// The Vectrex with a cartridge: the 6809 at 1.5 MHz, the 6522 VIA, the AY-3-8912 (the MSX
// core's AY-3-8910, the same chip with one port), 1 KB of RAM, the 8 KB BIOS (the player's own,
// vectrex.bin: the executive and Mine Storm) and the two controllers, a stick and four
// buttons each. Its screen draws lines, not tiles: the beam goes where two integrators
// take it (the DAC's X and Y, for as long as the ramp is on) and lights while /BLANK is
// high. plumemu follows the beam the way vecx does and draws its lines into a picture with
// the phosphor's glow and a little of the frame before, under the game's overlay if it has
// one. Run in frames of 30000 cycles (the BIOS's own, 50 a second). The machine plumemu
// drives as it drives the other consoles (plum::ConsoleBase).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ay8910.h"
#include "core/cheat_list.h"
#include "core/console_base.h"
#include "m6809.h"
#include "via6522.h"

namespace plumvec {

class Vectrex : public plum::ConsoleBase, private M6809Bus {
public:
    static constexpr double kClockHz = 1500000.0;
    static constexpr int kFrameCycles = 30000;
    static constexpr size_t kRamSize = 0x400;
    static constexpr size_t kBiosSize = 0x2000;
    static constexpr size_t kMaxRom = 0x10000;
    // The picture: the screen stands up, 4 wide by 5 high.
    static constexpr int kWidth = 360, kHeight = 448;
    // The beam's reach, as vecx counts it (the integrators' units).
    static constexpr int32_t kBeamWidth = 33000, kBeamHeight = 41000;

    Vectrex();

    // The BIOS (8 KB: Mine Storm and the executive; or the executive alone, 4 KB). False, with
    // why, if it is not one.
    bool setBios(std::vector<uint8_t> bios, std::string* error = nullptr);
    bool hasBios() const { return !bios_.empty(); }
    // The BIOS is the 4 KB one, the executive without Mine Storm.
    bool halfBios() const { return halfBios_; }
    // The cartridge jumps into Mine Storm's half of the BIOS (0xE000-0xEFFF), as Fortress of
    // Narzod does: with the 4 KB BIOS it hangs there.
    bool callsMineStorm() const;
    // A cartridge's image (.vec). False, with why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    // The title in the cartridge's header (the lines the BIOS shows under the copyright).
    std::string title() const;

    // The game's overlay (0xAARRGGBB, any size: it is stretched over the screen), or none.
    void setOverlay(const std::vector<uint32_t>& pixels, int width, int height);
    void clearOverlay() { overlay_.clear(); }
    bool hasOverlay() const { return !overlay_.empty(); }
    void setShowOverlay(bool on) { showOverlay_ = on; }

    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / kFrameCycles; }
    void setSampleRate(double hz) override { sampleRate_ = hz; }
    void clearAudio() override { samples_.clear(); }
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The two controllers: the stick on the cross, buttons 1 to 4 on Y, X, B and A (left
    // to right, as on the pad's face).
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 46; }  // RC_CONSOLE_VECTREX
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    M6809& cpu() { return cpu_; }
    Via6522& via() { return via_; }
    plummsx::Ay8910& psg() { return psg_; }
    uint8_t* ram() { return ram_; }
    uint8_t busRead(uint16_t a) { return read(a); }
    void busWrite(uint16_t a, uint8_t v) { write(a, v); }
    // The lines of the last frame (in the beam's units), for the tests.
    struct Line {
        int32_t x0, y0, x1, y1;
        int32_t z;       // brightness 0-127
        int32_t cycles;  // how long the beam took
    };
    const std::vector<Line>& lines() const { return shown_; }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter& w) override;
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    void analogUpdate();
    void psgUpdate();
    void beamStep();
    void endVector();
    void render();
    void plot(int x, int y, int32_t energy);
    uint8_t buttons() const;

    template <class Ar>
    void analogState(Ar& ar) {
        ar(xsh_, rsh_, ysh_, zsh_, dacSound_, curX_, curY_, vectoring_, vx0_, vy0_, vx1_, vy1_, vdx_, vdy_, vz_, vcycles_,
           psgAddress_, cycles_, dcIn_, dcOut_, sum_, sumCycles_, phase_);
    }

    M6809 cpu_{*this};
    Via6522 via_;
    plummsx::Ay8910 psg_;
    uint8_t ram_[kRamSize] = {};
    std::vector<uint8_t> bios_;
    bool halfBios_ = false;
    std::vector<uint8_t> rom_;
    uint32_t romCrc_ = 0;
    // The analog side: the DAC (port A, 0x80 the middle) and what the multiplexer held of it.
    int32_t xsh_ = 0x80, rsh_ = 0x80, ysh_ = 0x80, zsh_ = 0, dacSound_ = 0;
    int32_t curX_ = kBeamWidth / 2, curY_ = kBeamHeight / 2;
    bool vectoring_ = false;
    int32_t vx0_ = 0, vy0_ = 0, vx1_ = 0, vy1_ = 0, vdx_ = 0, vdy_ = 0, vz_ = 0, vcycles_ = 0;
    uint8_t psgAddress_ = 0;
    int32_t cycles_ = 0;  // into the frame
    uint8_t jch_[4] = {0x80, 0x80, 0x80, 0x80};  // the sticks: 1's X and Y, 2's X and Y
    uint8_t buttons_ = 0xFF;
    std::vector<Line> lines_, shown_;
    // The screen's light: what each dot holds (it fades from frame to frame).
    std::vector<int32_t> glow_ = std::vector<int32_t>(static_cast<size_t>(kWidth) * kHeight);
    std::vector<int32_t> blur_ = std::vector<int32_t>(static_cast<size_t>(kWidth) * kHeight);
    std::vector<uint32_t> overlay_;  // kWidth x kHeight, or empty
    bool showOverlay_ = true;
    // Sound: the AY and the DAC, averaged into samples.
    double sampleRate_ = 44100, phase_ = 0;
    int64_t sum_ = 0;
    int32_t sumCycles_ = 0;
    int32_t dcIn_ = 0, dcOut_ = 0;
    std::vector<int16_t> samples_;
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// A Vectrex cheat code: a RAM address and its byte, "XXXX:YY" (C800-CBFF). False, with why.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumvec
