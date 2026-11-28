// The WonderSwan's sound: four channels, each playing a waveform of 32 4-bit samples kept in
// RAM, with an 11-bit frequency and a 4-bit volume on each side. Channel 2 can play 8-bit
// samples written to it instead (voice), channel 3 can sweep its frequency and channel 4
// can play noise. Its ports are 0x80-0x9F.
#pragma once

#include <cstdint>
#include <vector>

namespace plumws {

class Sound {
public:
    static constexpr int kChannels = 4;
    static constexpr double kClockHz = 3072000.0;
    // The channels' output is taken every 128 cycles (24 kHz), as the chip mixes it.
    static constexpr int kTickCycles = 128;

    struct State {
        uint8_t port[0x20] = {};   // 0x80-0x9F as written
        int32_t counter[kChannels] = {};
        uint8_t index[kChannels] = {};
        uint16_t lfsr = 0;
        int32_t sweepCounter = 0;  // cycles to the next sweep step
        int32_t tickCycles = 0;    // cycles into the current tick
        uint8_t noiseOut = 0;
    };

    template <class Ar>
    void serialize(Ar& ar) {
        ar(st_.port, st_.counter, st_.index, st_.lfsr, st_.sweepCounter, st_.tickCycles, st_.noiseOut);
    }

    // `ram` is the console's RAM, where the waveforms are (port 0x8F says where).
    explicit Sound(const uint8_t* ram) : ram_(ram) { reset(); }

    void reset();
    uint8_t read(uint8_t port) const;
    void write(uint8_t port, uint8_t value);
    void setSampleRate(int hz);
    // Runs the chip for `cycles` processor cycles, adding stereo samples to the buffer.
    void run(int64_t cycles);
    const std::vector<int16_t>& samples() const { return samples_; }
    void clearSamples() { samples_.clear(); }

    // A channel's sample now (0-15; channel 2's voice 0-255), 0 when it is off.
    int channelSample(int ch) const;
    // A channel's frequency (11 bits) and its volume on each side (0-15).
    int frequency(int ch) const { return (st_.port[ch * 2] | (st_.port[ch * 2 + 1] << 8)) & 0x7FF; }
    int volume(int ch, bool right) const { return right ? (st_.port[8 + ch] & 0x0F) : (st_.port[8 + ch] >> 4); }

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    void tick();
    bool on(int ch) const { return (st_.port[0x10] >> ch) & 1; }

    const uint8_t* ram_;
    State st_;
    int sampleRate_ = 48000;
    double ticksPerSample_ = (kClockHz / kTickCycles) / 48000.0;
    double sampleTicks_ = 0;
    double accLeft_ = 0, accRight_ = 0;
    int accCount_ = 0;
    double lastLeft_ = 0, lastRight_ = 0;
    // A filter taking off the 4-bit samples' constant part, as the console's capacitor does.
    double dcLeft_ = 0, dcRight_ = 0;
    std::vector<int16_t> samples_;
};

}  // namespace plumws
