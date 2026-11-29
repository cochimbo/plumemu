// The Neo Geo Pocket's sound: a T6W28, Toshiba's SN76489 with a volume for each side (three
// square waves and a noise; the Z80 writes the left port at 0x4001 and the right one at
// 0x4000), and two 8-bit DACs the processors write directly. The chip runs at 192 kHz, a
// step every 32 clocks of the 6.144 MHz clock.
#pragma once

#include <cstdint>
#include <vector>

namespace plumngp {

class Sound {
public:
    static constexpr double kClockHz = 6144000.0;
    static constexpr int kTickClocks = 32;

    struct Tone {
        uint16_t counter = 0, pitch = 0;
        uint8_t output = 0;
        uint8_t left = 15, right = 15;  // attenuation, 15 silent
    };
    struct State {
        Tone tone[3];
        Tone noise;
        uint8_t rate = 0;
        bool white = false, flip = false;
        uint16_t lfsr = 0x4000;
        bool latchVolume = false;
        uint8_t latchChannel = 0;
        bool enabled = false;  // 0xB8: 0x55 on, 0xAA off
        uint8_t dacLeft = 0x80, dacRight = 0x80;
        int32_t tickClocks = 0;
    };

    template <class Ar>
    void serialize(Ar& ar) {
        for (Tone* t : {&st_.tone[0], &st_.tone[1], &st_.tone[2], &st_.noise}) ar(t->counter, t->pitch, t->output, t->left, t->right);
        ar(st_.rate, st_.white, st_.flip, st_.lfsr, st_.latchVolume, st_.latchChannel, st_.enabled, st_.dacLeft, st_.dacRight,
           st_.tickClocks);
    }

    Sound() { reset(); }
    void reset();
    void writeLeft(uint8_t value);
    void writeRight(uint8_t value);
    void setEnabled(bool on) { st_.enabled = on; }
    bool enabled() const { return st_.enabled; }
    void writeDacLeft(uint8_t v) { st_.dacLeft = v; }
    void writeDacRight(uint8_t v) { st_.dacRight = v; }

    void setSampleRate(int hz);
    // Runs the chip for `clocks` of the 6.144 MHz clock, adding stereo samples.
    void run(int64_t clocks);
    const std::vector<int16_t>& samples() const { return samples_; }
    void clearSamples() { samples_.clear(); }

    const State& state() const { return st_; }

private:
    void tick();

    State st_;
    double volume_[16] = {};
    int sampleRate_ = 48000;
    double ticksPerSample_ = (kClockHz / kTickClocks) / 48000.0;
    double sampleTicks_ = 0;
    double accLeft_ = 0, accRight_ = 0;
    int accCount_ = 0;
    double dcLeft_ = 0, dcRight_ = 0;
    std::vector<int16_t> samples_;
};

}  // namespace plumngp
