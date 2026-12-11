// The ARM7TDMI's multiply carry flag, from the model of its Booth multiplier in
// https://github.com/zaydlang/multiplication-algorithm (impl.h), described in
// https://bmchtech.github.io/post/multiply/.
//
// Altered from the original: ported to C++ for plumemu, the global shift register made
// local, and only the carry flag kept (the product comes from an ordinary multiply, so the
// partial sum is dropped).
// The original's license follows.
//
// Copyright (c) 2024 zaydlang
//
// This software is provided 'as-is', without any express or implied warranty. In no event
// will the authors be held liable for any damages arising from the use of this software.
//
// Permission is granted to anyone to use this software for any purpose, including
// commercial applications, and to alter it and redistribute it freely, subject to the
// following restrictions:
//
//     1. The origin of this software must not be misrepresented; you must not claim that
//        you wrote the original software. If you use this software in a product, an
//        acknowledgment in the product documentation would be appreciated but is not
//        required.
//     2. Altered source versions must be plainly marked as such, and must not be
//        misrepresented as being the original software.
//     3. This notice may not be removed or altered from any source distribution.

#include "gba_multiply_carry.h"

namespace plumnin::gba {

namespace {

inline uint64_t mask(int lo, int hi) { return ((1ull << (hi - lo)) - 1) << lo; }
inline bool bit(uint64_t x, int n) { return (x >> n) & 1; }
inline uint64_t signExtend(uint64_t v, int from, int to) { return bit(v, from - 1) ? v | mask(from, to) : v; }
inline uint64_t asr(uint64_t v, int shift, int size) {
    return static_cast<uint64_t>(static_cast<int64_t>(signExtend(v, size, 64)) >> shift) & mask(0, size);
}

struct Csa {
    uint64_t output, carry;
};

struct Recoded {
    uint64_t value;
    bool carry;
};

Recoded boothRecode(uint64_t input, unsigned chunk) {
    Recoded r{0, false};
    switch (chunk & 7) {
        case 1:
        case 2: r = {input, false}; break;
        case 3: r = {2 * input, false}; break;
        case 4: r = {~(2 * input), true}; break;
        case 5:
        case 6: r = {~input, true}; break;
        default: break;
    }
    r.value &= 0x3FFFFFFFFull;
    return r;
}

// One cycle: four Booth addends through four carry-save adders. `accShift` holds the upper
// 31 bits of a long accumulate, fed in two bits per adder.
Csa cycle(Csa in, uint64_t multiplicand, uint64_t multiplier, uint64_t& accShift) {
    Csa csa = in, out{0, 0};
    for (int i = 0; i < 4; ++i) {
        const Recoded addend = boothRecode(multiplicand, static_cast<unsigned>(multiplier >> (2 * i)));
        csa.output &= 0x1FFFFFFFFull;
        csa.carry &= 0x1FFFFFFFFull;
        const uint64_t a = csa.output, b = addend.value & 0x1FFFFFFFFull, c = csa.carry;
        Csa r{a ^ b ^ c, (a & b) | (b & c) | (c & a)};
        r.carry = r.carry << 1 | addend.carry;
        out.output |= (r.output & 3) << (2 * i);
        out.carry |= (r.carry & 3) << (2 * i);
        r.output >>= 2;
        r.carry >>= 2;
        const uint64_t magic = bit(accShift, 0) + !bit(csa.carry, 32) + !bit(addend.value, 33);
        r.output |= magic << 31;
        r.carry |= static_cast<uint64_t>(!bit(accShift, 1)) << 32;
        accShift >>= 2;
        csa = r;
    }
    out.output |= csa.output << 8;
    out.carry |= csa.carry << 8;
    return out;
}

struct U128 {
    uint64_t lo, hi;
};

U128 ror(U128 v, int s) { return {(v.lo >> s) | (v.hi << (64 - s)), (v.hi >> s) | (v.lo << (64 - s))}; }

}  // namespace

bool multiplyCarry(MultiplyKind kind, uint32_t rm, uint32_t rs, uint64_t accumulator) {
    const bool isSigned = kind != MultiplyKind::LongUnsigned;
    const bool isLong = kind != MultiplyKind::Short;
    const uint64_t multiplicand = isSigned ? signExtend(rm, 32, 34) : rm;
    uint64_t multiplier = isSigned ? signExtend(rs, 32, 34) : rs;
    uint64_t accShift = accumulator >> 34;
    Csa csa{accumulator, (multiplier & 1) ? ~multiplicand : 0};
    U128 carry{csa.carry & 1, 0};
    csa.output >>= 1;
    csa.carry >>= 1;
    carry = ror(carry, 1);
    int iterations = 0;
    do {
        csa = cycle(csa, multiplicand, multiplier, accShift);
        carry.lo |= csa.carry & 0xFF;
        csa.output >>= 8;
        csa.carry >>= 8;
        carry = ror(carry, 8);
        multiplier = asr(multiplier, 8, 33);
        ++iterations;
    } while (!(multiplier == 0 || (isSigned && multiplier == 0x1FFFFFFFFull)));
    static const int kCorrection[5] = {0, 23, 15, 7, 31};
    carry.lo |= csa.carry;
    carry = ror(carry, kCorrection[iterations]);
    if (!isLong && iterations == 4) return (carry.hi >> 31) & 1;
    return (carry.hi >> 63) & 1;
}

}  // namespace plumnin::gba
