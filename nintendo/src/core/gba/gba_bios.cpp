// The BIOS's calls (SWI), answered by the console when the player has not put the BIOS
// in: what each one does, as the documentation of the console describes them.
#include <cmath>

#include "gba.h"

namespace plumnin {

namespace {

constexpr double kPi = 3.14159265358979323846;

// sin and cos of an angle in 256ths of a turn, in 1.14 fixed point.
void sinCos(uint32_t angle, int32_t& s, int32_t& c) {
    const double a = static_cast<double>(angle & 0xFF) * 2.0 * kPi / 256.0;
    s = static_cast<int32_t>(std::lround(std::sin(a) * 16384.0));
    c = static_cast<int32_t>(std::lround(std::cos(a) * 16384.0));
}

}  // namespace

void GameBoyAdvance::buildStubBios() {
    // Just what the console needs when an interrupt comes: the vector jumps to a handler
    // that saves the registers, calls the game's handler (whose address the game keeps at
    // 03FFFFFC) and returns. The calls themselves are answered in hleBios().
    bios_.assign(0x4000, 0);
    auto put = [&](uint32_t at, uint32_t op) {
        for (int i = 0; i < 4; ++i) bios_[at + static_cast<uint32_t>(i)] = static_cast<uint8_t>(op >> (8 * i));
    };
    put(0x00, 0xEA00001E);  // b 0x80 (a reset goes to the cartridge, below)
    put(0x04, 0xE1B0F00E);  // movs pc, lr
    put(0x08, 0xE1B0F00E);  // movs pc, lr
    put(0x0C, 0xE25EF004);  // subs pc, lr, #4
    put(0x10, 0xE25EF008);  // subs pc, lr, #8
    put(0x18, 0xEA000042);  // b 0x128
    put(0x1C, 0xE25EF004);  // subs pc, lr, #4
    put(0x80, 0xE3A0E302);  // mov lr, #0x08000000
    put(0x84, 0xE12FFF1E);  // bx lr
    put(0x128, 0xE92D500F);  // stmfd sp!, {r0-r3, r12, lr}
    put(0x12C, 0xE3A00301);  // mov r0, #0x04000000
    put(0x130, 0xE28FE000);  // add lr, pc, #0
    put(0x134, 0xE510F004);  // ldr pc, [r0, #-4]
    put(0x138, 0xE8BD500F);  // ldmfd sp!, {r0-r3, r12, lr}
    put(0x13C, 0xE25EF004);  // subs pc, lr, #4
    // What the real BIOS has two instructions after that return, which reads of the BIOS
    // give back after an interrupt (games and tests look).
    put(0x144, 0xE55EC002);
}

bool GameBoyAdvance::softwareInterrupt(uint8_t number) {
    if (hasBios_ && !forceHle_) return false;
    hleBios(number);
    // A read of the BIOS after a call gives what its call handler fetched last.
    biosLatch_ = 0xE3A02004;
    return true;
}

void GameBoyAdvance::writeOut(uint32_t address, const std::vector<uint8_t>& data, bool halfwords) {
    if (halfwords) {
        for (size_t i = 0; i < data.size(); i += 2) {
            const uint16_t v = static_cast<uint16_t>(data[i] | (i + 1 < data.size() ? data[i + 1] << 8 : 0));
            write16(address + static_cast<uint32_t>(i), v, true);
        }
    } else {
        for (size_t i = 0; i < data.size(); ++i) write8(address + static_cast<uint32_t>(i), data[i], true);
    }
}

void GameBoyAdvance::hleIntrWait(bool discard, uint32_t flags) {
    ime_ = true;
    uint16_t seen = load16(0x03007FF8);
    if (discard && !intrWaiting_) {
        seen = static_cast<uint16_t>(seen & ~flags);
        store16(0x03007FF8, seen, 0xFFFF);
    }
    if (seen & flags) {
        store16(0x03007FF8, static_cast<uint16_t>(seen & ~flags), 0xFFFF);
        intrWaiting_ = false;
        return;
    }
    intrWaiting_ = true;
    // Not yet: halt, and call it again (without discarding) once an interrupt has been served.
    halted_ = true;
    cpu_.setReg(1, flags);
    cpu_.repeat();
}

void GameBoyAdvance::hleCpuSet(bool fast) {
    uint32_t src = cpu_.reg(0), dst = cpu_.reg(1);
    const uint32_t control = cpu_.reg(2);
    uint32_t count = control & 0x1FFFFF;
    const bool fill = control & (1u << 24);
    const bool wide = fast || (control & (1u << 26));
    if (fast) count = (count + 7) & ~7u;
    if (wide) {
        src &= ~3u;
        dst &= ~3u;
        const uint32_t first = read32(src, false);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t v = fill ? first : read32(src + i * 4, true);
            write32(dst + i * 4, v, true);
        }
    } else {
        src &= ~1u;
        dst &= ~1u;
        const uint16_t first = read16(src, false);
        for (uint32_t i = 0; i < count; ++i) {
            const uint16_t v = fill ? first : read16(src + i * 2, true);
            write16(dst + i * 2, v, true);
        }
    }
}

