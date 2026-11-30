// The MSX's slots, ports, cartridge mappers, keyboard and frames.
#include "msx.h"

#include <cstring>
#include <ctime>

#include "cbios.h"
#include "core/i18n.h"
#include "miniz.h"

namespace plummsx {

namespace {
// The keys on the keyboard's matrix that the pads press: {row, bit}.
struct Key {
    int row, bit;
};
constexpr Key kSpace{8, 0}, kLeft{8, 4}, kUp{8, 5}, kDown{8, 6}, kRight{8, 7};
constexpr Key kM{4, 2}, kN{4, 3}, kF1{6, 5}, kF2{6, 6}, kF3{6, 7}, kEsc{7, 2}, kReturn{7, 7};
}  // namespace

const Msx::StateFormat Msx::kStateFormat{0x58534D50 /* "PMSX" */, 1, 4u << 20, 1};

const char* mapperName(Mapper m) {
    switch (m) {
    case Mapper::Konami: return "Konami";
    case Mapper::KonamiScc: return "Konami SCC";
    case Mapper::Ascii8: return "ASCII 8 KB";
    case Mapper::Ascii16: return "ASCII 16 KB";
    default: return "plain";
    }
}

Mapper guessMapper(const std::vector<uint8_t>& rom) {
    // Each LD (nnnn),A to an address where one mapper switches its banks counts for it.
    int konami = 0, scc = 0, ascii8 = 0, ascii16 = 0;
    for (size_t i = 0; i + 2 < rom.size(); ++i) {
        if (rom[i] != 0x32) continue;
        const int a = rom[i + 1] | rom[i + 2] << 8;
        switch (a) {
        case 0x5000: case 0x9000: case 0xB000: ++scc; break;
        case 0x4000: case 0x8000: case 0xA000: ++konami; break;
        case 0x6800: case 0x7800: ++ascii8; break;
        case 0x6000: ++konami, ++ascii8, ++ascii16; break;
        case 0x7000: ++scc, ++ascii8, ++ascii16; break;
        case 0x77FF: ++ascii16; break;
        default: break;
        }
    }
    Mapper best = Mapper::KonamiScc;
    int most = scc;
    if (konami > most) best = Mapper::Konami, most = konami;
    if (ascii8 > most) best = Mapper::Ascii8, most = ascii8;
    if (ascii16 > most) best = Mapper::Ascii16, most = ascii16;
    return most ? best : Mapper::Ascii16;
}

Msx::Msx() : frame_(std::make_unique<plum::VideoFrame>()) {}

bool Msx::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() < 0x10 || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de MSX");
        return false;
    }
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    const auto header = [&](size_t at) { return at + 1 < data.size() && data[at] == 'A' && data[at + 1] == 'B'; };
    mapper_ = Mapper::Plain;
    romBase_ = 0x4000;
    if (data.size() <= 0x4000) {
        // 8 or 16 KB: at 0x4000, or at 0x8000 if it starts there.
        const int init = data.size() >= 4 ? data[2] | data[3] << 8 : 0;
        if (header(0) && init >= 0x8000 && init < 0xC000) romBase_ = 0x8000;
    } else if (data.size() <= 0x8000) {
        if (!header(0) && header(0x4000)) romBase_ = 0x0000;
    } else if (data.size() <= 0xC000 || (data.size() <= 0x10000 && !header(0) && header(0x4000))) {
        romBase_ = header(0) ? 0x4000 : 0x0000;
    } else {
        mapper_ = guessMapper(data);
    }
    rom_ = std::move(data);
    setMapper(mapper_);
    powerCycle();
    return true;
}

void Msx::setMapper(Mapper m) {
    mapper_ = m;
    if (m == Mapper::Plain) {
        banks_ = 0;
        return;
    }
    const size_t bank = m == Mapper::Ascii16 ? 0x4000 : 0x2000;
    size_t size = bank;
    while (size < rom_.size()) size <<= 1;
    rom_.resize(size, 0xFF);
    banks_ = static_cast<int32_t>(size / bank);
}

void Msx::reset() {
    cpu_.reset();
    vdp_.reset();
    vdp_.setTms(!msx2_);
    psg_.reset();
    scc_.reset();
    primary_ = 0;
    subslot_ = 0;
    ppiC_ = 0;
    for (int i = 0; i < 4; ++i) mapperPage_[i] = static_cast<uint8_t>(3 - i);
    if (mapper_ == Mapper::Ascii8 || mapper_ == Mapper::Ascii16) std::memset(bank_, 0, sizeof bank_);
    else for (int i = 0; i < 4; ++i) bank_[i] = static_cast<uint8_t>(i);
    rtcReg_ = 0;
    rtcMode_ = 0;
    cycles_ = 0;
    forgetLoadedThumbnail();
}

void Msx::powerCycle() {
    ram_.assign(msx2_ ? kMapperRam : 0x10000, 0);
    std::memset(rtc_, 0, sizeof rtc_);
    std::memset(vdp_.vram(), 0, V9938::kVramSize);
    cpu_.powerOn();
    reset();
}

// The bus.

uint8_t& Msx::ramAt(uint16_t address) {
    if (!msx2_) return ram_[address];
    const size_t segment = mapperPage_[address >> 14] & ((kMapperRam >> 14) - 1);
    return ram_[segment << 14 | (address & 0x3FFF)];
}

uint8_t Msx::ramByte(uint16_t address) const { return const_cast<Msx*>(this)->ramAt(address); }

uint8_t Msx::read(uint16_t address) {
    const int slot = slotOf(address);
    if (address == 0xFFFF && msx2_ && slot == 3) return static_cast<uint8_t>(~subslot_);
    switch (slot) {
    case 0:
        if (address < 0x8000) return (msx2_ ? kCbiosMainMsx2 : kCbiosMainMsx1)[address];
        if (address < 0xC000) return (msx2_ ? kCbiosLogoMsx2 : kCbiosLogoMsx1)[address - 0x8000];
        return 0xFF;
    case 1: return cartRead(address);
    case 3:
        if (!msx2_) return ram_[address];
        switch (subslotOf(address)) {
        case 0: return address < 0x4000 ? kCbiosSub[address] : 0xFF;
        case 2: return ramAt(address);
        default: return 0xFF;
        }
    default: return 0xFF;
    }
}

void Msx::write(uint16_t address, uint8_t value) {
    const int slot = slotOf(address);
    if (address == 0xFFFF && msx2_ && slot == 3) {
        subslot_ = value;
        return;
    }
    if (slot == 1) cartWrite(address, value);
    else if (slot == 3 && (!msx2_ || subslotOf(address) == 2)) ramAt(address) = value;
}

uint8_t Msx::cartRead(uint16_t address) {
    if (rom_.empty()) return 0xFF;
    if (mapper_ == Mapper::Plain) {
        const int off = address - romBase_;
        return off >= 0 && static_cast<size_t>(off) < rom_.size() ? rom_[static_cast<size_t>(off)] : 0xFF;
    }
    if (address < 0x4000 || address >= 0xC000) return 0xFF;
    if (mapper_ == Mapper::KonamiScc && address >= 0x9800 && address < 0xA000 && (bank_[2] & 0x3F) == 0x3F)
        return scc_.read(address & 0xFF);
    if (mapper_ == Mapper::Ascii16) {
        const size_t b = static_cast<size_t>(bank_[((address - 0x4000) >> 14) * 2] % banks_);
        return rom_[b << 14 | (address & 0x3FFF)];
    }
    const size_t b = static_cast<size_t>(bank_[(address - 0x4000) >> 13] % banks_);
    return rom_[b << 13 | (address & 0x1FFF)];
}

void Msx::cartWrite(uint16_t address, uint8_t value) {
    switch (mapper_) {
    case Mapper::Konami:
        if (address >= 0x6000 && address < 0xC000) bank_[(address - 0x4000) >> 13] = value;
        break;
    case Mapper::KonamiScc:
        if (address >= 0x9800 && address < 0xA000 && (bank_[2] & 0x3F) == 0x3F) {
            scc_.write(address & 0xFF, value);
            break;
        }
        if (address >= 0x4000 && address < 0xC000 && (address & 0x1800) == 0x1000) bank_[(address - 0x4000) >> 13] = value;
        break;
    case Mapper::Ascii8:
        if (address >= 0x6000 && address < 0x8000) bank_[(address >> 11) & 3] = value;
        break;
    case Mapper::Ascii16:
        if (address >= 0x6000 && address < 0x6800) bank_[0] = value;
        else if (address >= 0x7000 && address < 0x7800) bank_[2] = value;
        break;
    default: break;
    }
}

// The ports.

