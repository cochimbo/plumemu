// The WonderSwan and the WonderSwan Color with a cartridge: the V30MZ, the display and sound
// chips, the RAM (16 KB, 64 KB on the Color), the keys, the interrupt controller and its two
// timers, the console's EEPROM, and the cartridge's banks, save RAM or EEPROM. Run line by
// line, 256 cycles each. The machine plumemu drives as it drives the other consoles
// (plum::ConsoleBase): frames, sound, keys, savestates.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "core/console_base.h"
#include "display.h"
#include "eeprom.h"
#include "sound.h"
#include "v30mz.h"

namespace plumws {

// What a cartridge says about itself in its last ten bytes.
struct CartridgeInfo {
    uint8_t publisher = 0;
    bool color = false;  // made for the Color
    uint8_t gameId = 0, version = 0;
    uint8_t romSize = 0, saveType = 0;
    bool vertical = false;  // played with the console turned
    bool rtc = false;
    uint16_t checksum = 0;
    // The save memory the save type gives: SRAM or EEPROM, and its bytes.
    size_t sramBytes = 0, eepromBytes = 0;
};
CartridgeInfo readCartridgeInfo(const std::vector<uint8_t>& rom);

class WonderSwan : public plum::ConsoleBase, private V30MZBus {
public:
    static constexpr double kClockHz = 3072000.0;
    static constexpr int kLineCycles = 256;
    static constexpr size_t kRamSize = 0x10000;

    // The interrupt controller's lines (port 0xB2's and 0xB4's bits).
    enum Interrupt : uint8_t {
        SerialSend = 0x01, Key = 0x02, Cartridge = 0x04, SerialReceive = 0x08,
        LineMatch = 0x10, VBlankTimer = 0x20, VBlank = 0x40, HBlankTimer = 0x80
    };

    WonderSwan();

    // A cartridge's image (.ws or .wsc). It runs on a Color unless `color` says otherwise
    // (a WonderSwan plays the WonderSwan's games only; the Color plays both). False, with
    // why, if it is not one.
    bool loadRom(std::vector<uint8_t> data, std::string* error = nullptr);
    bool loaded() const { return !rom_.empty(); }
    void setColor(bool color);
    bool color() const { return color_; }
    const std::vector<uint8_t>& rom() const { return rom_; }
    uint32_t romCrc() const { return romCrc_; }
    const CartridgeInfo& info() const { return info_; }
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
        return plum::ConsoleBase::stateThumbnail(kStateFormat, state, pixels, width, height);
    }

    // The cartridge's battery-backed memory (its SRAM or EEPROM), to keep between sessions.
    bool hasSave() const { return !sram_.empty() || cartEeprom_.present(); }
    // The cartridge's SRAM as it is now (empty if it has none), for the level readers.
    const std::vector<uint8_t>& sram() const { return sram_; }
    std::vector<uint8_t> saveData() const;
    void setSaveData(const std::vector<uint8_t>& data);
    // Written since clearSaveChanged(): the battery save is due.
    bool saveChanged() const { return sramChanged_ || cartEeprom_.changed(); }
    void clearSaveChanged() {
        sramChanged_ = false;
        cartEeprom_.clearChanged();
    }
    // The console's own EEPROM (the owner's name and settings).
    std::vector<uint8_t>& consoleEeprom() { return internalEeprom_.data(); }

    void reset() override;
    void powerCycle() override;
    void runFrame() override;
    // The picture: on a vertical game (CartridgeInfo::vertical, or setVertical), turned a
    // quarter to the left, 144 x 224, as it is seen with the console turned.
    const plum::VideoFrame& frame() const override { return vertical_ ? *turned_ : *frame_; }
    bool vertical() const { return vertical_; }
    void setVertical(bool vertical);
    double refreshRate() const override { return kClockHz / (kLineCycles * display_.linesPerFrame()); }
    void setSampleRate(double hz) override { sound_.setSampleRate(static_cast<int>(hz)); }
    void clearAudio() override { sound_.clearSamples(); }
    const std::vector<int16_t>& audioSamples() const { return sound_.samples(); }

