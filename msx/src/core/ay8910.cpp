#include "ay8910.h"

#include <cstddef>

using std::size_t;

#include <cmath>

namespace plummsx {

namespace {
// Each of the 16 steps is 3 dB; 0 is silence.
struct Levels {
    std::array<int, 16> v{};
    Levels() {
        for (int i = 1; i < 16; ++i) v[static_cast<size_t>(i)] = static_cast<int>(8000.0 * std::pow(10.0, (i - 15) * 3.0 / 20.0));
    }
};
const Levels kLevels;
}  // namespace

void Ay8910::reset() {
    regs_.fill(0);
    regs_[7] = 0xBF;  // all off, port A in, port B out
    address_ = 0;
    toneCount_.fill(0);
    toneOut_.fill(false);
    noiseCount_ = 0;
    lfsr_ = 1;
    envCount_ = 0;
    envStep_ = 0;
    envHold_ = envAttack_ = false;
    cycles_ = 0;
    half_ = false;
    out_ = 0;
}

void Ay8910::write(uint8_t value) {
    static constexpr uint8_t kMask[16] = {0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
                                          0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF};
    regs_[address_] = value & kMask[address_];
    if (address_ == 13) {  // a new envelope starts
        envStep_ = 0;
        envCount_ = 0;
        envHold_ = false;
        envAttack_ = (value & 4) != 0;
    }
}

uint8_t Ay8910::read(uint8_t portA) const {
    if (address_ == 14) return portA;
    return regs_[address_];
}

void Ay8910::tick() {
    for (size_t ch = 0; ch < 3; ++ch) {
        const int period = (regs_[ch * 2] | regs_[ch * 2 + 1] << 8) ? (regs_[ch * 2] | regs_[ch * 2 + 1] << 8) : 1;
        if (++toneCount_[ch] >= period) {
            toneCount_[ch] = 0;
            toneOut_[ch] = !toneOut_[ch];
        }
    }
    half_ = !half_;
    if (half_) {
        const int np = regs_[6] ? regs_[6] : 1;
        if (++noiseCount_ >= np) {
            noiseCount_ = 0;
            lfsr_ = (lfsr_ >> 1) | (((lfsr_ ^ (lfsr_ >> 3)) & 1) << 16);
        }
        const int ep = (regs_[11] | regs_[12] << 8) ? (regs_[11] | regs_[12] << 8) : 1;
        if (++envCount_ >= ep) {
            envCount_ = 0;
            if (!envHold_ && ++envStep_ > 15) {
                const uint8_t shape = regs_[13];
                if (!(shape & 8)) {  // one ramp, then silence
                    envHold_ = true;
                    envAttack_ = false;
                } else if (shape & 1) {  // one ramp, then held (at the other end if alternating)
                    envHold_ = true;
                    if (shape & 2) envAttack_ = !envAttack_;
                } else {  // again and again (the other way each time if alternating)
                    envStep_ = 0;
                    if (shape & 2) envAttack_ = !envAttack_;
                }
            }
        }
    }
    const int env = envHold_ ? (envAttack_ ? 15 : 0) : envAttack_ ? envStep_ : 15 - envStep_;
    const bool noise = lfsr_ & 1;
    int out = 0;
    for (size_t ch = 0; ch < 3; ++ch) {
        const bool tone = toneOut_[ch] || (regs_[7] & (1 << ch));
        const bool nz = noise || (regs_[7] & (8 << ch));
        if (!(tone && nz)) continue;
        const uint8_t amp = regs_[8 + ch];
        out += kLevels.v[static_cast<size_t>((amp & 0x10) ? env : amp & 15)];
    }
    out_ = out;
}

void Ay8910::run(int cycles) {
    cycles_ += cycles;
    while (cycles_ >= 16) {  // the chip's clock (the Z80's / 2) divided by 8
        cycles_ -= 16;
        tick();
    }
}

}  // namespace plummsx
