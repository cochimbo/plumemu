// The Neo Geo Pocket and the Neo Geo Pocket Color with a cartridge: the TLCS-900/H and its
// timers, interrupt controller and micro DMA, the Z80 that plays the sound, the K2GE, the
// T6W28 and its DACs, the 12 KB of RAM (and the 4 KB the two processors share), the keys,
// the clock, and the cartridge's flash, which the games save to. There is no BIOS: a
// simulated one does what the games ask of SNK's (its system calls, its interrupt table in
// RAM, its font), and starts the game as SNK's leaves the machine. Run in clocks of the
// 6.144 MHz crystal, 515 to a line, 199 lines to a frame. The machine plumemu drives as it
// drives the other consoles (plum::ConsoleBase): frames, sound, keys, savestates.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "k2ge.h"
#include "sound.h"
#include "tlcs900h.h"
#include "z80.h"

namespace plumngp {

// What a cartridge says about itself in its first 64 bytes.
struct CartridgeInfo {
    bool licensed = false;   // "COPYRIGHT BY SNK CORPORATION" or " LICENSED BY SNK CORPORATION"
    uint32_t startPc = 0;
    uint16_t catalog = 0;
    uint8_t subCatalog = 0;
    bool color = false;      // made for the Color (0x23 = 0x10)
    std::string name;        // twelve characters
};
CartridgeInfo readCartridgeInfo(const std::vector<uint8_t>& rom);

class NeoGeoPocket : public plum::ConsoleBase, private Tlcs900hBus, private plumsg::Z80Bus {
public:
    static constexpr double kClockHz = 6144000.0;
    static constexpr int kLineClocks = 515;
    static constexpr size_t kRamSize = 0x4000;  // 0x4000-0x7FFF; the last 4 KB the Z80's too
    static constexpr size_t kMaxRom = 4u << 20;

    NeoGeoPocket();

    // A cartridge's image (.ngp, .ngc or .npc). It runs on a Color unless `color` says
    // otherwise (a black and white game on a Color runs in greys, as it does on the black
    // and white one). False, with why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    void setColor(bool color);
    bool color() const { return color_; }
    const std::vector<uint8_t>& rom() const { return original_; }
    uint32_t romCrc() const { return romCrc_; }
    const CartridgeInfo& info() const { return info_; }
    // The language the simulated BIOS was set to: English, or Japanese. The games read it
    // as they start.
    void setJapanese(bool japanese) {
        japanese_ = japanese;
        ram_[0x6F87 - 0x4000] = japanese ? 0x00 : 0x01;
    }
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    // What the game saved: the blocks of its flash it changed, in a file of plumemu's own
    // (the cartridge's other blocks are the image's). Empty if it never wrote any.
    bool hasSave() const { return true; }
    std::vector<uint8_t> saveData() const;
    void setSaveData(const std::vector<uint8_t>& data);
    // Written since clearSaveChanged(): the save is due.
    bool saveChanged() const { return flashChanged_; }
    void clearSaveChanged() { flashChanged_ = false; }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / (kLineClocks * gfx_.linesPerFrame()); }
    void setSampleRate(double hz) override { sound_.setSampleRate(static_cast<int>(hz)); }
    void clearAudio() override { sound_.clearSamples(); }
    const std::vector<int16_t>& audioSamples() const { return sound_.samples(); }

    // The keys: the cross, A, B and Option (the pad's Start). Only the first pad.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;

    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 14; }  // RC_CONSOLE_NEOGEO_POCKET
    std::vector<uint8_t> achievementsHashData() override { return original_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    Tlcs900h& cpu() { return cpu_; }
    plumsg::Z80& z80() { return z80_; }
    K2ge& gfx() { return gfx_; }
    Sound& sound() { return sound_; }
    uint8_t* ram() { return ram_; }
    // The bus as the processor sees it (the debugger's and the tests' way in).
    uint8_t busRead(uint32_t address) { return read8(address); }
    void busWrite(uint32_t address, uint8_t value) { write8(address, value); }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter& w) override;
    std::string checkStateHeader(const uint8_t* header) const override;
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    // The TLCS-900/H's bus.
    uint8_t read8(uint32_t address) override;
    void write8(uint32_t address, uint8_t value) override;
    int accessClocks(uint32_t address) override;
    bool trap(uint8_t opcode) override;
    // The Z80's.
    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t value) override;

    uint8_t ioRead(uint8_t port);
    void ioWrite(uint8_t port, uint8_t value);
    // The cartridge's two flash chips: the first at 0x200000, the second (a 32-megabit
    // cartridge's) at 0x800000.
    uint8_t flashRead(int chip, uint32_t offset);
    void flashWrite(int chip, uint32_t offset, uint8_t value);
    size_t chipSize(int chip) const;
    void eraseBlock(int chip, uint32_t offset);
    bool writable(int chip, uint32_t start, uint32_t length) const;

    // An interrupt source fired (its index in the BIOS's table at 0x6FB8, and its micro
    // DMA start code): a transfer if a channel waits on that code, else pending.
    void fire(int index, uint8_t code);
    void dmaTransfer(int ch);
    void checkInterrupts();
    void runTimers(int clocks);
    void endLine();
    uint8_t keys() const;
    uint8_t rtcRegister(int which) const;

    // The simulated BIOS.
    void buildBios();
    void startUp();
    void systemCall(uint32_t address);
    uint32_t pop32();

    Tlcs900h cpu_{*this};
    plumsg::Z80 z80_{*this};
    K2ge gfx_;
    Sound sound_;
    uint8_t ram_[kRamSize] = {};
    uint8_t io_[0x100] = {};
    std::vector<uint8_t> bios_;
    std::vector<uint8_t> rom_;       // the flash as it is now
    std::vector<uint8_t> original_;  // the image as loaded
    std::vector<bool> locked_;       // each 8 KB of the flash: protected (it holds the game)
    uint32_t romCrc_ = 0;
    CartridgeInfo info_;
    bool color_ = true;
    bool japanese_ = false;

    // The interrupts waiting (bit n: the BIOS table's entry n) and the priorities set.
    uint32_t pending_ = 0;
    uint16_t timer_[4] = {};
    int32_t timerClock_[4] = {};
    bool hblankTick_ = false;
    int32_t lineClock_ = 0;  // clocks into the line
    int line_ = 0;
    bool frameDone_ = false;
    int32_t z80Clock_ = 0;   // clocks the Z80 is behind
    bool z80On_ = false;
    uint8_t commByte_ = 0;
    // The flash's command state, for each chip.
    struct Flash {
        uint8_t step = 0;  // how far into a command's 0xAA, 0x55 sequence
        uint8_t mode = 0;  // 0 read, 1 ID, 2 program the next byte, 3 erase's second part
    } flash_[2];
    bool flashChanged_ = false;
    int64_t rtcSeconds_ = 0;  // the clock when the console started, in seconds since 1970
    plum::PadState pad_;
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// A Neo Geo Pocket cheat code: a RAM address and its byte, "XXXX:YY" (4000-7FFF). False,
// with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumngp
