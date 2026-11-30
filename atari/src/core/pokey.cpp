#include "pokey.h"

namespace plumatari {

void Pokey::reset() { *this = Pokey{}; }

void Pokey::write(uint8_t reg, uint8_t v) {
    switch (reg & 0x0F) {
        case 0: case 2: case 4: case 6: audf_[(reg & 0x0F) >> 1] = v; break;
        case 1: case 3: case 5: case 7: audc_[(reg & 0x0F) >> 1] = v; break;
        case 8: audctl_ = v; break;
        case 9:  // STIMER: the counters start again
            for (int c = 0; c < 4; ++c) reload(c);
            break;
        case 0x0F: skctl_ = v; break;
        default: break;
    }
}

uint8_t Pokey::read(uint8_t reg) const {
    if ((reg & 0x0F) == 0x0A) return static_cast<uint8_t>((audctl_ & 0x80) ? poly9_ : poly17_ >> 9);  // RANDOM
    return 0xFF;
}

// A channel's period in its own clock: AUDF + 1, more when it runs at 1.79 MHz (the
// counter's own delay), a pair's two registers as one.
void Pokey::reload(int ch) {
    ch &= 3;
    const bool fast = (ch == 0 && (audctl_ & 0x40)) || (ch == 2 && (audctl_ & 0x20));
    const bool joined = (ch == 1 && (audctl_ & 0x10)) || (ch == 3 && (audctl_ & 0x08));
    if (joined) {
        const bool lowFast = (ch == 1 && (audctl_ & 0x40)) || (ch == 3 && (audctl_ & 0x20));
        counter_[ch] = (audf_[ch & 2] | audf_[ch] << 8) + (lowFast ? 7 : 1);
    } else {
        counter_[ch] = audf_[ch] + (fast ? 4 : 1);
    }
}

void Pokey::underflow(int ch) {
    reload(ch);
    underflows_ |= static_cast<uint8_t>(1 << ch);
    const uint8_t c = audc_[ch];
    if ((c & 0x80) || (poly5_ & 1)) {
        if (c & 0x20) out_[ch] ^= 1;
        else if (c & 0x40) out_[ch] = poly4_ & 1;
        else out_[ch] = static_cast<uint8_t>(((audctl_ & 0x80) ? poly9_ : poly17_) & 1);
    }
    // The high-pass filters: channel 1's output against a latch the third clocks, the
    // second's against one the fourth clocks.
    if (ch == 2) hp_[0] = out_[0];
    if (ch == 3) hp_[1] = out_[1];
}

void Pokey::clockChannel(int ch) {
    if (--counter_[ch] <= 0) underflow(ch);
}

void Pokey::tick() {
    // The polynomial counters, one step a clock.
    poly4_ = static_cast<uint8_t>(((poly4_ << 1) | (((poly4_ >> 3) ^ (poly4_ >> 2)) & 1)) & 0x0F);
    poly5_ = static_cast<uint8_t>(((poly5_ << 1) | (((poly5_ >> 4) ^ (poly5_ >> 2)) & 1)) & 0x1F);
    poly9_ = static_cast<uint16_t>(((poly9_ << 1) | (((poly9_ >> 8) ^ (poly9_ >> 4)) & 1)) & 0x1FF);
    poly17_ = ((poly17_ << 1) | (((poly17_ >> 16) ^ (poly17_ >> 13)) & 1)) & 0x1FFFF;
    // The base clock: 64 kHz (every 28) or 15 kHz (every 114).
    bool base = false;
    if (++div64_ >= 28) div64_ = 0, base = !(audctl_ & 0x01);
    if (++div15_ >= 114) div15_ = 0, base = base || (audctl_ & 0x01);
    const bool join12 = audctl_ & 0x10, join34 = audctl_ & 0x08;
    // Channels 1 and 3 at 1.79 MHz or the base clock; 2 and 4 at the base clock or, joined,
    // as the high halves of 16-bit counters (the low halves then make no sound).
    if ((audctl_ & 0x40) || base) {
        if (join12) clockChannel(1);
        else clockChannel(0);
    }
    if (!join12 && base) clockChannel(1);
    if ((audctl_ & 0x20) || base) {
        if (join34) clockChannel(3);
        else clockChannel(2);
    }
    if (!join34 && base) clockChannel(3);
}

int Pokey::output() const {
    int sum = 0;
    for (int ch = 0; ch < 4; ++ch) {
        const uint8_t c = audc_[ch];
        const int volume = c & 0x0F;
        if ((ch == 0 && (audctl_ & 0x10)) || (ch == 2 && (audctl_ & 0x08))) continue;
        if (c & 0x10) {
            sum += volume;  // volume only
            continue;
        }
        uint8_t o = out_[ch];
        if (ch == 0 && (audctl_ & 0x04)) o ^= hp_[0];
        if (ch == 1 && (audctl_ & 0x02)) o ^= hp_[1];
        if (o) sum += volume;
    }
    return sum;
}

}  // namespace plumatari
