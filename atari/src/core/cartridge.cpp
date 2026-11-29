// The 2600's bank-switching schemes, and telling which one an image uses.
#include "cartridge.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "core/i18n.h"

namespace plumatari {

namespace {

// How many times any of the byte strings appears in the image.
int count(const std::vector<uint8_t>& rom, std::initializer_list<std::initializer_list<uint8_t>> patterns) {
    int n = 0;
    for (const auto& p : patterns) {
        const std::vector<uint8_t> v(p);
        auto it = rom.begin();
        while ((it = std::search(it, rom.end(), v.begin(), v.end())) != rom.end()) {
            ++n;
            ++it;
        }
    }
    return n;
}

// A Super Chip's 128 bytes of RAM sit in the first 256 bytes of each 4 KB bank: those are
// all the same byte in every bank (nothing of the game can be there).
bool hasSuperChip(const std::vector<uint8_t>& rom) {
    for (size_t bank = 0; bank + 4096 <= rom.size(); bank += 4096)
        for (size_t i = 1; i < 256; ++i)
            if (rom[bank + i] != rom[bank]) return false;
    return true;
}

bool is3F(const std::vector<uint8_t>& rom) { return count(rom, {{0x85, 0x3F}}) >= 2; }
bool is3E(const std::vector<uint8_t>& rom) { return count(rom, {{0x85, 0x3E, 0xA9, 0x00}}) >= 1; }
bool isE0(const std::vector<uint8_t>& rom) {
    return count(rom, {{0x8D, 0xE0, 0x1F}, {0x8D, 0xE0, 0x5F}, {0x8D, 0xE9, 0xFF}, {0x0C, 0xE0, 0x1F},
                       {0xAD, 0xE0, 0x1F}, {0xAD, 0xE9, 0xFF}, {0xAD, 0xED, 0xFF}, {0xAD, 0xF3, 0xBF}}) > 0;
}
bool isE7(const std::vector<uint8_t>& rom) {
    return count(rom, {{0xAD, 0xE2, 0xFF}, {0xAD, 0xE5, 0xFF}, {0xAD, 0xE5, 0x1F}, {0xAD, 0xE7, 0x1F},
                       {0x0C, 0xE7, 0x1F}, {0x8D, 0xE7, 0xFF}, {0x8D, 0xE7, 0x1F}}) > 0;
}
bool isFE(const std::vector<uint8_t>& rom) {
    return count(rom, {{0x20, 0x00, 0xD0, 0xC6, 0xC5}, {0x20, 0xC3, 0xF8, 0xA5, 0x82}, {0xD0, 0xFB, 0x20, 0x73, 0xFE},
                       {0x20, 0x00, 0xF0, 0x84, 0xD6}}) > 0;
}
bool isUA(const std::vector<uint8_t>& rom) {
    return count(rom, {{0x8D, 0x40, 0x02}, {0xAD, 0x40, 0x02}, {0xBD, 0x1F, 0x02}, {0x2C, 0xC0, 0x02},
                       {0x8D, 0xC0, 0x02}, {0xAD, 0xC0, 0x02}}) > 0;
}
bool isEF(const std::vector<uint8_t>& rom) {
    return count(rom, {{0x0C, 0xE0, 0xFF}, {0xAD, 0xE0, 0xFF}, {0x0C, 0xE0, 0x1F}, {0xAD, 0xE0, 0x1F}}) > 0;
}

}  // namespace

bool Cartridge::load(std::vector<uint8_t> rom, std::string* error) {
    using S = Scheme;
    const size_t size = rom.size();
    superChip_ = false;
    if (size == 0 || size > 512 * 1024) {
        if (error) *error = plum::tr("no es un cartucho de Atari 2600");
        return false;
    }
    if (size <= 2048) {
        // A smaller one (some homebrews) is repeated to fill 2 KB.
        while (rom.size() < 2048) rom.insert(rom.end(), rom.begin(), rom.begin() + static_cast<ptrdiff_t>(std::min(size, 2048 - rom.size())));
        scheme_ = S::Plain2K;
    } else if (size == 4096) {
        scheme_ = S::Plain4K;
    } else if (size == 8192) {
        if (hasSuperChip(rom)) scheme_ = S::F8, superChip_ = true;
        else if (isE0(rom)) scheme_ = S::E0;
        else if (is3E(rom)) scheme_ = S::E3;
        else if (is3F(rom)) scheme_ = S::F3;
        else if (isUA(rom)) scheme_ = S::UA;
        else if (isFE(rom)) scheme_ = S::FE;
        else scheme_ = S::F8;
    } else if (size == 12288) {
        scheme_ = S::FA;
    } else if (size == 16384) {
        if (hasSuperChip(rom)) scheme_ = S::F6, superChip_ = true;
        else if (isE7(rom)) scheme_ = S::E7;
        else if (is3E(rom)) scheme_ = S::E3;
        else if (is3F(rom)) scheme_ = S::F3;
        else scheme_ = S::F6;
    } else if (size == 32768) {
        if (hasSuperChip(rom)) scheme_ = S::F4, superChip_ = true;
        else if (is3E(rom)) scheme_ = S::E3;
        else if (is3F(rom)) scheme_ = S::F3;
        else scheme_ = S::F4;
    } else if (size == 65536 && !is3E(rom) && !is3F(rom) && isEF(rom)) {
        scheme_ = S::EF;
        superChip_ = hasSuperChip(rom);
    } else if (size % 2048 == 0) {
        scheme_ = is3E(rom) ? S::E3 : S::F3;
    } else {
        if (error) *error = plum::tr("no es un cartucho de Atari 2600");
        return false;
    }
    rom_ = std::move(rom);
    switch (scheme_) {
        case S::FA: ram_.assign(256, 0); break;
        case S::E7: ram_.assign(2048, 0); break;
        case S::E3: ram_.assign(32768, 0); break;
        default: ram_.assign(superChip_ ? 128 : 0, 0); break;
    }
    reset();
    return true;
}

std::string Cartridge::schemeName() const {
    using S = Scheme;
    std::string n;
    switch (scheme_) {
        case S::Plain2K: n = "2K"; break;
        case S::Plain4K: n = "4K"; break;
        case S::F8: n = "F8"; break;
        case S::F6: n = "F6"; break;
        case S::F4: n = "F4"; break;
        case S::FA: n = "FA"; break;
        case S::E0: n = "E0"; break;
        case S::E7: n = "E7"; break;
        case S::FE: n = "FE"; break;
        case S::F3: n = "3F"; break;
        case S::E3: n = "3E"; break;
        case S::UA: n = "UA"; break;
        case S::EF: n = "EF"; break;
    }
    return superChip_ ? n + "SC" : n;
}

void Cartridge::reset() {
    using S = Scheme;
    const uint16_t banks4k = static_cast<uint16_t>(std::max<size_t>(1, rom_.size() / 4096));
    std::memset(bank_, 0, sizeof bank_);
    ramBank_ = 0;
    fePending_ = false;
    switch (scheme_) {
        case S::F8: case S::F6: case S::F4: case S::FA: bank_[0] = static_cast<uint16_t>(banks4k - 1); break;
        case S::E0: bank_[0] = 4, bank_[1] = 5, bank_[2] = 6, bank_[3] = 7; break;
        default: break;
    }
}

void Cartridge::hotspot(uint16_t a) {
    using S = Scheme;
    a &= 0x1FFF;
    switch (scheme_) {
        case S::F8: if (a == 0x1FF8 || a == 0x1FF9) bank_[0] = static_cast<uint16_t>(a - 0x1FF8); break;
        case S::F6: if (a >= 0x1FF6 && a <= 0x1FF9) bank_[0] = static_cast<uint16_t>(a - 0x1FF6); break;
        case S::F4: if (a >= 0x1FF4 && a <= 0x1FFB) bank_[0] = static_cast<uint16_t>(a - 0x1FF4); break;
        case S::FA: if (a >= 0x1FF8 && a <= 0x1FFA) bank_[0] = static_cast<uint16_t>(a - 0x1FF8); break;
        case S::EF: if (a >= 0x1FE0 && a <= 0x1FEF) bank_[0] = static_cast<uint16_t>(a - 0x1FE0); break;
        case S::E0:
            if (a >= 0x1FE0 && a <= 0x1FF7) bank_[(a - 0x1FE0) >> 3] = a & 7;
            break;
        case S::E7:
            if (a >= 0x1FE0 && a <= 0x1FE7) bank_[0] = a & 7;  // 7: the 1 KB of RAM
            else if (a >= 0x1FE8 && a <= 0x1FEB) ramBank_ = a & 3;
            break;
        default: break;
    }
}

uint8_t Cartridge::read(uint16_t address) {
    using S = Scheme;
    hotspot(address);
    const uint32_t a = address & 0x0FFF;
    if (superChip_ && a >= 0x80 && a < 0x100) return ram_[a & 0x7F];
    switch (scheme_) {
        case S::Plain2K: return rom_[a & 0x7FF];
        case S::Plain4K: return rom_[a];
        case S::FA:
            if (a >= 0x100 && a < 0x200) return ram_[a & 0xFF];
            return romByte(bank_[0] * 4096u + a);
        case S::E0: return romByte(bank_[a >> 10] * 1024u + (a & 0x3FF));
        case S::E7:
            if (a < 0x800) {
                if (bank_[0] == 7) return a >= 0x400 ? ram_[a & 0x3FF] : 0xFF;
                return romByte(bank_[0] * 2048u + a);
            }
            if (a < 0xA00) return a >= 0x900 ? ram_[0x400 + ramBank_ * 256u + (a & 0xFF)] : 0xFF;
            return romByte(7 * 2048u + (a & 0x7FF));
        case S::F3: case S::E3: {
            const uint32_t last = static_cast<uint32_t>(rom_.size() / 2048 - 1);
            if (a >= 0x800) return romByte(last * 2048u + (a & 0x7FF));
            if (ramBank_ & 0x8000) return a < 0x400 ? ram_[((ramBank_ & 0x1F) * 1024u + a) % ram_.size()] : 0xFF;
            return romByte(bank_[0] * 2048u + a);
        }
        default: return romByte(bank_[0] * 4096u + a);
    }
}

void Cartridge::write(uint16_t address, uint8_t value) {
    using S = Scheme;
    hotspot(address);
    const uint32_t a = address & 0x0FFF;
    if (superChip_ && a < 0x80) {
        ram_[a] = value;
        return;
    }
    switch (scheme_) {
        case S::FA:
            if (a < 0x100) ram_[a] = value;
            break;
        case S::E7:
            if (a < 0x400 && bank_[0] == 7) ram_[a] = value;
            else if (a >= 0x800 && a < 0x900) ram_[0x400 + ramBank_ * 256u + (a & 0xFF)] = value;
            break;
        case S::E3:
            if ((ramBank_ & 0x8000) && a >= 0x400 && a < 0x800) ram_[((ramBank_ & 0x1F) * 1024u + (a & 0x3FF)) % ram_.size()] = value;
            break;
        default: break;
    }
}

void Cartridge::snoop(uint16_t address, uint8_t value, bool write) {
    using S = Scheme;
    switch (scheme_) {
        case S::F3: case S::E3:
            // A write to the TIA's 0x3F picks the lower slice's ROM bank, to 0x3E (3E) its RAM bank.
            if (write && (address & 0x1080) == 0 && (address & 0x3F) == 0x3F && (address & 0x1FFF) <= 0x3F) {
                bank_[0] = static_cast<uint16_t>(value % (rom_.size() / 2048));
                ramBank_ = 0;
            } else if (write && scheme_ == S::E3 && (address & 0x1FFF) == 0x3E) {
                ramBank_ = static_cast<uint16_t>(0x8000 | (value & 0x1F));
            }
            break;
        case S::UA:
            if ((address & 0x1260) == 0x220) bank_[0] = 0;
            else if ((address & 0x1260) == 0x240) bank_[0] = 1;
            break;
        case S::FE:
            // A JSR or RTS through the stack's 0x01FE: the byte after it says where it goes,
            // bit 5 clear for the bank at 0xD000 (bank 1), set for the one at 0xF000.
            if (fePending_) {
                bank_[0] = (value & 0x20) ? 0 : 1;
                fePending_ = false;
            }
            if ((address & 0x1FFF) == 0x01FE) fePending_ = true;
            break;
        default: break;
    }
}

}  // namespace plumatari
