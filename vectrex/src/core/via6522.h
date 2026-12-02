// The 6522 VIA, the Vectrex's go-between: port A drives the DAC (the beam's position and
// brightness, and the sound chip's bus), port B picks what the DAC goes to (its bits 0-2),
// talks to the AY-3-8912 (3 and 4) and reads the joysticks' comparator (5); timer 1 drives
// PB7, the integrators' /RAMP, timer 2 times the frames, the shift register drives CB2, the
// beam's /BLANK (lines and dots are shifted out of it), and CA2 is /ZERO, which pulls the beam
// back to the centre. One cycle at a time (1.5 MHz), as vecx does it.
#pragma once

#include <cstdint>

namespace plumvec {

class Via6522 {
public:
    void reset();
    // A register (0-15). portB5 is the comparator's bit; psg what the sound chip puts on
    // port A when it is read through it.
    uint8_t read(int reg, uint8_t portB5, bool psgReads, uint8_t psg);
    void write(int reg, uint8_t value);
    void tick();
    bool irq() const { return (ifr_ & ier_ & 0x7F) != 0; }

    uint8_t ora() const { return ora_; }
    uint8_t orb() const { return orb_; }
    // The integrators run (PB7 low, from timer 1 or the port).
    bool ramp() const { return (acr_ & 0x80) ? t1pb7_ == 0 : (orb_ & 0x80) == 0; }
    // CA2 low: the beam goes back to the centre.
    bool zero() const { return !ca2_; }
    // CB2 high: the beam lights (from the shift register or the PCR).
    bool beam() const { return (acr_ & 0x10) ? cb2s_ : cb2h_; }
    uint8_t ifr() const { return static_cast<uint8_t>(ifr_ | (irq() ? 0x80 : 0)); }

    template <class Ar>
    void state(Ar& ar) {
        ar(ora_, orb_, ddra_, ddrb_, acr_, pcr_, ifr_, ier_, sr_, srBits_, srCount_, srClock_, t1Count_, t1Latch_,
           t2Count_, t2Latch_, t1On_, t1Int_, t2On_, t2Int_, t1pb7_, ca2_, cb2h_, cb2s_, srHalf_);
    }

private:
    uint8_t ora_ = 0, orb_ = 0, ddra_ = 0, ddrb_ = 0, acr_ = 0, pcr_ = 0, ifr_ = 0, ier_ = 0;
    uint8_t sr_ = 0;
    int32_t srBits_ = 0;    // bits shifted so far (8: done)
    int32_t srCount_ = 0;   // timer 2's low byte, counting the shifts under its control
    bool srClock_ = false;
    bool srHalf_ = false;  // under the clock, the half of a bit's two cycles
    uint16_t t1Count_ = 0, t1Latch_ = 0, t2Count_ = 0;
    uint8_t t2Latch_ = 0;   // timer 2's low latch
    bool t1On_ = false, t1Int_ = false, t2On_ = false, t2Int_ = false;
    uint8_t t1pb7_ = 0x80;  // PB7 as timer 1 drives it
    bool ca2_ = true, cb2h_ = true, cb2s_ = false;
};

}  // namespace plumvec
