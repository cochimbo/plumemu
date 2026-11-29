// The Atari 2600 (VCS) with a cartridge: the 6507, the TIA, the RIOT (its 128 bytes of RAM,
// the joysticks' and switches' ports and its timer) and the cartridge with its banks. The
// machine plumemu drives as it drives the other consoles (plum::ConsoleBase): frames, sound,
// joysticks, savestates.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "cartridge.h"
#include "core/cheat_list.h"
#include "core/console_base.h"
#include "m6502.h"
#include "tia.h"

namespace plumatari {

class Atari2600 : public plum::ConsoleBase, private M6502Bus {
public:
    static constexpr double kNtscClockHz = 3579545.0 / 3;  // the processor's
    static constexpr double kPalClockHz = 3546894.0 / 3;
    static constexpr size_t kRamSize = 128;
    // The picture's lines: the 192 of a game's frame and a margin, more on a PAL set.
    static constexpr int kNtscHeight = 210, kPalHeight = 250;

    Atari2600();

    // A cartridge's image (.a26 or .bin). False, with why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !cart_.rom().empty(); }
    const Cartridge& cartridge() const { return cart_; }
    uint32_t romCrc() const { return romCrc_; }
    // A PAL console: told from the game's frames (more than 287 lines), or set.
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
    // The sound of the frames run, interleaved stereo at setSampleRate()'s rate.
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The joysticks: the cross and fire (A or B). The console's switches: Reset (Start),
    // Select (Select), the left and right difficulty switches (L and R of the first pad
    // flip them) and colour or black and white (its X flips it).
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    bool difficultyA(int player) const { return difficulty_[player & 1]; }
    bool blackAndWhite() const { return blackWhite_; }

    // RAM cheats, written again after every frame: CheatPatch addresses are RAM offsets
    // (0x00-0x7F, the bus's 0x80-0xFF), as decodeCheat() gives them.
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 25; }  // RC_CONSOLE_ATARI_2600
    std::vector<uint8_t> achievementsHashData() override { return cart_.rom(); }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    M6502& cpu() { return cpu_; }
    Tia& tia() { return tia_; }
    uint8_t* ram() { return ram_; }
    // The bus as the processor sees it (the tests' way in). A read or write here takes a cycle.
    uint8_t busRead(uint16_t address) { return read(address); }
    void busWrite(uint16_t address, uint8_t value) { write(address, value); }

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
    // One processor cycle: three of the TIA's clocks and one of the RIOT's timer.
    void cycle();
    uint8_t riotRead(uint16_t address);
    void riotWrite(uint16_t address, uint8_t value);
    uint8_t swcha() const;
    uint8_t swchb() const;
    void finishFrame();
    void mixAudio();

    M6502 cpu_{*this};
    Tia tia_;
    Cartridge cart_;
    uint8_t ram_[kRamSize] = {};
    uint32_t romCrc_ = 0;
    uint8_t bus_ = 0;  // the data bus's last byte
    // The RIOT.
    uint8_t timer_ = 0;
    uint16_t timerShift_ = 10;   // the interval: 1 << shift cycles (0, 3, 6, 10), or counting each cycle after it ran out
    uint16_t timerCount_ = 0;    // cycles to the next step
    bool timerFired_ = false;    // TIMINT bit 7
    bool timerFast_ = false;     // ran out: now one step a cycle
    uint8_t swacnt_ = 0, swbcnt_ = 0, swchaOut_ = 0, swchbOut_ = 0;
    // The controls.
    plum::PadState pads_[2];
    bool difficulty_[2] = {};
    bool blackWhite_ = false;
    bool lastL_ = false, lastR_ = false, lastX_ = false;
    // Video.
    bool pal_ = false;
    int palVotes_ = 0;
    int top_ = 34;         // the picture's first line after VSYNC
    int pendingTop_ = 34;  // a new top seen, and for how many frames in a row
    int topLocked_ = 0;
    std::unique_ptr<plum::VideoFrame> frame_;
    // Sound.
    double sampleRate_ = 48000;
    double samplePhase_ = 0;
    double dc_ = 0;
    std::vector<int16_t> samples_;
    std::vector<plum::CheatPatch> cheats_;
};

// A 2600 cheat code: a RAM address and its byte, "XX:YY" (80-FF, or 00-7F for the same
// bytes). False, with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumatari
