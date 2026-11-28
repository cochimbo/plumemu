// The HuC6280's PSG: six channels, each playing a 32-step waveform of 5-bit samples (or
// samples written one by one, DDA), with a 12-bit period, 32 volume levels and a left
// and right balance; channels 5 and 6 can play noise instead, and channel 2 can bend
// channel 1's pitch (the LFO). At 0x1FE800-0x1FEBFF (mirrored every 16 bytes).
#pragma once

#include <cstdint>
#include <vector>

namespace plumpce {

class Psg {
public:
    static constexpr int kChannels = 6;
    // Master clocks per PSG clock (3.58 MHz).
    static constexpr int kClocks = 6;
    static constexpr double kClockHz = 21477272.0 / kClocks;

    struct Channel {
        uint16_t frequency = 0;  // 12 bits: PSG clocks per waveform step (0 is 4096)
        uint8_t control = 0;     // bit 7 on, bit 6 DDA, bits 0-4 the volume
        uint8_t balance = 0;     // left in the high nibble, right in the low
        uint8_t wave[32] = {};
        uint8_t waveIndex = 0;   // where the next written sample goes
        uint8_t playIndex = 0;   // the step being played
        uint8_t dda = 0;         // the DDA's sample
        uint8_t noise = 0;       // channels 5 and 6: bit 7 on, bits 0-4 the frequency
        int32_t counter = 0;     // PSG clocks to the next step
        int32_t noiseCounter = 0;
        uint32_t lfsr = 1;
        uint8_t noiseOut = 0;
    };

    struct State {
        Channel channel[kChannels];
        uint8_t select = 0;
        uint8_t balance = 0;      // the main balance, left and right nibbles
        uint8_t lfoFrequency = 0;
        uint8_t lfoControl = 0;   // bit 7 reset (channel 2 held), bits 0-1 the depth
        int32_t clockRemainder = 0;
    };

    template <class Ar>
    void serialize(Ar& ar) {
        for (Channel& c : st_.channel)
            ar(c.frequency, c.control, c.balance, c.wave, c.waveIndex, c.playIndex, c.dda, c.noise, c.counter,
               c.noiseCounter, c.lfsr, c.noiseOut);
        ar(st_.select, st_.balance, st_.lfoFrequency, st_.lfoControl, st_.clockRemainder);
        gainDirty_ = true;
    }

    void reset();
    void write(uint32_t address, uint8_t value);
    void setSampleRate(int hz);
    // Runs the PSG for `clocks` master clocks, adding stereo samples to the buffer.
    void run(int64_t clocks);
    // The samples so far (left, right, left...), and their removal.
    const std::vector<int16_t>& samples() const { return samples_; }
    std::vector<int16_t>& samples() { return samples_; }  // the CD's sound is mixed into them
    int sampleRate() const { return sampleRate_; }
    void clearSamples() { samples_.clear(); }
    // A channel's output now, 0 when it is off or silent (for the tests and the
    // instrument views): its sample, from -16 to 15, as the channel plays it.
    int channelSample(int ch) const;
    // A channel's gain (0 to 1) on the left or right, from its volume and both balances.
    double gain(int ch, bool right) const;

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    void clockChannels(int psgClocks);

    State st_;
    int sampleRate_ = 48000;
    double clocksPerSample_ = kClockHz / 48000.0;
    double sampleClock_ = 0;      // PSG clocks into the current output sample
    double accLeft_ = 0, accRight_ = 0;
    int accCount_ = 0;
    std::vector<int16_t> samples_;
    float gainTable_[kChannels][2] = {};
    bool gainDirty_ = true;
};

}  // namespace plumpce
