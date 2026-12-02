// The VSU, the Virtual Boy's sound: five channels that play waveforms of 32 steps of 6 bits
// (the fifth can also sweep or modulate its frequency) and a sixth of noise, each with its
// envelope, its volume for each ear and a length. Stereo, at the rate asked for.
#pragma once

#include <cstdint>
#include <vector>

namespace plumvb {

class Vsu {
public:
    static constexpr double kClockHz = 20000000.0;

    void reset();
    void write8(uint32_t address, uint8_t value);
    uint8_t read8(uint32_t address) const;
    // Runs by that many cycles of the processor, making the samples they cover.
    void run(int cycles);
    void setSampleRate(double hz) { sampleRate_ = hz; }
    const std::vector<int16_t>& samples() const { return samples_; }
    void clearSamples() { samples_.clear(); }
    // Whether a channel sounds now (the tests).
    bool playing(int ch) const { return ch_[ch].on; }
    int frequency(int ch) const { return ch_[ch].freq; }

    template <class Ar>
    void state(Ar& ar) {
        ar(wave_, mod_);
        for (Channel& c : ch_)
            ar(c.on, c.intReg, c.lrv, c.freq, c.base, c.ev0, c.ev1, c.ram, c.swp, c.lengthLeft, c.envelope, c.envCount, c.freqCount,
               c.pos, c.sweepCount, c.modPos, c.lfsr, c.noiseOut);
        ar(sum_[0], sum_[1], sumCycles_, phase_, sub_, dcIn_[0], dcIn_[1], dcOut_[0], dcOut_[1]);
    }

private:
    struct Channel {
        bool on = false;
        uint8_t intReg = 0, lrv = 0, ev0 = 0, ev1 = 0, ram = 0, swp = 0;
        int32_t freq = 0;
        int32_t base = 0;  // the frequency written (modulation adds to it)
        int32_t lengthLeft = 0;  // cycles until it stops (with SxINT's bit 5)
        int32_t envelope = 0, envCount = 0;
        int32_t freqCount = 0;
        int32_t pos = 0;
        int32_t sweepCount = 0, modPos = 0;
        uint32_t lfsr = 0x7FFF;
        bool noiseOut = false;
    };
    void restart(int n);
    void tick(int cycles);
    int sample(int n) const;

    uint8_t wave_[5][32] = {};
    int8_t mod_[32] = {};
    Channel ch_[6];
    int64_t sum_[2] = {};
    int64_t sumCycles_ = 0;
    double phase_ = 0;
    double dcIn_[2] = {}, dcOut_[2] = {};
    double sampleRate_ = 44100;
    int32_t sub_ = 0;  // cycles not yet run (they go 4 at a time)
    std::vector<int16_t> samples_;
};

}  // namespace plumvb
