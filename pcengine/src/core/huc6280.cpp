// The HuC6280's instructions, its timer and its interrupt controller.
#include "huc6280.h"

namespace plumpce {

namespace {

// Cycles of each opcode, before a taken branch (+2), decimal mode (+1), the T flag (+3),
// a block transfer's bytes (+6 each) and the video chip's wait state (+1 per access).
// The opcodes the chip does not have run as two-cycle NOPs.
constexpr uint8_t kCycles[256] = {
    //  0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F
        8, 7, 3, 4, 6, 4, 6, 7, 3, 2, 2, 2, 7, 5, 7, 6,  // 0
        2, 7, 7, 4, 6, 4, 6, 7, 2, 5, 2, 2, 7, 5, 7, 6,  // 1
        7, 7, 3, 4, 4, 4, 6, 7, 4, 2, 2, 2, 5, 5, 7, 6,  // 2
        2, 7, 7, 2, 4, 4, 6, 7, 2, 5, 2, 2, 5, 5, 7, 6,  // 3
        7, 7, 3, 4, 8, 4, 6, 7, 3, 2, 2, 2, 4, 5, 7, 6,  // 4
        2, 7, 7, 5, 3, 4, 6, 7, 2, 5, 3, 2, 2, 5, 7, 6,  // 5
        7, 7, 2, 2, 4, 4, 6, 7, 4, 2, 2, 2, 7, 5, 7, 6,  // 6
        2, 7, 7, 17, 4, 4, 6, 7, 2, 5, 4, 2, 7, 5, 7, 6, // 7
        4, 7, 2, 7, 4, 4, 4, 7, 2, 2, 2, 2, 5, 5, 5, 6,  // 8
        2, 7, 7, 8, 4, 4, 4, 7, 2, 5, 2, 2, 5, 5, 5, 6,  // 9
        2, 7, 2, 7, 4, 4, 4, 7, 2, 2, 2, 2, 5, 5, 5, 6,  // A
        2, 7, 7, 8, 4, 4, 4, 7, 2, 5, 2, 2, 5, 5, 5, 6,  // B
        2, 7, 2, 17, 4, 4, 6, 7, 2, 2, 2, 2, 5, 5, 7, 6, // C
        2, 7, 7, 17, 3, 4, 6, 7, 2, 5, 3, 2, 2, 5, 7, 6, // D
        2, 7, 2, 17, 4, 4, 6, 7, 2, 2, 2, 2, 5, 5, 7, 6, // E
        2, 7, 7, 17, 2, 4, 6, 7, 2, 5, 4, 2, 2, 5, 7, 6, // F
};

// The vectors, at logical addresses (MPR7's page).
constexpr uint16_t kVectorIrq2 = 0xFFF6;  // and BRK
constexpr uint16_t kVectorIrq1 = 0xFFF8;
constexpr uint16_t kVectorTimer = 0xFFFA;
constexpr uint16_t kVectorNmi = 0xFFFC;
constexpr uint16_t kVectorReset = 0xFFFE;

// The I/O page's parts, as physical addresses.
constexpr uint32_t kVideoStart = 0x1FE000;  // VDC and VCE: one wait state each access
constexpr uint32_t kVideoEnd = 0x1FE800;
constexpr uint32_t kPsgStart = 0x1FE800;
constexpr uint32_t kTimerStart = 0x1FEC00;
constexpr uint32_t kIoStart = 0x1FF000;
constexpr uint32_t kIrqStart = 0x1FF400;
constexpr uint32_t kIrqEnd = 0x1FF800;

}  // namespace

void HuC6280::reset() {
    const uint64_t clock = st_.clock;
    const uint8_t lines = st_.irqLines;
    st_ = State{};
    st_.clock = clock;
    depth_ = 0;
    st_.irqLines = lines;
    st_.p = I;
    st_.mpr[7] = 0x00;
    st_.pc = static_cast<uint16_t>(read(kVectorReset) | (read(kVectorReset + 1) << 8));
}

void HuC6280::setIrq(Irq line, bool on) {
    st_.irqLines = static_cast<uint8_t>(on ? (st_.irqLines | line) : (st_.irqLines & ~line));
}

uint8_t HuC6280::readPhysical(uint32_t address) {
    address &= 0x1FFFFF;
    if (address >= kVideoStart && address < kVideoEnd) ++cycles_;
    if (address >= kPsgStart && address < kIrqEnd) {
        if (address < kTimerStart) return st_.ioBuffer;  // the PSG cannot be read
        if (address < kIoStart) {
            st_.ioBuffer = static_cast<uint8_t>((st_.ioBuffer & 0x80) | (st_.timerCounter & 0x7F));
            return st_.ioBuffer;
        }
        if (address >= kIrqStart) {
            switch (address & 3) {
                case 2: st_.ioBuffer = static_cast<uint8_t>((st_.ioBuffer & 0xF8) | st_.irqMask); break;
                case 3: st_.ioBuffer = static_cast<uint8_t>((st_.ioBuffer & 0xF8) | st_.irqLines | st_.timerPending); break;
                default: break;
            }
            return st_.ioBuffer;
        }
        st_.ioBuffer = bus_.read(address);  // the I/O port: the pads
        return st_.ioBuffer;
    }
    return bus_.read(address);
}

void HuC6280::writePhysical(uint32_t address, uint8_t value) {
    address &= 0x1FFFFF;
    if (address >= kVideoStart && address < kVideoEnd) ++cycles_;
    if (address >= kPsgStart && address < kIrqEnd) {
        st_.ioBuffer = value;
        if (address >= kTimerStart && address < kIoStart) {
            if (address & 1) {
                const uint8_t on = value & 1;
                if (on && !st_.timerOn) {
                    st_.timerCounter = st_.timerReload;
                    st_.timerClock = kTimerClocks;
                }
                st_.timerOn = on;
            } else {
                st_.timerReload = value & 0x7F;
            }
            return;
        }
        if (address >= kIrqStart) {
            switch (address & 3) {
                case 2: st_.irqMask = value & 7; break;
                case 3: st_.timerPending = 0; break;
                default: break;
            }
            return;
        }
    }
    bus_.write(address, value);  // the PSG and the I/O port too
}

void HuC6280::tickTimer(int clocks) {
    if (!st_.timerOn) return;
    st_.timerClock -= clocks;
    while (st_.timerClock <= 0) {
        st_.timerClock += kTimerClocks;
        if (st_.timerCounter == 0) {
            st_.timerCounter = st_.timerReload;
            st_.timerPending = TimerIrq;
        } else {
            --st_.timerCounter;
        }
    }
}

int HuC6280::step() {
    cycles_ = 0;
    const bool fast = st_.fast != 0;  // CSH and CSL themselves run at the old speed
    const uint8_t waiting = static_cast<uint8_t>((st_.irqLines | st_.timerPending) & ~st_.irqMask);
    if (st_.nmi) {
        st_.nmi = 0;
        interrupt(kVectorNmi);
    } else if (waiting && (!(st_.p & I) || (interruptsOnly_ && depth_ == 0))) {
        // (Out of the interrupts with only them running, the game's own SEI no longer
        // holds them off: its program is not running to clear it.)
        interrupt((waiting & TimerIrq) ? kVectorTimer : (waiting & Irq1) ? kVectorIrq1 : kVectorIrq2);
    } else if (interruptsOnly_ && depth_ == 0) {
        cycles_ = 2;  // waiting, out of the interrupts
    } else {
        execute(fetch());
    }
    const int clocks = cycles_ * (fast ? kFastClocks : kSlowClocks);
    st_.clock += static_cast<uint64_t>(clocks);
    tickTimer(clocks);
    return clocks;
}

int64_t HuC6280::run(int64_t clocks) {
    int64_t ran = 0;
    while (ran < clocks) ran += step();
    return ran;
}

void HuC6280::interrupt(uint16_t vector) {
    ++depth_;
    if (tracer_) tracer_->interrupt(vector);
    push(static_cast<uint8_t>(st_.pc >> 8));
    push(static_cast<uint8_t>(st_.pc));
    push(static_cast<uint8_t>(st_.p & ~B));
    st_.p = static_cast<uint8_t>((st_.p | I) & ~(D | T));
    st_.pc = static_cast<uint16_t>(read(vector) | (read(static_cast<uint16_t>(vector + 1)) << 8));
    cycles_ += 8;
}

uint8_t HuC6280::adc(uint8_t a, uint8_t m) {
    const int c = st_.p & C;
    if (st_.p & D) {
        ++cycles_;
        int lo = (a & 0x0F) + (m & 0x0F) + c;
        if (lo > 0x09) lo += 0x06;
        int sum = (a & 0xF0) + (m & 0xF0) + (lo > 0x0F ? 0x10 : 0) + (lo & 0x0F);
        // V is left as it was in decimal mode (as Mesen has it, which SingleStepTests follow).
        if (sum > 0x9F) sum += 0x60;
        setFlag(C, sum > 0xFF);
        const uint8_t r = static_cast<uint8_t>(sum);
        setNZ(r);
        return r;
    }
    const int sum = a + m + c;
    const uint8_t r = static_cast<uint8_t>(sum);
    setFlag(C, sum > 0xFF);
    setFlag(V, (~(a ^ m) & (a ^ r) & 0x80) != 0);
    setNZ(r);
    return r;
}

uint8_t HuC6280::sbc(uint8_t a, uint8_t m) {
    const int borrow = (st_.p & C) ? 0 : 1;
    const int diff = a - m - borrow;
    const uint8_t bin = static_cast<uint8_t>(diff);
    if (st_.p & D) {
        // Digit by digit, the low one first; V is left as it was.
        ++cycles_;
        int lo = (a & 0x0F) - (m & 0x0F) - borrow;
        if (lo < 0) lo = ((lo - 0x06) & 0x0F) - 0x10;
        int r = (a & 0xF0) - (m & 0xF0) + lo;
        setFlag(C, r >= 0);
        if (r < 0) r -= 0x60;
        const uint8_t out = static_cast<uint8_t>(r);
        setNZ(out);
        return out;
    }
    setFlag(V, ((a ^ m) & (a ^ bin) & 0x80) != 0);
    setFlag(C, diff >= 0);
    setNZ(bin);
    return bin;
}

void HuC6280::compare(uint8_t r, uint8_t m) {
    setFlag(C, r >= m);
    setNZ(static_cast<uint8_t>(r - m));
}

void HuC6280::bit(uint8_t m) {
    st_.p = static_cast<uint8_t>((st_.p & ~(N | V | Z)) | (m & (N | V)) | ((st_.a & m) ? 0 : Z));
}

uint8_t HuC6280::shift(uint8_t op, uint8_t v) {
    uint8_t r = v;
    switch (op >> 5) {
        case 0: setFlag(C, v & 0x80); r = static_cast<uint8_t>(v << 1); break;                        // ASL
        case 1: r = static_cast<uint8_t>((v << 1) | (st_.p & C)); setFlag(C, v & 0x80); break;        // ROL
        case 2: setFlag(C, v & 1); r = static_cast<uint8_t>(v >> 1); break;                           // LSR
        case 3: r = static_cast<uint8_t>((v >> 1) | ((st_.p & C) << 7)); setFlag(C, v & 1); break;    // ROR
        case 6: r = static_cast<uint8_t>(v - 1); break;                                               // DEC
        case 7: r = static_cast<uint8_t>(v + 1); break;                                               // INC
        default: break;
    }
    setNZ(r);
    return r;
}

void HuC6280::branch(bool taken) {
    const int8_t offset = static_cast<int8_t>(fetch());
    if (taken) {
        st_.pc = static_cast<uint16_t>(st_.pc + offset);
        cycles_ += 2;
    }
}

void HuC6280::accumulate(int kind, uint8_t m, bool t) {
    const uint16_t at = static_cast<uint16_t>(0x2000 | st_.x);
    const uint8_t a = t ? read(at) : st_.a;
    uint8_t r = 0;
    switch (kind) {
        case 0: r = static_cast<uint8_t>(a | m); setNZ(r); break;
        case 1: r = static_cast<uint8_t>(a & m); setNZ(r); break;
        case 2: r = static_cast<uint8_t>(a ^ m); setNZ(r); break;
        default: r = adc(a, m); break;
    }
    if (t) {
        write(at, r);
        cycles_ += 3;
    } else {
        st_.a = r;
    }
}

uint16_t HuC6280::groupAddress(uint8_t op) {
    switch (op & 0x1F) {
        case 0x01: return addrIndX();
        case 0x05: return addrZero();
        case 0x09: return st_.pc++;
        case 0x0D: return addrAbs();
        case 0x11: return addrIndY();
        case 0x12: return addrInd();
        case 0x15: return addrZeroX();
        case 0x19: return addrAbsY();
        default: return addrAbsX();  // 0x1D
    }
}

void HuC6280::blockTransfer(uint8_t op) {
    uint16_t src = fetch16();
    uint16_t dst = fetch16();
    uint32_t length = fetch16();
    if (length == 0) length = 0x10000;
    // The chip pushes Y, A and X before it copies and pulls them back after: a copy over
    // the stack changes what comes back.
    push(st_.y);
    push(st_.a);
    push(st_.x);
    for (uint32_t i = 0; i < length; ++i) {
        write(dst, read(src));
        cycles_ += 6;
        const int alt = (i & 1) ? -1 : 1;  // TIA's destination and TAI's source alternate
        switch (op) {
            case 0x73: ++src; ++dst; break;                                     // TII
            case 0xC3: --src; --dst; break;                                     // TDD
            case 0xD3: ++src; break;                                            // TIN
            case 0xE3: ++src; dst = static_cast<uint16_t>(dst + alt); break;     // TIA
            default: src = static_cast<uint16_t>(src + alt); ++dst; break;      // TAI
        }
    }
    st_.x = pull();
    st_.a = pull();
    st_.y = pull();
}

void HuC6280::execute(uint8_t op) {
    const bool t = (st_.p & T) != 0;
    st_.p = static_cast<uint8_t>(st_.p & ~T);
    cycles_ += kCycles[op];

    // RMBn, SMBn, BBRn, BBSn: bit n of a zero page byte.
    if ((op & 0x07) == 0x07) {
        const uint8_t mask = static_cast<uint8_t>(1 << ((op >> 4) & 7));
        const uint16_t at = addrZero();
        const uint8_t v = read(at);
        if ((op & 0x0F) == 0x07) {
            write(at, static_cast<uint8_t>((op & 0x80) ? (v | mask) : (v & ~mask)));
        } else {
            branch((op & 0x80) ? (v & mask) != 0 : (v & mask) == 0);
        }
        return;
    }

    switch (op) {
        // ORA AND EOR ADC STA LDA CMP SBC
        case 0x01: case 0x05: case 0x09: case 0x0D: case 0x11: case 0x12: case 0x15: case 0x19: case 0x1D:
        case 0x21: case 0x25: case 0x29: case 0x2D: case 0x31: case 0x32: case 0x35: case 0x39: case 0x3D:
        case 0x41: case 0x45: case 0x49: case 0x4D: case 0x51: case 0x52: case 0x55: case 0x59: case 0x5D:
        case 0x61: case 0x65: case 0x69: case 0x6D: case 0x71: case 0x72: case 0x75: case 0x79: case 0x7D:
            accumulate(op >> 5, read(groupAddress(op)), t);
            break;
        case 0x81: case 0x85: case 0x8D: case 0x91: case 0x92: case 0x95: case 0x99: case 0x9D:
            write(groupAddress(op), st_.a);
            break;
        case 0xA1: case 0xA5: case 0xA9: case 0xAD: case 0xB1: case 0xB2: case 0xB5: case 0xB9: case 0xBD:
            st_.a = read(groupAddress(op));
            setNZ(st_.a);
            break;
        case 0xC1: case 0xC5: case 0xC9: case 0xCD: case 0xD1: case 0xD2: case 0xD5: case 0xD9: case 0xDD:
            compare(st_.a, read(groupAddress(op)));
            break;
        case 0xE1: case 0xE5: case 0xE9: case 0xED: case 0xF1: case 0xF2: case 0xF5: case 0xF9: case 0xFD:
            st_.a = sbc(st_.a, read(groupAddress(op)));
            break;

        // ASL ROL LSR ROR DEC INC on memory, and on A
        case 0x06: case 0x26: case 0x46: case 0x66: case 0xC6: case 0xE6: {
            const uint16_t at = addrZero();
            write(at, shift(op, read(at)));
            break;
        }
        case 0x16: case 0x36: case 0x56: case 0x76: case 0xD6: case 0xF6: {
            const uint16_t at = addrZeroX();
            write(at, shift(op, read(at)));
            break;
        }
        case 0x0E: case 0x2E: case 0x4E: case 0x6E: case 0xCE: case 0xEE: {
            const uint16_t at = addrAbs();
            write(at, shift(op, read(at)));
            break;
        }
        case 0x1E: case 0x3E: case 0x5E: case 0x7E: case 0xDE: case 0xFE: {
            const uint16_t at = addrAbsX();
            write(at, shift(op, read(at)));
            break;
        }
        case 0x0A: case 0x2A: case 0x4A: case 0x6A: st_.a = shift(op, st_.a); break;
        case 0x1A: st_.a = shift(0xE0, st_.a); break;  // INC A
        case 0x3A: st_.a = shift(0xC0, st_.a); break;  // DEC A

        // Loads, stores, compares of X and Y
        case 0xA2: st_.x = fetch(); setNZ(st_.x); break;
        case 0xA6: st_.x = read(addrZero()); setNZ(st_.x); break;
        case 0xB6: st_.x = read(addrZeroY()); setNZ(st_.x); break;
        case 0xAE: st_.x = read(addrAbs()); setNZ(st_.x); break;
        case 0xBE: st_.x = read(addrAbsY()); setNZ(st_.x); break;
        case 0xA0: st_.y = fetch(); setNZ(st_.y); break;
        case 0xA4: st_.y = read(addrZero()); setNZ(st_.y); break;
        case 0xB4: st_.y = read(addrZeroX()); setNZ(st_.y); break;
        case 0xAC: st_.y = read(addrAbs()); setNZ(st_.y); break;
        case 0xBC: st_.y = read(addrAbsX()); setNZ(st_.y); break;
        case 0x86: write(addrZero(), st_.x); break;
        case 0x96: write(addrZeroY(), st_.x); break;
        case 0x8E: write(addrAbs(), st_.x); break;
        case 0x84: write(addrZero(), st_.y); break;
        case 0x94: write(addrZeroX(), st_.y); break;
        case 0x8C: write(addrAbs(), st_.y); break;
        case 0x64: write(addrZero(), 0); break;
        case 0x74: write(addrZeroX(), 0); break;
        case 0x9C: write(addrAbs(), 0); break;
        case 0x9E: write(addrAbsX(), 0); break;
        case 0xE0: compare(st_.x, fetch()); break;
        case 0xE4: compare(st_.x, read(addrZero())); break;
        case 0xEC: compare(st_.x, read(addrAbs())); break;
        case 0xC0: compare(st_.y, fetch()); break;
        case 0xC4: compare(st_.y, read(addrZero())); break;
        case 0xCC: compare(st_.y, read(addrAbs())); break;

        // BIT, TSB, TRB, TST
        case 0x89: bit(fetch()); break;
        case 0x24: bit(read(addrZero())); break;
        case 0x34: bit(read(addrZeroX())); break;
        case 0x2C: bit(read(addrAbs())); break;
        case 0x3C: bit(read(addrAbsX())); break;
        case 0x04: case 0x0C: case 0x14: case 0x1C: {
            const uint16_t at = (op & 0x08) ? addrAbs() : addrZero();
            const uint8_t v = read(at);
            bit(v);
            write(at, static_cast<uint8_t>((op & 0x10) ? (v & ~st_.a) : (v | st_.a)));
            break;
        }
        case 0x83: case 0x93: case 0xA3: case 0xB3: {
            const uint8_t mask = fetch();
            const uint16_t at = op == 0x83 ? addrZero() : op == 0x93 ? addrAbs() : op == 0xA3 ? addrZeroX() : addrAbsX();
            const uint8_t v = read(at);
            st_.p = static_cast<uint8_t>((st_.p & ~(N | V | Z)) | (v & (N | V)) | ((v & mask) ? 0 : Z));
            break;
        }

        // Branches
        case 0x10: branch(!(st_.p & N)); break;
        case 0x30: branch(st_.p & N); break;
        case 0x50: branch(!(st_.p & V)); break;
        case 0x70: branch(st_.p & V); break;
        case 0x90: branch(!(st_.p & C)); break;
        case 0xB0: branch(st_.p & C); break;
        case 0xD0: branch(!(st_.p & Z)); break;
        case 0xF0: branch(st_.p & Z); break;
        case 0x80: {  // BRA: its two taken cycles are in the table
            const int8_t offset = static_cast<int8_t>(fetch());
            st_.pc = static_cast<uint16_t>(st_.pc + offset);
            break;
        }

        // Jumps, calls, returns
        case 0x4C: st_.pc = fetch16(); break;
        case 0x6C: {
            const uint16_t at = fetch16();
            st_.pc = static_cast<uint16_t>(read(at) | (read(static_cast<uint16_t>(at + 1)) << 8));
            break;
        }
        case 0x7C: {
            const uint16_t at = static_cast<uint16_t>(fetch16() + st_.x);
            st_.pc = static_cast<uint16_t>(read(at) | (read(static_cast<uint16_t>(at + 1)) << 8));
            break;
        }
        case 0x20: {
            const uint16_t target = fetch16();
            if (tracer_) tracer_->call(target, st_.a, st_.x, st_.y);
            const uint16_t ret = static_cast<uint16_t>(st_.pc - 1);
            push(static_cast<uint8_t>(ret >> 8));
            push(static_cast<uint8_t>(ret));
            st_.pc = target;
            break;
        }
        case 0x44: {  // BSR
            const int8_t offset = static_cast<int8_t>(fetch());
            const uint16_t ret = static_cast<uint16_t>(st_.pc - 1);
            push(static_cast<uint8_t>(ret >> 8));
            push(static_cast<uint8_t>(ret));
            st_.pc = static_cast<uint16_t>(st_.pc + offset);
            if (tracer_) tracer_->call(st_.pc, st_.a, st_.x, st_.y);
            break;
        }
        case 0x60: {
            const uint8_t lo = pull();
            st_.pc = static_cast<uint16_t>((lo | (pull() << 8)) + 1);
            break;
        }
        case 0x40: {
            if (depth_ > 0) --depth_;
            if (tracer_) tracer_->returned();
            st_.p = static_cast<uint8_t>(pull() & ~B);
            const uint8_t lo = pull();
            st_.pc = static_cast<uint16_t>(lo | (pull() << 8));
            break;
        }
        case 0x00: {  // BRK: PC past its signature byte, B set, IRQ2's vector
            const uint16_t ret = static_cast<uint16_t>(st_.pc + 1);
            push(static_cast<uint8_t>(ret >> 8));
            push(static_cast<uint8_t>(ret));
            push(static_cast<uint8_t>(st_.p | B));
            st_.p = static_cast<uint8_t>((st_.p | I) & ~D);
            st_.pc = static_cast<uint16_t>(read(kVectorIrq2) | (read(kVectorIrq2 + 1) << 8));
            break;
        }

        // The stack
        case 0x08: push(static_cast<uint8_t>(st_.p | B)); break;
        case 0x28: st_.p = static_cast<uint8_t>(pull() & ~B); break;
        case 0x48: push(st_.a); break;
        case 0x68: st_.a = pull(); setNZ(st_.a); break;
        case 0xDA: push(st_.x); break;
        case 0xFA: st_.x = pull(); setNZ(st_.x); break;
        case 0x5A: push(st_.y); break;
        case 0x7A: st_.y = pull(); setNZ(st_.y); break;

        // Registers and flags
        case 0xAA: st_.x = st_.a; setNZ(st_.x); break;
        case 0x8A: st_.a = st_.x; setNZ(st_.a); break;
        case 0xA8: st_.y = st_.a; setNZ(st_.y); break;
        case 0x98: st_.a = st_.y; setNZ(st_.a); break;
        case 0xBA: st_.x = st_.s; setNZ(st_.x); break;
        case 0x9A: st_.s = st_.x; break;
        case 0xE8: setNZ(++st_.x); break;
        case 0xCA: setNZ(--st_.x); break;
        case 0xC8: setNZ(++st_.y); break;
        case 0x88: setNZ(--st_.y); break;
        case 0x18: setFlag(C, false); break;
        case 0x38: setFlag(C, true); break;
        case 0x58: setFlag(I, false); break;
        case 0x78: setFlag(I, true); break;
        case 0xB8: setFlag(V, false); break;
        case 0xD8: setFlag(D, false); break;
        case 0xF8: setFlag(D, true); break;

        // The HuC6280's own
        case 0x02: { const uint8_t v = st_.x; st_.x = st_.y; st_.y = v; break; }  // SXY
        case 0x22: { const uint8_t v = st_.a; st_.a = st_.x; st_.x = v; break; }  // SAX
        case 0x42: { const uint8_t v = st_.a; st_.a = st_.y; st_.y = v; break; }  // SAY
        case 0x62: st_.a = 0; break;                                              // CLA
        case 0x82: st_.x = 0; break;                                              // CLX
        case 0xC2: st_.y = 0; break;                                              // CLY
        case 0x03: writePhysical(kVideoStart, fetch()); break;                    // ST0
        case 0x13: writePhysical(kVideoStart + 2, fetch()); break;                // ST1
        case 0x23: writePhysical(kVideoStart + 3, fetch()); break;                // ST2
        case 0x53: {                                                              // TAM
            const uint8_t mask = fetch();
            for (int i = 0; i < 8; ++i)
                if (mask & (1 << i)) st_.mpr[i] = st_.a;
            break;
        }
        case 0x43: {                                                              // TMA
            // With more than one bit, the MPRs it picks are ORed together.
            const uint8_t mask = fetch();
            uint8_t v = 0;
            for (int i = 0; i < 8; ++i)
                if (mask & (1 << i)) v |= st_.mpr[i];
            if (mask) st_.a = v;
            break;
        }
        case 0x54: st_.fast = 0; break;                                           // CSL
        case 0xD4: st_.fast = 1; break;                                           // CSH
        case 0xF4: st_.p = static_cast<uint8_t>(st_.p | T); break;                 // SET
        case 0x73: case 0xC3: case 0xD3: case 0xE3: case 0xF3: blockTransfer(op); break;

        default: break;  // NOP (0xEA) and the opcodes the chip does not have
    }
}

}  // namespace plumpce
