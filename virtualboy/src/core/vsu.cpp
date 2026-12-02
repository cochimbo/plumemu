// The VSU's registers and channels.
#include "vsu.h"

#include <algorithm>
#include <cstring>

namespace plumvb {

namespace {
// Its clocks, in cycles of the 20 MHz processor.
constexpr int32_t kLengthUnit = 76800;     // 3.84 ms
constexpr int32_t kEnvelopeUnit = 307200;  // 15.36 ms
constexpr int32_t kSweepFast = 19200, kSweepSlow = 153600;  // 0.96 ms and 7.68 ms
// The noise's taps, by SxEV1's bits 4-6.
constexpr int kTaps[8] = {14, 10, 13, 4, 8, 6, 9, 11};
}  // namespace

void Vsu::reset() {
    std::memset(wave_, 0, sizeof wave_);
    std::memset(mod_, 0, sizeof mod_);
    for (Channel& c : ch_) c = Channel{};
    sum_[0] = sum_[1] = 0;
    sumCycles_ = 0;
    phase_ = 0;
    sub_ = 0;
    dcIn_[0] = dcIn_[1] = dcOut_[0] = dcOut_[1] = 0;
    samples_.clear();
}

void Vsu::restart(int n) {
    Channel& c = ch_[n];
    c.on = true;
    c.lengthLeft = ((c.intReg & 31) + 1) * kLengthUnit;
    c.envelope = c.ev0 >> 4;
    c.envCount = ((c.ev0 & 7) + 1) * kEnvelopeUnit;
    c.freq = c.base;
    c.freqCount = n == 5 ? (2048 - c.freq) * 10 : 2048 - c.freq;
    c.pos = 0;
    c.modPos = 0;
    c.sweepCount = ((c.swp >> 4) & 7) * ((c.swp & 0x80) ? kSweepSlow : kSweepFast);
    c.lfsr = 0x7FFF;
    c.noiseOut = false;
}

uint8_t Vsu::read8(uint32_t) const { return 0; }

void Vsu::write8(uint32_t a, uint8_t v) {
    a &= 0x7FF;
    if (a < 0x280) {
        wave_[a >> 7][(a >> 2) & 31] = v & 0x3F;
        return;
    }
    if (a < 0x300) {
        mod_[(a >> 2) & 31] = static_cast<int8_t>(v);
        return;
    }
    if (a < 0x400) return;
    if (a >= 0x580) {  // SSTOP
        if ((a & 0x7FC) == 0x580 && (v & 1))
            for (Channel& c : ch_) c.on = false;
        return;
    }
    const int n = static_cast<int>((a - 0x400) >> 6);
    Channel& c = ch_[n];
    switch ((a >> 2) & 15) {
    case 0:
        c.intReg = v;
        if (v & 0x80) restart(n);
        else c.on = false;
        break;
    case 1: c.lrv = v; break;
    case 2: c.base = (c.base & 0x700) | v, c.freq = c.base; break;
    case 3: c.base = (c.base & 0xFF) | (v & 7) << 8, c.freq = c.base; break;
    case 4: c.ev0 = v; break;
    case 5: c.ev1 = v; break;
    case 6: c.ram = v & 7; break;
    case 7: if (n == 4) c.swp = v; break;
    default: break;
    }
}

void Vsu::tick(int cycles) {
    const int ticks = cycles / 4;
    for (int n = 0; n < 6; ++n) {
        Channel& c = ch_[n];
        if (!c.on) continue;
        if (n < 5) {
            const int32_t period = std::max(1, 2048 - c.freq);
            c.freqCount -= ticks;
            while (c.freqCount <= 0) {
                c.freqCount += period;
                c.pos = (c.pos + 1) & 31;
            }
        } else {
            const int32_t period = std::max(1, 2048 - c.freq) * 10;
            c.freqCount -= ticks;
            const int tap = kTaps[(c.ev1 >> 4) & 7];
            while (c.freqCount <= 0) {
                c.freqCount += period;
                const uint32_t fb = ((c.lfsr >> 7) ^ (c.lfsr >> tap)) & 1;
                c.lfsr = ((c.lfsr << 1) & 0x7FFF) | fb;
                c.noiseOut = (c.lfsr & 1) != 0;
            }
        }
        if (c.intReg & 0x20) {
            c.lengthLeft -= cycles;
            if (c.lengthLeft <= 0) {
                c.on = false;
                continue;
            }
        }
        if (c.ev1 & 1) {
            c.envCount -= cycles;
            while (c.envCount <= 0) {
                c.envCount += ((c.ev0 & 7) + 1) * kEnvelopeUnit;
                if (c.ev0 & 8) {
                    if (c.envelope < 15) ++c.envelope;
                    else if (c.ev1 & 2) c.envelope = c.ev0 >> 4;
                } else {
                    if (c.envelope > 0) --c.envelope;
                    else if (c.ev1 & 2) c.envelope = c.ev0 >> 4;
                }
            }
        }
        if (n == 4 && (c.ev1 & 0x40) && ((c.swp >> 4) & 7)) {
            c.sweepCount -= cycles;
            while (c.sweepCount <= 0 && c.on) {
                c.sweepCount += ((c.swp >> 4) & 7) * ((c.swp & 0x80) ? kSweepSlow : kSweepFast);
                if (c.ev1 & 0x10) {  // modulation: the table's steps added to the frequency written
                    if (c.modPos >= 32) {
                        if (!(c.ev1 & 0x20)) break;
                        c.modPos = 0;
                    }
                    c.freq = std::clamp(c.base + mod_[c.modPos++], 0, 2047);
                } else {  // sweep: up or down by a part of itself
                    const int32_t d = c.freq >> (c.swp & 7);
                    c.freq += (c.swp & 8) ? d : -d;
                    if (c.freq > 2047 || c.freq < 0) {
                        c.on = false;
                        c.freq = std::clamp(c.freq, 0, 2047);
                    }
                }
            }
        }
    }
}

int Vsu::sample(int n) const {
    const Channel& c = ch_[n];
    if (n == 5) return c.noiseOut ? 63 : 0;
    return c.ram < 5 ? wave_[c.ram][c.pos] : 0;
}

void Vsu::run(int cycles) {
    sub_ += cycles;
    while (sub_ >= 4) {
        const int chunk = std::min<int>(sub_ & ~3, 160);
        sub_ -= chunk;
        tick(chunk);
        int out[2] = {0, 0};
        for (int n = 0; n < 6; ++n) {
            const Channel& c = ch_[n];
            if (!c.on) continue;
            const int s = sample(n);
            for (int ear = 0; ear < 2; ++ear) {
                const int vol = ear == 0 ? c.lrv >> 4 : c.lrv & 15;
                const int lv = vol * c.envelope;
                const int amp = lv ? (lv >> 3) + 1 : 0;
                out[ear] += s * amp;
            }
        }
        sum_[0] += static_cast<int64_t>(out[0]) * chunk;
        sum_[1] += static_cast<int64_t>(out[1]) * chunk;
        sumCycles_ += chunk;
        phase_ += chunk * sampleRate_;
        if (phase_ < kClockHz) continue;
        phase_ -= kClockHz;
        for (int ear = 0; ear < 2; ++ear) {
            const double x = static_cast<double>(sum_[ear]) / static_cast<double>(sumCycles_) * 2.0;
            // The waves are all above 0: what stays put is taken away.
            dcOut_[ear] = x - dcIn_[ear] + 0.995 * dcOut_[ear];
            dcIn_[ear] = x;
            const double y = std::clamp(dcOut_[ear], -32767.0, 32767.0);
            samples_.push_back(static_cast<int16_t>(y));
            sum_[ear] = 0;
        }
        sumCycles_ = 0;
    }
}

}  // namespace plumvb
