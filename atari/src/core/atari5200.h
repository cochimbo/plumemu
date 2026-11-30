// The Atari 5200 SuperSystem with a cartridge: its 6502 (SALLY, at 1.79 MHz, held while
// ANTIC reads memory), ANTIC (the display list: character and map modes, scrolling, the
// players' and missiles' graphics, the display list and vertical blank interrupts), the GTIA
// (colours, players and missiles, their priorities and collisions, the triggers), the POKEY
// (the sound, the keypads, the analogue sticks, its timers and interrupts), 16K of RAM, the
// cartridge (up to 32K, one chip or two) and the BIOS: the player's, or plumemu's own
// (bios5200.cpp, made by atari/tools/make_bios5200.py), which games call the same way.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "m6502.h"
#include "pokey.h"

namespace plumatari {

// plumemu's own BIOS (F800-FFFF).
extern const uint8_t kBios5200[0x800];

class Atari5200 : public plum::ConsoleBase, private M6502Bus {
public:
    static constexpr double kClockHz = 3579545.0 / 2.0;
    static constexpr int kLineCycles = 114, kLines = 262;
    // The lines ANTIC can draw (8-247) and the colour clocks shown (40-215, two pixels each:
    // the wide playfield's but for a few at each side).
    static constexpr int kFirstLine = 8, kHeight = 240;
    static constexpr int kFirstClock = 40, kWidth = 352;
    static constexpr size_t kRamSize = 0x4000;
    static constexpr size_t kBiosSize = 0x800;

    Atari5200();

    // A cartridge: 4K to 32K (a 16K one wired as one chip or two, as its code says).
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    // The player's BIOS (2K); empty to use plumemu's. Taken at the next power cycle.
    bool setBios(std::vector<uint8_t> bios, std::string* error = nullptr);
    bool ownBios() const { return bios_.empty(); }
    uint32_t romCrc() const { return romCrc_; }
    bool twoChips() const { return twoChips_; }
    // The cartridge's title (its 20 bytes at BFE8, in the 5200's screen codes), as text.
    std::string title() const;
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    const plum::VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return kClockHz / (kLineCycles * kLines); }
    void setSampleRate(double hz) override { sampleRate_ = hz > 0 ? hz : 48000; }
    void clearAudio() override { samples_.clear(); }
    const std::vector<int16_t>& audioSamples() const { return samples_; }

    // The two controllers: the cross the analogue stick (at its ends and its centre), A the
    // top fire buttons, B the bottom ones, and the keypad's keys games use most on the rest:
    // Start, Select Pause, Y 1, X 2, L * and R #.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;

    // RAM cheats, written again after every frame: addresses 0000-3FFF.
    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 50; }  // RC_CONSOLE_ATARI_5200
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    M6502& cpu() { return cpu_; }
    uint8_t* ram() { return ram_; }
    const Pokey& pokey() const { return pokey_; }
    int line() const { return line_; }
    // The bus as the processor sees it (the tests' way in): a read or a write takes a cycle.
    uint8_t busRead(uint16_t address) { return read(address); }
    void busWrite(uint16_t address, uint8_t value) { write(address, value); }
    // The same without a cycle or a side effect, as ANTIC reads it.
    uint8_t peek(uint16_t address) const;
    // POKEY writes since the last call, each its register in the high byte, its value in the
    // low one and the cycle of the frame above them (sacar canciones logs them).
    std::vector<uint32_t> takePokeyWrites() { return std::move(pokeyWrites_); }
    void logPokeyWrites(bool on) { logPokey_ = on; }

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
    // One machine cycle: the POKEY, the line's events (the interrupts at cycle 8, the line
    // drawn at kDrawCycle) and a new line at 114. A processor access first waits out the
    // cycles ANTIC takes and WSYNC.
    void cycle();
    void access();
    void startLine();
    void planDma(int playfieldBytes, int charBytes, bool lms, bool players, bool missiles);
    void antic();
    void fetchPlayers();
    void drawLine();
    void putRow(int y, const uint8_t* pf, const uint8_t* hires, bool hiresLine);
    uint8_t gtiaRead(uint8_t r);
    void gtiaWrite(uint8_t r, uint8_t v);
    uint8_t anticRead(uint8_t r);
    void anticWrite(uint8_t r, uint8_t v);
    uint8_t pokeyRead(uint8_t r);
    void pokeyWrite(uint8_t r, uint8_t v);
    void updateIrq();
    void keypadScan();
    void mixAudio();
    void buildMap();

    M6502 cpu_{*this};
    Pokey pokey_;
    std::vector<uint8_t> rom_, bios_;
    std::array<uint8_t, 0x8000> map_{};  // 4000-BFFF as the cartridge fills it
    uint8_t ram_[kRamSize] = {};
    uint32_t romCrc_ = 0;
    bool twoChips_ = false;

    // ANTIC.
    uint8_t dmactl_ = 0, chactl_ = 0, hscrol_ = 0, vscrol_ = 0, pmbase_ = 0, chbase_ = 0, nmien_ = 0, nmist_ = 0x1F;
    uint16_t dlist_ = 0, memScan_ = 0;
    uint8_t ir_ = 0;            // the display list's instruction being drawn
    int row_ = 0, lastRow_ = 0;  // the mode line's rows: the one drawn now and its last
    bool newModeLine_ = true, vscrollOn_ = false, waitVbl_ = false, dliPending_ = false;
    std::array<uint8_t, 64> lineData_{};  // the mode line's bytes (characters or map)
    int lineBytes_ = 0;
    bool wsync_ = false;
    std::array<bool, kLineCycles> stolen_{};

    // GTIA.
    uint8_t hposp_[4] = {}, hposm_[4] = {}, sizep_[4] = {}, sizem_ = 0, grafp_[4] = {}, grafm_ = 0;
    uint8_t colpm_[4] = {}, colpf_[4] = {}, colbk_ = 0, prior_ = 0, vdelay_ = 0, gractl_ = 0, consol_ = 0;
    uint8_t mpf_[4] = {}, ppf_[4] = {}, mpl_[4] = {}, ppl_[4] = {};
    uint8_t trigLatch_ = 0x0F;

    // POKEY's other half: its interrupts, the keypads, the pots.
    uint8_t irqen_ = 0, irqst_ = 0xFF, kbcode_ = 0xFF, skctl_ = 0, skstat_ = 0xFF;
    int lastKey_[4] = {-1, -1, -1, -1};
    bool lastBottom_[4] = {};

    // Timing.
    int line_ = 0, cycle_ = 0;
    bool frameDone_ = false;

    // The controls.
    plum::PadState pads_[4];
    std::unique_ptr<plum::VideoFrame> frame_;

    // Sound: the POKEY's level summed over each output sample.
    double sampleRate_ = 48000, samplePhase_ = 0, dc_ = 0;
    int64_t pokeySum_ = 0;
    int pokeyCount_ = 0;
    std::vector<int16_t> samples_;
    std::vector<plum::CheatPatch> cheats_;
    std::vector<uint32_t> pokeyWrites_;
    bool logPokey_ = false;
};

// A 5200 cheat code: a RAM address and its byte, "XXXX:YY" (0000-3FFF). False, with why, if it is not one.
bool decodeCheat5200(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumatari
