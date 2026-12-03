// The Neo Geo Pocket's buses, ports, timers, interrupts, micro DMA, flash and frames.
#include "ngpocket.h"

#include <cstring>
#include <ctime>

#include "core/i18n.h"
#include "miniz.h"

namespace plumngp {

namespace {

constexpr int kVisibleLines = K2ge::kHeight;
// The timers' prescaler outputs, in clocks: T1, T4, T16 and T256.
constexpr int kT1 = 256, kT4 = 1024, kT16 = 4096, kT256 = 65536;
// The BIOS table's entries the machine's interrupts use.
enum Entry { kVBlank = 5, kZ80 = 6, kTimer0 = 7, kTimer1 = 8, kTimer2 = 9, kTimer3 = 10, kDmaEnd0 = 14 };

}  // namespace

const NeoGeoPocket::StateFormat NeoGeoPocket::kStateFormat{0x50474E50 /* "PNGP" */, 1, 12u << 20, 1};

CartridgeInfo readCartridgeInfo(const std::vector<uint8_t>& rom) {
    CartridgeInfo c;
    if (rom.size() < 0x40) return c;
    const std::string id(reinterpret_cast<const char*>(rom.data()), 28);
    c.licensed = id == "COPYRIGHT BY SNK CORPORATION" || id == " LICENSED BY SNK CORPORATION";
    c.startPc = static_cast<uint32_t>(rom[0x1C] | rom[0x1D] << 8 | rom[0x1E] << 16 | rom[0x1F] << 24);
    c.catalog = static_cast<uint16_t>(rom[0x20] | rom[0x21] << 8);
    c.subCatalog = rom[0x22];
    c.color = rom[0x23] == 0x10;
    for (int i = 0; i < 12; ++i) {
        const char ch = static_cast<char>(rom[0x24 + i]);
        if (ch == 0) break;
        c.name += ch;
    }
    while (!c.name.empty() && c.name.back() == ' ') c.name.pop_back();
    return c;
}

NeoGeoPocket::NeoGeoPocket() : frame_(std::make_unique<plum::VideoFrame>()) {
    buildBios();
    rtcSeconds_ = static_cast<int64_t>(std::time(nullptr));
}

void NeoGeoPocket::setColor(bool color) { color_ = color; }

bool NeoGeoPocket::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() < 0x40 || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de Neo Geo Pocket");
        return false;
    }
    const CartridgeInfo info = readCartridgeInfo(data);
    const uint32_t start = info.startPc & 0xFFFFFF;
    const bool startsInRom = (start >= 0x200000 && start < 0x200000 + data.size()) ||
                             (data.size() > 0x200000 && start >= 0x800000 && start < 0x600000 + data.size());
    if (!startsInRom) {
        if (error) *error = plum::tr("no es un cartucho de Neo Geo Pocket");
        return false;
    }
    original_ = std::move(data);
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, original_.data(), original_.size()));
    info_ = info;
    // The flash as the chips are: 4, 8 or 16 megabits, two of 16 for 32; the rest erased.
    size_t size = 0x80000;
    while (size < original_.size() && size < 0x200000) size <<= 1;
    if (original_.size() > 0x200000) size = 0x400000;
    rom_ = original_;
    rom_.resize(size, 0xFF);
    locked_.assign(size / 0x2000, false);
    for (size_t i = 0; i < original_.size(); ++i)
        if (original_[i] != 0xFF) locked_[i / 0x2000] = true;
    flash_[0] = flash_[1] = Flash{};
    flashChanged_ = false;
    powerCycle();
    return true;
}

std::vector<uint8_t> NeoGeoPocket::saveData() const {
    // "NGPF", then each 256 bytes that differ from the image: their offset and them.
    std::vector<uint8_t> out;
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (i * 8)));
    };
    uint32_t count = 0;
    std::vector<uint32_t> pages;
    for (size_t at = 0; at < rom_.size(); at += 256) {
        bool same = true;
        for (size_t i = at; i < at + 256 && same; ++i) same = rom_[i] == (i < original_.size() ? original_[i] : 0xFF);
        if (!same) pages.push_back(static_cast<uint32_t>(at)), ++count;
    }
    if (!count) return out;
    out = {'N', 'G', 'P', 'F'};
    put32(count);
    for (uint32_t at : pages) {
        put32(at);
        out.insert(out.end(), rom_.begin() + at, rom_.begin() + at + 256);
    }
    return out;
}

void NeoGeoPocket::setSaveData(const std::vector<uint8_t>& data) {
    if (data.size() < 8 || std::memcmp(data.data(), "NGPF", 4) != 0) return;
    auto get32 = [&](size_t at) {
        return static_cast<uint32_t>(data[at] | data[at + 1] << 8 | data[at + 2] << 16 | static_cast<uint32_t>(data[at + 3]) << 24);
    };
    const uint32_t count = get32(4);
    size_t at = 8;
    for (uint32_t n = 0; n < count && at + 4 + 256 <= data.size(); ++n, at += 4 + 256) {
        const uint32_t offset = get32(at);
        if (offset % 256 || offset + 256 > rom_.size()) continue;
        std::memcpy(&rom_[offset], &data[at + 4], 256);
    }
    clearSaveChanged();
}

void NeoGeoPocket::reset() {
    cpu_.reset();
    z80_.reset();
    gfx_.reset();
    sound_.reset();
    std::memset(io_, 0, sizeof io_);
    pending_ = 0;
    std::memset(timer_, 0, sizeof timer_);
    std::memset(timerClock_, 0, sizeof timerClock_);
    hblankTick_ = false;
    lineClock_ = 0;
    line_ = 0;
    z80Clock_ = 0;
    z80On_ = false;
    commByte_ = 0;
    flash_[0] = flash_[1] = Flash{};
    gfx_.setLine(0);
    gfx_.setBlank(false);
    if (loaded()) startUp();
    forgetLoadedThumbnail();
}

void NeoGeoPocket::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    z80_.powerOn();
    reset();
}

// The processor's bus.

uint8_t NeoGeoPocket::read8(uint32_t address) {
    address &= 0xFFFFFF;
    if (address < 0x100) return ioRead(static_cast<uint8_t>(address));
    if (address >= 0x4000 && address < 0x8000) return ram_[address - 0x4000];
    if (address >= 0x8000 && address < 0xC000) return gfx_.read(address);
    if (address >= 0x200000 && address < 0x400000) return flashRead(0, address - 0x200000);
    if (address >= 0x800000 && address < 0xA00000) return flashRead(1, address - 0x800000);
    if (address >= 0xFF0000) return bios_[address & 0xFFFF];
    return 0;
}

void NeoGeoPocket::write8(uint32_t address, uint8_t value) {
    address &= 0xFFFFFF;
    if (address < 0x100) ioWrite(static_cast<uint8_t>(address), value);
    else if (address >= 0x4000 && address < 0x8000) ram_[address - 0x4000] = value;
    else if (address >= 0x8000 && address < 0xC000) gfx_.write(address, value);
    else if (address >= 0x200000 && address < 0x400000) flashWrite(0, address - 0x200000, value);
    else if (address >= 0x800000 && address < 0xA00000) flashWrite(1, address - 0x800000, value);
}

int NeoGeoPocket::accessClocks(uint32_t) { return 2; }

uint8_t NeoGeoPocket::keys() const {
    const plum::PadState& p = pad_;
    return static_cast<uint8_t>(static_cast<int>(p.up) | p.down << 1 | p.left << 2 | p.right << 3 | p.a << 4 | p.b << 5 | p.start << 6);
}

void NeoGeoPocket::setPads(const plum::PadState& one, const plum::PadState&) { pad_ = one; }

uint8_t NeoGeoPocket::rtcRegister(int which) const {
    // The clock: the time the console was switched on, plus the time it has run.
    const time_t now = static_cast<time_t>(rtcSeconds_ + static_cast<int64_t>(frames_ / 60));
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    auto bcd = [](int v) { return static_cast<uint8_t>((v / 10) << 4 | (v % 10)); };
    switch (which) {
    case 1: return bcd(t.tm_year % 100);
    case 2: return bcd(t.tm_mon + 1);
    case 3: return bcd(t.tm_mday);
    case 4: return bcd(t.tm_hour);
    case 5: return bcd(t.tm_min);
    case 6: return bcd(t.tm_sec);
    case 7: return static_cast<uint8_t>((t.tm_year % 4) << 4 | (t.tm_wday & 0x0F));
    default: return io_[0x90];
    }
}

uint8_t NeoGeoPocket::ioRead(uint8_t port) {
    if (port >= 0x90 && port <= 0x97) return rtcRegister(port - 0x90);
    switch (port) {
    // The interrupt controller: only whether each is waiting can be read.
    case 0x71: return static_cast<uint8_t>((pending_ >> kVBlank & 1) << 3 | (pending_ >> kZ80 & 1) << 7);
    case 0x73: return static_cast<uint8_t>((pending_ >> kTimer0 & 1) << 3 | (pending_ >> kTimer1 & 1) << 7);
    case 0x74: return static_cast<uint8_t>((pending_ >> kTimer2 & 1) << 3 | (pending_ >> kTimer3 & 1) << 7);
    case 0x77: return static_cast<uint8_t>((pending_ >> 11 & 1) << 3 | (pending_ >> 12 & 1) << 7);
    case 0x70: case 0x72: case 0x75: case 0x76: case 0x78: case 0x79: case 0x7A: return 0;
    case 0xB0: return keys();
    case 0xB1: return 0;  // the power switch: on
    case 0xBC: return commByte_;
    default: return io_[port];
    }
}

void NeoGeoPocket::ioWrite(uint8_t port, uint8_t value) {
    switch (port) {
    case 0x20:
        // TRUN: a timer stopped starts from 0 again.
        for (int t = 0; t < 4; ++t)
            if (!(value & (1 << t))) timer_[t] = 0;
        break;
    case 0x71: case 0x73: case 0x74: case 0x77: {
        // A 0 written to an interrupt's pending bit clears it.
        static constexpr int kLow[8] = {0, kVBlank, 0, kTimer0, kTimer2, 0, 0, 11};
        static constexpr int kHigh[8] = {0, kZ80, 0, kTimer1, kTimer3, 0, 0, 12};
        if (!(value & 0x08)) pending_ &= ~(1u << kLow[port - 0x70]);
        if (!(value & 0x80)) pending_ &= ~(1u << kHigh[port - 0x70]);
        break;
    }
    case 0xA0:
        if (!z80On_) sound_.writeRight(value);
        break;
    case 0xA1:
        if (!z80On_) sound_.writeLeft(value);
        break;
    case 0xA2: sound_.writeDacLeft(value); break;
    case 0xA3: sound_.writeDacRight(value); break;
    case 0xB8:
        if (value == 0x55) sound_.setEnabled(true);
        else if (value == 0xAA) sound_.setEnabled(false);
        break;
    case 0xB9:
        if (value == 0x55) z80On_ = true;
        else if (value == 0xAA) {
            z80On_ = false;
            z80_.reset();
        }
        break;
    case 0xBA: z80_.triggerNmi(); break;
    case 0xBC: commByte_ = value; break;
    default: break;
    }
    io_[port] = value;
}

// The flash.

size_t NeoGeoPocket::chipSize(int chip) const {
    if (chip == 0) return rom_.size() < 0x200000 ? rom_.size() : 0x200000;
    return rom_.size() > 0x200000 ? rom_.size() - 0x200000 : 0;
}

uint8_t NeoGeoPocket::flashRead(int chip, uint32_t offset) {
    const size_t size = chipSize(chip);
    if (offset >= size) return 0xFF;
    if (flash_[chip].mode == 1) {
        // The chip's ID: Toshiba's, and the size.
        switch (offset & 3) {
        case 0: return 0x98;
        case 1: return size == 0x80000 ? 0xAB : size == 0x100000 ? 0x2C : 0x2F;
        case 2: return 0x02;
        default: return 0x80;
        }
    }
    return rom_[(chip ? 0x200000 : 0) + offset];
}

void NeoGeoPocket::eraseBlock(int chip, uint32_t offset) {
    // 64 KB blocks, the last 64 KB in four: 32, 8, 8 and 16.
    const uint32_t size = static_cast<uint32_t>(chipSize(chip));
    if (offset >= size) return;
    uint32_t start = offset & ~0xFFFFu, length = 0x10000;
    if (start == size - 0x10000) {
        const uint32_t in = offset - start;
        if (in < 0x8000) length = 0x8000;
        else if (in < 0xA000) start += 0x8000, length = 0x2000;
        else if (in < 0xC000) start += 0xA000, length = 0x2000;
        else start += 0xC000, length = 0x4000;
    }
    if (!writable(chip, start, length)) return;
    std::memset(&rom_[(chip ? 0x200000 : 0) + start], 0xFF, length);
    flashChanged_ = true;
}

bool NeoGeoPocket::writable(int chip, uint32_t start, uint32_t length) const {
    // The blocks that hold the game came protected from the factory (some games check:
    // Card Fighters' Clash erases its own code, and stops if that worked). The blocks
    // that are blank in the image are the ones a game saves to.
    const size_t from = (chip ? 0x200000 : 0) + start;
    for (size_t unit = from / 0x2000; unit < (from + length + 0x1FFF) / 0x2000 && unit < locked_.size(); ++unit)
        if (locked_[unit]) return false;
    return true;
}

void NeoGeoPocket::flashWrite(int chip, uint32_t offset, uint8_t value) {
    const size_t size = chipSize(chip);
    if (!size) return;
    Flash& f = flash_[chip];
    if (f.mode == 2) {
        // Programming clears bits only.
        if (offset < size && writable(chip, offset & ~0x1FFFu, 0x2000)) {
            uint8_t& b = rom_[(chip ? 0x200000 : 0) + offset];
            if ((b & value) != b) {
                b &= value;
                flashChanged_ = true;
            }
        }
        f.mode = 0;
        f.step = 0;
        return;
    }
    if (value == 0xF0) {
        f.mode = 0;
        f.step = 0;
        return;
    }
    const uint32_t command = offset & 0x7FFF;
    switch (f.step) {
    case 0: f.step = command == 0x5555 && value == 0xAA ? 1 : 0; return;
    case 1: f.step = command == 0x2AAA && value == 0x55 ? 2 : 0; return;
    case 2:
        f.step = 0;
        if (command != 0x5555) return;
        if (value == 0x90) f.mode = 1;
        else if (value == 0xA0) f.mode = 2;
        else if (value == 0x80 || value == 0x9A) f.step = 3;
        return;
    case 3: f.step = command == 0x5555 && value == 0xAA ? 4 : 0; return;
    case 4: f.step = command == 0x2AAA && value == 0x55 ? 5 : 0; return;
    default:
        f.step = 0;
        f.mode = 0;
        if (command == 0x5555 && value == 0x10) {
            for (uint32_t at = 0; at < size; at += 0x2000) eraseBlock(chip, at);
        } else if (value == 0x30) {
            eraseBlock(chip, offset);
        }
        return;
    }
}

// The Z80's bus: the shared 4 KB, the sound chip, the byte the processors pass each other
// and the interrupt it raises on the TLCS-900/H.

uint8_t NeoGeoPocket::read(uint16_t address) {
    if (address < 0x1000) return ram_[0x3000 + address];
    if (address == 0x8000) return commByte_;
    return 0;
}

void NeoGeoPocket::write(uint16_t address, uint8_t value) {
    if (address < 0x1000) ram_[0x3000 + address] = value;
    else if (address == 0x4000) sound_.writeRight(value);
    else if (address == 0x4001) sound_.writeLeft(value);
    else if (address == 0x8000) commByte_ = value;
    else if (address == 0xC000) fire(kZ80, 0x0C);
}

uint8_t NeoGeoPocket::in(uint16_t) { return 0; }

void NeoGeoPocket::out(uint16_t, uint8_t) { z80_.setIrqLine(false); }

// Interrupts and the micro DMA.

void NeoGeoPocket::fire(int index, uint8_t code) {
    for (int ch = 0; ch < 4; ++ch) {
        if (io_[0x7C + ch] == code && code) {
            dmaTransfer(ch);
            return;
        }
    }
    pending_ |= 1u << index;
}

void NeoGeoPocket::dmaTransfer(int ch) {
    uint16_t count = cpu_.dmaCount(ch);
    if (count == 0) return;
    const uint8_t mode = cpu_.dmaMode(ch);
    const int size = mode & 3;
    const int bytes = size == 0 ? 1 : size == 1 ? 2 : 4;
    uint32_t src = cpu_.dmaSource(ch), dst = cpu_.dmaTarget(ch);
    auto copy = [&] {
        if (bytes == 1) cpu_.write8(dst, cpu_.read8(src));
        else if (bytes == 2) cpu_.write16(dst, cpu_.read16(src));
        else cpu_.write32(dst, cpu_.read32(src));
    };
    switch ((mode >> 2) & 7) {
    case 0: copy(), dst += bytes; break;
    case 1: copy(), dst -= bytes; break;
    case 2: copy(), src += bytes; break;
    case 3: copy(), src -= bytes; break;
    case 4: copy(); break;
    case 5: ++src; break;  // counts
    default: break;
    }
    cpu_.setDmaSource(ch, src);
    cpu_.setDmaTarget(ch, dst);
    cpu_.setDmaCount(ch, --count);
    if (count == 0) {
        // The end of the transfer, through the BIOS's table at once.
        cpu_.interrupt(static_cast<uint8_t>(0x74 + ch * 4), 7);
        io_[0x7C + ch] = 0;
    }
}

void NeoGeoPocket::checkInterrupts() {
    // In this order; each at the level its register gives (0 and 7 never taken).
    static constexpr struct {
        int entry;
        uint8_t reg;
        int shift;
        uint8_t vector;
    } kSources[8] = {{kVBlank, 0x71, 0, 0x2C}, {kZ80, 0x71, 4, 0x30}, {kTimer0, 0x73, 0, 0x40}, {kTimer1, 0x73, 4, 0x44},
                     {kTimer2, 0x74, 0, 0x48}, {kTimer3, 0x74, 4, 0x4C}, {11, 0x77, 0, 0x64}, {12, 0x77, 4, 0x60}};
    for (const auto& s : kSources) {
        if (!(pending_ & (1u << s.entry))) continue;
        const int level = (io_[s.reg] >> s.shift) & 7;
        if (level == 0 || level == 7 || cpu_.iff > level) continue;
        pending_ &= ~(1u << s.entry);
        cpu_.interrupt(s.vector, level);
        return;
    }
}

// Lines and timers.

void NeoGeoPocket::endLine() {
    // The K2GE's HBlank (each line but the last ones of the picture): timer 0 can count it.
    const int period = gfx_.linesPerFrame() - 1;
    hblankTick_ = (line_ < kVisibleLines - 1 || line_ == period) && gfx_.hblankIrq();
    if (line_ < kVisibleLines && drawing_) gfx_.renderLine(line_, *frame_);
    ++line_;
    if (line_ == kVisibleLines) {
        gfx_.setBlank(true);
        frameDone_ = true;
        if (gfx_.vblankIrq()) fire(kVBlank, 0x0B);
    }
    if (line_ > period) {
        line_ = 0;
        gfx_.setBlank(false);
    }
    gfx_.setLine(line_);
}

void NeoGeoPocket::runTimers(int clocks) {
    lineClock_ += clocks;
    if (lineClock_ >= kLineClocks) {
        lineClock_ -= kLineClocks;
        endLine();
    }
    const uint8_t run = io_[0x20];
    auto tick = [&](int t, int rate) {
        while (timerClock_[t] >= rate) {
            ++timer_[t];
            timerClock_[t] -= rate;
        }
    };
    // A match: the counter back to 0 and the interrupt (or a DMA transfer).
    auto match = [&](int t) {
        const uint8_t reg = io_[t < 2 ? 0x22 + t : 0x24 + t];
        return timer_[t] >= (reg ? reg : 256);
    };
    for (int t = 0; t < 4; ++t) timerClock_[t] += clocks;
    bool chain = false;
    // Timers 0 and 1 (T01MOD at 0x24); 1 can count 0's matches.
    const uint8_t mod01 = io_[0x24];
    if (run & 0x01) {
        switch (mod01 & 3) {
        case 0:
            if (hblankTick_) ++timer_[0], timerClock_[0] = 0, hblankTick_ = false;
            break;
        case 1: tick(0, kT1); break;
        case 2: tick(0, kT4); break;
        default: tick(0, kT16); break;
        }
        if (match(0)) {
            timer_[0] = 0;
            chain = true;
            fire(kTimer0, 0x10);
        }
    }
    if (run & 0x02) {
        switch ((mod01 >> 2) & 3) {
        case 0:
            if (chain) ++timer_[1], timerClock_[1] = 0;
            break;
        case 1: tick(1, kT1); break;
        case 2: tick(1, kT16); break;
        default: tick(1, kT256); break;
        }
        if (match(1)) {
            timer_[1] = 0;
            fire(kTimer1, 0x11);
        }
    }
    // Timers 2 and 3 (T23MOD at 0x28); timer 3 also interrupts the Z80.
    chain = false;
    const uint8_t mod23 = io_[0x28];
    if (run & 0x04) {
        switch (mod23 & 3) {
        case 0: break;
        case 1: tick(2, kT1 / 2); break;
        case 2: tick(2, kT4); break;
        default: tick(2, kT16); break;
        }
        if (match(2)) {
            timer_[2] = 0;
            chain = true;
            fire(kTimer2, 0x12);
        }
    }
    if (run & 0x08) {
        switch ((mod23 >> 2) & 3) {
        case 0:
            if (chain) ++timer_[3], timerClock_[3] = 0;
            break;
        case 1: tick(3, kT1); break;
        case 2: tick(3, kT16); break;
        default: tick(3, kT256); break;
        }
        if (match(3)) {
            timer_[3] = 0;
            z80_.setIrqLine(true);
            fire(kTimer3, 0x13);
        }
    }
}

