// The Lynx's processor: a 65SC02, the CMOS 6502 without the bit instructions (BBR, BBS,
// RMB, SMB) or WAI and STP. Run an instruction at a time, which says how many cycles it
// took; the bus has no timing of its own.
#pragma once

#include <cstdint>

namespace plumatari {

class C65SC02Bus {
public:
    virtual ~C65SC02Bus() = default;
    virtual uint8_t read(uint16_t address) = 0;
    virtual void write(uint16_t address, uint8_t value) = 0;
};

// What a watcher (Sacar canciones) is told as the processor runs.
class C65SC02Tracer {
public:
    virtual ~C65SC02Tracer() = default;
    // A JSR to `to`, with the registers as they were at the call.
    virtual void call(uint16_t to, uint8_t a, uint8_t x, uint8_t y) = 0;
    // An interrupt taken (by its vector), and an RTI.
    virtual void interrupt(uint16_t vector) = 0;
    virtual void returned() = 0;
};

class C65SC02 {
public:
    enum Flag : uint8_t { C = 1, Z = 2, I = 4, D = 8, B = 0x10, U = 0x20, V = 0x40, N = 0x80 };
    struct State {
        uint16_t pc = 0;
        uint8_t a = 0, x = 0, y = 0, sp = 0xFF, p = I | U;
        bool irqLine = false, nmiPending = false;
    };

    explicit C65SC02(C65SC02Bus& bus) : bus_(bus) {}
    void reset();
    // One instruction, or the interrupt before it: its cycles.
    int step();
    void setIrq(bool on) { s_.irqLine = on; }
    void nmi() { s_.nmiPending = true; }

    void setTracer(C65SC02Tracer* tracer) { tracer_ = tracer; }
    // Only the interrupts run: out of them the processor waits (Sacar canciones' way of
    // hearing a game's sound program alone). How deep in interrupts it is, for that.
    void setInterruptsOnly(bool on) { interruptsOnly_ = on; }
    int interruptDepth() const { return depth_; }
    void setInterruptDepth(int depth) { depth_ = depth; }

    State& state() { return s_; }
    const State& state() const { return s_; }
    template <class Ar>
    void serialize(Ar& ar) {
        ar(s_.pc, s_.a, s_.x, s_.y, s_.sp, s_.p, s_.irqLine, s_.nmiPending);
    }

private:
    uint8_t rd(uint16_t a) { return bus_.read(a); }
    void wr(uint16_t a, uint8_t v) { bus_.write(a, v); }
    uint8_t fetch() { return rd(s_.pc++); }
    uint16_t fetch16() {
        const uint8_t lo = fetch();
        return static_cast<uint16_t>(lo | fetch() << 8);
    }
    uint16_t read16(uint16_t a) { return static_cast<uint16_t>(rd(a) | rd(static_cast<uint16_t>(a + 1)) << 8); }
    uint16_t readZp16(uint8_t z) { return static_cast<uint16_t>(rd(z) | rd(static_cast<uint8_t>(z + 1)) << 8); }
    void push(uint8_t v) { wr(static_cast<uint16_t>(0x100 | s_.sp--), v); }
    uint8_t pop() { return rd(static_cast<uint16_t>(0x100 | ++s_.sp)); }
    void setZN(uint8_t v) { s_.p = static_cast<uint8_t>((s_.p & ~(Z | N)) | (v ? 0 : Z) | (v & N)); }
    void flag(Flag f, bool on) { s_.p = static_cast<uint8_t>(on ? s_.p | f : s_.p & ~f); }
    int interrupt(uint16_t vector, bool brk);
    void adc(uint8_t v);
    void sbc(uint8_t v);
    void compare(uint8_t r, uint8_t v);

    C65SC02Bus& bus_;
    State s_;
    int extra_ = 0;  // a page crossed, a decimal operation
    C65SC02Tracer* tracer_ = nullptr;
    bool interruptsOnly_ = false;
    int depth_ = 0;
};

}  // namespace plumatari
