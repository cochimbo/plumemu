// The Atari Lynx: its 65SC02, Mikey (the eight timers, the four sound channels, the
// interrupts, the display's DMA and palette, the cartridge's address lines) and Suzy (the
// sprite engine that draws chains of sprite control blocks into RAM, the multiplier and
// divider, the joypad and the cartridge's ports), 64K of RAM and the 512-byte boot ROM.
// A .lnx cartridge boots through that ROM (lynxboot.img, the user's), as on the console; a
// BLL program (.o, "BS93") is loaded into RAM and run without it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "c65sc02.h"
#include "core/cheat_list.h"
#include "core/console_base.h"

namespace plumatari {

class Lynx : public plum::ConsoleBase, private C65SC02Bus {
public:
    static constexpr double kClockHz = 16000000.0;  // the system's clock; the processor's cycle is 4 of it and more
    static constexpr int kWidth = 160, kHeight = 102;
    static constexpr size_t kBiosSize = 512;

    Lynx();

    // The boot ROM (lynxboot.img): needed for a .lnx, not for a BLL program. False if it is
    // not one.
    bool setBios(const std::vector<uint8_t>& rom);
    bool hasBios() const { return hasBios_; }
    // A .lnx (or headerless .lyx) cartridge, or a BLL program. False, with why (a missing
    // boot ROM says "BIOS").
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return loaded_; }
    const std::string& title() const { return title_; }
    // How the game is held: 0 straight, 1 turned left, 2 turned right (the .lnx's header).
    int rotation() const { return rotation_; }
    void setRotation(int r);
    uint32_t romCrc() const { return romCrc_; }
    const std::vector<uint8_t>& cartData() const { return cart_; }
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return rotation_ ? *turned_ : *frame_; }
    double refreshRate() const override;
    void setSampleRate(double hz) override { sampleRate_ = hz > 0 ? hz : 48000; }
    void clearAudio() override { samples_.clear(); }
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The joypad: the cross (turned with the picture), A (the outer button), B (the inner),
    // Option 1 (L), Option 2 (R) and Pause (Start).
    void setPads(const plum::PadState& one, const plum::PadState& two) override;

    // RAM cheats, written after every frame: CheatPatch addresses are RAM's (0000-FFFF).
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 13; }  // RC_CONSOLE_ATARI_LYNX
    std::vector<uint8_t> achievementsHashData() override { return cart_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    C65SC02& cpu() { return cpu_; }
    uint8_t* ram() { return ram_.data(); }
    // The bus as the processor sees it (the tests' way in).
    uint8_t busRead(uint16_t address) { return read(address); }
    void busWrite(uint16_t address, uint8_t value) { write(address, value); }
    int linesThisFrame() const { return lastLines_; }

    // For Sacar canciones: the RAM as the processor reads and writes it, and the writes to
    // Mikey's sound registers (FD20-FD50) with the system's ticks then.
    std::function<void(uint16_t address, uint8_t value, bool write)> onRam;
    std::function<void(uint8_t reg, uint8_t value, uint64_t ticks)> onSoundWrite;
    // The system's ticks (16 MHz) since the machine was made: a savestate does not take it
    // back.
    uint64_t ticks() const { return ticks_; }
    // Mikey's sound alone, for a VGM's player: a write to one of its sound registers, and
    // time run for it (the timers that clock nothing else stopped).
    void soundWrite(uint8_t reg, uint8_t value) {
        if (reg >= 0x20 && reg <= 0x50) mikeyWrite(reg, value);
    }
    void runSound(int ticks) { advance(ticks); }
    // The sound registers as they are (FD20-FD50), for a recording's start.
    uint8_t soundRegister(uint8_t reg) { return mikeyRead(reg); }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter&) override {}
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    // A timer, or a sound channel's counter: its reload value, control, count and status.
    struct Counter {
        uint8_t backup = 0, ctla = 0, count = 0, ctlb = 0;
    };
    struct Channel {
        int8_t volume = 0, output = 0;
        uint8_t feedback = 0;
        uint16_t shift = 0;  // 12 bits
    };

    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    uint8_t mikeyRead(uint8_t r);
    void mikeyWrite(uint8_t r, uint8_t v);
    uint8_t suzyRead(uint8_t r);
    void suzyWrite(uint8_t r, uint8_t v);
    uint8_t cartRead(int bank);
    // Time: the system's ticks, the timers each microsecond.
    void advance(int ticks);
    void microsecond();
    void clockCounter(int i, int depth);
    void underflow(int i, int depth);
    void line();
    void endFrame();
    void updateIrq() { cpu_.setIrq(pending_ != 0); }
    // Suzy.
    int paintSprites();
    void drawSprite(uint16_t scb, int& cost);
    void multiply();
    void divide();
    uint16_t& sreg(int r) { return suzy_[static_cast<size_t>(r >> 1)]; }
    uint16_t peek16(uint16_t a) const { return static_cast<uint16_t>(ram_[a] | ram_[static_cast<uint16_t>(a + 1)] << 8); }
    void turnFrame();
    uint8_t joypad() const;

    C65SC02 cpu_{*this};
    std::array<uint8_t, 0x10000> ram_{};
    std::array<uint8_t, kBiosSize> bios_{};
    bool hasBios_ = false, loaded_ = false, bll_ = false;
    std::vector<uint8_t> program_;  // a BLL program, loaded at each reset
    uint16_t programAt_ = 0;
    // The cartridge: its two banks, their pages, the address shifted in.
    std::vector<uint8_t> cart_;
    size_t bank1At_ = 0;
    uint32_t pageSize_[2] = {};
    uint8_t shifter_ = 0;
    uint32_t counter_ = 0;
    bool strobe_ = false, addrData_ = false;
    std::string title_;
    int rotation_ = 0;
    uint32_t romCrc_ = 0;
    uint8_t mapctl_ = 0;
    // Mikey.
    Counter counters_[12];  // the timers, then the sound channels
    Channel channels_[4];
    uint8_t pending_ = 0;   // the interrupts
    uint8_t dispctl_ = 0, pbkup_ = 0, iodir_ = 0, iodat_ = 0, sysctl1_ = 0, serctl_ = 0, mstereo_ = 0;
    uint16_t dispadr_ = 0, lineAdr_ = 0;
    uint8_t green_[16] = {}, bluered_[16] = {};
    int lineCount_ = 0, lastLines_ = 0;
    uint32_t us_ = 0;
    uint64_t ticks_ = 0;
    int subTick_ = 0;
    bool sleeping_ = false;
    // Suzy: its address registers (FC00-FC2F), the maths, the sprite controls.
    uint16_t suzy_[24] = {};
    uint8_t math_[16] = {};  // A-P, A first
    bool mathOverflow_ = false, lastCarry_ = false;
    uint8_t sprctl0_ = 0, sprctl1_ = 0, sprcoll_ = 0, sprsys_ = 0, sprgo_ = 0, suzyBusEn_ = 0;
    uint8_t pens_[16] = {};
    // The controls.
    plum::PadState pad_;
    // Frames and sound.
    bool frameDone_ = false;
    std::unique_ptr<plum::VideoFrame> frame_, turned_;
    double sampleRate_ = 48000, samplePhase_ = 0;
    double accL_ = 0, accR_ = 0;
    int accN_ = 0;
    std::vector<int16_t> samples_;
    std::vector<plum::CheatPatch> cheats_;
};

// A Lynx cheat code: a RAM address and its byte, "XXXX:YY".
bool decodeCheatLynx(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumatari
