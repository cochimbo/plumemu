#include "pads.h"

namespace plumpce {

void Pads::write(uint8_t value) {
    if (value & 2) {
        st_.port = 0;
    } else if (!(st_.output & 1) && (value & 1) && multitap_) {
        st_.port = static_cast<uint8_t>(st_.port < kPorts ? st_.port + 1 : st_.port);
    }
    st_.output = value & 3;
}

uint8_t Pads::read() const {
    // Bit 7: no CD (the CD-ROM², when there is one, holds it low); bit 6 the region, low on
    // a Japanese PC Engine and high on a TurboGrafx-16 (the games that check it refuse to
    // start on the other one); bits 4 and 5 high.
    uint8_t v = static_cast<uint8_t>(0x80 | 0x30 | (japanese_ ? 0 : 0x40));
    const int port = multitap_ ? st_.port : 0;
    if (port >= kPorts) return static_cast<uint8_t>(v | 0x0F);  // past the fifth pad: nothing there
    if (st_.output & 2) return v;  // CLR held: a pad's 74HC157 is off and its four lines read low
    const plum::PadState& p = pads_[port];
    uint8_t held = 0;
    if (st_.output & 1) {
        held = static_cast<uint8_t>((p.up ? 1 : 0) | (p.right ? 2 : 0) | (p.down ? 4 : 0) | (p.left ? 8 : 0));
    } else {
        // I is the pad's right button (A on a Nintendo layout), II the left one (B).
        held = static_cast<uint8_t>((p.a ? 1 : 0) | (p.b ? 2 : 0) | (p.select ? 4 : 0) | (p.start ? 8 : 0));
    }
    return static_cast<uint8_t>(v | (~held & 0x0F));
}

}  // namespace plumpce
