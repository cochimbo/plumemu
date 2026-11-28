#include "psg.h"

#include <algorithm>
#include <cmath>

namespace plumpce {

namespace {

// The attenuation in decibels of a volume (5 bits, 1.5 dB a step) and a balance nibble
// (3 dB a step), 0 being silence.
double volumeDb(int v) { return (31 - v) * 1.5; }
double balanceDb(int v) { return (15 - v) * 3.0; }

}  // namespace

void Psg::reset() {
    st_ = State{};
    for (Channel& c : st_.channel) c.lfsr = 1;
    gainDirty_ = true;
}

void Psg::setSampleRate(int hz) {
    sampleRate_ = std::max(8000, hz);
    clocksPerSample_ = kClockHz / sampleRate_;
}

void Psg::write(uint32_t address, uint8_t value) {
    Channel& c = st_.channel[st_.select < kChannels ? st_.select : 0];
    const bool valid = st_.select < kChannels;
    switch (address & 0x0F) {
        case 0: st_.select = value & 7; break;
        case 1: st_.balance = value; gainDirty_ = true; break;
        case 2: if (valid) c.frequency = static_cast<uint16_t>((c.frequency & 0xF00) | value); break;
        case 3: if (valid) c.frequency = static_cast<uint16_t>((c.frequency & 0x0FF) | ((value & 0x0F) << 8)); break;
        case 4:
            if (!valid) break;
            // DDA on with the channel off rewinds the waveform's write position.
            if ((value & 0xC0) == 0x40) c.waveIndex = 0;
            c.control = value;
            gainDirty_ = true;
            break;
        case 5: if (valid) { c.balance = value; gainDirty_ = true; } break;
        case 6:
            if (!valid) break;
            if (c.control & 0x40) {
                c.dda = value & 0x1F;
            } else if (!(c.control & 0x80)) {
                c.wave[c.waveIndex] = value & 0x1F;
                c.waveIndex = (c.waveIndex + 1) & 31;
            }
            break;
        case 7: if (valid) c.noise = value; break;
        case 8: st_.lfoFrequency = value; break;
        case 9:
            st_.lfoControl = value;
            if (value & 0x80) st_.channel[1].playIndex = 0;
            break;
        default: break;
    }
}

double Psg::gain(int ch, bool right) const {
    const Channel& c = st_.channel[ch];
    if (!(c.control & 0x80)) return 0;
    const int v = c.control & 0x1F;
    const int b = right ? (c.balance & 0x0F) : (c.balance >> 4);
    const int m = right ? (st_.balance & 0x0F) : (st_.balance >> 4);
    if (!v || !b || !m) return 0;
    return std::pow(10.0, -(volumeDb(v) + balanceDb(b) + balanceDb(m)) / 20.0);
}

int Psg::channelSample(int ch) const {
    const Channel& c = st_.channel[ch];
    if (!(c.control & 0x80)) return 0;
    // Channel 2 is the LFO's while it bends channel 1: not heard itself.
    if (ch == 1 && (st_.lfoControl & 3)) return 0;
    if (c.control & 0x40) return c.dda - 16;
    if (ch >= 4 && (c.noise & 0x80)) return c.noiseOut ? 15 : -16;
    return c.wave[c.playIndex] - 16;
}

void Psg::clockChannels(int psgClocks) {
    const int lfoDepth = st_.lfoControl & 3;
    for (int ch = 0; ch < kChannels; ++ch) {
        Channel& c = st_.channel[ch];
        if (ch >= 4 && (c.noise & 0x80)) {
            const int period = std::max(1, (0x1F - (c.noise & 0x1F))) * 64;
            c.noiseCounter -= psgClocks;
            while (c.noiseCounter <= 0) {
                c.noiseCounter += period;
                // The 18-bit LFSR's taps (0, 1, 11, 12, 17).
                const uint32_t bit = ((c.lfsr >> 0) ^ (c.lfsr >> 1) ^ (c.lfsr >> 11) ^ (c.lfsr >> 12) ^ (c.lfsr >> 17)) & 1;
                c.lfsr = (c.lfsr >> 1) | (bit << 17);
                c.noiseOut = c.lfsr & 1;
            }
            continue;
        }
        if (!(c.control & 0x80) || (c.control & 0x40)) continue;
        if (ch == 1 && (st_.lfoControl & 0x80)) continue;  // the LFO held at its reset
        int period = c.frequency ? c.frequency : 0x1000;
        if (ch == 1 && lfoDepth) period *= std::max(1, static_cast<int>(st_.lfoFrequency));
        if (ch == 0 && lfoDepth && (st_.channel[1].control & 0x80)) {
            const Channel& lfo = st_.channel[1];
            const int bend = (lfo.wave[lfo.playIndex] - 16) << ((lfoDepth - 1) * 2);
            period = std::clamp(period + bend, 1, 0x1000);
        }
        if (period < 8) continue;  // too short to step: a level, held where it is
        c.counter -= psgClocks;
        while (c.counter <= 0) {
            c.counter += period;
            c.playIndex = (c.playIndex + 1) & 31;
        }
    }
}

void Psg::run(int64_t clocks) {
    if (gainDirty_) {
        for (int ch = 0; ch < kChannels; ++ch) {
            gainTable_[ch][0] = static_cast<float>(gain(ch, false));
            gainTable_[ch][1] = static_cast<float>(gain(ch, true));
        }
        gainDirty_ = false;
    }
    int64_t total = clocks + st_.clockRemainder;
    const int64_t psgClocks = total / kClocks;
    st_.clockRemainder = static_cast<int32_t>(total % kClocks);
    // In steps of a few PSG clocks, averaging into the output samples.
    constexpr int kStep = 8;
    for (int64_t done = 0; done < psgClocks;) {
        const int n = static_cast<int>(std::min<int64_t>(kStep, psgClocks - done));
        clockChannels(n);
        done += n;
        double l = 0, r = 0;
        for (int ch = 0; ch < kChannels; ++ch) {
            const int s = channelSample(ch);
            if (!s) continue;
            l += s * gainTable_[ch][0];
            r += s * gainTable_[ch][1];
        }
        accLeft_ += l * n;
        accRight_ += r * n;
        accCount_ += n;
        sampleClock_ += n;
        if (sampleClock_ >= clocksPerSample_) {
            sampleClock_ -= clocksPerSample_;
            // Six channels at full volume reach 6 * 16: scaled to most of 16 bits.
            const double scale = 32767.0 / (6 * 16);
            auto out = [&](double v) {
                return static_cast<int16_t>(std::clamp(v / accCount_ * scale, -32768.0, 32767.0));
            };
            samples_.push_back(out(accLeft_));
            samples_.push_back(out(accRight_));
            accLeft_ = accRight_ = 0;
            accCount_ = 0;
        }
    }
}

}  // namespace plumpce
