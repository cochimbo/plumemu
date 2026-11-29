// The Atari 7800 (ProSystem) with a cartridge: its 6502 (SALLY, at 1.79 MHz, 1.19 when it
// reaches the TIA or the RIOT, held while MARIA reads memory), MARIA (the display lists'
// objects drawn line by line, at 160 or 320 pixels a line, and its display list
// interrupts), the TIA for the sound and the buttons, the RIOT, 4K of RAM and the
// cartridge with its banks and its POKEY. Started as its BIOS leaves it (in 7800 mode,
// with the cartridge's own code running), without the BIOS.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "cart7800.h"
#include "core/cheat_list.h"
#include "core/console_base.h"
#include "m6502.h"
#include "pokey.h"
#include "tia.h"

namespace plumatari {

class Atari7800 : public plum::ConsoleBase, private M6502Bus {
public:
    // MARIA's clock, four of the processor's cycles; a line is 454 of them.
    static constexpr double kNtscClockHz = 7159090.0, kPalClockHz = 7093788.0;
    static constexpr int kLineClocks = 454;
    static constexpr int kNtscLines = 263, kPalLines = 313;
    // The lines MARIA draws (the rest are the vertical blank): 243 NTSC, 293 PAL.
    static constexpr int kFirstLine = 16;
    static constexpr int kNtscHeight = 243, kPalHeight = 293;
    static constexpr int kWidth = 320;
    static constexpr size_t kRamSize = 0x1000;  // 1800-27FF

    Atari7800();

    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !cart_.rom().empty(); }
    const Cart7800& cartridge() const { return cart_; }
    uint32_t romCrc() const { return romCrc_; }
    bool pal() const { return pal_; }
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override;
    void setSampleRate(double hz) override { sampleRate_ = hz > 0 ? hz : 48000; }
    void clearAudio() override { samples_.clear(); }
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The joysticks: the cross, the right button (A) and the left one (B). The console's
    // buttons: Reset (Start), Select (Select) and Pause (X); L and R of the first pad flip
    // the difficulty switches.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    bool difficultyA(int player) const { return difficulty_[player & 1]; }

    // RAM cheats, written again after every frame: CheatPatch addresses are offsets into
    // the 4K of RAM (1800-27FF), as decodeCheat7800() gives them.
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 51; }  // RC_CONSOLE_ATARI_7800
    std::vector<uint8_t> achievementsHashData() override { return cart_.rom(); }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    M6502& cpu() { return cpu_; }
    uint8_t* ram() { return ram_; }
    uint8_t mariaRegister(int r) const { return regs_[r & 0x1F]; }
    int line() const { return line_; }
    // The bus as the processor sees it (the tests' way in). A read or write here takes a cycle.
    uint8_t busRead(uint16_t address) { return read(address); }
    void busWrite(uint16_t address, uint8_t value) { write(address, value); }
    // The same without a cycle or a side effect, as MARIA reads it.
    uint8_t peek(uint16_t address) const;

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter&) override {}
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    bool slow(uint16_t address) const;
    // Time passes: MARIA's clocks, with the TIA (one clock in two), the RIOT's timer and the
    // POKEY (one in four), the lines and MARIA's reads at their start.
    void advance(int clocks);
    void startLine();
    void dma();
    int drawLine(uint32_t* row);
    void drawByte(int& x, uint8_t b, uint8_t palette, bool indirect);
    void put(int hx, uint8_t value, bool indirect);
    void finishRow(int y);
    uint8_t riotRead(uint16_t address);
    void riotWrite(uint16_t address, uint8_t value);
    uint8_t swcha() const;
    uint8_t swchb() const;
    void mixAudio();

    M6502 cpu_{*this};
    Tia tia_;
    Pokey pokey_;
    Cart7800 cart_;
    uint8_t ram_[kRamSize] = {};
    uint8_t riotRam_[128] = {};
    uint32_t romCrc_ = 0;
    bool pal_ = false;
    // MARIA: its registers (20-3F), the display list list's place, the zone being drawn.
    uint8_t regs_[32] = {};
    uint16_t dll_ = 0, dl_ = 0;
    uint8_t offset_ = 0;
    bool dli_ = false, h16_ = false, h8_ = false;
    bool writeMode_ = false;
    bool wsync_ = false;
    // The line being built, at 320 pixels: bits 0-4 the colour register, bit 5 drawn,
    // bit 6 drawn by a character map (indirect).
    std::array<uint8_t, kWidth> lineBuf_{};
    // Timing.
    int line_ = 0, clock_ = 0;
    bool dmaDone_ = false, frameDone_ = false;
    int tiaPhase_ = 0, cpuPhase_ = 0;
    // The RIOT.
    uint8_t timer_ = 0;
    uint16_t timerShift_ = 10, timerCount_ = 1024;
    bool timerFired_ = false, timerFast_ = false;
    uint8_t swacnt_ = 0, swbcnt_ = 0, swchaOut_ = 0, swchbOut_ = 0;
    // The controls.
    plum::PadState pads_[2];
    bool difficulty_[2] = {};
    bool lastL_ = false, lastR_ = false;
    std::unique_ptr<plum::VideoFrame> frame_;
    // Sound: the POKEY's level summed over each of the TIA's samples.
    double sampleRate_ = 48000, samplePhase_ = 0, dc_ = 0;
    int pokeySum_ = 0, pokeyCount_ = 0;
    size_t tiaSamples_ = 0;
    std::vector<uint8_t> pokeyAudio_;
    std::vector<int16_t> samples_;
    std::vector<plum::CheatPatch> cheats_;
};

// A 7800 cheat code: a RAM address and its byte, "XXXX:YY" (1800-27FF, or 0040-00FF and
// 0140-01FF for the bytes they show). False, with why, if it is not one.
bool decodeCheat7800(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumatari
