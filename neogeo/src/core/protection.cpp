// The protection chips of the later cartridges; see protection.h. Registers, bit orders and
// bank tables after MAME's Neo Geo protection devices and the NeoGeo Development Wiki
// (public domain). MAME's devices carry this notice:
//
//   Copyright (c) S. Smith, David Haywood, Fabio Priuli, iq_132 and the MAME team.
//   Redistribution and use in source and binary forms, with or without modification, are
//   permitted provided that the following conditions are met: (1) redistributions of source
//   code must retain the above copyright notice, this list of conditions and the following
//   disclaimer; (2) redistributions in binary form must reproduce the above copyright
//   notice, this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution; (3) neither the name of the
//   copyright holder nor the names of its contributors may be used to endorse or promote
//   products derived from this software without specific prior written permission.
//   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
//   EXPRESS OR IMPLIED WARRANTIES ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
//   CONTRIBUTORS BE LIABLE FOR ANY DAMAGES ARISING IN ANY WAY OUT OF THE USE OF THIS
//   SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. (BSD-3-Clause)
#include "protection.h"

#include <array>
#include <cstddef>

namespace plumneo {

namespace {

// The NEO-SMA of each game: where the bank is written, which bits of the word make the
// bank's number (bit 0 first), where its random numbers are read, and where each bank
// starts in the program after its first megabyte.
struct Sma {
    uint32_t bankAddress;
    std::array<uint8_t, 6> bits;
    uint32_t rngA, rngB;
    std::vector<uint32_t> banks;
};

const Sma kKof99{0x2FFFF0, {14, 6, 8, 10, 12, 5}, 0x2FFFF8, 0x2FFFFA,
                 {0x000000, 0x100000, 0x200000, 0x300000, 0x3CC000, 0x4CC000, 0x3F2000, 0x4F2000, 0x407800, 0x507800, 0x40D000,
                  0x50D000, 0x417800, 0x517800, 0x420800, 0x520800, 0x424800, 0x524800, 0x429000, 0x529000, 0x42E800, 0x52E800,
                  0x431800, 0x531800, 0x54D000, 0x551000, 0x567000, 0x592800, 0x588800, 0x581800, 0x599800, 0x594800, 0x598000}};

const Sma kGarou{0x2FFFC0, {5, 9, 7, 6, 14, 12}, 0x2FFFCC, 0x2FFFF0,
                 {0x000000, 0x100000, 0x200000, 0x300000, 0x280000, 0x380000, 0x2D0000, 0x3D0000, 0x2F0000, 0x3F0000, 0x400000,
                  0x500000, 0x420000, 0x520000, 0x440000, 0x540000, 0x498000, 0x598000, 0x4A0000, 0x5A0000, 0x4A8000, 0x5A8000,
                  0x4B0000, 0x5B0000, 0x4B8000, 0x5B8000, 0x4C0000, 0x5C0000, 0x4C8000, 0x5C8000, 0x4D0000, 0x5D0000, 0x458000,
                  0x558000, 0x460000, 0x560000, 0x468000, 0x568000, 0x470000, 0x570000, 0x478000, 0x578000, 0x480000, 0x580000,
                  0x488000, 0x588000, 0x490000, 0x590000, 0x5D0000, 0x5D8000, 0x5E0000, 0x5E8000, 0x5F0000, 0x5F8000, 0x600000}};

const Sma kGarouH{0x2FFFC0, {4, 8, 14, 2, 11, 13}, 0x2FFFCC, 0x2FFFF0,
                  {0x000000, 0x100000, 0x200000, 0x300000, 0x280000, 0x380000, 0x2D0000, 0x3D0000, 0x2C8000, 0x3C8000, 0x400000,
                   0x500000, 0x420000, 0x520000, 0x440000, 0x540000, 0x598000, 0x698000, 0x5A0000, 0x6A0000, 0x5A8000, 0x6A8000,
                   0x5B0000, 0x6B0000, 0x5B8000, 0x6B8000, 0x5C0000, 0x6C0000, 0x5C8000, 0x6C8000, 0x5D0000, 0x6D0000, 0x458000,
                   0x558000, 0x460000, 0x560000, 0x468000, 0x568000, 0x470000, 0x570000, 0x478000, 0x578000, 0x480000, 0x580000,
                   0x488000, 0x588000, 0x490000, 0x590000, 0x5D8000, 0x6D8000, 0x5E0000, 0x6E0000, 0x5E8000, 0x6E8000, 0x6E8000}};

const Sma kMslug3{0x2FFFE4, {14, 12, 15, 6, 3, 9}, 0x2FFFF8, 0x2FFFFA,
                  {0x000000, 0x020000, 0x040000, 0x060000, 0x070000, 0x090000, 0x0B0000, 0x0D0000, 0x0E0000, 0x0F0000,
                   0x120000, 0x130000, 0x140000, 0x150000, 0x180000, 0x190000, 0x1A0000, 0x1B0000, 0x1E0000, 0x1F0000,
                   0x200000, 0x210000, 0x240000, 0x250000, 0x260000, 0x270000, 0x2A0000, 0x2B0000, 0x2C0000, 0x2D0000,
                   0x300000, 0x310000, 0x320000, 0x330000, 0x360000, 0x370000, 0x380000, 0x390000, 0x3C0000, 0x3D0000,
                   0x400000, 0x410000, 0x440000, 0x450000, 0x460000, 0x470000, 0x4A0000, 0x4B0000, 0x4C0000}};

const Sma kKof2000{0x2FFFEC, {15, 14, 7, 3, 10, 5}, 0x2FFFD8, 0x2FFFDA,
                   {0x000000, 0x100000, 0x200000, 0x300000, 0x3F7800, 0x4F7800, 0x3FF800, 0x4FF800, 0x407800, 0x507800,
                    0x40F800, 0x50F800, 0x416800, 0x516800, 0x41D800, 0x51D800, 0x424000, 0x524000, 0x523800, 0x623800,
                    0x526000, 0x626000, 0x528000, 0x628000, 0x52A000, 0x62A000, 0x52B800, 0x62B800, 0x52D000, 0x62D000,
                    0x52E800, 0x62E800, 0x618000, 0x619000, 0x61A000, 0x61A800}};

const Sma* smaOf(Protection::Kind kind) {
    switch (kind) {
        case Protection::Kind::Kof99: return &kKof99;
        case Protection::Kind::Garou: return &kGarou;
        case Protection::Kind::GarouH: return &kGarouH;
        case Protection::Kind::Mslug3: return &kMslug3;
        case Protection::Kind::Kof2000: return &kKof2000;
        default: return nullptr;
    }
}

constexpr uint32_t kSmaPresent = 0x2FE446;  // reads 0x9A37 when the chip is there

}  // namespace

Protection::Kind Protection::detect(const std::vector<uint8_t>& p) {
    if (p.size() < 0x200000) return Kind::None;
    const uint16_t ngh = static_cast<uint16_t>(p[0x108] << 8 | p[0x109]);
    // The chip's banks are reached only through it: a program laid out for it is its
    // first megabyte and then the 8 MB the chip banks.
    const bool smaLayout = p.size() == 0x900000;
    switch (ngh) {
        case 0x0251: return smaLayout ? Kind::Kof99 : Kind::None;
        case 0x0253: {
            if (!smaLayout) return Kind::None;
            // The home cartridge's chip (garouh) banks otherwise: told by its program, whose
            // first bank switch is a different word.
            return Kind::Garou;
        }
        case 0x0256: return smaLayout ? Kind::Mslug3 : Kind::None;
        case 0x0257: return smaLayout ? Kind::Kof2000 : Kind::None;
        case 0x0242: return p.size() == 0x600000 ? Kind::Kof98 : Kind::None;
        case 0x0250: return Kind::Mslugx;
        case 0x0268: case 0x0269: case 0x0271: return Kind::Pvc;
        default: return Kind::None;
    }
}

void Protection::reset() {
    rng_ = 0x2345;
    kof98State_ = 0;
    mslugxCounter_ = 0;
    mslugxCommand_ = 0;
    if (kind_ == Kind::Pvc) pvcRam_.assign(0x1000, 0);
    else pvcRam_.clear();
}

bool Protection::read16(uint32_t a, uint16_t& v, const std::vector<uint8_t>& p, const uint8_t* ram) {
    if (const Sma* sma = smaOf(kind_)) {
        if (a == kSmaPresent) {
            v = 0x9A37;
            return true;
        }
        if (a == sma->rngA || a == sma->rngB) {
            // A 16-bit shift register; each read steps it.
            v = rng_;
            const uint16_t r = rng_;
            const uint16_t bit = ((r >> 2) ^ (r >> 3) ^ (r >> 5) ^ (r >> 6) ^ (r >> 7) ^ (r >> 11) ^ (r >> 12) ^ (r >> 15)) & 1;
            rng_ = static_cast<uint16_t>(r << 1 | bit);
            return true;
        }
        return false;
    }
    switch (kind_) {
        case Kind::Kof98:
            // A ROM overlay over the header's first long word, checked at times in the game.
            if ((a == 0x100 || a == 0x102) && kof98State_ != 0) {
                v = kof98State_ == 1 ? (a == 0x100 ? 0x00C2 : 0x00FD) : (a == 0x100 ? 0x4E45 : 0x4F2D);
                return true;
            }
            return false;
        case Kind::Mslugx:
            if (a >= 0x2FFFE0 && a <= 0x2FFFEF) {
                auto bitAt = [&](uint32_t n) -> uint16_t {
                    const uint32_t at = 0xDEDD2 + ((n >> 3) & 0xFFF);
                    const uint8_t byte = at < p.size() ? p[at] : 0xFF;
                    return static_cast<uint16_t>((byte >> (~n & 7)) & 1);
                };
                v = 0;
                if (mslugxCommand_ == 0x0001) {
                    v = bitAt(mslugxCounter_++);
                } else if (mslugxCommand_ == 0x0FFF) {
                    const uint32_t select = static_cast<uint32_t>((ram[0xF00A] << 8 | ram[0xF00B]) - 1);
                    v = bitAt(select);
                }
                return true;
            }
            return false;
        case Kind::Pvc:
            if (a >= 0x2FE000) {
                v = pvcRam_[(a - 0x2FE000) >> 1];
                return true;
            }
            return false;
        default: return false;
    }
}

bool Protection::write16(uint32_t a, uint16_t v, uint16_t mask, uint32_t& bank, uint32_t programSize) {
    if (const Sma* sma = smaOf(kind_)) {
        if (a != sma->bankAddress) return a >= 0x2FFFF0;  // the usual bank switch is not there
        uint32_t n = 0;
        for (size_t i = 0; i < sma->bits.size(); ++i) n |= static_cast<uint32_t>((v >> sma->bits[i]) & 1) << i;
        const uint32_t to = 0x100000 + (n < sma->banks.size() ? sma->banks[n] : 0);
        bank = to < programSize ? to : 0x100000;
        return true;
    }
    switch (kind_) {
        case Kind::Kof98:
            if (a == 0x20AAAA) {
                if (v == 0x0090) kof98State_ = 1;
                else if (v == 0x00F0) kof98State_ = 2;
                return true;
            }
            return false;
        case Kind::Mslugx:
            if (a >= 0x2FFFE0 && a <= 0x2FFFEF) {
                switch (a & 0xF) {
                    case 0x0: mslugxCommand_ = 0; break;                    // a new read
                    case 0x2: case 0x4: mslugxCommand_ |= v; break;         // the command, pulsed
                    case 0xA: mslugxCounter_ = 0; mslugxCommand_ = 0; break;  // start
                    default: break;
                }
                return true;
            }
            return false;
        case Kind::Pvc: {
            if (a < 0x2FE000) return false;
            const uint32_t i = (a - 0x2FE000) >> 1;
            pvcRam_[i] = static_cast<uint16_t>((pvcRam_[i] & ~mask) | (v & mask));
            if (i == 0xFF0) {
                // A colour, unpacked: the Neo Geo's 16 bits to 5-bit green/blue and dark/red.
                const uint16_t pen = pvcRam_[0xFF0];
                const uint16_t b = static_cast<uint16_t>((pen & 0x000F) << 1 | (pen & 0x1000) >> 12);
                const uint16_t g = static_cast<uint16_t>((pen & 0x00F0) >> 3 | (pen & 0x2000) >> 13);
                const uint16_t r = static_cast<uint16_t>((pen & 0x0F00) >> 7 | (pen & 0x4000) >> 14);
                const uint16_t s = static_cast<uint16_t>((pen & 0x8000) >> 15);
                pvcRam_[0xFF1] = static_cast<uint16_t>(g << 8 | b);
                pvcRam_[0xFF2] = static_cast<uint16_t>(s << 8 | r);
            } else if (i == 0xFF4 || i == 0xFF5) {
                // And packed again.
                const uint16_t gb = pvcRam_[0xFF4], sr = pvcRam_[0xFF5];
                pvcRam_[0xFF6] = static_cast<uint16_t>((gb & 0x001E) >> 1 | (gb & 0x1E00) >> 5 | (sr & 0x001E) << 7 |
                                                       (gb & 0x0001) << 12 | (gb & 0x0100) << 5 | (sr & 0x0001) << 14 |
                                                       (sr & 0x0100) << 7);
            } else if (i >= 0xFF8) {
                // The bank: a byte address in the program after its first megabyte.
                const uint32_t to = 0x100000 + (static_cast<uint32_t>(pvcRam_[0xFF8] >> 8) | static_cast<uint32_t>(pvcRam_[0xFF9]) << 8);
                pvcRam_[0xFF8] = static_cast<uint16_t>((pvcRam_[0xFF8] & 0xFE00) | 0x00A0);
                pvcRam_[0xFF9] &= 0x7FFF;
                bank = to < programSize ? to : 0x100000;
            }
            return true;
        }
        default: return false;
    }
}

}  // namespace plumneo