void GameBoyAdvance::hleBitUnpack() {
    uint32_t src = cpu_.reg(0), dst = cpu_.reg(1) & ~3u;
    const uint32_t info = cpu_.reg(2);
    const uint32_t length = read16(info, false);
    const uint32_t srcWidth = read8(info + 2, false), dstWidth = read8(info + 3, false);
    uint32_t offset = read32(info + 4, false);
    const bool zeros = offset >> 31;
    offset &= 0x7FFFFFFF;
    if (!srcWidth || srcWidth > 8 || !dstWidth || dstWidth > 32) return;
    uint32_t out = 0, bits = 0;
    const uint32_t mask = (1u << srcWidth) - 1;
    for (uint32_t i = 0; i < length; ++i) {
        const uint8_t b = read8(src++, true);
        for (uint32_t s = 0; s < 8; s += srcWidth) {
            uint32_t v = (b >> s) & mask;
            if (v || zeros) v += offset;
            out |= (dstWidth == 32 ? v : (v & ((1u << dstWidth) - 1))) << bits;
            bits += dstWidth;
            if (bits >= 32) {
                write32(dst, out, true);
                dst += 4;
                out = 0;
                bits = 0;
            }
        }
    }
}

void GameBoyAdvance::hleLz77(bool vram) {
    uint32_t src = cpu_.reg(0);
    const uint32_t header = read32(src & ~3u, false);
    const size_t size = header >> 8;
    src += 4;
    std::vector<uint8_t> out;
    out.reserve(size);
    while (out.size() < size) {
        uint8_t flags = read8(src++, true);
        for (int i = 0; i < 8 && out.size() < size; ++i, flags = static_cast<uint8_t>(flags << 1)) {
            if (flags & 0x80) {
                const uint8_t b0 = read8(src++, true), b1 = read8(src++, true);
                const size_t length = (b0 >> 4) + 3u, back = ((b0 & 0xFu) << 8 | b1) + 1u;
                for (size_t k = 0; k < length && out.size() < size; ++k)
                    out.push_back(back <= out.size() ? out[out.size() - back] : 0);
            } else {
                out.push_back(read8(src++, true));
            }
        }
    }
    writeOut(cpu_.reg(1), out, vram);
}

void GameBoyAdvance::hleHuffman() {
    const uint32_t src = cpu_.reg(0) & ~3u;
    uint32_t dst = cpu_.reg(1) & ~3u;
    const uint32_t header = read32(src, false);
    const uint32_t width = header & 15, size = header >> 8;
    if (width != 4 && width != 8) return;
    const uint32_t tree = src + 4;
    const uint32_t root = tree + 1;
    uint32_t data = tree + (read8(tree, true) + 1u) * 2;
    uint32_t node = root;
    uint8_t value = read8(root, true);
    uint32_t out = 0, bits = 0, written = 0;
    while (written < size) {
        const uint32_t word = read32(data, true);
        data += 4;
        for (int bit = 31; bit >= 0 && written < size; --bit) {
            const uint32_t dir = word >> bit & 1;
            const uint32_t child = (node & ~1u) + (value & 0x3Fu) * 2 + 2 + dir;
            const bool leaf = dir ? (value & 0x40) : (value & 0x80);
            if (leaf) {
                out |= static_cast<uint32_t>(read8(child, true) & ((1u << width) - 1)) << bits;
                bits += width;
                node = root;
                value = read8(root, true);
                if (bits == 32) {
                    write32(dst, out, true);
                    dst += 4;
                    written += 4;
                    out = 0;
                    bits = 0;
                }
            } else {
                node = child;
                value = read8(child, true);
            }
        }
    }
}

void GameBoyAdvance::hleRunLength(bool vram) {
    uint32_t src = cpu_.reg(0);
    const uint32_t header = read32(src & ~3u, false);
    const size_t size = header >> 8;
    src += 4;
    std::vector<uint8_t> out;
    out.reserve(size);
    while (out.size() < size) {
        const uint8_t flag = read8(src++, true);
        if (flag & 0x80) {
            const size_t length = (flag & 0x7Fu) + 3u;
            const uint8_t b = read8(src++, true);
            for (size_t k = 0; k < length && out.size() < size; ++k) out.push_back(b);
        } else {
            const size_t length = (flag & 0x7Fu) + 1u;
            for (size_t k = 0; k < length && out.size() < size; ++k) out.push_back(read8(src++, true));
        }
    }
    writeOut(cpu_.reg(1), out, vram);
}

void GameBoyAdvance::hleDiff(bool sixteen, bool vram) {
    uint32_t src = cpu_.reg(0);
    const uint32_t header = read32(src & ~3u, false);
    const size_t size = header >> 8;
    src += 4;
    std::vector<uint8_t> out;
    out.reserve(size);
    if (sixteen) {
        uint16_t v = 0;
        while (out.size() < size) {
            v = static_cast<uint16_t>(v + read16(src, true));
            src += 2;
            out.push_back(static_cast<uint8_t>(v));
            out.push_back(static_cast<uint8_t>(v >> 8));
        }
    } else {
        uint8_t v = 0;
        while (out.size() < size) {
            v = static_cast<uint8_t>(v + read8(src++, true));
            out.push_back(v);
        }
    }
    writeOut(cpu_.reg(1), out, vram || sixteen);
}

void GameBoyAdvance::hleBgAffine() {
    uint32_t src = cpu_.reg(0), dst = cpu_.reg(1);
    const uint32_t count = cpu_.reg(2);
    for (uint32_t i = 0; i < count; ++i, src += 20, dst += 16) {
        const int32_t ox = static_cast<int32_t>(read32(src, true)), oy = static_cast<int32_t>(read32(src + 4, true));
        const int32_t dx = static_cast<int16_t>(read16(src + 8, true)), dy = static_cast<int16_t>(read16(src + 10, true));
        const int32_t sx = static_cast<int16_t>(read16(src + 12, true)), sy = static_cast<int16_t>(read16(src + 14, true));
        int32_t s, c;
        sinCos(read16(src + 16, true) >> 8, s, c);
        const int32_t pa = (sx * c) >> 14, pb = -((sx * s) >> 14), pc = (sy * s) >> 14, pd = (sy * c) >> 14;
        write16(dst, static_cast<uint16_t>(pa), true);
        write16(dst + 2, static_cast<uint16_t>(pb), true);
        write16(dst + 4, static_cast<uint16_t>(pc), true);
        write16(dst + 6, static_cast<uint16_t>(pd), true);
        write32(dst + 8, static_cast<uint32_t>(ox - (pa * dx + pb * dy)), true);
        write32(dst + 12, static_cast<uint32_t>(oy - (pc * dx + pd * dy)), true);
    }
}

void GameBoyAdvance::hleObjAffine() {
    uint32_t src = cpu_.reg(0), dst = cpu_.reg(1);
    const uint32_t count = cpu_.reg(2), stride = cpu_.reg(3);
    for (uint32_t i = 0; i < count; ++i, src += 8) {
        const int32_t sx = static_cast<int16_t>(read16(src, true)), sy = static_cast<int16_t>(read16(src + 2, true));
        int32_t s, c;
        sinCos(read16(src + 4, true) >> 8, s, c);
        const int32_t p[4] = {(sx * c) >> 14, -((sx * s) >> 14), (sy * s) >> 14, (sy * c) >> 14};
        for (int k = 0; k < 4; ++k) {
            write16(dst, static_cast<uint16_t>(p[k]), true);
            dst += stride;
        }
    }
}

void GameBoyAdvance::hleRegisterRamReset(uint32_t flags) {
    if (flags & 0x01) ewram_.fill(0);
    if (flags & 0x02) std::fill(iwram_.begin(), iwram_.begin() + 0x7E00, uint8_t{0});
    if (flags & 0x04) ppu_.palette.fill(0);
    if (flags & 0x08) ppu_.vram.fill(0);
    if (flags & 0x10) ppu_.oam.fill(0);
    if (flags & 0x40) {
        syncSound();
        apu_.resetGba();
        soundcntH_ = soundcntX_ = 0;
        fifo_ = {};
    }
    if (flags & 0x80) {
        for (uint32_t r = 0x08; r < 0x56; ++r) ppu_.write(r, 0);
        ppu_.write(0x21, 1);
        ppu_.write(0x27, 1);
        ppu_.write(0x31, 1);
        ppu_.write(0x37, 1);
    }
    // It always leaves the screen in forced blank.
    ppu_.write(0, 0x80);
    ppu_.write(1, 0);
}

