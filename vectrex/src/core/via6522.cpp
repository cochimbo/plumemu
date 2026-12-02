#include "via6522.h"

namespace plumvec {

void Via6522::reset() {
    ora_ = orb_ = ddra_ = ddrb_ = acr_ = pcr_ = ifr_ = ier_ = 0;
    sr_ = 0;
    srBits_ = 8;
    srCount_ = 0;
    srClock_ = srHalf_ = false;
    t1Count_ = t1Latch_ = t2Count_ = 0;
    t2Latch_ = 0;
    t1On_ = t1Int_ = t2On_ = t2Int_ = false;
    t1pb7_ = 0x80;
    ca2_ = cb2h_ = true;
    cb2s_ = false;
}

uint8_t Via6522::read(int reg, uint8_t portB5, bool psgReads, uint8_t psg) {
    switch (reg & 15) {
    case 0x0: {
        // Bit 5 is the comparator's (an input), bit 7 timer 1's when it drives it.
        if (acr_ & 0x80) return static_cast<uint8_t>((orb_ & 0x5F) | t1pb7_ | (portB5 & 0x20));
        return static_cast<uint8_t>((orb_ & 0xDF) | (portB5 & 0x20));
    }
    case 0x1:
        if ((pcr_ & 0x0E) == 0x08) ca2_ = false;  // handshake
        [[fallthrough]];
    case 0xF: return psgReads ? psg : ora_;
    case 0x2: return ddrb_;
    case 0x3: return ddra_;
    case 0x4:
        ifr_ &= static_cast<uint8_t>(~0x40);
        return static_cast<uint8_t>(t1Count_);
    case 0x5: return static_cast<uint8_t>(t1Count_ >> 8);
    case 0x6: return static_cast<uint8_t>(t1Latch_);
    case 0x7: return static_cast<uint8_t>(t1Latch_ >> 8);
    case 0x8:
        ifr_ &= static_cast<uint8_t>(~0x20);
        return static_cast<uint8_t>(t2Count_);
    case 0x9: return static_cast<uint8_t>(t2Count_ >> 8);
    case 0xA:
        ifr_ &= static_cast<uint8_t>(~0x04);
        if (acr_ & 0x1C) srBits_ = 0;
        return sr_;
    case 0xB: return acr_;
    case 0xC: return pcr_;
    case 0xD: return ifr();
    default: return static_cast<uint8_t>(ier_ | 0x80);
    }
}

void Via6522::write(int reg, uint8_t v) {
    switch (reg & 15) {
    case 0x0:
        orb_ = v;
        if ((pcr_ & 0xE0) == 0x80) cb2h_ = false;  // handshake
        break;
    case 0x1:
        if ((pcr_ & 0x0E) == 0x08) ca2_ = false;
        [[fallthrough]];
    case 0xF: ora_ = v; break;
    case 0x2: ddrb_ = v; break;
    case 0x3: ddra_ = v; break;
    case 0x4:
    case 0x6: t1Latch_ = static_cast<uint16_t>((t1Latch_ & 0xFF00) | v); break;
    case 0x5:
        t1Latch_ = static_cast<uint16_t>((t1Latch_ & 0x00FF) | v << 8);
        t1Count_ = t1Latch_;
        ifr_ &= static_cast<uint8_t>(~0x40);
        t1On_ = t1Int_ = true;
        t1pb7_ = 0;
        break;
    case 0x7:
        t1Latch_ = static_cast<uint16_t>((t1Latch_ & 0x00FF) | v << 8);
        ifr_ &= static_cast<uint8_t>(~0x40);
        break;
    case 0x8: t2Latch_ = v; break;
    case 0x9:
        t2Count_ = static_cast<uint16_t>(v << 8 | t2Latch_);
        ifr_ &= static_cast<uint8_t>(~0x20);
        t2On_ = t2Int_ = true;
        break;
    case 0xA:
        sr_ = v;
        ifr_ &= static_cast<uint8_t>(~0x04);
        if (acr_ & 0x1C) srBits_ = 0;
        srHalf_ = false;
        break;
    case 0xB: acr_ = v; break;
    case 0xC:
        pcr_ = v;
        ca2_ = (v & 0x0E) != 0x0C;
        cb2h_ = (v & 0xE0) != 0xC0;
        break;
    case 0xD: ifr_ &= static_cast<uint8_t>(~(v & 0x7F)); break;
    default:
        if (v & 0x80) ier_ |= v & 0x7F;
        else ier_ &= static_cast<uint8_t>(~(v & 0x7F));
        break;
    }
}

void Via6522::tick() {
    if (t1On_) {
        if (t1Count_-- == 0) {
            if (acr_ & 0x40) {  // free running: PB7 flips each time
                ifr_ |= 0x40;
                t1pb7_ ^= 0x80;
                t1Count_ = t1Latch_;
            } else if (t1Int_) {  // one shot
                ifr_ |= 0x40;
                t1pb7_ = 0x80;
                t1Int_ = false;
            }
        }
    }
    if (t2On_ && !(acr_ & 0x20)) {
        if (t2Count_-- == 0 && t2Int_) {
            ifr_ |= 0x20;
            t2Int_ = false;
        }
    }
    // The shift register's clock from timer 2's low latch (every other time it runs out).
    bool t2Shift = false;
    if (--srCount_ < 0) {
        srCount_ = t2Latch_;
        srClock_ = !srClock_;
        t2Shift = !srClock_;
    }
    if (srBits_ < 8) {
        bool shift = false, count = true;
        switch (acr_ & 0x1C) {
        case 0x10: shift = t2Shift, count = false; break;  // out, free running at timer 2's rate
        case 0x14: shift = t2Shift; break;                  // out at timer 2's rate
        case 0x18:  // out at the clock's rate: CB1 ticks at half of it, a bit each two cycles
            srHalf_ = !srHalf_;
            shift = !srHalf_;
            break;
        default: break;                                     // in, or under CB1: not used
        }
        if (shift) {
            cb2s_ = (sr_ & 0x80) != 0;
            sr_ = static_cast<uint8_t>(sr_ << 1 | (cb2s_ ? 1 : 0));
            if (count && ++srBits_ == 8) ifr_ |= 0x04;
        }
    }
    // CA2 and CB2's pulses last a cycle.
    if ((pcr_ & 0x0E) == 0x0A) ca2_ = true;
    if ((pcr_ & 0xE0) == 0xA0) cb2h_ = true;
}

}  // namespace plumvec
