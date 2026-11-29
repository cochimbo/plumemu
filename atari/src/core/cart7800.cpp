#include "cart7800.h"

#include <cstddef>
#include <cstring>

#include "core/i18n.h"

namespace plumatari {

bool Cart7800::load(std::vector<uint8_t> data, std::string* error) {
    header_ = data.size() > 128 && std::memcmp(&data[1], "ATARI7800", 9) == 0;
    uint8_t typeHigh = 0, typeLow = 0;
    title_.clear();
    pal_ = false;
    if (header_) {
        for (int i = 17; i < 49 && data[static_cast<size_t>(i)]; ++i) title_ += static_cast<char>(data[static_cast<size_t>(i)]);
        while (!title_.empty() && title_.back() == ' ') title_.pop_back();
        typeHigh = data[53];
        typeLow = data[54];
        pal_ = data[57] & 0x01;
        data.erase(data.begin(), data.begin() + 128);
    }
    if (data.size() < 0x1000 || data.size() > 0x100000) {
        if (error) *error = plum::tr("no es un cartucho de Atari 7800");
        return false;
    }
    rom_ = std::move(data);
    banks_ = static_cast<int>(rom_.size() / 0x4000);
    pokey4000_ = typeLow & 0x01;
    pokey450_ = typeLow & 0x40;
    ram4000_ = typeLow & 0x04;
    bank6At4000_ = typeLow & 0x10;
    firstBankAt4000_ = false;
    if (typeHigh & 0x01) scheme_ = Scheme::Activision;
    else if (typeHigh & 0x02) scheme_ = Scheme::Absolute;
    else if ((typeLow & 0x02) || (!header_ && rom_.size() > 0xC000)) scheme_ = Scheme::SuperGame;
    else scheme_ = Scheme::Flat;
    if (scheme_ == Scheme::SuperGame) {
        if (rom_.size() % 0x4000 || banks_ < 2) {
            if (error) *error = plum::tr("no es un cartucho de Atari 7800");
            return false;
        }
        // 144K: the first bank at 4000, the eight after it switched at 8000.
        firstBankAt4000_ = banks_ == 9;
    }
    if ((scheme_ == Scheme::Absolute && rom_.size() < 0x10000) || (scheme_ == Scheme::Activision && rom_.size() < 0x20000)) {
        if (error) *error = plum::tr("no es un cartucho de Atari 7800");
        return false;
    }
    reset();
    return true;
}

void Cart7800::reset() {
    bank_ = 0;
    ram_.fill(0);
}

int64_t Cart7800::romOffset(uint16_t a) const {
    const int64_t size = static_cast<int64_t>(rom_.size());
    switch (scheme_) {
        case Scheme::Flat: {
            const int64_t start = 0x10000 - size;
            return a >= start ? a - start : -1;
        }
        case Scheme::SuperGame: {
            const int64_t in = a & 0x3FFF;
            if (a >= 0xC000) return (banks_ - 1) * 0x4000 + in;
            if (a >= 0x8000) {
                const int switched = firstBankAt4000_ ? banks_ - 1 : banks_;
                return ((bank_ % switched) + (firstBankAt4000_ ? 1 : 0)) * 0x4000 + in;
            }
            if (firstBankAt4000_) return in;
            if (bank6At4000_) return (6 % banks_) * 0x4000 + in;
            return -1;
        }
        case Scheme::Absolute: {
            const int64_t in = a & 0x3FFF;
            if (a >= 0xC000) return 3 * 0x4000 + in;
            if (a >= 0x8000) return 2 * 0x4000 + in;
            return (bank_ & 1) * 0x4000 + in;
        }
        case Scheme::Activision: {
            // 8K pieces at 4000 (13), 6000 (12), 8000 (15), E000 (14); A000-DFFF a 16K bank.
            if (a < 0x6000) return 13 * 0x2000 + (a & 0x1FFF);
            if (a < 0x8000) return 12 * 0x2000 + (a & 0x1FFF);
            if (a < 0xA000) return 15 * 0x2000 + (a & 0x1FFF);
            if (a < 0xE000) return (bank_ & 7) * 0x4000 + ((a - 0xA000) & 0x3FFF);
            return 14 * 0x2000 + (a & 0x1FFF);
        }
    }
    return -1;
}

uint8_t Cart7800::read(uint16_t a) const {
    if (a < 0x8000 && a >= 0x4000 && ram4000_ && scheme_ == Scheme::SuperGame) return ram_[a & 0x3FFF];
    const int64_t o = romOffset(a);
    return o >= 0 && o < static_cast<int64_t>(rom_.size()) ? rom_[static_cast<size_t>(o)] : 0;
}

void Cart7800::write(uint16_t a, uint8_t v) {
    switch (scheme_) {
        case Scheme::SuperGame:
            if (a >= 0x4000 && a < 0x8000 && ram4000_) ram_[a & 0x3FFF] = v;
            else if (a >= 0x8000 && a < 0xC000) bank_ = v;
            break;
        case Scheme::Absolute:
            if (a == 0x8000 && (v == 1 || v == 2)) bank_ = static_cast<uint8_t>(v - 1);
            break;
        case Scheme::Activision:
            if (a >= 0xFF80 && a <= 0xFF8F) bank_ = static_cast<uint8_t>(a & 7);
            break;
        default: break;
    }
}

}  // namespace plumatari
