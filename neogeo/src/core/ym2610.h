// The Neo Geo's sound chip, the Yamaha YM2610 (OPNB): four FM channels like the Mega
// Drive's YM2612, the SSG (three square waves and noise, an AY-3-8910), six ADPCM-A
// channels that play the cartridge's samples at 18.5 kHz and one ADPCM-B channel at any
// rate, with timers A and B that interrupt the Z80. The synthesis is Aaron Giles's ymfm
// (BSD-3), the same as the Mega Drive's; this class drives it from the console's clock,
// reads the samples from the cartridge's V ROMs and mixes it at the frontend's rate.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace plumneo {

class Ym2610 {
public:
    static constexpr double kClockHz = 8000000.0;  // the Neo Geo's 24 MHz / 3
    static constexpr int kClocksPerSample = 144;   // 55.5 kHz

    Ym2610();
    ~Ym2610();
    Ym2610(const Ym2610&) = delete;
    Ym2610& operator=(const Ym2610&) = delete;

    // The samples: ADPCM-A's ROM, and ADPCM-B's (empty: the same as ADPCM-A's, as most
    // cartridges have one set of V ROMs for both).
    void setSampleRoms(const std::vector<uint8_t>* a, const std::vector<uint8_t>* b) {
        romA_ = a;
        romB_ = b;
    }
    // The chip's IRQ output (the Z80's interrupt line).
    std::function<void(bool)> onIrq;
    // Every write to a register (port 0 or 1), at clockPosition(): for recording a VGM.
    std::function<void(int port, uint8_t reg, uint8_t value)> onWrite;

    void reset();
    // Brings the chip up to `clocks` of its own 8 MHz clock (a running count).
    void runUntil(uint64_t clocks);
    uint64_t clockPosition() const { return now_; }
    void setClockPosition(uint64_t c) { now_ = position_ = c; }
    // offset 0..3: address/data of port A and port B. Run the chip up to now first.
    void write(int offset, uint8_t value);
    uint8_t read(int offset);
    // The chip's registers as last written (0x000-0x0FF port A, 0x100-0x1FF port B).
    uint8_t reg(int index) const { return regs_[static_cast<size_t>(index & 0x1FF)]; }
    // Those and the addresses last latched, for savestates.
    template <class Ar>
    void serializeRegs(Ar& ar) {
        ar(regs_, address_);
    }

    // Mutes the FM channels in `mask` (bit 0 = the first of the four), the SSG with bit 4,
    // ADPCM-A with bit 5 and ADPCM-B with bit 6 (for listening to some alone).
    void setMuted(uint32_t mask) { muted_ = mask; }

    void setOutputRate(double hz) { outRate_ = hz; }
    // Interleaved left/right samples at the output rate, made since clearSamples().
    const std::vector<int16_t>& samples() const { return out_; }
    void clearSamples() { out_.clear(); }

    void saveState(std::vector<uint8_t>& out);
    bool loadState(const std::vector<uint8_t>& in);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    const std::vector<uint8_t>* romA_ = nullptr;
    const std::vector<uint8_t>* romB_ = nullptr;
    uint64_t position_ = 0;  // clocks already turned into samples
    uint64_t now_ = 0;
    uint32_t muted_ = 0;
    std::array<uint8_t, 0x200> regs_{};
    std::array<uint8_t, 2> address_{};
    double outRate_ = 44100.0;
    double phase_ = 0;  // where the next output sample falls, in chip samples after prev_
    int32_t prevL_ = 0, prevR_ = 0;
    std::vector<int16_t> out_;
    void produce(int32_t l, int32_t r);
};

}  // namespace plumneo