void NeoGeoPocket::runFrame() {
    if (!loaded()) return;
    // The BIOS's copy of the keys, which the games read.
    ram_[0x6F82 - 0x4000] = keys();
    frameDone_ = false;
    while (!frameDone_) {
        if (pending_) checkInterrupts();
        int clocks = cpu_.step() / 2;
        if (clocks < 1) clocks = 1;
        runTimers(clocks);
        if (z80On_) {
            z80Clock_ += clocks;
            while (z80Clock_ > 0) z80Clock_ -= z80_.step() * 2;
        }
        sound_.run(clocks);
    }
    for (const plum::CheatPatch& c : cheats_) {
        if (c.address < 0x4000 || c.address >= 0x8000) continue;
        uint8_t& b = ram_[c.address - 0x4000];
        if (c.compare < 0 || b == c.compare) b = static_cast<uint8_t>(c.value);
    }
    frame_->frameNumber = frames_;
    ++frames_;
}

uint32_t NeoGeoPocket::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t NeoGeoPocket::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // rcheevos's map: the 16 KB of RAM at 0x4000 (the Z80's 4 KB last) from 0.
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string NeoGeoPocket::stateError(StateError e) const {
    switch (e) {
    case StateError::NotAState: return plum::tr("el archivo no es un estado de Neo Geo Pocket");
    case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
    case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
    default: return plum::tr("el estado está dañado");
    }
}

void NeoGeoPocket::saveStateHeader(plum::StateWriter& w) {
    uint8_t color = color_ ? 1 : 0;
    w(color);
}

std::string NeoGeoPocket::checkStateHeader(const uint8_t* header) const {
    if ((header[0] != 0) == color_) return {};
    return color_ ? plum::tr("el estado es de una Neo Geo Pocket, no de una Neo Geo Pocket Color")
                  : plum::tr("el estado es de una Neo Geo Pocket Color, no de una Neo Geo Pocket");
}

void NeoGeoPocket::saveBlocks(StateBlocks& blocks) {
    blocks.add("NGCP", [&](plum::StateWriter& w) { cpu_.state(w); });
    blocks.add("NGZ8", [&](plum::StateWriter& w) { z80_.state(w); });
    blocks.add("NGGE", [&](plum::StateWriter& w) { gfx_.state(w); });
    blocks.add("NGSN", [&](plum::StateWriter& w) { sound_.serialize(w); });
    blocks.add("NGMM", [&](plum::StateWriter& w) {
        w(ram_, io_, pending_, timer_, timerClock_, hblankTick_, lineClock_, line_, z80Clock_, z80On_, commByte_);
        for (const Flash& f : flash_) w(f.step, f.mode);
        w(rtcSeconds_);
        std::vector<uint8_t> flash = saveData();
        w(flash);
    });
}

bool NeoGeoPocket::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("NGCP")) cpu_.state(r);
    else if (id == fourcc("NGZ8")) z80_.state(r);
    else if (id == fourcc("NGGE")) gfx_.state(r);
    else if (id == fourcc("NGSN")) sound_.serialize(r);
    else if (id == fourcc("NGMM")) {
        r(ram_, io_, pending_, timer_, timerClock_, hblankTick_, lineClock_, line_, z80Clock_, z80On_, commByte_);
        for (Flash& f : flash_) r(f.step, f.mode);
        r(rtcSeconds_);
        std::vector<uint8_t> flash;
        r(flash);
        const bool changed = flashChanged_;
        const size_t size = rom_.size();
        rom_ = original_;
        rom_.resize(size, 0xFF);
        setSaveData(flash);
        flashChanged_ = changed;
    }
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 7) return false;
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
        if (error) *error = plum::tr("un código de Neo Geo Pocket es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (address < 0x4000 || address >= 0x8000) {
        if (error) *error = plum::tr("la dirección no es de la RAM (4000-7FFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumngp
