// The Neo Geo's buses, registers, interrupts, timer and frames.
#include "neogeo.h"

#include <algorithm>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumneo {

namespace {

constexpr int kVblankLine = 240;              // vertical blank starts (its interrupt)
constexpr int kVblankReloadPixel = 0x11F;     // where on that line the timer reloads, if set to
constexpr uint8_t kTimerEnable = 0x10, kTimerLoadOnWrite = 0x20, kTimerLoadAtVblank = 0x40, kTimerRepeat = 0x80;
constexpr size_t kSramSize = 0x10000;

uint8_t bcd(int v) { return static_cast<uint8_t>((v / 10) << 4 | (v % 10)); }

}  // namespace

// --- The calendar -----------------------------------------------------------------------

void Calendar::reset(int64_t seconds) {
    base_ = seconds;
    shift_ = 0;
    command_ = latched_ = 0;
    data_ = clock_ = strobe_ = false;
    tpPeriod_ = 375000;
}

uint64_t Calendar::timeBits(uint64_t now) const {
    // Days since 1970 into a date (Howard Hinnant's civil_from_days).
    const int64_t s = seconds(now);
    int64_t days = s / 86400;
    int64_t rem = s % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    const int weekday = static_cast<int>(((days % 7) + 11) % 7);  // 1970-01-01 was a Thursday (4)
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    const int month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    const int year = static_cast<int>(yoe + era * 400 + (month <= 2 ? 1 : 0));
    const int hour = static_cast<int>(rem / 3600), minute = static_cast<int>(rem / 60 % 60), second = static_cast<int>(rem % 60);
    return static_cast<uint64_t>(bcd(second)) | static_cast<uint64_t>(bcd(minute)) << 8 | static_cast<uint64_t>(bcd(hour)) << 16 |
           static_cast<uint64_t>(bcd(day)) << 24 | static_cast<uint64_t>(weekday) << 32 | static_cast<uint64_t>(month) << 36 |
           static_cast<uint64_t>(bcd(year % 100)) << 40;
}

void Calendar::write(bool data, bool clock, bool strobe, uint64_t now) {
    data_ = data;
    if (clock && !clock_) {
        // A rising clock: in shift mode the 48 bits move down one, the command's lowest
        // going in at the top; the command takes the data line's bit at its top.
        if (latched_ == 1) shift_ = (shift_ >> 1) | (static_cast<uint64_t>(command_ & 1) << 47);
        command_ = static_cast<uint8_t>((command_ >> 1) | (data ? 8 : 0));
    }
    clock_ = clock;
    if (strobe && !strobe_) {
        latched_ = command_;
        switch (latched_) {
            case 0x2: {  // time set: what was shifted in becomes the time
                auto from = [&](int at) { return static_cast<int>(((shift_ >> at) & 0x0F) + ((shift_ >> (at + 4)) & 0x0F) * 10); };
                const int second = from(0), minute = from(8), hour = from(16);
                const int64_t s = seconds(now);
                const int64_t day = s - ((s % 86400) + 86400) % 86400;
                base_ = day + hour * 3600 + minute * 60 + second - static_cast<int64_t>(now / 24000000u);
                break;
            }
            case 0x3: shift_ = timeBits(now); break;  // time read
            case 0x4: tpPeriod_ = 375000; break;      // 64 Hz
            case 0x5: tpPeriod_ = 93750; break;       // 256 Hz
            case 0x6: tpPeriod_ = 11719; break;       // 2048 Hz
            case 0x7: tpPeriod_ = 5859; break;        // 4096 Hz
            case 0x8: tpPeriod_ = 24000000; break;    // 1 s
            case 0x9: tpPeriod_ = 240000000; break;   // 10 s
            default: break;
        }
        if (latched_ == 0x3) latched_ = 1;  // shifted out from here on
    }
    strobe_ = strobe;
}

bool Calendar::dataOut(uint64_t now) const {
    if (latched_ == 0) return (now / 12000000u) & 1;  // register hold: a 1 Hz square
    return (shift_ & 1) != 0;
}

bool Calendar::timePulse(uint64_t now) const { return ((now % tpPeriod_) * 2 / tpPeriod_) != 0; }

// --- The machine ------------------------------------------------------------------------

const NeoGeo::StateFormat NeoGeo::kStateFormat{0x4F454E50 /* "PNEO" */, 1, 1u << 22, 1};

NeoGeo::NeoGeo() : frame_(std::make_unique<plum::VideoFrame>()) {
    Video::setupFrame(*frame_);
    ym_.onIrq = [this](bool on) {
        z80_.setIrqLine(on);
        if (on && onSoundTick) onSoundTick();
    };
}

NeoGeo::~NeoGeo() = default;

void NeoGeo::setBios(Bios bios) {
    bios_ = std::move(bios);
    if (bios_.mvs && sram_.size() != kSramSize) sram_.assign(kSramSize, 0);
    if (!bios_.mvs) sram_.clear();
}

bool NeoGeo::loadGame(RomSet set, std::string* error) {
    if (!hasBios()) {
        if (error) *error = plum::tr("los juegos de Neo Geo necesitan su BIOS (neogeo.zip): indícala en Consola > BIOS");
        return false;
    }
    set_ = std::move(set);
    {
        // The home cartridge of Garou (MAME's garouh) has its own SMA, which banks otherwise.
        Protection::Kind kind = Protection::detect(set_.p);
        if (kind == Protection::Kind::Garou && set_.name == "garouh") kind = Protection::Kind::GarouH;
        protection_.setup(kind);
    }
    {
        // Garou and Metal Slug 3 bank their fix tiles by rows (their HUDs, ARMS and BOMB, the
        // time); King of Fighters 2000, 2003, Metal Slug 5 and SNK vs. Capcom by tiles.
        const uint16_t n = ngh();
        video_.setFixBankType(n == 0x0253 || n == 0x0256 ? 1 : n == 0x0257 || n == 0x0266 || n == 0x0269 || n == 0x0271 ? 2 : 0);
    }
    video_.setRoms(&set_.c, &set_.s, &bios_.sfix, &bios_.lo);
    ym_.setSampleRoms(&set_.vA, &set_.vB);
    forgetLoadedThumbnail();
    powerCycle();
    return true;
}

uint16_t NeoGeo::ngh() const { return set_.p.size() >= 0x10A ? static_cast<uint16_t>(set_.p[0x108] << 8 | set_.p[0x109]) : 0; }

void NeoGeo::setSaveData(const std::vector<uint8_t>& data) {
    if (!mvs()) return;
    sram_.assign(kSramSize, 0);
    std::copy_n(data.begin(), std::min(data.size(), kSramSize), sram_.begin());
    // Metal Slug 3, the first time it runs, writes its settings to the backup RAM and then
    // waits for the watchdog to reset the board; if it is not reset it leaves 1 at 0xD00100,
    // and from then on, seeing it, it keeps the screen black for good. Before the watchdog
    // (plumemu 0.0.10) that is what it left in its .sav: put back as a real board leaves it.
    if (ngh() == 0x0256 && sram_[0x100] == 0 && sram_[0x101] == 1) sram_[0x101] = 0;
}

namespace {
// How long the watchdog waits for a kick: 3244030 of the 24 MHz clock (0.135 s, about eight
// frames), as MAME has it.
constexpr uint64_t kWatchdogClocks = 3244030;
}  // namespace

void NeoGeo::startUp() {
    watchdog_ = cpuTime_ + kWatchdogClocks;
    biosVectors_ = true;
    z80Bios_ = mvs() && !bios_.sm1.empty();
    video_.setFixFromCartridge(!mvs());
    bank_ = set_.p.size() > 0x100000 ? 0x100000 : 0;
    protection_.reset();
    soundCommand_ = soundReply_ = 0;
    nmiEnabled_ = nmiPending_ = false;
    z80Bank_[0] = 0x1E * 0x800u;
    z80Bank_[1] = 0x0E * 0x1000u;
    z80Bank_[2] = 0x06 * 0x2000u;
    z80Bank_[3] = 0x02 * 0x4000u;
    timerFire_ = vblankReload_ = 0;
    timerCounter_ = 0;
    timerControl_ = 0;
    vblankIrq_ = timerIrq_ = false;
    resetIrq_ = true;
    sramLocked_ = true;
    outputs_ = 0;
    video_.setPaletteBank(0);
    video_.setShadow(false);
    ym_.reset();
    cpu_.reset();
    z80_.reset();
    updateIrq();
}

