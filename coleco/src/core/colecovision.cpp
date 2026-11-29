// The ColecoVision's bus, ports, controllers and frames.
#include "colecovision.h"

#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumcv {

namespace {
// The keypad's keys as the controller reads them (bits 0-3, low when pressed): 0-9, * and #.
constexpr uint8_t kKey[12] = {0x0A, 0x0D, 0x07, 0x0C, 0x02, 0x03, 0x0E, 0x05, 0x01, 0x0B, 0x09, 0x06};
constexpr int kStar = 10, kHash = 11;
}  // namespace

const ColecoVision::StateFormat ColecoVision::kStateFormat{0x53564350 /* "PCVS" */, 1, 1u << 20, 1};

ColecoVision::ColecoVision() : frame_(std::make_unique<plum::VideoFrame>()) { setBios({}); }

bool ColecoVision::setBios(std::vector<uint8_t> bios, std::string* error) {
    if (!bios.empty()) {
        if (bios.size() != kBiosSize) {
            if (error) *error = plum::tr("la BIOS de la ColecoVision tiene que ser de 8 KB");
            return false;
        }
        bios_ = std::move(bios);
        realBios_ = true;
        return true;
    }
    // plumemu's: the stack, then the cartridge's start address (0x800A); each RST and the
    // NMI to the cartridge's own jumps (0x800C-0x8023).
    bios_.assign(kBiosSize, 0xFF);
    const uint8_t start[] = {0xF3, 0x31, 0x00, 0x74, 0x2A, 0x0A, 0x80, 0xE9};
    std::memcpy(bios_.data(), start, sizeof start);
    for (int i = 1; i < 8; ++i) {
        const int to = 0x800C + (i - 1) * 3;
        bios_[static_cast<size_t>(i * 8)] = 0xC3;
        bios_[static_cast<size_t>(i * 8 + 1)] = static_cast<uint8_t>(to);
        bios_[static_cast<size_t>(i * 8 + 2)] = static_cast<uint8_t>(to >> 8);
    }
    bios_[0x66] = 0xC3;
    bios_[0x67] = 0x21;
    bios_[0x68] = 0x80;
    realBios_ = false;
    return true;
}

bool ColecoVision::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() < 0x10 || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de ColecoVision");
        return false;
    }
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    banks_ = 0;
    if (data.size() > 0x8000) {
        // A MegaCart: banks of 16 KB, the last one always at 0x8000.
        size_t size = 0x4000;
        while (size < data.size()) size <<= 1;
        data.resize(size, 0xFF);
        banks_ = static_cast<int>(size / 0x4000);
    }
    rom_ = std::move(data);
    powerCycle();
    return true;
}

std::string ColecoVision::title() const {
    // The header's text (at 0x8024): "PRESENTS COMPANY'S/GAME/1983", the BIOS's title screen.
    if (rom_.empty()) return {};
    const size_t base = banks_ ? rom_.size() - 0x4000 : 0;
    if (base + 0x60 > rom_.size()) return {};
    const uint8_t* h = &rom_[base];
    if (!((h[0] == 0xAA && h[1] == 0x55) || (h[0] == 0x55 && h[1] == 0xAA))) return {};
    std::string text;
    for (size_t i = 0x24; i < 0x60 && h[i] >= 0x20 && h[i] < 0x7F; ++i) text += static_cast<char>(h[i]);
    const size_t a = text.find('/');
    if (a == std::string::npos) return {};
    const size_t b = text.find('/', a + 1);
    if (b == std::string::npos) return {};
    std::string t = text.substr(a + 1, b - a - 1);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}

void ColecoVision::reset() {
    cpu_.reset();
    vdp_.reset();
    psg_.reset();
    bank_ = 0;
    keypad_ = false;
    nmiLine_ = false;
    cycles_ = 0;
    forgetLoadedThumbnail();
}

void ColecoVision::powerCycle() {
    // Its RAM comes up with a pattern of its own; games that read it before writing do not
    // mind which.
    std::memset(ram_, 0, sizeof ram_);
    cpu_.powerOn();
    reset();
}

uint8_t ColecoVision::read(uint16_t address) {
    if (address < 0x2000) return bios_[address];
    if (address < 0x6000) return 0xFF;  // the expansion port: nothing there
    if (address < 0x8000) return ram_[address & 0x3FF];
    if (rom_.empty()) return 0xFF;
    if (!banks_) {
        const size_t at = address - 0x8000u;
        return at < rom_.size() ? rom_[at] : 0xFF;
    }
    if (address >= 0xFFC0) bank_ = (address & 0x3F) % banks_;  // reading here selects the bank
    if (address < 0xC000) return rom_[rom_.size() - 0x4000 + (address - 0x8000u)];
    return rom_[static_cast<size_t>(bank_) * 0x4000 + (address - 0xC000u)];
}

