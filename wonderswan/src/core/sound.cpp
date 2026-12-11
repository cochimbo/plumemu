// The four channels, their sweep and noise, and the mix.
#include "sound.h"

#include <algorithm>

namespace plumws {

namespace {

// The ports, from 0x80.
constexpr int kVolume = 0x08, kSweepAmount = 0x0C, kSweepTime = 0x0D, kNoise = 0x0E, kWaveBase = 0x0F;
constexpr int kControl = 0x10, kOutput = 0x11, kVoiceVolume = 0x14;
// The noise's feedback bit for each of its eight modes (port 0x8E bits 0-2).
constexpr int kNoiseTaps[8] = {14, 10, 13, 4, 8, 6, 9, 11};
constexpr int kSweepCycles = 8192;

}  // namespace

void Sound::reset() {
    st_ = State{};
    st_.sweepCounter = kSweepCycles;
    for (int ch = 0; ch < kChannels; ++ch) st_.counter[ch] = 2048;
    sampleTicks_ = 0;
    accLeft_ = accRight_ = 0;
    accCount_ = 0;
    dcLeft_ = dcRight_ = 0;
    lastLeft_ = lastRight_ = 0;
}

uint8_t Sound::read(uint8_t port) const {
    const int p = (port - 0x80) & 0x1F;
    if (p == 0x12) return static_cast<uint8_t>(st_.lfsr);
    if (p == 0x13) return static_cast<uint8_t>((st_.lfsr >> 8) & 0x7F);
    if (p == kOutput) return static_cast<uint8_t>((st_.port[p] & 0x0F) | 0x80);  // headphones in; 4-6 read 0
    return st_.port[p];
}

void Sound::write(uint8_t port, uint8_t value) {
    const int p = (port - 0x80) & 0x1F;
    if (p == kNoise && (value & 0x08)) {
        st_.lfsr = 0;
        value &= static_cast<uint8_t>(~0x08);
    }
    if (p == kSweepTime) st_.sweepCounter = kSweepCycles;
    st_.port[p] = value;
}

void Sound::setSampleRate(int hz) {
    sampleRate_ = hz > 0 ? hz : 48000;
    ticksPerSample_ = (kClockHz / kTickCycles) / sampleRate_;
}

int Sound::channelSample(int ch) const {
    if (!on(ch)) return 0;
    if (ch == 1 && (st_.port[kControl] & 0x20)) return st_.port[kVolume + 1];
    if (ch == 3 && (st_.port[kControl] & 0x80)) return st_.noiseOut ? 15 : 0;
    const uint32_t wave = (static_cast<uint32_t>(st_.port[kWaveBase]) << 6) + static_cast<uint32_t>(ch * 16);
    const uint8_t b = ram_[(wave + (st_.index[ch] >> 1)) & 0xFFFF];
    return (st_.index[ch] & 1) ? (b >> 4) : (b & 0x0F);
}

void Sound::tick() {
    // The channels' counters: a step of the waveform every 2048 - frequency cycles.
    for (int ch = 0; ch < kChannels; ++ch) {
        const int period = 2048 - frequency(ch);
        st_.counter[ch] -= kTickCycles;
        while (st_.counter[ch] <= 0) {
            st_.counter[ch] += period;
            st_.index[ch] = static_cast<uint8_t>((st_.index[ch] + 1) & 31);
            if (ch == 3 && (st_.port[kControl] & 0x80) && (st_.port[kNoise] & 0x10)) {
                const int tap = kNoiseTaps[st_.port[kNoise] & 7];
                const int bit = ((st_.lfsr >> 7) ^ (st_.lfsr >> tap) ^ 1) & 1;
                st_.lfsr = static_cast<uint16_t>(((st_.lfsr << 1) | bit) & 0x7FFF);
                st_.noiseOut = static_cast<uint8_t>(bit);
            }
        }
    }
    // Channel 3's sweep: its amount added every (time + 1) * 8192 cycles.
    if ((st_.port[kControl] & 0x40) && st_.port[kSweepTime]) {
        st_.sweepCounter -= kTickCycles;
        if (st_.sweepCounter <= 0) {
            st_.sweepCounter += kSweepCycles * (st_.port[kSweepTime] + 1);
            const int f = (frequency(2) + static_cast<int8_t>(st_.port[kSweepAmount])) & 0x7FF;
            st_.port[4] = static_cast<uint8_t>(f);
            st_.port[5] = static_cast<uint8_t>(f >> 8);
        }
    }
    // The mix: each channel's sample times its volume on each side (10 bits in all).
    int left = 0, right = 0;
    for (int ch = 0; ch < kChannels; ++ch) {
        if (!on(ch)) continue;
        if (ch == 1 && (st_.port[kControl] & 0x20)) {
            const int v = st_.port[kVolume + 1], vv = st_.port[kVoiceVolume];
            left += (vv & 0x08) ? v : (vv & 0x04) ? v >> 1 : 0;
            right += (vv & 0x02) ? v : (vv & 0x01) ? v >> 1 : 0;
            continue;
        }
        const int s = channelSample(ch);
        left += s * volume(ch, false);
        right += s * volume(ch, true);
    }
    accLeft_ += left;
    accRight_ += right;
    ++accCount_;
    sampleTicks_ += 1;
    while (sampleTicks_ >= ticksPerSample_) {
        sampleTicks_ -= ticksPerSample_;
        // At 48 kHz a tick makes two samples: the second is the same as the first.
        if (accCount_) {
            lastLeft_ = accLeft_ / accCount_;
            lastRight_ = accRight_ / accCount_;
        }
        const double l = lastLeft_, r = lastRight_;
        accLeft_ = accRight_ = 0;
        accCount_ = 0;
        dcLeft_ += (l - dcLeft_) * 0.002;
        dcRight_ += (r - dcRight_) * 0.002;
        auto out = [](double v) { return static_cast<int16_t>(std::clamp(v * 32.0, -32768.0, 32767.0)); };
        samples_.push_back(out(l - dcLeft_));
        samples_.push_back(out(r - dcRight_));
    }
}

void Sound::run(int64_t cycles) {
    st_.tickCycles += static_cast<int32_t>(cycles);
    while (st_.tickCycles >= kTickCycles) {
        st_.tickCycles -= kTickCycles;
        tick();
    }
}

}  // namespace plumws