void NeoGeo::reset() {
    if (!loaded()) return;
    forgetLoadedThumbnail();
    startUp();
}

void NeoGeo::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(z80Ram_, 0, sizeof z80Ram_);
    video_.reset();
    video_.clearPalettes();
    cpuTime_ = z80Time_ = frameStart_ = 0;
    ym_.setClockPosition(0);
    frames_ = 0;
    calendar_.reset(clockStart_);
    z80_.powerOn();
    if (loaded()) startUp();
}

void NeoGeo::updateIrq() {
    cpu_.setIrqLevel(resetIrq_ ? 3 : timerIrq_ ? 2 : vblankIrq_ ? 1 : 0);
}

// --- The 68000's bus --------------------------------------------------------------------

uint16_t NeoGeo::romWord(const std::vector<uint8_t>& rom, uint32_t offset) const {
    if (rom.empty()) return 0xFFFF;
    offset %= static_cast<uint32_t>(rom.size());
    offset &= ~1u;
    return static_cast<uint16_t>(rom[offset] << 8 | rom[offset + 1]);
}

uint16_t NeoGeo::read16(uint32_t a) {
    a &= 0xFFFFFE;
    uint16_t v = 0;
    switch (a >> 20) {
        case 0x0:
            if (a < 0x80 && biosVectors_) return romWord(bios_.rom, a);
            if (protection_.kind() != Protection::Kind::None && protection_.read16(a, v, set_.p, ram_)) return v;
            return romWord(set_.p, a & 0xFFFFF);
        case 0x1: return static_cast<uint16_t>(ram_[a & 0xFFFF] << 8 | ram_[(a & 0xFFFF) + 1]);
        case 0x2:
            if (protection_.kind() != Protection::Kind::None && protection_.read16(a, v, set_.p, ram_)) return v;
            return romWord(set_.p, bank_ + (a & 0xFFFFF));
        case 0x3: return ioRead(a);
        case 0x4: case 0x5: case 0x6: case 0x7: return video_.paletteRead(a >> 1);
        case 0xC: return romWord(bios_.rom, a & 0x1FFFF);
        case 0xD:
            if (!sram_.empty()) return static_cast<uint16_t>(sram_[a & 0xFFFF] << 8 | sram_[(a & 0xFFFF) + 1]);
            return 0xFFFF;
        default: return 0xFFFF;  // the memory card's slot, empty, and nothing
    }
}

uint8_t NeoGeo::read8(uint32_t a) {
    const uint16_t w = read16(a & ~1u);
    return static_cast<uint8_t>((a & 1) ? w : w >> 8);
}

void NeoGeo::write16(uint32_t a, uint16_t v) { writeWord(a, v, 0xFFFF); }

void NeoGeo::writeWord(uint32_t a, uint16_t v, uint16_t mask) {
    a &= 0xFFFFFE;
    switch (a >> 20) {
        case 0x1:
            ram_[a & 0xFFFF] = static_cast<uint8_t>(v >> 8);
            ram_[(a & 0xFFFF) + 1] = static_cast<uint8_t>(v);
            return;
        case 0x2:
            // A protection chip's registers, and the bank it chooses.
            if (protection_.kind() != Protection::Kind::None &&
                protection_.write16(a, v, mask, bank_, static_cast<uint32_t>(set_.p.size())))
                return;
            // The P ROM's bank, chosen by a write near the end of its window.
            if (a >= 0x2FFFF0 && set_.p.size() > 0x100000) {
                uint32_t bank = ((v & 7) + 1) * 0x100000u;
                if (bank >= set_.p.size()) bank = 0x100000;
                bank_ = bank;
            }
            return;
        case 0x3: ioWrite(a, v, true, true); return;
        case 0x4: case 0x5: case 0x6: case 0x7: video_.paletteWrite(a >> 1, v); return;
        case 0xD:
            if (!sram_.empty() && !sramLocked_) {
                sram_[a & 0xFFFF] = static_cast<uint8_t>(v >> 8);
                sram_[(a & 0xFFFF) + 1] = static_cast<uint8_t>(v);
                sramChanged_ = true;
            }
            return;
        default: return;
    }
}

void NeoGeo::write8(uint32_t a, uint8_t v) {
    const bool odd = (a & 1) != 0;
    switch (a >> 20) {
        case 0x1: ram_[a & 0xFFFF] = v; return;
        case 0x2: writeWord(a & ~1u, odd ? v : static_cast<uint16_t>(v << 8 | v), odd ? 0x00FF : 0xFF00); return;
        case 0x3:
            // The video chip sees a byte on both halves of the bus; the rest only on its half.
            if (((a >> 16) & 0xE) == 0xC) lspcWrite((a >> 1) & 7, static_cast<uint16_t>(v << 8 | v));
            else ioWrite(a & ~1u, odd ? v : static_cast<uint16_t>(v << 8), !odd, odd);
            return;
        case 0x4: case 0x5: case 0x6: case 0x7: {
            const uint16_t old = video_.paletteRead((a & ~1u) >> 1);
            video_.paletteWrite((a & ~1u) >> 1, odd ? static_cast<uint16_t>((old & 0xFF00) | v) : static_cast<uint16_t>((old & 0x00FF) | v << 8));
            return;
        }
        case 0xD:
            if (!sram_.empty() && !sramLocked_) {
                sram_[a & 0xFFFF] = v;
                sramChanged_ = true;
            }
            return;
        default: return;
    }
}

int NeoGeo::currentLine() const { return static_cast<int>(((cpuTime_ - frameStart_) / kLineClocks) % kLines); }

uint16_t NeoGeo::ioRead(uint32_t a) {
    auto joystick = [](const plum::PadState& p) {
        // Active low: up, down, left, right, A, B, C, D.
        const uint8_t on = static_cast<uint8_t>(static_cast<int>(p.up) | p.down << 1 | p.left << 2 | p.right << 3 | p.b << 4 | p.a << 5 | p.y << 6 | p.x << 7);
        return static_cast<uint8_t>(~on);
    };
    switch ((a >> 16) & 0xE) {
        case 0x0: {  // 0x300000: player 1, and the MVS's DIP switches
            // 0x300081: the test button, bit 7 (low while pressed): R on the pad.
            if (a & 0x80) return static_cast<uint16_t>(joystick(pads_[0]) << 8 | (mvs() && pads_[0].r ? 0x7F : 0xFF));
            const uint8_t dips = mvs() ? static_cast<uint8_t>(~dips_) : 0xFF;
            return static_cast<uint16_t>(joystick(pads_[0]) << 8 | dips);
        }
        case 0x2: {  // 0x320000: the Z80's reply, the coins and the calendar
            syncZ80();
            uint8_t status = 0x3F;
            if (mvs()) {
                if (pads_[0].select) status &= static_cast<uint8_t>(~0x01);
                if (pads_[1].select) status &= static_cast<uint8_t>(~0x02);
            }
            if (calendar_.timePulse(cpuTime_)) status |= 0x40;
            if (calendar_.dataOut(cpuTime_)) status |= 0x80;
            return static_cast<uint16_t>(soundReply_ << 8 | status);
        }
        case 0x4: return static_cast<uint16_t>(joystick(pads_[1]) << 8 | 0xFF);  // 0x340000: player 2
        case 0x8: {  // 0x380000: Start and Select, no memory card, and AES or MVS
            uint8_t s = 0x7F;
            auto clear = [&](bool on, int bit) {
                if (on) s &= static_cast<uint8_t>(~(1 << bit));
            };
            clear(pads_[0].start, 0);
            clear(pads_[0].select && !mvs(), 1);
            clear(pads_[1].start, 2);
            clear(pads_[1].select && !mvs(), 3);
            if (mvs()) s |= 0x80;
            return static_cast<uint16_t>(s << 8 | 0xFF);
        }
        case 0xC: {  // 0x3C0000: the LSPC
            switch ((a >> 1) & 3) {
                case 0: case 1: return video_.readData();
                case 2: return video_.modulo();
                default: {
                    // The line counter (0xF8-0x1FF), PAL off, the auto-animation counter.
                    int v = currentLine() + 0x100;
                    if (v >= 0x200) v -= kLines;
                    return static_cast<uint16_t>(v << 7 | (video_.animationCounter() & 7));
                }
            }
        }
        default: return 0xFFFF;
    }
}

void NeoGeo::ioWrite(uint32_t a, uint16_t v, bool high, bool low) {
    switch ((a >> 16) & 0xE) {
        case 0x0:  // 0x300001: the watchdog, kicked
            watchdog_ = cpuTime_ + kWatchdogClocks;
            return;
        case 0x2:          // 0x320000: a command for the Z80
            if (!high) return;
            syncZ80();
            soundCommand_ = static_cast<uint8_t>(v >> 8);
            if (onSoundCommand) onSoundCommand(soundCommand_);
            nmiPending_ = true;
            if (nmiEnabled_) z80_.triggerNmi();
            return;
        case 0x8:  // 0x380000: the outputs (low byte)
            if (!low) return;
            switch ((a >> 4) & 7) {
                case 0: outputs_ = static_cast<uint8_t>(v); break;  // REG_POUTPUT
                case 5:                                             // REG_RTCCTRL
                    if (mvs()) calendar_.write(v & 1, (v & 2) != 0, (v & 4) != 0, cpuTime_);
                    break;
                default: break;  // the memory card's bank, slots, LEDs, coin counters
            }
            return;
        case 0xA:  // 0x3A0000: the system latches (low byte, each its own address)
            if (low) systemControl(a);
            return;
        case 0xC: lspcWrite((a >> 1) & 7, v); return;
        default: return;
    }
}

void NeoGeo::systemControl(uint32_t a) {
    const bool bit = ((a >> 4) & 1) != 0;
    switch ((a >> 1) & 7) {
        case 0: video_.setShadow(bit); break;            // REG_NOSHADOW / REG_SHADOW
        case 1: biosVectors_ = !bit; break;              // REG_SWPBIOS / REG_SWPROM
        case 5:                                          // REG_BRDFIX / REG_CRTFIX
            if (mvs()) {
                video_.setFixFromCartridge(bit);
                if (!bios_.sm1.empty() && z80Bios_ == bit) {
                    syncZ80();
                    z80Bios_ = !bit;
                }
            }
            break;
        case 6: sramLocked_ = !bit; break;               // REG_SRAMLOCK / REG_SRAMUNLOCK
        case 7: video_.setPaletteBank(bit ? 0 : 1); break;  // REG_PALBANK1 / REG_PALBANK0
        default: break;                                  // the memory card's
    }
}

void NeoGeo::lspcWrite(uint32_t reg, uint16_t v) {
    switch (reg) {
        case 0: video_.setAddress(v); break;
        case 1: video_.writeData(v); break;
        case 2: video_.setModulo(v); break;
        case 3:
            video_.setMode(v);
            timerControl_ = static_cast<uint8_t>(v & 0xF0);
            break;
        case 4: timerCounter_ = (timerCounter_ & 0x0000FFFFu) | static_cast<uint32_t>(v) << 16; break;
        case 5:
            timerCounter_ = (timerCounter_ & 0xFFFF0000u) | v;
            if (timerControl_ & kTimerLoadOnWrite) timerReload();
            break;
        case 6:
            if (v & 1) resetIrq_ = false;
            if (v & 2) timerIrq_ = false;
            if (v & 4) vblankIrq_ = false;
            updateIrq();
            break;
        default: break;  // REG_TIMERSTOP, for PAL machines
    }
}

void NeoGeo::timerReload() {
    // It counts down at the pixel clock and runs out after counter + 1 pixels.
    timerFire_ = cpuTime_ + (static_cast<uint64_t>(timerCounter_) + 1) * 4;
}

void NeoGeo::timerFired() {
    const uint64_t at = timerFire_;
    timerFire_ = 0;
    if (timerControl_ & kTimerEnable) {
        timerIrq_ = true;
        updateIrq();
    }
    if (timerControl_ & kTimerRepeat) timerFire_ = at + (static_cast<uint64_t>(timerCounter_) + 1) * 4;
}

// --- The Z80's bus ----------------------------------------------------------------------

uint8_t NeoGeo::read(uint16_t a) {
    const std::vector<uint8_t>& rom = z80Rom();
    if (a >= 0xF800) return z80Ram_[a & 0x7FF];
    if (rom.empty()) return 0xFF;
    uint32_t offset = a;
    if (a >= 0xF000) offset = z80Bank_[0] + (a & 0x7FF);
    else if (a >= 0xE000) offset = z80Bank_[1] + (a & 0xFFF);
    else if (a >= 0xC000) offset = z80Bank_[2] + (a & 0x1FFF);
    else if (a >= 0x8000) offset = z80Bank_[3] + (a & 0x3FFF);
    return rom[offset % rom.size()];
}

void NeoGeo::write(uint16_t a, uint8_t v) {
    if (a >= 0xF800) z80Ram_[a & 0x7FF] = v;
}

uint8_t NeoGeo::in(uint16_t port) {
    const uint8_t low = static_cast<uint8_t>(port);
    if (low == 0x00) {
        nmiPending_ = false;
        return soundCommand_;
    }
    if (low >= 0x04 && low <= 0x07) {
        ym_.runUntil(z80Time_ / 3);
        return ym_.read(low & 3);
    }
    if ((low & 0x0F) >= 0x08 && (low & 0x0F) <= 0x0B) {
        // Bank switching by reading a port: the bank in the address's high byte.
        static constexpr uint32_t kSizes[4] = {0x800, 0x1000, 0x2000, 0x4000};
        const int window = low & 3;
        z80Bank_[window] = static_cast<uint32_t>(port >> 8) * kSizes[window];
        return 0;
    }
    return 0;
}

void NeoGeo::out(uint16_t port, uint8_t v) {
    const uint8_t low = static_cast<uint8_t>(port);
    if (low >= 0x04 && low <= 0x07) {
        ym_.runUntil(z80Time_ / 3);
        ym_.write(low & 3, v);
    } else if (low == 0x08 || low == 0x18) {
        const bool was = nmiEnabled_;
        nmiEnabled_ = low == 0x08;
        if (nmiEnabled_ && !was && nmiPending_) z80_.triggerNmi();
    } else if (low == 0x0C) {
        soundReply_ = v;
    }
}

// --- Running ----------------------------------------------------------------------------

void NeoGeo::sendSoundCommand(uint8_t command) {
    syncZ80();
    soundCommand_ = command;
    nmiPending_ = true;
    if (nmiEnabled_) z80_.triggerNmi();
}

void NeoGeo::syncZ80() {
    while (z80Time_ < cpuTime_) z80Time_ += static_cast<uint64_t>(z80_.step()) * 6;
}

void NeoGeo::runUntil(uint64_t target) {
    while (cpuTime_ < target) {
        uint64_t stop = std::min(target, cpuTime_ + 256);
        if (timerFire_ && timerFire_ < stop) stop = timerFire_;
        if (vblankReload_ && vblankReload_ < stop) stop = vblankReload_;
        if (soundOnly_) cpuTime_ = stop;
        while (cpuTime_ < stop) cpuTime_ += static_cast<uint64_t>(cpu_.step()) * 2;
        if (timerFire_ && cpuTime_ >= timerFire_) timerFired();
        if (vblankReload_ && cpuTime_ >= vblankReload_) {
            vblankReload_ = 0;
            timerReload();
        }
        if (!soundOnly_ && cpuTime_ >= watchdog_) startUp();  // not kicked in time: a reset
        syncZ80();
        // The YM2610 kept up too, not only when the Z80 touches it: its timers interrupt the
        // Z80 when they run out, which is the sound program's tempo (a Z80 waiting in a loop
        // that does not read the chip would otherwise hear them late, or two as one).
        ym_.runUntil(z80Time_ / 3);
    }
}

void NeoGeo::runFrame() {
    if (!loaded()) return;
    for (int line = 0; line < kLines; ++line) {
        const uint64_t start = frameStart_ + static_cast<uint64_t>(line) * kLineClocks;
        if (line == kVblankLine) {
            vblankIrq_ = true;
            updateIrq();
            video_.vblank();
            if (timerControl_ & kTimerLoadAtVblank) vblankReload_ = start + kVblankReloadPixel * 4;
        }
        if (drawing_) video_.renderLine(line, *frame_);
        runUntil(start + kLineClocks);
    }
    frameStart_ += kFrameClocks;
    ym_.runUntil(z80Time_ / 3);
    for (const plum::CheatPatch& c : cheats_) {
        const uint32_t at = c.address & 0xFFFF;
        if (c.compare < 0 || ram_[at] == c.compare) ram_[at] = static_cast<uint8_t>(c.value);
    }
    frame_->frameNumber = frames_;
    ++frames_;
}

void NeoGeo::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
}

uint32_t NeoGeo::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t NeoGeo::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

// --- Savestates -------------------------------------------------------------------------

std::string NeoGeo::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de Neo Geo");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro juego");
        default: return plum::tr("el estado está dañado");
    }
}

void NeoGeo::saveStateHeader(plum::StateWriter& w) {
    uint8_t m = mvs() ? 1 : 0;
    w(m);
}

std::string NeoGeo::checkStateHeader(const uint8_t* header) const {
    if ((header[0] != 0) == mvs()) return {};
    return mvs() ? plum::tr("el estado es de una Neo Geo AES y la BIOS elegida es de MVS")
                 : plum::tr("el estado es de una Neo Geo MVS y la BIOS elegida es de AES");
}

void NeoGeo::saveBlocks(StateBlocks& blocks) {
    blocks.add("NG68", [&](plum::StateWriter& w) {
        cpu_.state(w);
        cpu_.irqState(w);
        cpu_.prefetchState(w);
    });
    blocks.add("NGZ8", [&](plum::StateWriter& w) { z80_.state(w); });
    blocks.add("NGVD", [&](plum::StateWriter& w) { video_.serialize(w); });
    blocks.add("NGYM", [&](plum::StateWriter& w) {
        std::vector<uint8_t> chip;
        ym_.saveState(chip);
        uint64_t clock = ym_.clockPosition();
        w(chip, clock);
    });
    blocks.add("NGYR", [&](plum::StateWriter& w) { ym_.serializeRegs(w); });
    blocks.add("NGMM", [&](plum::StateWriter& w) {
        w(ram_, z80Ram_, sram_, sramLocked_, cpuTime_, z80Time_, frameStart_, timerFire_, vblankReload_, timerCounter_,
          timerControl_, vblankIrq_, timerIrq_, resetIrq_, biosVectors_, z80Bios_, bank_, soundCommand_, soundReply_,
          nmiEnabled_, nmiPending_, z80Bank_, outputs_);
        calendar_.serialize(w);
    });
    blocks.add("NGWD", [&](plum::StateWriter& w) { w(watchdog_); });  // after NGMM, which sets it for older states
    if (protection_.kind() != Protection::Kind::None) blocks.add("NGPR", [&](plum::StateWriter& w) { protection_.serialize(w); });
}

bool NeoGeo::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("NG68")) {
        cpu_.state(r);
        cpu_.irqState(r);
        cpu_.prefetchState(r);
    } else if (id == fourcc("NGZ8")) {
        z80_.state(r);
    } else if (id == fourcc("NGVD")) {
        video_.serialize(r);
    } else if (id == fourcc("NGYM")) {
        std::vector<uint8_t> chip;
        uint64_t clock = 0;
        r(chip, clock);
        if (!r.ok() || !ym_.loadState(chip)) return false;
        ym_.setClockPosition(clock);
    } else if (id == fourcc("NGYR")) {
        ym_.serializeRegs(r);
    } else if (id == fourcc("NGPR")) {
        protection_.serialize(r);
    } else if (id == fourcc("NGWD")) {
        r(watchdog_);
    } else if (id == fourcc("NGMM")) {
        r(ram_, z80Ram_, sram_, sramLocked_, cpuTime_, z80Time_, frameStart_, timerFire_, vblankReload_, timerCounter_,
          timerControl_, vblankIrq_, timerIrq_, resetIrq_, biosVectors_, z80Bios_, bank_, soundCommand_, soundReply_, nmiEnabled_,
          nmiPending_, z80Bank_, outputs_);
        calendar_.serialize(r);
        watchdog_ = cpuTime_ + kWatchdogClocks;  // a state from before it was kept: kicked now
        updateIrq();
    }
    return r.ok();
}

// --- Cheats -----------------------------------------------------------------------------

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
        if (error) *error = plum::tr("un código de Neo Geo es una dirección de la RAM y su byte: 10XXXX:YY");
        return false;
    }
    if (address >= 0x100000 && address < 0x110000) address -= 0x100000;
    if (address >= NeoGeo::kRamSize) {
        if (error) *error = plum::tr("la dirección no es de la RAM (100000-10FFFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumneo
