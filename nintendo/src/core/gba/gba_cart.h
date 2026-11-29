#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/state_io.h"

namespace plumnin::gba {

// What a cartridge keeps its saves in, as the library its game was built with says
// in the ROM ("SRAM_V", "FLASH1M_V", "EEPROM_V"...).
enum class SaveType : uint8_t { None = 0, Sram = 1, Flash64 = 2, Flash128 = 3, Eeprom = 4 };

// The cartridge: the ROM, the save chip (SRAM, Flash or EEPROM) and the real-time clock
// some games carry (Pokémon Ruby, Sapphire, Emerald...) on its GPIO port.
class Cartridge {
public:
    void load(std::vector<uint8_t> rom);
    void reset();
    const std::vector<uint8_t>& rom() const { return rom_; }
    std::string title() const;
    SaveType saveType() const { return type_; }
    bool hasRtc() const { return rtc_; }

    // The ROM at 08000000 (and its mirrors), with the clock's registers at 080000C4.
    uint16_t read16(uint32_t offset) const {
        if (gpioReadable_ && offset >= 0xC4 && offset < 0xCA) return gpioRead(offset);
        if (offset + 1 < rom_.size()) return static_cast<uint16_t>(rom_[offset] | rom_[offset + 1] << 8);
        // Past the end, the bus gives back the address it was given, a halfword of it.
        return static_cast<uint16_t>(offset >> 1);
    }
    void writeRom16(uint32_t offset, uint16_t value);

    // 0E000000: SRAM or Flash, a byte at a time.
    uint8_t readSave(uint32_t offset);
    void writeSave(uint32_t offset, uint8_t value);
    // The EEPROM, a bit per access, at the top of the ROM's space.
    bool isEepromAddress(uint32_t address) const {
        return type_ == SaveType::Eeprom && (rom_.size() <= 0x1000000 ? (address >> 24) == 0x0D : address >= 0x0DFFFF00);
    }
    uint16_t readEeprom();
    void writeEeprom(uint16_t value);
    // A DMA of `count` halfwords to the EEPROM: its length says how big it is.
    void eepromDmaHint(uint32_t count);

    // The battery-backed save, and whether it was written to.
    std::vector<uint8_t> saveData() const { return save_; }
    void loadSaveData(const std::vector<uint8_t>& data);
    bool saveChanged() const { return saveChanged_; }
    void clearSaveChanged() { saveChanged_ = false; }

    // The clock's time: the computer's when the game started, plus how long it has run.
    void setClockBase(int64_t unixSeconds) { clockBase_ = unixSeconds; }
    void advanceClock(uint64_t cycles) { clockCycles_ += cycles; }

    template <class Ar>
    void state(Ar& ar) {
        ar(save_, flashState_, flashBank_, flashId_, eepromBits_, eepromCount_, eepromAddress_, eepromOut_,
           eepromOutBits_, eepromLarge_, eepromSized_, eepromReading_, eepromKind_, gpioData_, gpioDir_, gpioReadable_, rtcState_,
           rtcBits_, rtcBitCount_, rtcCommand_, rtcOut_, rtcOutBits_, rtcControl_, rtcSck_, rtcCs_, rtcSio_, clockBase_,
           clockCycles_);
    }

private:
    uint16_t gpioRead(uint32_t offset) const;
    void rtcPins(uint8_t pins);
    void rtcByte(uint8_t value);
    void rtcTime(uint8_t out[7]) const;

    std::vector<uint8_t> rom_;
    SaveType type_ = SaveType::None;
    std::vector<uint8_t> save_;
    bool saveChanged_ = false;

    // Flash: where its command sequence is, the bank (the 128 KB one's two), and the ID mode.
    uint8_t flashState_ = 0;
    uint8_t flashBank_ = 0;
    bool flashId_ = false;

    // EEPROM: the bits of the request being received, and those of the answer.
    uint64_t eepromBits_ = 0;
    uint32_t eepromCount_ = 0;
    uint32_t eepromAddress_ = 0;
    uint64_t eepromOut_ = 0;
    int eepromOutBits_ = 0;
    bool eepromLarge_ = false, eepromSized_ = false, eepromReading_ = false;
    uint8_t eepromKind_ = 0;

    // The GPIO port and the Seiko S-3511 clock on it.
    bool rtc_ = false;
    uint8_t gpioData_ = 0, gpioDir_ = 0;
    bool gpioReadable_ = false;
    uint8_t rtcState_ = 0;  // 0 waiting for a command, 1 receiving data, 2 sending
    uint32_t rtcBits_ = 0;
    int rtcBitCount_ = 0;
    uint8_t rtcCommand_ = 0;
    std::vector<uint8_t> rtcOut_;
    int rtcOutBits_ = 0;
    uint8_t rtcControl_ = 0x40;  // 24-hour mode
    bool rtcSck_ = false, rtcCs_ = false, rtcSio_ = false;
    int64_t clockBase_ = 0;
    uint64_t clockCycles_ = 0;
};

}  // namespace plumnin::gba
