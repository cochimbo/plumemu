// A 7800 cartridge: its ROM (with or without its .a78 header) and how it is mapped into
// 4000-FFFF: flat, or in 16K banks as the SuperGame carts (with RAM, or a bank, at 4000),
// Absolute's and Activision's switch them; and where its POKEY is, if it has one.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plumatari {

class Cart7800 {
public:
    enum class Scheme : uint8_t { Flat, SuperGame, Absolute, Activision };
    enum class Slot : uint8_t { None, Rom, Ram, Pokey };

    // A .a78 (its 128-byte header says how the cartridge is built) or a bare image. False,
    // with why, if it is not one.
    bool load(std::vector<uint8_t> data, std::string* error);
    void reset();

    const std::vector<uint8_t>& rom() const { return rom_; }  // without the header
    bool hasHeader() const { return header_; }
    const std::string& title() const { return title_; }
    bool pal() const { return pal_; }
    Scheme scheme() const { return scheme_; }
    bool pokeyAt4000() const { return pokey4000_; }
    bool pokeyAt450() const { return pokey450_; }

    // 4000-FFFF (a POKEY at 4000 is the caller's: pokey(address)).
    bool pokey(uint16_t address) const { return pokey4000_ && address >= 0x4000 && address < 0x8000; }
    uint8_t read(uint16_t address) const;
    void write(uint16_t address, uint8_t value);

    template <class Ar>
    void serialize(Ar& ar) {
        ar(bank_, ram_);
    }

private:
    // Where each 16K of 4000-FFFF (4000, 8000, C000) reads from: an offset into the ROM.
    int64_t romOffset(uint16_t address) const;

    std::vector<uint8_t> rom_;
    std::array<uint8_t, 0x4000> ram_{};
    std::string title_;
    bool header_ = false, pal_ = false;
    Scheme scheme_ = Scheme::Flat;
    bool ram4000_ = false, bank6At4000_ = false, firstBankAt4000_ = false;
    bool pokey4000_ = false, pokey450_ = false;
    uint8_t bank_ = 0;
    int banks_ = 0;  // 16K ones
};

}  // namespace plumatari
