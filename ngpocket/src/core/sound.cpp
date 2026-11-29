// The T6W28 and the DACs.
#include "sound.h"

#include <algorithm>
#include <cmath>

namespace plumngp {

void Sound::reset() {
    st_ = State{};
    // Each step of attenuation is 2 dB.
    for (int level = 0; level < 15; ++level) volume_[level] = std::pow(2.0, level * -2.0 / 6.0);
    volume_[15] = 0;
}

void Sound::writeLeft(uint8_t value) {
    // The tones' pitches and the left volumes.
    if (value & 0x80) {
        st_.latchVolume = (value & 0x10) != 0;
        st_.latchChannel = (value >> 5) & 3;
        if (st_.latchVolume) {
            Tone& t = st_.latchChannel == 3 ? st_.noise : st_.tone[st_.latchChannel];
            t.left = value & 0x0F;
        } else if (st_.latchChannel < 3) {
            Tone& t = st_.tone[st_.latchChannel];
            t.pitch = static_cast<uint16_t>((t.pitch & 0x3F0) | (value & 0x0F));
        }
    } else if (!st_.latchVolume && st_.latchChannel < 3) {
        Tone& t = st_.tone[st_.latchChannel];
        t.pitch = static_cast<uint16_t>((t.pitch & 0x00F) | (value & 0x3F) << 4);
    }
}

void Sound::writeRight(uint8_t value) {
    // The right volumes, the noise's pitch (on channel 2's latch) and its control.
    if (value & 0x80) {
        st_.latchVolume = (value & 0x10) != 0;
        st_.latchChannel = (value >> 5) & 3;
        if (st_.latchVolume) {
            Tone& t = st_.latchChannel == 3 ? st_.noise : st_.tone[st_.latchChannel];
            t.right = value & 0x0F;
        } else if (st_.latchChannel == 2) {
            st_.noise.pitch = static_cast<uint16_t>((st_.noise.pitch & 0x3F0) | (value & 0x0F));
        } else if (st_.latchChannel == 3) {
            st_.rate = value & 3;
            st_.white = (value & 0x04) != 0;
            st_.lfsr = 0x4000;
        }
    } else if (!st_.latchVolume && st_.latchChannel == 2) {
        st_.noise.pitch = static_cast<uint16_t>((st_.noise.pitch & 0x00F) | (value & 0x3F) << 4);
    }
}

void Sound::setSampleRate(int hz) {
    sampleRate_ = hz > 0 ? hz : 48000;
    ticksPerSample_ = (kClockHz / kTickClocks) / sampleRate_;
}

void Sound::tick() {
    for (Tone& t : st_.tone) {
        if (t.counter-- == 0) {
            t.counter = t.pitch;
            t.output ^= 1;
        }
    }
    Tone& n = st_.noise;
    if (n.counter-- == 0) {
        static constexpr uint16_t kRates[3] = {0x10, 0x20, 0x40};
        n.counter = st_.rate == 3 ? n.pitch : kRates[st_.rate];
        st_.flip = !st_.flip;
        if (st_.flip) {
            n.output = !(st_.lfsr & 1);
            const int bit = (st_.lfsr ^ ((st_.lfsr >> 2) & (st_.white ? 1 : 0))) & 1;
            st_.lfsr = static_cast<uint16_t>(bit << 14 | st_.lfsr >> 1);
        }
    }
    double left = 0, right = 0;
    if (st_.enabled) {
        for (const Tone* t : {&st_.tone[0], &st_.tone[1], &st_.tone[2], &st_.noise}) {
            if (!t->output) continue;
            left += volume_[t->left];
            right += volume_[t->right];
        }
        left /= 4;
        right /= 4;
    }
    left += (st_.dacLeft - 0x80) / 256.0;
    right += (st_.dacRight - 0x80) / 256.0;
    accLeft_ += left;
    accRight_ += right;
    ++accCount_;
    sampleTicks_ += 1;
    while (sampleTicks_ >= ticksPerSample_) {
        sampleTicks_ -= ticksPerSample_;
        double l = 0, r = 0;
        if (accCount_) l = accLeft_ / accCount_, r = accRight_ / accCount_;
        accLeft_ = accRight_ = 0;
        accCount_ = 0;
        // Off the constant part, as the console's capacitor does.
        dcLeft_ += (l - dcLeft_) * 0.002;
        dcRight_ += (r - dcRight_) * 0.002;
        auto out = [](double v) { return static_cast<int16_t>(std::clamp(v * 20000.0, -32768.0, 32767.0)); };
        samples_.push_back(out(l - dcLeft_));
        samples_.push_back(out(r - dcRight_));
    }
}

void Sound::run(int64_t clocks) {
    st_.tickClocks += static_cast<int32_t>(clocks);
    while (st_.tickClocks >= kTickClocks) {
        st_.tickClocks -= kTickClocks;
        tick();
    }
}

}  // namespace plumngp
