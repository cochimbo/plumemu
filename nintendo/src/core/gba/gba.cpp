#include "gba.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"

namespace plumnin {

namespace {

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// The Game Boy's sound registers (FF10-FF26) where the Advance has them, from 04000060.
uint16_t soundRegister(uint32_t offset) {
    static const uint8_t kMap[0x28] = {
        0x10, 0,    0x11, 0x12, 0x13, 0x14, 0, 0,  // 60-67
        0x16, 0x17, 0,    0,    0x18, 0x19, 0, 0,  // 68-6F
        0x1A, 0,    0x1B, 0x1C, 0x1D, 0x1E, 0, 0,  // 70-77
        0x20, 0x21, 0,    0,    0x22, 0x23, 0, 0,  // 78-7F
        0x24, 0x25, 0,    0,    0x26, 0,    0, 0,  // 80-87
    };
    if (offset < 0x60 || offset >= 0x88) return 0;
    const uint8_t r = kMap[offset - 0x60];
    return r ? static_cast<uint16_t>(0xFF00 | r) : 0;
}

constexpr uint32_t kPrescale[4] = {1, 64, 256, 1024};

// The computer's local time, as seconds since 1970 as if it were UTC.
int64_t localNow() {
    const std::time_t t = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    utc.tm_isdst = -1;
    const std::time_t asLocal = std::mktime(&utc);
    return static_cast<int64_t>(t) + static_cast<int64_t>(t - asLocal);
}

std::string& biosFile() {
    static std::string path;
    return path;
}

}  // namespace

void GameBoyAdvance::setBiosFile(std::string path) { biosFile() = std::move(path); }

GameBoyAdvance::GameBoyAdvance() : frame_(std::make_unique<VideoFrame>()) {
    VideoFrame& f = *frame_;
    f.width = gba::kScreenWidth;
    f.height = gba::kScreenHeight;
    f.wideLeft = f.wideRight = 0;
    f.interlaced = false;
    f.aspectLines = gba::kScreenHeight;
    f.screenAspect = 1.5f;
    cpu_.setBus(this);
    ppu_.setFrame(frame_.get());
    apu_.setSampleRate(44100);
}

GameBoyAdvance::~GameBoyAdvance() = default;

bool GameBoyAdvance::insert(const std::vector<uint8_t>& rom, std::string* error) {
    if (rom.size() < 0xC0 || rom.size() > 0x2000000) {
        if (error) *error = tr("no es un cartucho de Game Boy Advance");
        return false;
    }
    cart_.load(rom);
    bios_.clear();
    if (!biosFile().empty()) {
        std::ifstream in(std::filesystem::u8path(biosFile()), std::ios::binary);
        bios_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (bios_.size() != 0x4000) bios_ = findFirmware("gba_bios.bin");
    if (bios_.empty()) bios_ = findFirmware("gba.bin");
    hasBios_ = bios_.size() == 0x4000;
    if (!hasBios_) bios_.clear();
    loadNotice_ = hasBios_ ? std::string() : tr("Sin la BIOS de la Game Boy Advance (gba_bios.bin): el juego arranca sin su logo y plumemu hace lo que ella haría.");
    ramCheats_.clear();
    powerCycle();
    return true;
}

void GameBoyAdvance::powerCycle() {
    ewram_.fill(0);
    iwram_.fill(0);
    reset();
}

void GameBoyAdvance::reset() {
    cart_.reset();
    cart_.setClockBase(localNow());
    ppu_.reset();
    apu_.resetGba();
    ie_ = if_ = 0;
    ime_ = false;
    dispstat_ = vcount_ = 0;
    keycnt_ = 0;
    keys_ = 0x3FF;
    soundcntH_ = soundcntX_ = 0;
    soundbias_ = 0x200;
    postflg_ = 0;
    halted_ = false;
    intrWaiting_ = false;
    sio_.fill(0);
    rcnt_ = 0x8000;
    dma_ = {};
    dmaActive_ = -1;
    timers_ = {};
    fifo_ = {};
    now_ = soundAt_ = timersAt_ = sequencerAt_ = lineStart_ = 0;
    waitcnt_ = 0;
    updateWaits();
    if (hasBios_ && !forceHle_) {
        cpu_.reset();
        biosLatch_ = 0;
    } else {
        buildStubBios();
        cpu_.skipBios(0x08000000);
        postflg_ = 1;
        biosLatch_ = 0xE129F000;
    }
    forgetLoadedThumbnail();
}

void GameBoyAdvance::updateWaits() {
    static const int kN[4] = {4, 3, 2, 8};
    const int sram = kN[waitcnt_ & 3];
    const int n0 = kN[waitcnt_ >> 2 & 3], s0 = (waitcnt_ & 0x10) ? 1 : 2;
    const int n1 = kN[waitcnt_ >> 5 & 3], s1 = (waitcnt_ & 0x80) ? 1 : 4;
    const int n2 = kN[waitcnt_ >> 8 & 3], s2 = (waitcnt_ & 0x400) ? 1 : 8;
    prefetch_ = waitcnt_ & 0x4000;
    for (int r = 0; r < 16; ++r) waitN16_[r] = waitS16_[r] = waitN32_[r] = waitS32_[r] = 1;
    waitN16_[2] = waitS16_[2] = 3;
    waitN32_[2] = waitS32_[2] = 6;
    waitN32_[5] = waitS32_[5] = waitN32_[6] = waitS32_[6] = 2;
    const int ws[3][2] = {{n0, s0}, {n1, s1}, {n2, s2}};
    for (int i = 0; i < 3; ++i)
        for (int r = 8 + i * 2; r < 10 + i * 2; ++r) {
            waitN16_[r] = 1 + ws[i][0];
            waitS16_[r] = 1 + ws[i][1];
            waitN32_[r] = waitN16_[r] + waitS16_[r];
            waitS32_[r] = 2 * waitS16_[r];
        }
    for (int r = 14; r < 16; ++r) waitN16_[r] = waitS16_[r] = waitN32_[r] = waitS32_[r] = 1 + sram;
}

// ---- Memory ----

uint32_t GameBoyAdvance::biosRead32(uint32_t address) {
    // The BIOS only answers the code running inside it; the rest get the last thing it read.
    if (cpu_.current() < 0x4000 && dmaActive_ < 0) {
        const uint32_t a = address & 0x3FFC;
        biosLatch_ = static_cast<uint32_t>(bios_[a] | bios_[a + 1] << 8 | bios_[a + 2] << 16 | bios_[a + 3] << 24);
    }
    return biosLatch_;
}

uint16_t GameBoyAdvance::load16(uint32_t address) {
    switch (address >> 24) {
        case 0x00:
            if (address < 0x4000) return static_cast<uint16_t>(biosRead32(address) >> ((address & 2) * 8));
            break;
        case 0x02: {
            const uint32_t a = address & 0x3FFFE;
            return static_cast<uint16_t>(ewram_[a] | ewram_[a + 1] << 8);
        }
        case 0x03: {
            const uint32_t a = address & 0x7FFE;
            return static_cast<uint16_t>(iwram_[a] | iwram_[a + 1] << 8);
        }
        case 0x04:
            if ((address & 0xFFFFFF) < 0x400) return ioRead16(address & 0x3FE);
            break;
        case 0x05: {
            const uint32_t a = address & 0x3FE;
            return static_cast<uint16_t>(ppu_.palette[a] | ppu_.palette[a + 1] << 8);
        }
        case 0x06: {
            uint32_t a = address & 0x1FFFE;
            if (a >= 0x18000) a -= 0x8000;
            return static_cast<uint16_t>(ppu_.vram[a] | ppu_.vram[a + 1] << 8);
        }
        case 0x07: {
            const uint32_t a = address & 0x3FE;
            return static_cast<uint16_t>(ppu_.oam[a] | ppu_.oam[a + 1] << 8);
        }
        case 0x08:
        case 0x09:
        case 0x0A:
        case 0x0B:
        case 0x0C:
        case 0x0D:
            if (cart_.isEepromAddress(address)) return cart_.readEeprom();
            return cart_.read16(address & 0x1FFFFFE);
        case 0x0E:
        case 0x0F: return static_cast<uint16_t>(cart_.readSave(address) * 0x0101);
        default: break;
    }
    return static_cast<uint16_t>(cpu_.openBus() >> ((address & 2) * 8));
}

uint8_t GameBoyAdvance::load8(uint32_t address) {
    if ((address >> 24) == 0x0E || (address >> 24) == 0x0F) return cart_.readSave(address);
    return static_cast<uint8_t>(load16(address & ~1u) >> ((address & 1) * 8));
}

uint32_t GameBoyAdvance::read32(uint32_t address, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, true));
    address &= ~3u;
    if ((address >> 24) == 0 && address < 0x4000) return biosRead32(address);
    if ((address >> 24) >= 0x0E) return cart_.readSave(address) * 0x01010101u;
    return static_cast<uint32_t>(load16(address)) | static_cast<uint32_t>(load16(address + 2)) << 16;
}

uint16_t GameBoyAdvance::read16(uint32_t address, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, false));
    return load16(address & ~1u);
}

uint8_t GameBoyAdvance::read8(uint32_t address, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, false));
    return load8(address);
}

uint32_t GameBoyAdvance::fetch32(uint32_t address, bool seq) {
    const uint32_t r = address >> 24;
    if (prefetch_ && seq && r >= 8 && r < 0x0E) now_ += 2;
    else now_ += static_cast<uint64_t>(waits(address, seq, true));
    address &= ~3u;
    if (r == 0 && address < 0x4000) {
        // What the BIOS answers others is what it fetched last.
        const uint32_t a = address & 0x3FFC;
        biosLatch_ = static_cast<uint32_t>(bios_[a] | bios_[a + 1] << 8 | bios_[a + 2] << 16 | bios_[a + 3] << 24);
        return biosLatch_;
    }
    return static_cast<uint32_t>(load16(address)) | static_cast<uint32_t>(load16(address + 2)) << 16;
}

uint16_t GameBoyAdvance::fetch16(uint32_t address, bool seq) {
    const uint32_t r = address >> 24;
    if (prefetch_ && seq && r >= 8 && r < 0x0E) now_ += 1;
    else now_ += static_cast<uint64_t>(waits(address, seq, false));
    address &= ~1u;
    if (r == 0 && address < 0x4000) {
        const uint32_t a = address & 0x3FFC;
        biosLatch_ = static_cast<uint32_t>(bios_[a] | bios_[a + 1] << 8 | bios_[a + 2] << 16 | bios_[a + 3] << 24);
        return static_cast<uint16_t>(biosLatch_ >> ((address & 2) * 8));
    }
    return load16(address);
}

void GameBoyAdvance::store16(uint32_t address, uint16_t value, uint16_t mask) {
    auto put = [&](uint8_t* p) {
        if (mask & 0x00FF) p[0] = static_cast<uint8_t>(value);
        if (mask & 0xFF00) p[1] = static_cast<uint8_t>(value >> 8);
    };
    switch (address >> 24) {
        case 0x02: put(&ewram_[address & 0x3FFFE]); break;
        case 0x03: put(&iwram_[address & 0x7FFE]); break;
        case 0x04:
            if ((address & 0xFFFFFF) < 0x400) ioWrite16(address & 0x3FE, value, mask);
            break;
        case 0x05: put(&ppu_.palette[address & 0x3FE]); break;
        case 0x06: {
            uint32_t a = address & 0x1FFFE;
            if (a >= 0x18000) a -= 0x8000;
            put(&ppu_.vram[a]);
            break;
        }
        case 0x07: put(&ppu_.oam[address & 0x3FE]); break;
        case 0x08:
        case 0x09:
        case 0x0A:
        case 0x0B:
        case 0x0C:
        case 0x0D:
            if (cart_.isEepromAddress(address)) cart_.writeEeprom(value);
            else cart_.writeRom16(address & 0x1FFFFFE, value);
            break;
        default: break;
    }
}

void GameBoyAdvance::store8(uint32_t address, uint8_t value) {
    const uint32_t r = address >> 24;
    switch (r) {
        case 0x02: ewram_[address & 0x3FFFF] = value; break;
        case 0x03: iwram_[address & 0x7FFF] = value; break;
        case 0x04:
            if ((address & 0xFFFFFF) < 0x400) {
                const uint16_t shift = (address & 1) * 8;
                ioWrite16(address & 0x3FE, static_cast<uint16_t>(value << shift), static_cast<uint16_t>(0xFF << shift));
            }
            break;
        case 0x05: {
            // 8-bit writes to the palette and the backgrounds' VRAM write the byte twice;
            // to the sprites' VRAM and to OAM, nothing.
            const uint32_t a = address & 0x3FE;
            ppu_.palette[a] = ppu_.palette[a + 1] = value;
            break;
        }
        case 0x06: {
            uint32_t a = address & 0x1FFFE;
            if (a >= 0x18000) a -= 0x8000;
            if (a < (ppu_.inBitmapMode() ? 0x14000u : 0x10000u)) ppu_.vram[a] = ppu_.vram[a + 1] = value;
            break;
        }
        case 0x0E:
        case 0x0F: cart_.writeSave(address, value); break;
        default: break;
    }
}

void GameBoyAdvance::write32(uint32_t address, uint32_t value, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, true));
    if ((address >> 24) >= 0x0E) {
        // The 8-bit bus takes the byte the address points at.
        cart_.writeSave(address, static_cast<uint8_t>(value >> ((address & 3) * 8)));
        return;
    }
    address &= ~3u;
    store16(address, static_cast<uint16_t>(value), 0xFFFF);
    store16(address + 2, static_cast<uint16_t>(value >> 16), 0xFFFF);
}

void GameBoyAdvance::write16(uint32_t address, uint16_t value, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, false));
    if ((address >> 24) >= 0x0E) {
        cart_.writeSave(address, static_cast<uint8_t>(value >> ((address & 1) * 8)));
        return;
    }
    store16(address & ~1u, value, 0xFFFF);
}

void GameBoyAdvance::write8(uint32_t address, uint8_t value, bool seq) {
    now_ += static_cast<uint64_t>(waits(address, seq, false));
    store8(address, value);
}

uint32_t GameBoyAdvance::peek32(uint32_t address) {
    return static_cast<uint32_t>(load16(address & ~3u)) | static_cast<uint32_t>(load16((address & ~3u) + 2)) << 16;
}

// ---- Registers ----

uint16_t GameBoyAdvance::ioRead16(uint32_t offset) {
    if (offset < 0x58) {
        if (offset == 0x04) return dispstat_;
        if (offset == 0x06) return vcount_;
        return static_cast<uint16_t>(ppu_.read(offset) | ppu_.read(offset + 1) << 8);
    }
    if (offset >= 0x60 && offset < 0x88) {
        if (offset == 0x82) return soundcntH_ & 0x770F;
        syncSound();
        uint16_t v = 0;
        for (uint32_t i = 0; i < 2; ++i) {
            const uint16_t r = soundRegister(offset + i);
            if (r) v = static_cast<uint16_t>(v | apu_.read(r) << (8 * i));
        }
        if (offset == 0x84) v &= 0x8F;
        // The lengths and frequencies cannot be read back.
        if (offset == 0x64 || offset == 0x6C || offset == 0x74 || offset == 0x7C) v &= 0x4000;
        if (offset == 0x62 || offset == 0x68) v &= 0xFFC0;
        if (offset == 0x72) v &= 0xE000;
        if (offset == 0x78) v &= 0xFF00;
        if (offset == 0x70) v = static_cast<uint16_t>(v & 0xE0);
        return v;
    }
    if (offset == 0x88) return soundbias_;
    if (offset >= 0x90 && offset < 0xA0) {
        syncSound();
        return static_cast<uint16_t>(apu_.read(static_cast<uint16_t>(0xFF30 + offset - 0x90)) |
                                     apu_.read(static_cast<uint16_t>(0xFF31 + offset - 0x90)) << 8);
    }
    if (offset >= 0xB0 && offset < 0xE0) {
        const uint32_t n = (offset - 0xB0) / 12, r = (offset - 0xB0) % 12;
        if (r == 10) return dma_[n].control & (n == 3 ? 0xFFE0 : 0xF7E0);
        return 0;
    }
    if (offset >= 0x100 && offset < 0x110) {
        const Timer& t = timers_[(offset - 0x100) / 4];
        return (offset & 2) ? t.control : t.counter;
    }
    if (offset >= 0x120 && offset < 0x130) return static_cast<uint16_t>(sio_[offset - 0x120] | sio_[offset - 0x11F] << 8);
    switch (offset) {
        case 0x130: return keys_;
        case 0x132: return keycnt_;
        case 0x134: return rcnt_;
        case 0x200: return ie_;
        case 0x202: return if_;
        case 0x204: return waitcnt_;
        case 0x208: return ime_ ? 1 : 0;
        case 0x300: return postflg_;
        default: return 0;
    }
}

void GameBoyAdvance::ioWrite16(uint32_t offset, uint16_t value, uint16_t mask) {
    auto merge = [&](uint16_t old) { return static_cast<uint16_t>((old & ~mask) | (value & mask)); };
    if (offset < 0x58) {
        if (offset == 0x04) {
            dispstat_ = static_cast<uint16_t>((dispstat_ & 0x0007) | (merge(dispstat_) & 0xFF38));
            return;
        }
        if (offset == 0x06) return;
        if (mask & 0x00FF) ppu_.write(offset, static_cast<uint8_t>(value));
        if (mask & 0xFF00) ppu_.write(offset + 1, static_cast<uint8_t>(value >> 8));
        return;
    }
    if (offset >= 0x60 && offset < 0x88) {
        if (offset == 0x82) {
            soundcntH_ = merge(soundcntH_);
            if (soundcntH_ & 0x0800) fifo_[0] = Fifo{};
            if (soundcntH_ & 0x8000) fifo_[1] = Fifo{};
            soundcntH_ &= 0x770F;
            syncSound();
            return;
        }
        syncSound();
        if (offset == 0x84 && (mask & 0xFF)) soundcntX_ = value & 0x80;
        for (uint32_t i = 0; i < 2; ++i) {
            if (!(mask & (0xFF << (8 * i)))) continue;
            const uint16_t r = soundRegister(offset + i);
            if (r) apu_.write(r, static_cast<uint8_t>(value >> (8 * i)));
        }
        return;
    }
    if (offset == 0x88) {
        soundbias_ = merge(soundbias_);
        return;
    }
    if (offset >= 0x90 && offset < 0xA0) {
        syncSound();
        if (mask & 0xFF) apu_.write(static_cast<uint16_t>(0xFF30 + offset - 0x90), static_cast<uint8_t>(value));
        if (mask & 0xFF00) apu_.write(static_cast<uint16_t>(0xFF31 + offset - 0x90), static_cast<uint8_t>(value >> 8));
        return;
    }
    if (offset >= 0xA0 && offset < 0xA8) {
        Fifo& f = fifo_[(offset - 0xA0) / 4];
        for (int i = 0; i < 2; ++i) {
            if (!(mask & (0xFF << (8 * i)))) continue;
            if (f.count < 32) {
                f.data[static_cast<size_t>((f.read + f.count) & 31)] = static_cast<int8_t>(value >> (8 * i));
                ++f.count;
            }
        }
        return;
    }
    if (offset >= 0xB0 && offset < 0xE0) {
        const int n = static_cast<int>((offset - 0xB0) / 12);
        const uint32_t r = (offset - 0xB0) % 12;
        Dma& d = dma_[static_cast<size_t>(n)];
        switch (r) {
            case 0: d.sad = (d.sad & 0xFFFF0000u) | merge(static_cast<uint16_t>(d.sad)); break;
            case 2: d.sad = (d.sad & 0xFFFFu) | static_cast<uint32_t>(merge(static_cast<uint16_t>(d.sad >> 16))) << 16; break;
            case 4: d.dad = (d.dad & 0xFFFF0000u) | merge(static_cast<uint16_t>(d.dad)); break;
            case 6: d.dad = (d.dad & 0xFFFFu) | static_cast<uint32_t>(merge(static_cast<uint16_t>(d.dad >> 16))) << 16; break;
            case 8: d.cnt = merge(d.cnt); break;
            default: {
                const uint16_t old = d.control;
                d.control = merge(d.control);
                dmaControl(n, old, d.control);
                break;
            }
        }
        return;
    }
    if (offset >= 0x100 && offset < 0x110) {
        Timer& t = timers_[(offset - 0x100) / 4];
        catchUp(0);
        if (offset & 2) {
            const uint16_t old = t.control;
            t.control = merge(t.control) & 0xC7;
            if (!(old & 0x80) && (t.control & 0x80)) {
                t.counter = t.reload;
                t.sub = 0;
            }
        } else {
            t.reload = merge(t.reload);
        }
        return;
    }
    if (offset >= 0x120 && offset < 0x130) {
        if (mask & 0xFF) sio_[offset - 0x120] = static_cast<uint8_t>(value);
        if (mask & 0xFF00) sio_[offset - 0x11F] = static_cast<uint8_t>(value >> 8);
        // A transfer started with no one at the other end ends at once.
        if (offset == 0x128 && (sio_[8] & 0x80)) {
            sio_[8] &= 0x7F;
            if (sio_[9] & 0x40) raise(7);
        }
        return;
    }
    switch (offset) {
        case 0x132:
            keycnt_ = merge(keycnt_);
            checkKeypad();
            break;
        case 0x134: rcnt_ = merge(rcnt_); break;
        case 0x200: ie_ = merge(ie_) & 0x3FFF; break;
        case 0x202: if_ = static_cast<uint16_t>(if_ & ~(value & mask)); break;
        case 0x204:
            waitcnt_ = merge(waitcnt_) & 0x5FFF;
            updateWaits();
            break;
        case 0x208:
            if (mask & 1) ime_ = value & 1;
            break;
        case 0x300:
            if (mask & 0xFF) postflg_ = value & 1;
            if (mask & 0xFF00) halted_ = true;  // HALTCNT: halt or stop, both until an interrupt
            break;
        default: break;
    }
}

void GameBoyAdvance::checkKeypad() {
    if (!(keycnt_ & 0x4000)) return;
    const uint16_t pressed = static_cast<uint16_t>(~keys_ & 0x3FF), want = keycnt_ & 0x3FF;
    const bool hit = (keycnt_ & 0x8000) ? (pressed & want) == want && want : (pressed & want) != 0;
    if (hit) raise(12);
}

// ---- DMA ----

void GameBoyAdvance::dmaControl(int n, uint16_t old, uint16_t value) {
    if ((old & 0x8000) || !(value & 0x8000)) return;
    Dma& d = dma_[static_cast<size_t>(n)];
    d.src = d.sad & (n == 0 ? 0x07FFFFFFu : 0x0FFFFFFFu);
    d.dst = d.dad & (n == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu);
    const uint32_t cnt = n == 3 ? d.cnt : (d.cnt & 0x3FFFu);
    d.count = cnt ? cnt : (n == 3 ? 0x10000u : 0x4000u);
    if (n == 3 && cart_.isEepromAddress(d.dst)) cart_.eepromDmaHint(d.count);
    if (((value >> 12) & 3) == 0) runDma(n);
}

void GameBoyAdvance::dmaTrigger(int timing) {
    for (int n = 0; n < 4; ++n) {
        const Dma& d = dma_[static_cast<size_t>(n)];
        if ((d.control & 0x8000) && ((d.control >> 12) & 3) == timing) runDma(n);
    }
}

void GameBoyAdvance::runDma(int n) {
    Dma& d = dma_[static_cast<size_t>(n)];
    const int timing = d.control >> 12 & 3;
    const bool sound = timing == 3 && (n == 1 || n == 2);
    const bool wide = sound || (d.control & 0x400);
    const int srcCtl = d.control >> 7 & 3, dstCtl = sound ? 2 : (d.control >> 5 & 3);
    const uint32_t step = wide ? 4 : 2;
    const uint32_t count = sound ? 4 : d.count;
    const int was = dmaActive_;
    dmaActive_ = n;
    now_ += 2;
    bool seq = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (wide) {
            const uint32_t v = read32(d.src, seq);
            write32(d.dst, v, seq);
        } else {
            const uint16_t v = read16(d.src, seq);
            write16(d.dst, v, seq);
        }
        seq = true;
        if (srcCtl == 0 || srcCtl == 3) d.src += step;
        else if (srcCtl == 1) d.src -= step;
        if (dstCtl == 0 || dstCtl == 3) d.dst += step;
        else if (dstCtl == 1) d.dst -= step;
    }
    dmaActive_ = was;
    if (d.control & 0x4000) raise(8 + n);
    if ((d.control & 0x200) && timing != 0) {
        const uint32_t cnt = n == 3 ? d.cnt : (d.cnt & 0x3FFFu);
        d.count = cnt ? cnt : (n == 3 ? 0x10000u : 0x4000u);
        if (dstCtl == 3) d.dst = d.dad & (n == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu);
    } else {
        d.control &= 0x7FFF;
    }
}

void GameBoyAdvance::soundFifoRequest(int fifo) {
    for (int n = 1; n <= 2; ++n) {
        const Dma& d = dma_[static_cast<size_t>(n)];
        if ((d.control & 0x8000) && ((d.control >> 12) & 3) == 3 && (d.dad & 0x0FFFFFFF) == 0x040000A0u + 4u * static_cast<uint32_t>(fifo)) {
            runDma(n);
            return;
        }
    }
}

// ---- Timers and sound ----

void GameBoyAdvance::catchUp(uint64_t) {
    if (now_ > timersAt_) {
        tickTimers(now_ - timersAt_);
        timersAt_ = now_;
    }
}

void GameBoyAdvance::tickTimers(uint64_t cycles) {
    for (int n = 0; n < 4; ++n) {
        Timer& t = timers_[static_cast<size_t>(n)];
        if (!(t.control & 0x80) || (n > 0 && (t.control & 4))) continue;
        const uint32_t pre = kPrescale[t.control & 3];
        const uint64_t total = static_cast<uint64_t>(t.sub) + cycles;
        uint64_t ticks = total / pre;
        t.sub = static_cast<uint32_t>(total % pre);
        while (ticks) {
            const uint64_t left = 0x10000u - t.counter;
            if (ticks < left) {
                t.counter = static_cast<uint16_t>(t.counter + ticks);
                break;
            }
            ticks -= left;
            t.counter = t.reload;
            timerOverflow(n);
        }
    }
}

void GameBoyAdvance::timerOverflow(int n) {
    Timer& t = timers_[static_cast<size_t>(n)];
    if (t.control & 0x40) raise(3 + n);
    if (n < 2) {
        bool changed = false;
        for (int f = 0; f < 2; ++f) {
            const bool timer1 = soundcntH_ & (f == 0 ? 0x400 : 0x4000);
            if ((timer1 ? 1 : 0) != n) continue;
            Fifo& q = fifo_[static_cast<size_t>(f)];
            if (!changed) syncSound();
            changed = true;
            if (q.count) {
                q.sample = q.data[q.read];
                q.read = (q.read + 1) & 31;
                --q.count;
            }
            if (q.count <= 16) soundFifoRequest(f);
        }
    }
    if (n < 3) {
        Timer& next = timers_[static_cast<size_t>(n + 1)];
        if ((next.control & 0x80) && (next.control & 4) && ++next.counter == 0) {
            next.counter = next.reload;
            timerOverflow(n + 1);
        }
    }
}

