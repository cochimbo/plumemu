// The PC Engine's pad port (the I/O port at 0x1FF000): a pad of two buttons (I and II)
// with Select and Run, through a multitap for up to five. A write sets SEL (bit 0: the
// cross on 1, the buttons on 0) and CLR (bit 1: back to the first pad); the multitap
// moves to the next pad as SEL rises. A read gives four bits, low while held, with the
// console's region and its CD port above them.
#pragma once

#include <cstdint>

#include "core/pad_state.h"

namespace plumpce {

class Pads {
public:
    static constexpr int kPorts = 5;

    struct State {
        uint8_t output = 0;  // the last write: SEL and CLR
        uint8_t port = 0;    // the multitap's pad
    };

    // Pads beyond the first are only there with the multitap.
    void setMultitap(bool on) { multitap_ = on; }
    bool multitap() const { return multitap_; }
    // The Japanese PC Engine (bit 6 low) or the TurboGrafx-16 (bit 6 high).
    void setJapanese(bool on) { japanese_ = on; }
    void setPad(int port, const plum::PadState& pad) {
        if (port >= 0 && port < kPorts) pads_[port] = pad;
    }
    void reset() { st_ = State{}; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(st_.output, st_.port);
    }

    void write(uint8_t value);
    uint8_t read() const;

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    State st_;
    plum::PadState pads_[kPorts];
    bool multitap_ = false;
    bool japanese_ = true;
};

}  // namespace plumpce
