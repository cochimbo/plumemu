// The chips some later cartridges carry beside their program ROMs, which the game checks
// for and through which it reaches part of its program: the NEO-SMA (King of Fighters '99
// and 2000, Garou, Metal Slug 3), the NEO-PVC (Metal Slug 5, SNK vs. Capcom, King of
// Fighters 2003) and the logic of King of Fighters '98 and Metal Slug X. They work on the
// program as it is once decrypted (a .neo, or a set already decrypted), which is how the
// cartridge's own chip hands it to the 68000.
//
// How each chip answers, its registers and its bank tables come from MAME's Neo Geo
// protection devices (BSD-3-Clause, copyright S. Smith, David Haywood, Fabio Priuli,
// iq_132 and the MAME team) and from the NeoGeo Development Wiki (public domain).
#pragma once

#include <cstdint>
#include <vector>

namespace plumneo {

class Protection {
public:
    enum class Kind : uint8_t { None, Kof99, Garou, GarouH, Mslug3, Kof2000, Kof98, Mslugx, Pvc };

    // Which chip the game has, from its program (its size and its NGH number).
    static Kind detect(const std::vector<uint8_t>& p);

    void setup(Kind kind) { kind_ = kind; reset(); }
    void reset();
    Kind kind() const { return kind_; }
    // The usual bank switch (a write at 0x2FFFF0) is the chip's own on these.
    bool ownsBanking() const { return kind_ == Kind::Kof99 || kind_ == Kind::Garou || kind_ == Kind::GarouH ||
                                      kind_ == Kind::Mslug3 || kind_ == Kind::Kof2000 || kind_ == Kind::Pvc; }

    // A read the chip answers (true, with the word in v). p is the program, ram the work RAM.
    bool read16(uint32_t a, uint16_t& v, const std::vector<uint8_t>& p, const uint8_t* ram);
    // A write the chip takes (true); mask is which of the word's bytes are written. A new
    // bank for 0x200000~0x2FFFFF (an offset in the program) goes to bank.
    bool write16(uint32_t a, uint16_t v, uint16_t mask, uint32_t& bank, uint32_t programSize);

    template <class Ar>
    void serialize(Ar& ar) {
        ar(rng_, kof98State_, mslugxCounter_, mslugxCommand_, pvcRam_);
    }

private:
    Kind kind_ = Kind::None;
    uint16_t rng_ = 0x2345;
    uint8_t kof98State_ = 0;
    uint32_t mslugxCounter_ = 0;
    uint16_t mslugxCommand_ = 0;
    std::vector<uint16_t> pvcRam_;  // the PVC's 8 KB at 0x2FE000
};

}  // namespace plumneo
