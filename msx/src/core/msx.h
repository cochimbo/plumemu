// The MSX and the MSX2 with a cartridge: the Z80, the TMS9918A (the MSX's) or V9938 (the
// MSX2's), the AY-3-8910, the PPI with the keyboard and the slots, 64 KB of RAM (the MSX2's
// 256 KB behind its memory mapper), the MSX2's clock chip, and the cartridge in slot 1 with
// its mapper (plain, Konami, Konami with the SCC, ASCII 8 KB or 16 KB). The BIOS is
// C-BIOS, a free one, built in. Run in lines of 228 Z80 cycles, 262 to a frame. The
// machine plumemu drives as it drives the other consoles (plum::ConsoleBase).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ay8910.h"
#include "core/cheat_list.h"
#include "core/console_base.h"
#include "scc.h"
#include "v9938.h"
#include "z80.h"

namespace plummsx {

enum class Mapper { Plain, Konami, KonamiScc, Ascii8, Ascii16 };
// The mapper a cartridge most likely has, from the bank switches its code writes.
Mapper guessMapper(const std::vector<uint8_t>& rom);
const char* mapperName(Mapper m);

class Msx : public plum::ConsoleBase, private plumsg::Z80Bus {
public:
    static constexpr double kClockHz = 3579545.0;
    static constexpr int kLineCycles = 228;
    static constexpr size_t kMapperRam = 0x40000;  // the MSX2's 256 KB
    static constexpr size_t kMaxRom = 4u << 20;

    Msx();

    // An MSX (the default) or an MSX2. Takes effect at the next power cycle (loadRom does one).
    void setMsx2(bool msx2) { msx2_ = msx2; }
    bool msx2() const { return msx2_; }
    // A cartridge's image (.rom, .mx1, .mx2). Its mapper is guessed unless given.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    void setMapper(Mapper m);
    Mapper mapper() const { return mapper_; }
    bool loaded() const { return !rom_.empty(); }
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }

    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / (kLineCycles * V9938::kLines); }
    void setSampleRate(double hz) override { sampleRate_ = hz; }
    void clearAudio() override { samples_.clear(); }
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The joysticks (A and B their two triggers), and the keys the games use most on the
    // first pad: A space, B M, Start F1, Select Esc, X Return, Y N, L F2, R F3, the cross the
    // cursor keys.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    // A key of the keyboard matrix (row 0-10, bit 0-7) held down, on top of the pads.
    void setKey(int row, int bit, bool down);
    void setUnlimitedSprites(bool on) { vdp_.setUnlimitedSprites(on); }
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 29; }  // RC_CONSOLE_MSX
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    plumsg::Z80& cpu() { return cpu_; }
    V9938& vdp() { return vdp_; }
    Ay8910& psg() { return psg_; }
    // The bus and the ports as the Z80 sees them (the debugger's and the tests' way in).
    uint8_t busRead(uint16_t address) { return read(address); }
    void busWrite(uint16_t address, uint8_t value) { write(address, value); }
    uint8_t portIn(uint16_t port) { return in(port); }
    void portOut(uint16_t port, uint8_t value) { out(port, value); }
    // The RAM the CPU sees at 0xC000-0xFFFF (where the BIOS and the games keep their
    // variables), whatever the slots show there now.
    uint8_t ramByte(uint16_t address) const;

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
    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t value) override;

    uint8_t cartRead(uint16_t address);
    void cartWrite(uint16_t address, uint8_t value);
    uint8_t& ramAt(uint16_t address);  // slot 3's RAM (through the mapper on the MSX2)
    int slotOf(uint16_t address) const { return (primary_ >> ((address >> 14) * 2)) & 3; }
    int subslotOf(uint16_t address) const { return (subslot_ >> ((address >> 14) * 2)) & 3; }
    uint8_t joystick(int which) const;
    uint8_t rtcRead() const;
    void rtcWrite(uint8_t value);
    void mix(int cycles);

    plumsg::Z80 cpu_{*this};
    V9938 vdp_;
    Ay8910 psg_;
    Scc scc_;
    bool msx2_ = false;
    std::vector<uint8_t> ram_;  // 64 KB, or the MSX2's 256 KB
    uint8_t mapperPage_[4] = {3, 2, 1, 0};
    uint8_t primary_ = 0;  // port 0xA8
    uint8_t subslot_ = 0;  // slot 3's (0xFFFF), the MSX2's
    uint8_t ppiC_ = 0;     // port 0xAA: the keyboard's row, the click...
    uint8_t keys_[11] = {};      // held: a bit set for a key down
    uint8_t padKeys_[11] = {};   // those the pads hold
    plum::PadState pads_[2];
    uint8_t rtcReg_ = 0;
    uint8_t rtc_[4][13] = {};
    uint8_t rtcMode_ = 0;

    std::vector<uint8_t> rom_;
    uint32_t romCrc_ = 0;
    Mapper mapper_ = Mapper::Plain;
    int32_t romBase_ = 0x4000;  // a plain cartridge's first address
    uint8_t bank_[4] = {0, 1, 2, 3};  // the 8 KB banks at 0x4000, 0x6000, 0x8000, 0xA000 (16 KB: [0], [2])
    int32_t banks_ = 0;           // how many banks the cartridge has (of 8 or 16 KB)

    int32_t cycles_ = 0;
    // The sound: the mix's sum over the cycles of the sample being made.
    double sampleRate_ = 44100.0;
    double phase_ = 0;
    int64_t sum_ = 0;
    int32_t sumCycles_ = 0;
    double dcIn_ = 0, dcOut_ = 0;
    std::vector<int16_t> samples_;

    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// An MSX cheat code: a RAM address and its byte, "XXXX:YY" (C000-FFFF, where the games
// keep their variables). False, with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plummsx