void ColecoVision::write(uint16_t address, uint8_t value) {
    if (address >= 0x6000 && address < 0x8000) ram_[address & 0x3FF] = value;
    else if (banks_ && address >= 0xFFC0) bank_ = (address & 0x3F) % banks_;
}

uint8_t ColecoVision::in(uint16_t port) {
    switch (port & 0xE0) {
    case 0xA0: {
        const uint8_t v = (port & 1) ? vdp_.readStatus() : vdp_.readData();
        checkNmi();
        return v;
    }
    case 0xE0: return controller((port >> 1) & 1);
    default: return 0xFF;
    }
}

void ColecoVision::out(uint16_t port, uint8_t value) {
    switch (port & 0xE0) {
    case 0x80: keypad_ = true; break;
    case 0xC0: keypad_ = false; break;
    case 0xA0:
        if (port & 1) vdp_.writeControl(value);
        else vdp_.writeData(value);
        checkNmi();
        break;
    case 0xE0: psg_.write(value); break;
    default: break;
    }
}

uint8_t ColecoVision::controller(int which) const {
    const plum::PadState& p = pads_[which];
    if (!keypad_) {
        uint8_t v = 0x7F;
        if (p.up) v &= ~0x01;
        if (p.right) v &= ~0x02;
        if (p.down) v &= ~0x04;
        if (p.left) v &= ~0x08;
        if (p.a) v &= ~0x40;
        return v;
    }
    uint8_t key = 0x0F;
    if (p.start) key &= kKey[1];
    if (p.select) key &= kKey[2];
    if (p.y) key &= kKey[3];
    if (p.x) key &= kKey[4];
    if (p.l) key &= kKey[kStar];
    if (p.r) key &= kKey[kHash];
    return static_cast<uint8_t>(0x30 | (p.b ? 0 : 0x40) | key);
}

void ColecoVision::checkNmi() {
    // The VDP's interrupt goes to the Z80's NMI, which takes it on its edge.
    const bool line = vdp_.irq();
    if (line && !nmiLine_) cpu_.triggerNmi();
    nmiLine_ = line;
}

void ColecoVision::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
}

void ColecoVision::runFrame() {
    if (!loaded()) return;
    for (int line = 0; line < Tms9918::kLines; ++line) {
        while (cycles_ < kLineCycles) {
            const int c = cpu_.step();
            cycles_ += c;
            psg_.run(c);
            checkNmi();
        }
        cycles_ -= kLineCycles;
        vdp_.runLine(line, drawing_, *frame_);
        checkNmi();
    }
    for (const plum::CheatPatch& c : cheats_) {
        if (c.address < 0x6000 || c.address >= 0x8000) continue;
        uint8_t& b = ram_[c.address & 0x3FF];
        if (c.compare < 0 || b == c.compare) b = static_cast<uint8_t>(c.value);
    }
    frame_->frameNumber = frames_;
    ++frames_;
}

uint32_t ColecoVision::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t ColecoVision::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // rcheevos's map: the 1 KB of RAM from 0.
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string ColecoVision::stateError(StateError e) const {
    switch (e) {
    case StateError::NotAState: return plum::tr("el archivo no es un estado de ColecoVision");
    case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
    case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
    default: return plum::tr("el estado está dañado");
    }
}

void ColecoVision::saveStateHeader(plum::StateWriter& w) {
    uint8_t zero = 0;
    w(zero);
}

void ColecoVision::saveBlocks(StateBlocks& blocks) {
    blocks.add("CVZ8", [&](plum::StateWriter& w) { cpu_.state(w); });
    blocks.add("CVVD", [&](plum::StateWriter& w) { vdp_.state(w); });
    blocks.add("CVSN", [&](plum::StateWriter& w) { psg_.state(w); });
    blocks.add("CVMM", [&](plum::StateWriter& w) { w(ram_, bank_, keypad_, nmiLine_, cycles_); });
}

bool ColecoVision::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("CVZ8")) cpu_.state(r);
    else if (id == fourcc("CVVD")) vdp_.state(r);
    else if (id == fourcc("CVSN")) psg_.state(r);
    else if (id == fourcc("CVMM")) r(ram_, bank_, keypad_, nmiLine_, cycles_);
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 4) return false;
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
        if (error) *error = plum::tr("un código de ColecoVision es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (address < 0x6000 || address >= 0x8000) {
        if (error) *error = plum::tr("la dirección no es de la RAM (6000-7FFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumcv
