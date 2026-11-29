// The ColecoVision with a cartridge: the Z80, the TMS9918A, the SN76489AN, 1 KB of RAM, the
// two controllers (a stick, two fire buttons and a keypad of twelve keys each) and the 8 KB
// BIOS, Coleco's own (coleco.rom, which the player brings) or, without it, a few bytes of
// plumemu's that start the cartridge (enough for the games that do not call the BIOS).
// Cartridges of up to 32 KB at 0x8000, and the bigger ones (MegaCart) in 16 KB banks. Run
// in lines of 228 Z80 cycles, 262 to a frame. The machine plumemu drives as it drives the
// other consoles (plum::ConsoleBase).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "sn76489.h"
#include "tms9918.h"
#include "z80.h"

namespace plumcv {

class ColecoVision : public plum::ConsoleBase, private plumsg::Z80Bus {
public:
    static constexpr double kClockHz = 3579545.0;
    static constexpr int kLineCycles = 228;
    static constexpr size_t kRamSize = 0x400;
    static constexpr size_t kBiosSize = 0x2000;
    static constexpr size_t kMaxRom = 1u << 20;

    ColecoVision();

    // The BIOS (8 KB): Coleco's. Empty: plumemu's few bytes. False, with why, if it is not one.
    bool setBios(std::vector<uint8_t> bios, std::string* error = nullptr);
    bool hasBios() const { return realBios_; }
    // A cartridge's image (.col). False, with why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    // The title the cartridge shows (from its header, for the BIOS's screen), if it has one.
    std::string title() const;

    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / (kLineCycles * Tms9918::kLines); }
    void setSampleRate(double hz) override { psg_.setSampleRate(hz); }
    void clearAudio() override { psg_.clearSamples(); }
    const std::vector<int16_t>& audioSamples() const { return psg_.samples(); }

    // The two controllers: the stick, A the left fire button, B the right one, and the
    // keypad's keys on the rest: Start 1, Select 2, Y 3, X 4, L * and R #.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    void setUnlimitedSprites(bool on) { vdp_.setUnlimitedSprites(on); }
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 44; }  // RC_CONSOLE_COLECOVISION
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    plumsg::Z80& cpu() { return cpu_; }
    Tms9918& vdp() { return vdp_; }
    Sn76489& psg() { return psg_; }
    uint8_t* ram() { return ram_; }
    // The bus and the ports as the Z80 sees them (the debugger's and the tests' way in).
    uint8_t busRead(uint16_t address) { return read(address); }
    uint8_t portIn(uint16_t port) { return in(port); }
    void portOut(uint16_t port, uint8_t value) { out(port, value); }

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
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t value) override;
    uint8_t controller(int which) const;
    void checkNmi();

    plumsg::Z80 cpu_{*this};
    Tms9918 vdp_;
    Sn76489 psg_;
    uint8_t ram_[kRamSize] = {};
    std::vector<uint8_t> bios_;
    bool realBios_ = false;
    std::vector<uint8_t> rom_;
    uint32_t romCrc_ = 0;
    int banks_ = 0;        // a MegaCart's 16 KB banks (0: a cartridge of 32 KB or less)
    int32_t bank_ = 0;     // the one at 0xC000
    bool keypad_ = false;  // the controllers read the keypads (else the sticks)
    bool nmiLine_ = false;
    int32_t cycles_ = 0;   // into the line
    plum::PadState pads_[2];
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// A ColecoVision cheat code: a RAM address and its byte, "XXXX:YY" (6000-7FFF, the 1 KB
// seen eight times). False, with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumcv
