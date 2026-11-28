// The PC Engine / TurboGrafx-16 with a HuCard: the HuC6280 and its PSG, the VDC and the
// VCE, 8 KB of RAM and the pad port, run line by line. The machine plumemu drives as it
// drives the other consoles (plum::ConsoleBase): frames, sound, pads, savestates.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "huc6260.h"
#include "huc6270.h"
#include "huc6280.h"
#include "pads.h"
#include "psg.h"

namespace plumpce {

class PcEngine : public plum::ConsoleBase, private HuC6280Bus {
public:
    static constexpr double kMasterHz = 21477272.0;
    static constexpr int kLineClocks = 1365;  // master clocks a line
    static constexpr int kRamSize = 0x2000;

    PcEngine();

    // A HuCard's image (.pce): with or without the 512-byte header some dumps carry, and
    // the TurboGrafx-16's cards with their data lines reversed. False, with why, if it is
    // not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    // The card as it runs (without its header, the lines put right) and its CRC-32.
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    // The card came with its lines reversed: a TurboGrafx-16 one.
    bool turboGrafxCard() const { return reversed_; }
    // The picture saved inside a state file, 0xFFRRGGBB.
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kMasterHz / (kLineClocks * vce_.linesPerFrame()); }
    void setSampleRate(double hz) override { psg_.setSampleRate(static_cast<int>(hz)); }
    void clearAudio() override { psg_.clearSamples(); }
    // The sound of the frames run, interleaved stereo at setSampleRate()'s rate.
    const std::vector<int16_t>& audioSamples() const { return psg_.samples(); }

    void setPads(const plum::PadState& one, const plum::PadState& two) override {
        pads_.setPad(0, one);
        pads_.setPad(1, two);
    }
    void setPad(int port, const plum::PadState& pad) { pads_.setPad(port, pad); }
    // The multitap, for up to five pads (it is what lets the second pad be read).
    void setMultitap(bool on) { pads_.setMultitap(on); }
    // A PC Engine (Japan) or a TurboGrafx-16, as the games read it from the pad port.
    void setJapanese(bool on) { pads_.setJapanese(on); }

    // RAM cheats, written again after every frame: CheatPatch addresses are RAM offsets
    // (0x0000-0x1FFF), as decodeCheat() gives them.
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 8; }  // RC_CONSOLE_PC_ENGINE
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    HuC6280& cpu() { return cpu_; }
    HuC6270& vdc() { return vdc_; }
    HuC6260& vce() { return vce_; }
    Psg& psg() { return psg_; }
    uint8_t* ram() { return ram_; }

    // The physical bus as the processor sees it (the debugger's and the tests' way in).
    uint8_t busRead(uint32_t address) { return read(address); }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter&) override {}
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    uint8_t read(uint32_t address) override;
    void write(uint32_t address, uint8_t value) override;
    // The card's byte at a physical address (banks 0x00-0x7F).
    uint8_t romRead(uint32_t address) const;
    void flushPsg() {
        psg_.run(psgClocks_);
        psgClocks_ = 0;
    }

    HuC6280 cpu_{*this};
    HuC6260 vce_;
    HuC6270 vdc_{vce_};
    Psg psg_;
    Pads pads_;
    uint8_t ram_[kRamSize] = {};
    std::vector<uint8_t> rom_;
    uint32_t romCrc_ = 0;
    uint32_t romBanks_ = 0;  // 8 KB banks, rounded up to a power of two
    bool reversed_ = false;
    bool streetFighter_ = false;  // the 2.5 MB card's mapper (Street Fighter II')
    uint8_t sf2Bank_ = 0;
    int64_t lineClocks_ = 0;  // master clocks the processor is ahead of (or behind) the line
    int64_t psgClocks_ = 0;   // master clocks the PSG has not run yet
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// A PC Engine cheat code: a RAM address and its byte, "F8XXXX:YY" (the physical address,
// banks F8-FB) or "2XXX:YY"/"3XXX:YY" (the logical one, where games see their RAM). False,
// with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumpce
