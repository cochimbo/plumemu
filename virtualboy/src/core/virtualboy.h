// The Virtual Boy with a cartridge: the V810 at 20 MHz, the VIP, the VSU, 64 KB of RAM, the
// cartridge's ROM and its RAM (where games keep their saves, with a battery), the timer and
// the controller, with two crosses, A, B, L, R, Start and Select. Run in display frames of
// 20 ms (50 a second). The machine plumemu drives as it drives the other consoles
// (plum::ConsoleBase).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "v810.h"
#include "vip.h"
#include "vsu.h"

namespace plumvb {

class VirtualBoy : public plum::ConsoleBase, private V810Bus {
public:
    static constexpr size_t kRamSize = 0x10000;
    static constexpr size_t kSramSize = 0x10000;
    static constexpr size_t kMaxRom = 16u << 20;
    static constexpr double kClockHz = 20000000.0;

    VirtualBoy();

    // A cartridge's image (.vb). False, with why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    // The title in the cartridge's header (Shift-JIS, in UTF-8).
    std::string title() const;

    // How the two eyes are shown.
    void setStereo(Stereo s) { stereo_ = s; }
    Stereo stereo() const { return stereo_; }

    // The cartridge's RAM, kept with its battery.
    bool hasSave() const { return sramUsed_; }
    bool saveChanged() const { return sramChanged_; }
    void clearSaveChanged() { sramChanged_ = false; }
    std::vector<uint8_t> saveData() const { return sram_; }
    void setSaveData(const std::vector<uint8_t>& data);

    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / Vip::kFrameCycles; }
    void setSampleRate(double hz) override { vsu_.setSampleRate(hz); }
    void clearAudio() override { vsu_.clearSamples(); }
    const std::vector<int16_t>& audioSamples() const { return vsu_.samples(); }

    // The controller: the left cross on the pad's cross, A and B, L and R, Start and
    // Select where a Nintendo pad has them; the right cross on the second pad's cross.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 28; }  // RC_CONSOLE_VIRTUAL_BOY
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    V810& cpu() { return cpu_; }
    Vip& vip() { return vip_; }
    Vsu& vsu() { return vsu_; }
    uint8_t* ram() { return ram_.data(); }
    // The bus as the processor sees it (the tests' way in).
    uint32_t busRead32(uint32_t a) { return read32(a); }
    void busWrite16(uint32_t a, uint16_t v) { write16(a, v); }
    // The controller's 16 bits as the console reads them.
    uint16_t padBits() const { return pad_; }

protected:
    static const StateFormat kStateFormat;
    const StateFormat& stateFormat() const override { return kStateFormat; }
    std::string stateError(StateError e) const override;
    uint32_t stateCrc() const override { return romCrc_; }
    void saveStateHeader(plum::StateWriter& w) override;
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, plum::StateReader& r) override;

private:
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    uint32_t read32(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    void write32(uint32_t a, uint32_t v) override;
    int waits(uint32_t a) const override;
    uint8_t readHw(uint32_t a);
    void writeHw(uint32_t a, uint8_t v);
    void runTimer(int cycles);
    void updateIrq();

    V810 cpu_{*this};
    Vip vip_;
    Vsu vsu_;
    std::vector<uint8_t> ram_ = std::vector<uint8_t>(kRamSize);
    std::vector<uint8_t> sram_ = std::vector<uint8_t>(kSramSize);
    std::vector<uint8_t> rom_;
    uint32_t romMask_ = 0;
    uint32_t romCrc_ = 0;
    bool sramUsed_ = false, sramChanged_ = false;
    // The hardware's registers.
    uint8_t scr_ = 0, wcr_ = 0, tcr_ = 0, ccr_ = 0, ccsr_ = 0, cdtr_ = 0;
    uint16_t sdr_ = 0;  // SDLR and SDHR: the controller as last read
    uint16_t timerReload_ = 0, timerCount_ = 0xFFFF;
    int32_t timerSub_ = 0;
    bool timerZero_ = false;
    uint16_t pad_ = 0x0002;
    Stereo stereo_ = Stereo::Anaglyph;
    std::unique_ptr<plum::VideoFrame> frame_;
    std::vector<plum::CheatPatch> cheats_;
};

// Shift-JIS text (a header's, up to `size` bytes or a 0) in UTF-8.
std::string shiftJisToUtf8(const uint8_t* text, size_t size);

// A Virtual Boy cheat code: an address of the RAM (0000-FFFF, 0x05000000 on) and its byte,
// "XXXX:YY". False, with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumvb
