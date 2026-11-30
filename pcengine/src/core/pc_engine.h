// The PC Engine / TurboGrafx-16 with a HuCard: the HuC6280 and its PSG, the VDC and the
// VCE, 8 KB of RAM and the pad port, run line by line. Or with the CD-ROM² unit: a System
// Card in the HuCard slot and a disc in the drive, with the CD's 64 KB of RAM, the Super
// CD-ROM²'s 192 KB and an Arcade Card. The machine plumemu drives as it drives the other
// consoles (plum::ConsoleBase): frames, sound, pads, savestates.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/cd_image.h"
#include "core/console_base.h"
#include "cd_unit.h"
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
    // A CD game: the System Card the user has (any of them; a Super one, 3.0, for the
    // Super CD-ROM² games) and the disc. False, with why, if the card is not a HuCard.
    bool loadCd(std::vector<uint8_t> systemCard, std::unique_ptr<plum::CdImage> disc, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    bool cdMode() const { return disc_ != nullptr; }
    plum::CdImage* disc() { return disc_.get(); }
    // The card as it runs (without its header, the lines put right) and its CRC-32.
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    // What savestates and battery saves are tied to: the card's CRC, or the disc's.
    uint32_t gameCrc() const { return discCrc_ ? discCrc_ : romCrc_; }

    // The CD's battery-backed RAM (BRAM), where CD games save: to keep between sessions.
    std::vector<uint8_t> saveData() const;
    void setSaveData(const std::vector<uint8_t>& data);
    bool hasSave() const { return cdMode(); }
    bool saveChanged() const { return cd_.bramChanged(); }
    void clearSaveChanged() { cd_.clearBramChanged(); }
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
    uint32_t achievementsConsole() const override { return cdMode() ? 76 : 8; }  // RC_CONSOLE_PC_ENGINE(_CD)
    std::vector<uint8_t> achievementsHashData() override;
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    HuC6280& cpu() { return cpu_; }
    HuC6270& vdc() { return vdc_; }
    HuC6260& vce() { return vce_; }
    Psg& psg() { return psg_; }
    CdUnit& cd() { return cd_; }
    ArcadeCard& arcadeCard() { return arcade_; }
    uint8_t* ram() { return ram_; }

    // The master clocks the sound has run so far (with those still to run), and each write
    // to the PSG as it comes, with its register (0-15) and the clock then: what Sacar
    // canciones records.
    uint64_t soundClock() const { return soundClock_ + static_cast<uint64_t>(psgClocks_); }
    std::function<void(uint8_t reg, uint8_t value, uint64_t clock)> onPsgWrite;
    // Each read and write of the RAM (its offset, 0-0x1FFF), for Sacar canciones.
    std::function<void(uint16_t index, uint8_t value, bool write)> onRam;

    // The physical bus as the processor sees it (the debugger's and the tests' way in).
    uint8_t busRead(uint32_t address) { return read(address); }
    void busWrite(uint32_t address, uint8_t value) { write(address, value); }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return gameCrc(); }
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
        soundClock_ += static_cast<uint64_t>(psgClocks_);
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
    uint64_t soundClock_ = 0;  // and those it has
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
    // The CD.
    std::unique_ptr<plum::CdImage> disc_;
    uint32_t discCrc_ = 0;
    CdUnit cd_;
    ArcadeCard arcade_;
    std::vector<uint8_t> cdRam_, superRam_;  // 64 KB at banks 0x80-0x87, 192 KB at 0x68-0x7F
};

// A PC Engine cheat code: a RAM address and its byte, "F8XXXX:YY" (the physical address,
// banks F8-FB) or "2XXX:YY"/"3XXX:YY" (the logical one, where games see their RAM). False,
// with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumpce
