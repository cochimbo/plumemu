// General Instrument's AY-3-8910, the MSX's sound (some have Yamaha's YM2149, the same to
// the games): three square waves, a noise and an envelope, off half the Z80's clock, and
// two ports, which on the MSX read the joysticks (A) and pick which one (B).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace plummsx {

class Ay8910 {
public:
    void reset();
    void select(uint8_t r) { address_ = r & 15; }
    void write(uint8_t value);
    uint8_t read(uint8_t portA) const;
    uint8_t reg(int r) const { return regs_[static_cast<std::size_t>(r & 15)]; }
    // Advances by this many Z80 cycles; output() is the mix then, at full scale ±1 per channel.
    void run(int cycles);
    // The three channels' level now (0 .. 3 * 8000).
    int output() const { return out_; }

    template <class Ar>
    void state(Ar& ar) {
        ar(regs_, address_, toneCount_, toneOut_, noiseCount_, lfsr_, envCount_, envStep_, envHold_, envAttack_, cycles_, half_);
    }

private:
    void tick();

    std::array<uint8_t, 16> regs_{};
    uint8_t address_ = 0;
    std::array<int32_t, 3> toneCount_{};
    std::array<bool, 3> toneOut_{};
    int32_t noiseCount_ = 0;
    uint32_t lfsr_ = 1;
    int32_t envCount_ = 0;
    int32_t envStep_ = 0;  // 0..15 into the envelope's ramp
    bool envHold_ = false, envAttack_ = false;
    int32_t cycles_ = 0;
    bool half_ = false;  // the noise and the envelope run at half the tones' rate
    int out_ = 0;
};

}  // namespace plummsx
