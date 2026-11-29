// A 2600 cartridge and its bank switching: the 4 KB the console sees at 0x1000-0x1FFF, and
// how the bigger ones swap their banks into it (by touching an address, a "hotspot"), some
// with their own RAM. The scheme is told from the image's size and the code in it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumatari {

class Cartridge {
public:
    enum class Scheme : uint8_t { Plain2K, Plain4K, F8, F6, F4, FA, E0, E7, FE, F3, E3, UA, EF };

    // False, with why, if no scheme fits its size.
    bool load(std::vector<uint8_t> rom, std::string* error);
    Scheme scheme() const { return scheme_; }
    bool superChip() const { return superChip_; }
    // Its name ("F8", "F6SC"...).
    std::string schemeName() const;
    const std::vector<uint8_t>& rom() const { return rom_; }
    void reset();

    // A cartridge access (address bit 12 set): its byte, or the write. `value` is what the
    // processor wrote or, on a read, nothing it can know.
    uint8_t read(uint16_t address);
    void write(uint16_t address, uint8_t value);
    // Every access on the bus, the cartridge's or not: the hotspots outside its space
    // (3F's and 3E's writes to 0x3F and 0x3E, UA's 0x220 and 0x240, FE's stack).
    void snoop(uint16_t address, uint8_t value, bool write);

    std::vector<uint8_t>& ram() { return ram_; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(bank_[0], bank_[1], bank_[2], bank_[3], ram_, ramBank_, fePending_);
    }

private:
    uint8_t romByte(uint32_t offset) const { return rom_[offset % rom_.size()]; }
    void hotspot(uint16_t address);

    std::vector<uint8_t> rom_;
    std::vector<uint8_t> ram_;
    Scheme scheme_ = Scheme::Plain4K;
    bool superChip_ = false;
    // The bank in each slice of the cartridge space (1 KB slices for E0, 2 KB for E7 and
    // 3F/3E, 4 KB for the rest: only bank_[0] then).
    uint16_t bank_[4] = {};
    uint16_t ramBank_ = 0;   // E7's 256-byte RAM bank; 3E's: 0x8000 | bank for RAM in the lower slice
    bool fePending_ = false;  // FE: 0x01FE was just accessed, the next byte picks the bank
};

}  // namespace plumatari