void GameBoyAdvance::hleSoftReset() {
    const bool ram = iwram_[0x7FFA] != 0;
    std::fill(iwram_.begin() + 0x7E00, iwram_.end(), uint8_t{0});
    cpu_.skipBios(ram ? 0x02000000 : 0x08000000);
}

void GameBoyAdvance::hleBios(uint8_t number) {
    now_ += 16;
    switch (number) {
        case 0x00: hleSoftReset(); break;
        case 0x01: hleRegisterRamReset(cpu_.reg(0)); break;
        case 0x02:
        case 0x03: halted_ = true; break;
        case 0x04: hleIntrWait(cpu_.reg(0) != 0, cpu_.reg(1)); break;
        case 0x05: hleIntrWait(true, 1); break;
        case 0x06:
        case 0x07: {
            const int64_t a = static_cast<int32_t>(cpu_.reg(number == 6 ? 0 : 1));
            const int64_t b = static_cast<int32_t>(cpu_.reg(number == 6 ? 1 : 0));
            if (b == 0) {
                cpu_.setReg(0, a < 0 ? 0xFFFFFFFFu : 1u);
                cpu_.setReg(1, static_cast<uint32_t>(a));
                cpu_.setReg(3, 1);
                break;
            }
            const int64_t q = a / b, r = a % b;
            cpu_.setReg(0, static_cast<uint32_t>(q));
            cpu_.setReg(1, static_cast<uint32_t>(r));
            cpu_.setReg(3, static_cast<uint32_t>(q < 0 ? -q : q));
            break;
        }
        case 0x08: {
            const uint32_t v = cpu_.reg(0);
            uint32_t r = static_cast<uint32_t>(std::sqrt(static_cast<double>(v)));
            while (static_cast<uint64_t>(r) * r > v) --r;
            while (static_cast<uint64_t>(r + 1) * (r + 1) <= v) ++r;
            cpu_.setReg(0, r);
            break;
        }
        case 0x09: {
            // The BIOS's polynomial for the arctangent of a 1.14 number.
            const int32_t x = static_cast<int32_t>(cpu_.reg(0));
            const int32_t a = -((x * x) >> 14);
            int32_t b = ((0xA9 * a) >> 14) + 0x390;
            b = ((b * a) >> 14) + 0x91C;
            b = ((b * a) >> 14) + 0xFB6;
            b = ((b * a) >> 14) + 0x16AA;
            b = ((b * a) >> 14) + 0x2081;
            b = ((b * a) >> 14) + 0x3651;
            b = ((b * a) >> 14) + 0xA2F9;
            cpu_.setReg(0, static_cast<uint32_t>((static_cast<int64_t>(x) * b) >> 16));
            break;
        }
        case 0x0A: {
            const double x = static_cast<int16_t>(cpu_.reg(0)), y = static_cast<int16_t>(cpu_.reg(1));
            double t = std::atan2(y, x) / (2.0 * kPi);
            if (t < 0) t += 1.0;
            cpu_.setReg(0, static_cast<uint32_t>(std::lround(t * 65536.0)) & 0xFFFF);
            break;
        }
        case 0x0B: hleCpuSet(false); break;
        case 0x0C: hleCpuSet(true); break;
        case 0x0D: cpu_.setReg(0, 0xBAAE187F); break;
        case 0x0E: hleBgAffine(); break;
        case 0x0F: hleObjAffine(); break;
        case 0x10: hleBitUnpack(); break;
        case 0x11: hleLz77(false); break;
        case 0x12: hleLz77(true); break;
        case 0x13: hleHuffman(); break;
        case 0x14: hleRunLength(false); break;
        case 0x15: hleRunLength(true); break;
        case 0x16: hleDiff(false, false); break;
        case 0x17: hleDiff(false, true); break;
        case 0x18: hleDiff(true, true); break;
        case 0x19: soundbias_ = static_cast<uint16_t>((soundbias_ & 0xFC00) | (cpu_.reg(0) ? 0x200 : 0)); break;
        case 0x1F: {
            const uint32_t freq = read32(cpu_.reg(0) + 4, false);
            const double key = static_cast<double>(cpu_.reg(1)) + static_cast<double>(cpu_.reg(2)) / 256.0;
            cpu_.setReg(0, static_cast<uint32_t>(static_cast<double>(freq) / std::pow(2.0, (180.0 - key) / 12.0)));
            break;
        }
        case 0x25: cpu_.setReg(0, 1); break;  // MultiBoot: nobody at the other end
        default: break;                        // the BIOS's own sound driver and the rest: nothing
    }
}

}  // namespace plumnin
