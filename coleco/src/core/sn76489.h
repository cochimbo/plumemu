// Texas Instruments' SN76489AN, the ColecoVision's sound: three square waves and a noise,
// each with 16 steps of loudness, off the Z80's clock divided by 16. TI's own, which differs
// from Sega's copy (plumsg::Psg) in its noise: 15 bits, fed back from its two lowest.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace plumcv {

class Sn76489 {
public:
    static constexpr double kClock = 3579545.0;

    Sn76489() { reset(); }
    void reset();
    void write(uint8_t value);
    void setSampleRate(double hz) { sampleRate_ = hz; }
    // Advances by this many Z80 cycles, adding samples (left and right, the same) as they fall due.
    void run(int cycles);
    const std::vector<int16_t>& samples() const { return samples_; }
    void clearSamples() { samples_.clear(); }
    uint16_t period(int channel) const { return period_[static_cast<size_t>(channel & 3)]; }
    uint8_t attenuation(int channel) const { return attenuation_[static_cast<size_t>(channel & 3)]; }

    template <class Ar>
    void state(Ar& ar) {
        ar(period_, attenuation_, counter_, output_, lfsr_, latched_, cycles_, phase_, sum_, ticks_);
    }

private:
    void tick();

    std::array<uint16_t, 4> period_{};
    std::array<uint8_t, 4> attenuation_{};
    std::array<int32_t, 4> counter_{};
    std::array<int32_t, 4> output_{};
    uint16_t lfsr_ = 0x4000;
    int32_t latched_ = 0;
    int32_t cycles_ = 0;
    double phase_ = 0;
    int32_t sum_ = 0;
    int32_t ticks_ = 0;
    double sampleRate_ = 44100.0;
    std::vector<int16_t> samples_;
};

}  // namespace plumcv