uint8_t Msx::joystick(int which) const {
    const plum::PadState& p = pads_[which];
    uint8_t v = 0x3F;
    if (p.up) v &= ~0x01;
    if (p.down) v &= ~0x02;
    if (p.left) v &= ~0x04;
    if (p.right) v &= ~0x08;
    if (p.a) v &= ~0x10;
    if (p.b) v &= ~0x20;
    return static_cast<uint8_t>(v | 0x40);
}

uint8_t Msx::in(uint16_t port) {
    switch (port & 0xFF) {
    case 0x98: return vdp_.readData();
    case 0x99: {
        const uint8_t v = vdp_.readStatus();
        cpu_.setIrqLine(vdp_.irq());
        return v;
    }
    case 0xA2: return psg_.read(joystick((psg_.reg(15) >> 6) & 1));
    case 0xA8: return primary_;
    case 0xA9: {
        const int row = ppiC_ & 15;
        return row < 11 ? static_cast<uint8_t>(~(keys_[row] | padKeys_[row])) : 0xFF;
    }
    case 0xAA: return ppiC_;
    case 0xB5: return msx2_ ? rtcRead() : 0xFF;
    case 0xFC: case 0xFD: case 0xFE: case 0xFF:
        return msx2_ ? static_cast<uint8_t>(mapperPage_[port & 3] | ~((kMapperRam >> 14) - 1)) : 0xFF;
    default: return 0xFF;
    }
}

void Msx::out(uint16_t port, uint8_t value) {
    switch (port & 0xFF) {
    case 0x98: vdp_.writeData(value); break;
    case 0x99:
        vdp_.writeControl(value);
        cpu_.setIrqLine(vdp_.irq());
        break;
    case 0x9A: vdp_.writePalette(value); break;
    case 0x9B: vdp_.writeIndirect(value); break;
    case 0xA0: psg_.select(value); break;
    case 0xA1: psg_.write(value); break;
    case 0xA8: primary_ = value; break;
    case 0xAA: ppiC_ = value; break;
    case 0xAB:
        if (!(value & 0x80)) {
            const int bit = (value >> 1) & 7;
            if (value & 1) ppiC_ |= static_cast<uint8_t>(1 << bit);
            else ppiC_ &= static_cast<uint8_t>(~(1 << bit));
        }
        break;
    case 0xB4: rtcReg_ = value & 15; break;
    case 0xB5:
        if (msx2_) rtcWrite(value);
        break;
    case 0xFC: case 0xFD: case 0xFE: case 0xFF:
        if (msx2_) mapperPage_[port & 3] = value;
        break;
    default: break;
    }
}

uint8_t Msx::rtcRead() const {
    if (rtcReg_ == 13) return static_cast<uint8_t>(0xF0 | rtcMode_);
    if (rtcReg_ > 13) return 0xFF;
    const int block = rtcMode_ & 3;
    if (block != 0) return static_cast<uint8_t>(0xF0 | rtc_[block][rtcReg_]);
    const time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    const int v[13] = {t.tm_sec % 10, t.tm_sec / 10, t.tm_min % 10, t.tm_min / 10, t.tm_hour % 10, t.tm_hour / 10, t.tm_wday,
                       t.tm_mday % 10, t.tm_mday / 10, (t.tm_mon + 1) % 10, (t.tm_mon + 1) / 10, (t.tm_year - 80) % 10,
                       ((t.tm_year - 80) / 10) % 10};
    return static_cast<uint8_t>(0xF0 | v[rtcReg_]);
}

void Msx::rtcWrite(uint8_t value) {
    if (rtcReg_ == 13) rtcMode_ = value & 15;
    else if (rtcReg_ < 13 && (rtcMode_ & 3)) rtc_[rtcMode_ & 3][rtcReg_] = value & 15;
}

void Msx::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
    std::memset(padKeys_, 0, sizeof padKeys_);
    const auto press = [&](bool on, Key k) {
        if (on) padKeys_[k.row] |= static_cast<uint8_t>(1 << k.bit);
    };
    press(one.up, kUp);
    press(one.down, kDown);
    press(one.left, kLeft);
    press(one.right, kRight);
    press(one.a, kSpace);
    press(one.b, kM);
    press(one.start, kF1);
    press(one.select, kEsc);
    press(one.x, kReturn);
    press(one.y, kN);
    press(one.l, kF2);
    press(one.r, kF3);
}

