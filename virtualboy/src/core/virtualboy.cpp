// The Virtual Boy's bus, hardware registers, controller and frames.
#include "virtualboy.h"

#include <algorithm>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumvb {

const VirtualBoy::StateFormat VirtualBoy::kStateFormat{0x53425650 /* "PVBS" */, 1, 2u << 20, 1};

VirtualBoy::VirtualBoy() : frame_(std::make_unique<plum::VideoFrame>()) {}

bool VirtualBoy::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() < 0x400 || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de Virtual Boy");
        return false;
    }
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    // The ROM is seen again and again up to 16 MB: a size that is no power of two is
    // filled up to one with itself.
    size_t size = 1;
    while (size < data.size()) size <<= 1;
    const size_t had = data.size();
    data.resize(size);
    for (size_t i = had; i < size; ++i) data[i] = data[i - had];
    rom_ = std::move(data);
    romMask_ = static_cast<uint32_t>(rom_.size() - 1);
    std::fill(sram_.begin(), sram_.end(), uint8_t{0});
    sramUsed_ = sramChanged_ = false;
    powerCycle();
    return true;
}

namespace {

// The two-byte characters of Shift-JIS, 189 to a lead byte (0x81-0x9F, then 0xE0-0xFC).
const uint16_t kShiftJis[] = {
#include "shift_jis_table.inc"
};

void putUtf8(std::string& s, uint32_t c) {
    if (c < 0x80) {
        s += static_cast<char>(c);
    } else if (c < 0x800) {
        s += static_cast<char>(0xC0 | c >> 6);
        s += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        s += static_cast<char>(0xE0 | c >> 12);
        s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (c & 0x3F));
    }
}

}  // namespace

std::string shiftJisToUtf8(const uint8_t* text, size_t size) {
    std::string out;
    for (size_t i = 0; i < size && text[i]; ++i) {
        const uint8_t c = text[i];
        if (c < 0x80) {
            out += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : ' ';
        } else if (c >= 0xA1 && c <= 0xDF) {  // half-width katakana
            putUtf8(out, 0xFF61u + (c - 0xA1u));
        } else if (((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) && i + 1 < size && text[i + 1] >= 0x40 &&
                   text[i + 1] <= 0xFC) {
            const size_t row = c <= 0x9F ? c - 0x81u : c - 0xE0u + 0x1Fu;
            const uint16_t u = kShiftJis[row * 189 + (text[++i] - 0x40u)];
            if (u == 0x3000) out += ' ';  // the wide space
            else if (u) putUtf8(out, u);
        }
    }
    return out;
}

std::string VirtualBoy::title() const {
    // The header, 544 bytes from the end: the title, 20 bytes of Shift-JIS.
    if (rom_.size() < 0x220) return {};
    std::string t = shiftJisToUtf8(&rom_[rom_.size() - 0x220], 20);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    size_t start = 0;
    while (start < t.size() && t[start] == ' ') ++start;
    return t.substr(start);
}

void VirtualBoy::setSaveData(const std::vector<uint8_t>& data) {
    std::fill(sram_.begin(), sram_.end(), uint8_t{0});
    std::copy_n(data.begin(), std::min(data.size(), sram_.size()), sram_.begin());
    sramUsed_ = !data.empty();
    sramChanged_ = false;
}

void VirtualBoy::reset() {
    cpu_.reset();
    vip_.reset();
    vsu_.reset();
    scr_ = wcr_ = tcr_ = ccr_ = ccsr_ = cdtr_ = 0;
    sdr_ = 0;
    timerReload_ = 0;
    timerCount_ = 0xFFFF;
    timerSub_ = 0;
    timerZero_ = false;
    forgetLoadedThumbnail();
}

void VirtualBoy::powerCycle() {
    std::fill(ram_.begin(), ram_.end(), uint8_t{0});
    reset();
}

// The bus: the top 5 bits of an address are not looked at; bits 24-26 pick what answers.

int VirtualBoy::waits(uint32_t a) const {
    switch ((a >> 24) & 7) {
    case 7: return (wcr_ & 1) ? 1 : 2;  // the ROM: one wait or two, as WCR says
    case 6: return (wcr_ & 2) ? 1 : 2;
    case 0: return 1;
    default: return 0;
    }
}

uint8_t VirtualBoy::read8(uint32_t a) {
    switch ((a >> 24) & 7) {
    case 0: return vip_.read8(a);
    case 2: return readHw(a);
    case 5: return ram_[a & 0xFFFF];
    case 6: return sram_[a & 0xFFFF];
    case 7: return rom_.empty() ? 0xFF : rom_[a & romMask_];
    default: return 0;
    }
}

uint16_t VirtualBoy::read16(uint32_t a) {
    a &= ~1u;
    switch ((a >> 24) & 7) {
    case 0: return vip_.read16(a);
    case 2: return readHw(a);
    case 5: return static_cast<uint16_t>(ram_[a & 0xFFFF] | ram_[(a + 1) & 0xFFFF] << 8);
    case 6: return static_cast<uint16_t>(sram_[a & 0xFFFF] | sram_[(a + 1) & 0xFFFF] << 8);
    case 7:
        if (rom_.empty()) return 0xFFFF;
        return static_cast<uint16_t>(rom_[a & romMask_] | rom_[(a + 1) & romMask_] << 8);
    default: return 0;
    }
}

uint32_t VirtualBoy::read32(uint32_t a) {
    a &= ~3u;
    return read16(a) | static_cast<uint32_t>(read16(a + 2)) << 16;
}

void VirtualBoy::write8(uint32_t a, uint8_t v) {
    switch ((a >> 24) & 7) {
    case 0: vip_.write8(a, v); break;
    case 1: vsu_.write8(a, v); break;
    case 2: writeHw(a, v); break;
    case 5: ram_[a & 0xFFFF] = v; break;
    case 6:
        if (sram_[a & 0xFFFF] != v) sramChanged_ = true;
        sram_[a & 0xFFFF] = v;
        sramUsed_ = true;
        break;
    default: break;
    }
}

void VirtualBoy::write16(uint32_t a, uint16_t v) {
    a &= ~1u;
    switch ((a >> 24) & 7) {
    case 0: vip_.write16(a, v); break;
    case 1:
    case 2: write8(a, static_cast<uint8_t>(v)); break;  // 8-bit registers on the low byte
    default:
        write8(a, static_cast<uint8_t>(v));
        write8(a + 1, static_cast<uint8_t>(v >> 8));
        break;
    }
}

void VirtualBoy::write32(uint32_t a, uint32_t v) {
    a &= ~3u;
    write16(a, static_cast<uint16_t>(v));
    write16(a + 2, static_cast<uint16_t>(v >> 16));
}

uint8_t VirtualBoy::readHw(uint32_t a) {
    switch (a & 0x3C) {
    case 0x00: return static_cast<uint8_t>(ccr_ | 0x6D);  // the link port: nobody there
    case 0x04: return static_cast<uint8_t>(ccsr_ | 0x60);
    case 0x08: return cdtr_;
    case 0x0C: return 0;
    case 0x10: return static_cast<uint8_t>(sdr_);
    case 0x14: return static_cast<uint8_t>(sdr_ >> 8);
    case 0x18: return static_cast<uint8_t>(timerCount_);
    case 0x1C: return static_cast<uint8_t>(timerCount_ >> 8);
    case 0x20: return static_cast<uint8_t>((tcr_ & 0x19) | (timerZero_ ? 2 : 0) | 0xE4);
    case 0x24: return static_cast<uint8_t>(wcr_ | 0xFC);
    case 0x28: return static_cast<uint8_t>((scr_ & 0x80) | 0x4C);
    default: return 0;
    }
}

void VirtualBoy::writeHw(uint32_t a, uint8_t v) {
    switch (a & 0x3C) {
    case 0x00: ccr_ = v & 0x94; break;
    case 0x04: ccsr_ = v & 0x9F; break;
    case 0x08: cdtr_ = v; break;
    case 0x18:
        timerReload_ = static_cast<uint16_t>((timerReload_ & 0xFF00) | v);
        timerCount_ = timerReload_;
        break;
    case 0x1C:
        timerReload_ = static_cast<uint16_t>((timerReload_ & 0x00FF) | v << 8);
        timerCount_ = timerReload_;
        break;
    case 0x20:
        // Z-Stat-Clr (which does nothing while the running timer sits at 0), and the
        // interrupt switched off, which takes the zero away too: how the games answer it.
        if ((v & 4) && !((tcr_ & 1) && timerCount_ == 0)) timerZero_ = false;
        if ((v & 1) && !(tcr_ & 1)) timerSub_ = (v & 0x10) ? 400 : 2000;
        tcr_ = v & 0x19;
        if (!(tcr_ & 8)) timerZero_ = false;
        break;
    case 0x24: wcr_ = v & 3; break;
    case 0x28:
        // Bit 2 reads the controller (the hardware's way, which the games use): at once.
        if ((v & 4) && !(v & 1)) sdr_ = pad_;
        scr_ = v & 0x80;
        break;
    default: break;
    }
}

void VirtualBoy::runTimer(int cycles) {
    if (!(tcr_ & 1)) return;
    const int32_t tick = (tcr_ & 0x10) ? 400 : 2000;  // every 20 or 100 microseconds
    timerSub_ -= cycles;
    while (timerSub_ <= 0) {
        timerSub_ += tick;
        if (timerCount_ == 0 || --timerCount_ == 0) {
            timerZero_ = true;
            timerCount_ = timerReload_;
        }
    }
}

void VirtualBoy::updateIrq() {
    int level = -1;
    if (timerZero_ && (tcr_ & 8)) level = 1;
    if (vip_.irq()) level = 4;
    cpu_.setIrq(level);
}

void VirtualBoy::setPads(const plum::PadState& one, const plum::PadState& two) {
    uint16_t p = 0x0002;  // bit 1: a controller is there; bit 0, its battery is fine
    if (one.a) p |= 0x0004;
    if (one.b) p |= 0x0008;
    if (one.r) p |= 0x0010;
    if (one.l) p |= 0x0020;
    if (two.up) p |= 0x0040;
    if (two.right) p |= 0x0080;
    if (one.right) p |= 0x0100;
    if (one.left) p |= 0x0200;
    if (one.down) p |= 0x0400;
    if (one.up) p |= 0x0800;
    if (one.start) p |= 0x1000;
    if (one.select) p |= 0x2000;
    if (two.left) p |= 0x4000;
    if (two.down) p |= 0x8000;
    pad_ = p;
}

void VirtualBoy::runFrame() {
    if (!loaded()) return;
    while (!vip_.frameDone()) {
        updateIrq();
        int c = cpu_.step();
        if (cpu_.halted()) {
            // Waiting for an interrupt: straight to the next thing that can bring one.
            int limit = 4000;
            if ((tcr_ & 1) && (tcr_ & 8)) limit = std::max<int32_t>(1, timerSub_);
            c = std::max(c, vip_.cyclesToEvent(limit));
        }
        vip_.run(c);
        vsu_.run(c);
        runTimer(c);
    }
    if (drawing_) vip_.output(*frame_, stereo_);
    vip_.newFrame();
    for (const plum::CheatPatch& p : cheats_) {
        uint8_t& b = ram_[p.address & 0xFFFF];
        if (p.compare < 0 || b == p.compare) b = static_cast<uint8_t>(p.value);
    }
    frame_->frameNumber = frames_;
    ++frames_;
}

uint32_t VirtualBoy::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_.data(), ram_.size())); }

uint32_t VirtualBoy::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // rcheevos's map: the RAM, then the cartridge's RAM.
    uint32_t n = 0;
    for (; n < count; ++n) {
        const uint32_t a = address + n;
        if (a < kRamSize) buffer[n] = ram_[a];
        else if (a < kRamSize + kSramSize) buffer[n] = sram_[a - kRamSize];
        else break;
    }
    return n;
}

std::string VirtualBoy::stateError(StateError e) const {
    switch (e) {
    case StateError::NotAState: return plum::tr("el archivo no es un estado de Virtual Boy");
    case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
    case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
    default: return plum::tr("el estado está dañado");
    }
}

void VirtualBoy::saveStateHeader(plum::StateWriter& w) {
    uint8_t zero = 0;
    w(zero);
}

void VirtualBoy::saveBlocks(StateBlocks& blocks) {
    blocks.add("VBCP", [&](plum::StateWriter& w) { cpu_.state(w); });
    blocks.add("VBVP", [&](plum::StateWriter& w) { vip_.state(w); });
    blocks.add("VBSU", [&](plum::StateWriter& w) { vsu_.state(w); });
    blocks.add("VBMM", [&](plum::StateWriter& w) {
        w(ram_, sram_, sramUsed_, scr_, wcr_, tcr_, ccr_, ccsr_, cdtr_, sdr_, timerReload_, timerCount_, timerSub_, timerZero_);
    });
}

bool VirtualBoy::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("VBCP")) cpu_.state(r);
    else if (id == fourcc("VBVP")) vip_.state(r);
    else if (id == fourcc("VBSU")) vsu_.state(r);
    else if (id == fourcc("VBMM")) {
        r(ram_, sram_, sramUsed_, scr_, wcr_, tcr_, ccr_, ccsr_, cdtr_, sdr_, timerReload_, timerCount_, timerSub_, timerZero_);
        if (ram_.size() != kRamSize || sram_.size() != kSramSize) return false;
    }
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 8) return false;
        uint32_t n = 0;
        for (char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            n = n << 4 | static_cast<uint32_t>(d);
        }
        *v = n;
        return true;
    };
    uint32_t address = 0, value = 0;
    if (colon == std::string::npos || !hex(code.substr(0, colon), &address) || !hex(code.substr(colon + 1), &value) ||
        value > 0xFF) {
        if (error) *error = plum::tr("un código de Virtual Boy es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    // 05001234 as the processor sees it, or 1234 inside the RAM.
    if (address >= 0x10000 && (address & 0x07FF0000u) != 0x05000000u) {
        if (error) *error = plum::tr("la dirección no es de la RAM (0000-FFFF)");
        return false;
    }
    out->address = address & 0xFFFF;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumvb
