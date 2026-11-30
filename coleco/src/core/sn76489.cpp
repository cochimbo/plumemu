#include "sn76489.h"

#include <cmath>

namespace plumcv {

namespace {
// 2 dB a step; 15 is silence. The four at full loudness fit in a sample.
struct Volume {
    std::array<int, 16> level{};
    Volume() {
        for (int i = 0; i < 15; ++i) level[static_cast<size_t>(i)] = static_cast<int>(7000.0 * std::pow(10.0, -i / 10.0));
        level[15] = 0;
    }
};
const Volume kVolume;
}  // namespace

void Sn76489::reset() {
    period_.fill(0);
    attenuation_.fill(15);
    counter_.fill(0);
    output_.fill(1);
    lfsr_ = 0x4000;
    latched_ = 0;
    cycles_ = 0;
    phase_ = 0;
    sum_ = 0;
    ticks_ = 0;
    samples_.clear();
}

void Sn76489::write(uint8_t value) {
    if (value & 0x80) latched_ = (value >> 4) & 7;
    const size_t ch = static_cast<size_t>(latched_ >> 1);
    if (latched_ & 1) {
        attenuation_[ch] = value & 0x0F;
    } else if (ch == 3) {
        period_[3] = value & 0x07;
        lfsr_ = 0x4000;
    } else if (value & 0x80) {
        period_[ch] = static_cast<uint16_t>((period_[ch] & 0x3F0) | (value & 0x0F));
    } else {
        period_[ch] = static_cast<uint16_t>((period_[ch] & 0x00F) | ((value & 0x3F) << 4));
    }
}

void Sn76489::tick() {
    for (size_t ch = 0; ch < 3; ++ch) {
        if (--counter_[ch] > 0) continue;
        counter_[ch] = period_[ch] ? period_[ch] : 0x400;
        output_[ch] = period_[ch] == 1 ? 1 : -output_[ch];
    }
    if (--counter_[3] <= 0) {
        const int rate = period_[3] & 3;
        counter_[3] = rate == 3 ? (period_[2] ? period_[2] : 0x400) : (0x10 << rate);
        output_[3] = -output_[3];
        if (output_[3] > 0) {
            const bool white = (period_[3] & 4) != 0;
            const uint16_t in = white ? ((lfsr_ ^ (lfsr_ >> 1)) & 1) : (lfsr_ & 1);
            lfsr_ = static_cast<uint16_t>((lfsr_ >> 1) | (in << 14));
        }
    }
    int v = 0;
    for (size_t ch = 0; ch < 4; ++ch) {
        const int out = ch == 3 ? ((lfsr_ & 1) ? 1 : -1) : output_[ch];
        v += out * kVolume.level[attenuation_[ch]];
    }
    sum_ += v;
    ++ticks_;
}

void Sn76489::run(int cycles) {
    cycles_ += cycles;
    const double tickRate = kClock / 16;
    while (cycles_ >= 16) {
        cycles_ -= 16;
        tick();
        phase_ += sampleRate_;
        if (phase_ >= tickRate) {
            phase_ -= tickRate;
            const int16_t s = static_cast<int16_t>(sum_ / ticks_);
            samples_.push_back(s);
            samples_.push_back(s);
            sum_ = 0;
            ticks_ = 0;
        }
    }
}

}  // namespace plumcv