    // The keys: the X cross (the pad's cross), the Y cross (the pad's X up, R right, Y down
    // and L left), A, B and Start. Only the first pad: the console has one. A vertical
    // game is played on the Y cross, turned with the picture (the pad's cross), and the X
    // cross (the pad's X, A, B and Y as they sit, top, right, bottom and left); its A and B
    // are the pad's L and R.
    void setPads(const plum::PadState& one, const plum::PadState& two) override;

    void setCheats(const std::vector<plum::CheatPatch>& cheats) { cheats_ = cheats; }

    uint32_t checksum() override;
    uint32_t achievementsConsole() const override { return 53; }  // RC_CONSOLE_WONDERSWAN
    std::vector<uint8_t> achievementsHashData() override { return rom_; }
    uint32_t readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) override;

    V30MZ& cpu() { return cpu_; }
    Display& display() { return display_; }
    Sound& sound() { return sound_; }
    uint8_t* ram() { return ram_; }
    // Sacar canciones watches through these: the RAM's reads and writes (by the processor),
    // and the writes to the sound chip's ports (0x80-0x9F) with the processor's cycle count.
    std::function<void(uint16_t offset, uint8_t value, bool write)> onRam;
    std::function<void(uint8_t port, uint8_t value, uint64_t cycles)> onSoundWrite;
    // The bus as the processor sees it (the debugger's and the tests' way in).
    uint8_t busRead(uint32_t address) { return read(address); }
    uint8_t portRead(uint8_t port) { return in(port); }
    void portWrite(uint8_t port, uint8_t value) { out(port, value); }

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
    uint8_t read(uint32_t address) override;
    void write(uint32_t address, uint8_t value) override;
    uint8_t in(uint16_t port) override;
    uint8_t port(uint8_t p);  // a port as it is, before the bits that read back
    void out(uint16_t port, uint8_t value) override;
    uint8_t romRead(uint32_t offset) const { return rom_[offset & romMask_]; }
    // An interrupt happened: latched if it is enabled, and the processor's line set.
    void raise(uint8_t which);
    void updateIrq();
    uint8_t keys() const;
    void generalDma();
    void soundDma(int cycles);
    void soundWrite(uint8_t port, uint8_t value) {
        sound_.write(port, value);
        if (onSoundWrite) onSoundWrite(port, value, cpu_.state().cycles);
    }
    void startUp();
    void turnFrame();

    V30MZ cpu_{*this};
    uint8_t ram_[kRamSize] = {};
    Display display_{ram_, true};
    Sound sound_{ram_};
    Eeprom internalEeprom_;
    Eeprom cartEeprom_;
    std::vector<uint8_t> rom_;
    std::vector<uint8_t> sram_;
    uint32_t romMask_ = 0;
    uint32_t romCrc_ = 0;
    CartridgeInfo info_;
    bool color_ = true;
    bool sramChanged_ = false;
    // The ports the machine keeps itself (0x40-0x5F, 0x62, 0xA0-0xFF).
    uint8_t port_[0x100] = {};
    uint8_t irqStatus_ = 0;
    uint16_t hTimer_ = 0, vTimer_ = 0;
    int32_t soundDmaCycles_ = 0;
    plum::PadState pad_;
    uint8_t lastKeys_ = 0;
    int64_t lineCycles_ = 0;  // cycles the processor is ahead of (or behind) the line
    std::unique_ptr<plum::VideoFrame> frame_;
    std::unique_ptr<plum::VideoFrame> turned_;  // frame_ turned, for a vertical game
    bool vertical_ = false;
    std::vector<plum::CheatPatch> cheats_;
};

// A WonderSwan cheat code: a RAM address and its byte, "XXXX:YY" (0000-FFFF; a WonderSwan
// has 0000-3FFF). False, with why, if it is not one.
bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error);

}  // namespace plumws