void GameBoyAdvance::syncSound() {
    while (soundAt_ + 4 <= now_) {
        const uint64_t chunk = std::min<uint64_t>(128, (now_ - soundAt_) & ~uint64_t{3});
        apu_.run(static_cast<int>(chunk / 4));
        soundAt_ += chunk;
        if (soundAt_ - sequencerAt_ >= 32768) {
            sequencerAt_ += 32768;
            apu_.frameSequencerClock();
        }
    }
    // The samples from here on, with the levels the FIFOs have now.
    static const int kPsg[4] = {1, 2, 4, 4};
    int left = 0, right = 0;
    if (soundcntX_ & 0x80) {
        const int a = fifo_[0].sample * ((soundcntH_ & 4) ? 4 : 2), b = fifo_[1].sample * ((soundcntH_ & 8) ? 4 : 2);
        if (soundcntH_ & 0x200) left += a;
        if (soundcntH_ & 0x100) right += a;
        if (soundcntH_ & 0x2000) left += b;
        if (soundcntH_ & 0x1000) right += b;
    }
    apu_.setGbaMix(kPsg[soundcntH_ & 3], left, right);
}

// ---- Running ----

void GameBoyAdvance::runUntil(uint64_t target) {
    while (now_ < target) {
        if (halted_) {
            if (ie_ & if_) {
                halted_ = false;
            } else {
                now_ += std::min<uint64_t>(target - now_, 64);
                catchUp(0);
                continue;
            }
        }
        cpu_.step(irqPending());
        catchUp(0);
    }
}

void GameBoyAdvance::runFrame() {
    const PadState& p = pads_[0];
    keys_ = static_cast<uint16_t>(~((p.a ? 1 : 0) | (p.b ? 2 : 0) | (p.select ? 4 : 0) | (p.start ? 8 : 0) | (p.right ? 16 : 0) |
                                    (p.left ? 32 : 0) | (p.up ? 64 : 0) | (p.down ? 128 : 0) | (p.r ? 256 : 0) | (p.l ? 512 : 0)) &
                                  0x3FF);
    // The cross cannot be pressed both ways at once.
    if (!(keys_ & 0x30)) keys_ |= 0x30;
    if (!(keys_ & 0xC0)) keys_ |= 0xC0;
    checkKeypad();
    applyRamCheats();
    ppu_.setDrawing(drawing_);
    for (int line = 0; line < gba::kLines; ++line) {
        vcount_ = static_cast<uint16_t>(line);
        dispstat_ &= static_cast<uint16_t>(~0x0006);
        if (line == (dispstat_ >> 8)) {
            dispstat_ |= 4;
            if (dispstat_ & 0x20) raise(2);
        }
        if (line == gba::kScreenHeight) {
            dispstat_ |= 1;
            if (dispstat_ & 0x08) raise(0);
            ppu_.vblank();
            dmaTrigger(1);
        } else if (line == gba::kLines - 1) {
            dispstat_ &= static_cast<uint16_t>(~1);
        }
        runUntil(lineStart_ + gba::kHdrawCycles);
        dispstat_ |= 2;
        if (dispstat_ & 0x10) raise(1);
        if (line < gba::kScreenHeight) {
            ppu_.renderLine(line);
            dmaTrigger(2);
        }
        runUntil(lineStart_ + gba::kCyclesPerLine);
        lineStart_ += gba::kCyclesPerLine;
        if (line % 16 == 15) syncSound();
    }
    syncSound();
    apu_.takeSamples(audio_.output());
    cart_.advanceClock(gba::kCyclesPerFrame);
    ++frames_;
    frame_->frameNumber = frames_;
}

// ---- Cheats, achievements, states ----

const char* GameBoyAdvance::cheatFormats() {
    return N_("una dirección y su valor (02001234:0F o 03004000:1234) o CodeBreaker sin cifrar (32001234 000F)");
}

CheatDecoder GameBoyAdvance::decoder() {
    return [](const std::string& text, CheatPatch* out, std::string* error) {
        std::string c;
        for (char ch : text)
            if (ch != '-' && ch != ' ') c += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        CheatPatch p;
        p.ram = true;
        auto hexOf = [&](const std::string& s, uint32_t& v) {
            if (s.empty() || s.size() > 8) return false;
            v = 0;
            for (char ch : s) {
                const int d = hexDigit(ch);
                if (d < 0) return false;
                v = v << 4 | static_cast<uint32_t>(d);
            }
            return true;
        };
        const size_t colon = c.find(':');
        uint32_t address = 0, value = 0;
        if (colon != std::string::npos) {
            const std::string v = c.substr(colon + 1);
            if (!hexOf(c.substr(0, colon), address) || !hexOf(v, value) || (v.size() != 2 && v.size() != 4)) {
                if (error) *error = tr("un código de Game Boy Advance es una dirección y su valor: 02001234:0F");
                return false;
            }
            p.byte = v.size() == 2;
        } else if (c.size() == 12 && (c[0] == '3' || c[0] == '8')) {
            // CodeBreaker: 3 writes a byte, 8 a halfword.
            if (!hexOf(c.substr(1, 7), address) || !hexOf(c.substr(8), value)) {
                if (error) *error = tr("el código CodeBreaker no es hexadecimal");
                return false;
            }
            p.byte = c[0] == '3';
        } else {
            if (error) *error = tr("un código de Game Boy Advance es una dirección y su valor: 02001234:0F");
            return false;
        }
        const uint32_t region = address >> 24;
        if (region != 2 && region != 3) {
            if (error) *error = tr("el código apunta fuera de la RAM (02xxxxxx o 03xxxxxx)");
            return false;
        }
        p.address = address;
        p.value = static_cast<uint16_t>(value);
        if (out) *out = p;
        return true;
    };
}

void GameBoyAdvance::setCheats(const std::vector<CheatPatch>& patches) {
    ramCheats_.clear();
    for (const CheatPatch& p : patches)
        if (p.ram) ramCheats_.push_back(p);
}

void GameBoyAdvance::applyRamCheats() {
    for (const CheatPatch& p : ramCheats_) {
        if (p.byte) store8(p.address, static_cast<uint8_t>(p.value));
        else store16(p.address & ~1u, p.value, 0xFFFF);
    }
}

std::vector<MemoryRegion> GameBoyAdvance::memoryMap() {
    // RetroAchievements' map of the Advance: the internal work RAM, then the external.
    return {{0x00000, iwram_.data(), iwram_.size()}, {0x08000, ewram_.data(), ewram_.size()}};
}

void GameBoyAdvance::saveBlocks(StateBlocks& blocks) {
    blocks.add("GACP", [&](StateWriter& w) { cpu_.state(w); });
    blocks.add("GAMM", [&](StateWriter& w) {
        w(ewram_, iwram_, ie_, if_, waitcnt_, ime_, dispstat_, vcount_, keycnt_, soundcntH_, soundcntX_, soundbias_, postflg_,
          halted_, intrWaiting_, sio_, rcnt_, biosLatch_, now_, soundAt_, timersAt_, sequencerAt_, lineStart_);
        for (Dma& d : dma_) w(d.sad, d.dad, d.cnt, d.control, d.src, d.dst, d.count);
        for (Timer& t : timers_) w(t.reload, t.control, t.counter, t.sub);
        for (Fifo& f : fifo_) {
            std::array<uint8_t, 32> bytes;
            for (size_t i = 0; i < 32; ++i) bytes[i] = static_cast<uint8_t>(f.data[i]);
            uint8_t s = static_cast<uint8_t>(f.sample);
            w(bytes, f.read, f.count, s);
        }
    });
    blocks.add("GAPP", [&](StateWriter& w) { ppu_.state(w); });
    blocks.add("GAAP", [&](StateWriter& w) {
        apu_.state(w);
        apu_.gbaState(w);
    });
    blocks.add("GACT", [&](StateWriter& w) { cart_.state(w); });
}

bool GameBoyAdvance::loadBlock(uint32_t id, StateReader& r) {
    if (id == fourcc("GACP")) {
        cpu_.state(r);
    } else if (id == fourcc("GAMM")) {
        r(ewram_, iwram_, ie_, if_, waitcnt_, ime_, dispstat_, vcount_, keycnt_, soundcntH_, soundcntX_, soundbias_, postflg_,
          halted_, intrWaiting_, sio_, rcnt_, biosLatch_, now_, soundAt_, timersAt_, sequencerAt_, lineStart_);
        for (Dma& d : dma_) r(d.sad, d.dad, d.cnt, d.control, d.src, d.dst, d.count);
        for (Timer& t : timers_) r(t.reload, t.control, t.counter, t.sub);
        for (Fifo& f : fifo_) {
            std::array<uint8_t, 32> bytes{};
            uint8_t s = 0;
            r(bytes, f.read, f.count, s);
            for (size_t i = 0; i < 32; ++i) f.data[i] = static_cast<int8_t>(bytes[i]);
            f.sample = static_cast<int8_t>(s);
            f.read &= 31;
            f.count = std::min<uint8_t>(f.count, 32);
        }
        updateWaits();
    } else if (id == fourcc("GAPP")) {
        ppu_.state(r);
    } else if (id == fourcc("GAAP")) {
        apu_.state(r);
        apu_.gbaState(r);
    } else if (id == fourcc("GACT")) {
        cart_.state(r);
    }
    return r.ok();
}

}  // namespace plumnin
