// Atari's POKEY as some 7800 cartridges carry it: four sound channels, their polynomial
// noise, the 16-bit pairs and the high-pass filters, and RANDOM. Run at the processor's
// clock (1.79 MHz), one tick() each.
#pragma once

#include <cstdint>

namespace plumatari {

class Pokey {
public:
    void reset();
    void write(uint8_t reg, uint8_t value);
    uint8_t read(uint8_t reg) const;
    void tick();
    // The four channels' sum, 0-60.
    int output() const;
    // The channels whose counters ran out since the last call (bit 0 the first): the
    // 5200's timer interrupts (1, 2 and 4).
    uint8_t takeUnderflows() {
        const uint8_t u = underflows_;
        underflows_ = 0;
        return u;
    }
    // A channel's level, 0-15 (0 when silent): what sacar canciones reads.
    int channelVolume(int ch) const { return audc_[ch & 3] & 0x0F; }
    uint8_t audf(int ch) const { return audf_[ch & 3]; }
    uint8_t audc(int ch) const { return audc_[ch & 3]; }
    uint8_t audctl() const { return audctl_; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(audf_, audc_, audctl_, skctl_, counter_, out_, hp_, poly4_, poly5_, poly9_, poly17_, div64_, div15_);
    }

private:
    void reload(int ch);
    void underflow(int ch);
    void clockChannel(int ch);

    uint8_t audf_[4] = {}, audc_[4] = {};
    uint8_t audctl_ = 0, skctl_ = 0;
    int32_t counter_[4] = {};
    uint8_t out_[4] = {}, hp_[2] = {};
    uint8_t poly4_ = 0x0F, poly5_ = 0x1F;
    uint16_t poly9_ = 0x1FF;
    uint32_t poly17_ = 0x1FFFF;
    uint8_t div64_ = 0, div15_ = 0;
    uint8_t underflows_ = 0;  // not saved: taken every cycle
};

}  // namespace plumatari