void Msx::setKey(int row, int bit, bool down) {
    if (row < 0 || row > 10 || bit < 0 || bit > 7) return;
    if (down) keys_[row] |= static_cast<uint8_t>(1 << bit);
    else keys_[row] &= static_cast<uint8_t>(~(1 << bit));
}

// The frames.

void Msx::mix(int cycles) {
    psg_.run(cycles);
    if (mapper_ == Mapper::KonamiScc) scc_.run(cycles);
    const int v = psg_.output() + (mapper_ == Mapper::KonamiScc ? scc_.output() : 0) + ((ppiC_ & 0x80) ? 3000 : 0);
    sum_ += static_cast<int64_t>(v) * cycles;
    sumCycles_ += cycles;
    phase_ += cycles * sampleRate_;
    if (phase_ < kClockHz) return;
    phase_ -= kClockHz;
    const double x = static_cast<double>(sum_) / sumCycles_;
    // The AY's output is all above 0: what stays put is taken away.
    dcOut_ = x - dcIn_ + 0.995 * dcOut_;
    dcIn_ = x;
    const double y = dcOut_ < -32767 ? -32767 : dcOut_ > 32767 ? 32767 : dcOut_;
    samples_.push_back(static_cast<int16_t>(y));
    samples_.push_back(static_cast<int16_t>(y));
    sum_ = 0;
    sumCycles_ = 0;
}

void Msx::runFrame() {
    if (!loaded()) return;
    for (int line = 0; line < V9938::kLines; ++line) {
        while (cycles_ < kLineCycles) {
            const int c = cpu_.step();
            cycles_ += c;
            mix(c);
        }
        cycles_ -= kLineCycles;
        vdp_.runLine(line, drawing_, *frame_);
        cpu_.setIrqLine(vdp_.irq());
    }
    for (const plum::CheatPatch& c : cheats_) {
        if (c.address < 0xC000 || c.address > 0xFFFF) continue;
        uint8_t& b = ramAt(static_cast<uint16_t>(c.address));
        if (c.compare < 0 || b == c.compare) b = static_cast<uint8_t>(c.value);
    }
    frame_->frameNumber = frames_;
    ++frames_;
}

uint32_t Msx::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_.data(), ram_.size())); }

uint32_t Msx::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // The RAM the CPU sees, 0x0000-0xFFFF of slot 3 (through the mapper's pages).
    uint32_t n = 0;
    for (; n < count && address + n < 0x10000; ++n) buffer[n] = ramAt(static_cast<uint16_t>(address + n));
    return n;
}

std::string Msx::stateError(StateError e) const {
    switch (e) {
    case StateError::NotAState: return plum::tr("el archivo no es un estado de MSX");
    case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
    case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
    default: return plum::tr("el estado está dañado");
    }
}

void Msx::saveStateHeader(plum::StateWriter& w) {
    uint8_t two = msx2_ ? 1 : 0;
    w(two);
}

std::string Msx::checkStateHeader(const uint8_t* header) const {
    if ((header[0] != 0) == msx2_) return {};
    return msx2_ ? plum::tr("el estado es de un MSX, no de un MSX2") : plum::tr("el estado es de un MSX2, no de un MSX");
}

void Msx::saveBlocks(StateBlocks& blocks) {
    blocks.add("MXZ8", [&](plum::StateWriter& w) { cpu_.state(w); });
    blocks.add("MXVD", [&](plum::StateWriter& w) { vdp_.state(w); });
    blocks.add("MXAY", [&](plum::StateWriter& w) { psg_.state(w); });
    blocks.add("MXSC", [&](plum::StateWriter& w) { scc_.state(w); });
    blocks.add("MXMM", [&](plum::StateWriter& w) {
        w(ram_, mapperPage_, primary_, subslot_, ppiC_, rtcReg_, rtc_, rtcMode_, bank_, cycles_);
    });
}

bool Msx::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("MXZ8")) cpu_.state(r);
    else if (id == fourcc("MXVD")) vdp_.state(r);
    else if (id == fourcc("MXAY")) psg_.state(r);
    else if (id == fourcc("MXSC")) scc_.state(r);
    else if (id == fourcc("MXMM")) r(ram_, mapperPage_, primary_, subslot_, ppiC_, rtcReg_, rtc_, rtcMode_, bank_, cycles_);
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
        if (error) *error = plum::tr("un código de MSX es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (address < 0xC000) {
        if (error) *error = plum::tr("la dirección no es de la RAM (C000-FFFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plummsx
