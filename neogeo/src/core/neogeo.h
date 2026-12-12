// The Neo Geo with a cartridge, as a home console (AES) or an arcade board (MVS): the
// 68000 at 12 MHz with its RAM, the BIOS, the cartridge's banked program and the MVS's
// backup RAM and calendar; the Z80 at 4 MHz with the sound program's banks and the
// YM2610; the LSPC's picture, timer and interrupts. Run against a 24 MHz clock, line by
// line (264 lines of 384 pixels, about 59.19 frames a second). The machine plumemu drives
// as it drives the other consoles (plum::ConsoleBase): frames, sound, pads, savestates.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "game_file.h"
#include "m68k.h"
#include "protection.h"
#include "video.h"
#include "ym2610.h"
#include "z80.h"

namespace plumneo {

// The MVS's calendar chip, a NEC uPD4990A: the date and time shifted in and out a bit at
// a time, and its time pulse, which the BIOS watches.
class Calendar {
public:
    void reset(int64_t seconds);  // the time it holds, seconds since 1970
    void write(bool data, bool clock, bool strobe, uint64_t now);
    bool dataOut(uint64_t now) const;
    bool timePulse(uint64_t now) const;

    template <class Ar>
    void serialize(Ar& ar) {
        ar(base_, shift_, command_, latched_, data_, clock_, strobe_, tpPeriod_);
    }

private:
    int64_t seconds(uint64_t now) const { return base_ + static_cast<int64_t>(now / 24000000u); }
    uint64_t timeBits(uint64_t now) const;
    int64_t base_ = 0;          // seconds at clock 0
    uint64_t shift_ = 0;        // the 48-bit shift register
    uint8_t command_ = 0;       // the 4 bits shifted in last
    uint8_t latched_ = 0;       // the command in force
    bool data_ = false, clock_ = false, strobe_ = false;
    uint32_t tpPeriod_ = 375000;  // master clocks of the time pulse's cycle (64 Hz)
};

class NeoGeo : public plum::ConsoleBase, private plumsg::M68kBus, private plumsg::Z80Bus {
public:
    static constexpr double kMasterHz = 24000000.0;
    static constexpr int kLineClocks = 384 * 4;  // master clocks a line
    static constexpr int kLines = 264;
    static constexpr int kFrameClocks = kLineClocks * kLines;
    static constexpr size_t kRamSize = 0x10000;

    NeoGeo();
    ~NeoGeo() override;

    // The console's ROMs (from neogeo.zip). An MVS BIOS makes it an arcade board.
    void setBios(Bios bios);
    bool hasBios() const { return !bios_.rom.empty(); }
    const Bios& bios() const { return bios_; }
    // A cartridge (readRomSet). False, with why, if it cannot run (no BIOS yet).
    bool loadGame(RomSet set, std::string* error = nullptr);
    bool loaded() const { return !set_.p.empty(); }
    const RomSet& game() const { return set_; }
    bool mvs() const { return bios_.mvs; }
    // The game's name, as its cartridge says in its header: none, so the set's.
    std::string title() const { return set_.name; }
    uint16_t ngh() const;  // the game's number (its NGH), from its header
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    // The MVS's backup RAM (settings, high scores), to keep between sessions.
    bool hasSave() const { return mvs(); }
    std::vector<uint8_t> saveData() const { return sram_; }
    void setSaveData(const std::vector<uint8_t>& data);
    bool saveChanged() const { return sramChanged_; }
    void clearSaveChanged() { sramChanged_ = false; }
    // The MVS's DIP switches (bit set = switch on), and the date the calendar starts at.
    // DIP 1 is the setting mode (the BIOS's menu for difficulty, blood, continues...; the test
    // button, R on the pad, opens it too, as it is read apart), DIP 7 free play.
    static constexpr uint8_t kDipSettingMode = 0x01;
    static constexpr uint8_t kDipFreePlay = 0x40;
    void setDipSwitches(uint8_t on) { dips_ = on; }
    void setClock(int64_t seconds) { clockStart_ = seconds; }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kMasterHz / kFrameClocks; }
    void setSampleRate(double hz) override { ym_.setOutputRate(hz); }
    void clearAudio() override { ym_.clearSamples(); }
    const std::vector<int16_t>& audioSamples() const { return ym_.samples(); }

    // The joysticks: A, B, C and D are the pad's south, east, west and north buttons (its
    // b, a, y and x), Start and Select; on an MVS, Select puts in a coin.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 27; }  // RC_CONSOLE_ARCADE
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    // Sacar canciones: the 68000 stopped (the Z80 and the sound chip go on), and a command
    // for the Z80 as the 68000 sends one.
    void setSoundOnly(bool on) { soundOnly_ = on; }
    void sendSoundCommand(uint8_t command);
    // Called as the sound chip's timer interrupts the Z80: the sound program's ticks.
    std::function<void()> onSoundTick;
    // Called with each command the 68000 sends the Z80.
    std::function<void(uint8_t)> onSoundCommand;
    const uint8_t* z80Ram() const { return z80Ram_; }

    plumsg::M68000& cpu() { return cpu_; }
    plumsg::Z80& z80() { return z80_; }
    Video& video() { return video_; }
    Ym2610& ym() { return ym_; }
    uint8_t* ram() { return ram_; }
    // The 68000's bus, as the tests see it.
    uint16_t busRead16(uint32_t a) { return read16(a); }
    void busWrite16(uint32_t a, uint16_t v) { write16(a, v); }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return set_.crc; }
    void saveStateHeader(plum::StateWriter& w) override;
    std::string checkStateHeader(const uint8_t* header) const override;
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    // The 68000's bus.
    uint8_t read8(uint32_t addr) override;
    uint16_t read16(uint32_t addr) override;
    void write8(uint32_t addr, uint8_t value) override;
    void write16(uint32_t addr, uint16_t value) override;
    void writeWord(uint32_t addr, uint16_t value, uint16_t mask);  // mask: the bytes written
    uint16_t romWord(const std::vector<uint8_t>& rom, uint32_t offset) const;
    uint16_t ioRead(uint32_t addr);
    void ioWrite(uint32_t addr, uint16_t value, bool high, bool low);
    void lspcWrite(uint32_t reg, uint16_t value);
    void systemControl(uint32_t addr);
    // The Z80's bus.
    uint8_t read(uint16_t addr) override;
    void write(uint16_t addr, uint8_t value) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t value) override;

    void startUp();
    void updateIrq();
    void runUntil(uint64_t target);
    void syncZ80();
    void timerReload();
    void timerFired();
    int currentLine() const;
    const std::vector<uint8_t>& z80Rom() const { return (z80Bios_ && !bios_.sm1.empty()) ? bios_.sm1 : set_.m; }

    Bios bios_;
    RomSet set_;
    plumsg::M68000 cpu_{*this};
    plumsg::Z80 z80_{*this};
    Video video_;
    Ym2610 ym_;
    Calendar calendar_;
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;

    uint8_t ram_[kRamSize] = {};
    uint8_t z80Ram_[0x800] = {};
    std::vector<uint8_t> sram_;  // the MVS's 64 KB backup RAM
    bool sramChanged_ = false;
    bool sramLocked_ = true;

    // Clocks, in master clocks (24 MHz) since the game started.
    uint64_t cpuTime_ = 0, z80Time_ = 0, frameStart_ = 0;
    uint64_t timerFire_ = 0;      // when the LSPC's timer runs out (0: not counting)
    uint64_t vblankReload_ = 0;   // when it reloads after vertical blank, if set to
    uint32_t timerCounter_ = 0;
    uint8_t timerControl_ = 0;    // REG_LSPCMODE's bits 4-7
    bool vblankIrq_ = false, timerIrq_ = false, resetIrq_ = false;

    bool biosVectors_ = true;
    bool z80Bios_ = false;  // the Z80 runs the MVS's SM1
    uint32_t bank_ = 0;     // offset of the P ROM's bank at 0x200000
    uint8_t soundCommand_ = 0, soundReply_ = 0;
    bool nmiEnabled_ = false, nmiPending_ = false;
    uint32_t z80Bank_[4] = {0x1E * 0x800u, 0x0E * 0x1000u, 0x06 * 0x2000u, 0x02 * 0x4000u};  // F000, E000, C000, 8000
    uint8_t outputs_ = 0;  // REG_POUTPUT
    // The watchdog: unless the program writes 0x300001 before this (of cpuTime_), the board
    // starts again. Games test it at boot, and a board without one (a copy) gets a WARNING.
    uint64_t watchdog_ = 0;
    Protection protection_;  // the cartridge's protection chip, if it has one
    uint8_t dips_ = 0;
    int64_t clockStart_ = 0;
    plum::PadState pads_[2];
    bool soundOnly_ = false;
};

// A Neo Geo cheat code: an address of the 68000's RAM and its byte, "10XXXX:YY"
// (100000-10FFFF; also as the RAM's own offset, 0000-FFFF). False, with why.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumneo
