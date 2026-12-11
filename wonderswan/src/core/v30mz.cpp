// The V30MZ's instructions and its interrupts.
#include "v30mz.h"
#include <climits>
#include <initializer_list>

namespace plumws {

namespace {

constexpr bool parity(uint8_t v) {
    v ^= static_cast<uint8_t>(v >> 4);
    v ^= static_cast<uint8_t>(v >> 2);
    v ^= static_cast<uint8_t>(v >> 1);
    return (v & 1) == 0;
}

}  // namespace

void V30MZ::reset() {
    const uint64_t cycles = st_.cycles;
    st_ = State{};
    st_.cycles = cycles;
    depth_ = 0;
    st_.seg[CS] = 0xFFFF;
    st_.ip = 0;
    st_.flags = kFixedFlags;
    prefixSeg_ = -1;
    rep_ = 0;
    interruptsHeld_ = false;
}

int64_t V30MZ::run(int64_t cycles) {
    int64_t ran = 0;
    while (ran < cycles) ran += step();
    return ran;
}

void V30MZ::interrupt(uint8_t vector) {
    ++depth_;
    if (tracer_) tracer_->interrupt(vector);
    push(static_cast<uint16_t>(st_.flags | kFixedFlags));
    setFlag(IF, false);
    setFlag(TF, false);
    push(st_.seg[CS]);
    push(st_.ip);
    st_.ip = read16(0, static_cast<uint16_t>(vector * 4));
    st_.seg[CS] = read16(0, static_cast<uint16_t>(vector * 4 + 2));
    st_.halted = 0;
}

int V30MZ::step() {
    // Interrupts between instructions: the NMI always, the controller's line when IF is set.
    if (!interruptsHeld_) {
        if (st_.nmi) {
            st_.nmi = 0;
            interrupt(2);
            st_.cycles += 10;
            return 10;
        }
        // (Out of the interrupts with only them running, the game's CLI no longer holds
        // them off: its program is not running to set IF again.)
        if (st_.irqLine && (flag(IF) || (interruptsOnly_ && depth_ == 0))) {
            interrupt(st_.irqVector);
            st_.cycles += 10;
            return 10;
        }
    }
    interruptsHeld_ = false;
    if (st_.halted || (interruptsOnly_ && depth_ == 0)) {
        st_.cycles += 1;
        return 1;
    }
    const bool trap = flag(TF);
    start_ = st_.ip;
    prefixSeg_ = -1;
    rep_ = 0;
    cycles_ = 0;
    uint8_t op = fetch();
    // The prefixes: segments, REP, LOCK.
    for (;;) {
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) prefixSeg_ = (op >> 3) & 3;
        else if (op == 0xF2 || op == 0xF3) rep_ = op;
        else if (op != 0xF0) break;
        // A segment prefix costs nothing (FluBBa's WSTimingTest); REP and LOCK a cycle.
        if (op != 0x26 && op != 0x2E && op != 0x36 && op != 0x3E) cycles_ += 1;
        op = fetch();
    }
    execute(op);
    if (trap && flag(TF) && st_.ip != start_) interrupt(1);
    if (cycles_ < 1) cycles_ = 1;
    st_.cycles += static_cast<uint64_t>(cycles_);
    return cycles_;
}

V30MZ::ModRM V30MZ::modrm() {
    const uint8_t b = fetch();
    ModRM m{b >> 6, (b >> 3) & 7, b & 7, 0, 0};
    if (m.mod == 3) {
        // A register as the address (LEA, LES, LDS, far CALL and JMP): the chip makes
        // one of these sums instead (FluBBa's WSCpuTest).
        static const int base[8] = {BX, BX, BP, BP, SI, DI, BP, BX};
        static const int index[8] = {AX, CX, DX, BX, SP, BP, SI, DI};
        const bool stack = m.rm == 2 || m.rm == 3 || m.rm == 6;
        m.seg = st_.seg[prefixSeg_ >= 0 ? prefixSeg_ : stack ? SS : DS];
        m.off = static_cast<uint16_t>(st_.r[base[m.rm]] + st_.r[index[m.rm]]);
        return m;
    }
    uint16_t off = 0;
    int seg = DS;
    switch (m.rm) {
        case 0: off = static_cast<uint16_t>(st_.r[BX] + st_.r[SI]); break;
        case 1: off = static_cast<uint16_t>(st_.r[BX] + st_.r[DI]); break;
        case 2: off = static_cast<uint16_t>(st_.r[BP] + st_.r[SI]), seg = SS; break;
        case 3: off = static_cast<uint16_t>(st_.r[BP] + st_.r[DI]), seg = SS; break;
        case 4: off = st_.r[SI]; break;
        case 5: off = st_.r[DI]; break;
        case 6:
            if (m.mod == 0) off = fetch16();
            else off = st_.r[BP], seg = SS;
            break;
        default: off = st_.r[BX]; break;
    }
    if (m.mod == 1) off = static_cast<uint16_t>(off + static_cast<int8_t>(fetch()));
    else if (m.mod == 2) off = static_cast<uint16_t>(off + fetch16());
    m.seg = st_.seg[prefixSeg_ >= 0 ? prefixSeg_ : seg];
    m.off = off;
    return m;
}

uint8_t V30MZ::getRM8(const ModRM& m) { return m.mod == 3 ? reg8(m.rm) : read8(m.seg, m.off); }
uint16_t V30MZ::getRM16(const ModRM& m) { return m.mod == 3 ? st_.r[m.rm] : read16(m.seg, m.off); }
void V30MZ::setRM8(const ModRM& m, uint8_t v) {
    if (m.mod == 3) setReg8(m.rm, v);
    else write8(m.seg, m.off, v);
}
void V30MZ::setRM16(const ModRM& m, uint16_t v) {
    if (m.mod == 3) st_.r[m.rm] = v;
    else write16(m.seg, m.off, v);
}

void V30MZ::setSZP8(uint8_t v) {
    setFlag(SF, (v & 0x80) != 0);
    setFlag(ZF, v == 0);
    setFlag(PF, parity(v));
}

void V30MZ::setSZP16(uint16_t v) {
    setFlag(SF, (v & 0x8000) != 0);
    setFlag(ZF, v == 0);
    setFlag(PF, parity(static_cast<uint8_t>(v)));
}

uint8_t V30MZ::alu8(int kind, uint8_t a, uint8_t b) {
    unsigned r = 0;
    switch (kind) {
        case 0:  // ADD
        case 2: {  // ADC
            const unsigned c = kind == 2 && flag(CF) ? 1 : 0;
            r = a + b + c;
            setFlag(CF, r > 0xFF);
            setFlag(OF, ((a ^ r) & (b ^ r) & 0x80) != 0);
            setFlag(AF, ((a ^ b ^ r) & 0x10) != 0);
            break;
        }
        case 3:  // SBB
        case 5:  // SUB
        case 7: {  // CMP
            const unsigned c = kind == 3 && flag(CF) ? 1 : 0;
            r = a - b - c;
            setFlag(CF, (r & 0x100) != 0);
            setFlag(OF, ((a ^ b) & (a ^ r) & 0x80) != 0);
            setFlag(AF, ((a ^ b ^ r) & 0x10) != 0);
            break;
        }
        default:  // OR AND XOR
            r = kind == 1 ? (a | b) : kind == 4 ? (a & b) : (a ^ b);
            setFlag(CF, false);
            setFlag(OF, false);
            setFlag(AF, false);
            break;
    }
    const uint8_t v = static_cast<uint8_t>(r);
    setSZP8(v);
    return kind == 7 ? a : v;
}

uint16_t V30MZ::alu16(int kind, uint16_t a, uint16_t b) {
    uint32_t r = 0;
    switch (kind) {
        case 0:
        case 2: {
            const uint32_t c = kind == 2 && flag(CF) ? 1 : 0;
            r = static_cast<uint32_t>(a) + b + c;
            setFlag(CF, r > 0xFFFF);
            setFlag(OF, ((a ^ r) & (b ^ r) & 0x8000) != 0);
            setFlag(AF, ((a ^ b ^ r) & 0x10) != 0);
            break;
        }
        case 3:
        case 5:
        case 7: {
            const uint32_t c = kind == 3 && flag(CF) ? 1 : 0;
            r = static_cast<uint32_t>(a) - b - c;
            setFlag(CF, (r & 0x10000) != 0);
            setFlag(OF, ((a ^ b) & (a ^ r) & 0x8000) != 0);
            setFlag(AF, ((a ^ b ^ r) & 0x10) != 0);
            break;
        }
        default:
            r = kind == 1 ? (a | b) : kind == 4 ? (a & b) : (a ^ b);
            setFlag(CF, false);
            setFlag(OF, false);
            setFlag(AF, false);
            break;
    }
    const uint16_t v = static_cast<uint16_t>(r);
    setSZP16(v);
    return kind == 7 ? a : v;
}

uint8_t V30MZ::inc8(uint8_t v, int d) {
    const uint8_t r = static_cast<uint8_t>(v + d);
    setFlag(OF, d > 0 ? r == 0x80 : r == 0x7F);
    setFlag(AF, ((v ^ r) & 0x10) != 0);
    setSZP8(r);
    return r;
}

uint16_t V30MZ::inc16(uint16_t v, int d) {
    const uint16_t r = static_cast<uint16_t>(v + d);
    setFlag(OF, d > 0 ? r == 0x8000 : r == 0x7FFF);
    setFlag(AF, ((v ^ r) & 0x10) != 0);
    setSZP16(r);
    return r;
}

uint8_t V30MZ::shift8(int kind, uint8_t v, int count) {
    // The count is taken & 0x1F; with none left the carry stays, but the other flags are
    // still set from the (unchanged) value (FluBBa's WSCpuTest).
    count &= 0x1F;
    for (int i = 0; i < count; ++i) {
        const bool msb = (v & 0x80) != 0, lsb = (v & 1) != 0;
        switch (kind) {
            case 0: v = static_cast<uint8_t>((v << 1) | (msb ? 1 : 0)), setFlag(CF, msb); break;
            case 1: v = static_cast<uint8_t>((v >> 1) | (lsb ? 0x80 : 0)), setFlag(CF, lsb); break;
            case 2: v = static_cast<uint8_t>((v << 1) | (flag(CF) ? 1 : 0)), setFlag(CF, msb); break;
            case 3: v = static_cast<uint8_t>((v >> 1) | (flag(CF) ? 0x80 : 0)), setFlag(CF, lsb); break;
            case 4: v = static_cast<uint8_t>(v << 1), setFlag(CF, msb); break;
            case 6: v = 0, setFlag(CF, false); break;  // not a second SHL: it clears
            case 5: v = static_cast<uint8_t>(v >> 1), setFlag(CF, lsb); break;
            default: v = static_cast<uint8_t>((v >> 1) | (v & 0x80)), setFlag(CF, lsb); break;
        }
    }
    switch (kind) {
        case 0:
        case 2:
        case 4:
        case 6: setFlag(OF, ((v & 0x80) != 0) != flag(CF)); break;
        default: setFlag(OF, ((v ^ (v << 1)) & 0x80) != 0); break;  // the top two bits differ
    }
    if (kind >= 4) {
        setSZP8(v);
        setFlag(AF, false);
    }
    return v;
}

uint16_t V30MZ::shift16(int kind, uint16_t v, int count) {
    // The count is taken & 0x1F; with none left the carry stays, but the other flags are
    // still set from the (unchanged) value (FluBBa's WSCpuTest).
    count &= 0x1F;
    for (int i = 0; i < count; ++i) {
        const bool msb = (v & 0x8000) != 0, lsb = (v & 1) != 0;
        switch (kind) {
            case 0: v = static_cast<uint16_t>((v << 1) | (msb ? 1 : 0)), setFlag(CF, msb); break;
            case 1: v = static_cast<uint16_t>((v >> 1) | (lsb ? 0x8000 : 0)), setFlag(CF, lsb); break;
            case 2: v = static_cast<uint16_t>((v << 1) | (flag(CF) ? 1 : 0)), setFlag(CF, msb); break;
            case 3: v = static_cast<uint16_t>((v >> 1) | (flag(CF) ? 0x8000 : 0)), setFlag(CF, lsb); break;
            case 4: v = static_cast<uint16_t>(v << 1), setFlag(CF, msb); break;
            case 6: v = 0, setFlag(CF, false); break;  // not a second SHL: it clears
            case 5: v = static_cast<uint16_t>(v >> 1), setFlag(CF, lsb); break;
            default: v = static_cast<uint16_t>((v >> 1) | (v & 0x8000)), setFlag(CF, lsb); break;
        }
    }
    switch (kind) {
        case 0:
        case 2:
        case 4:
        case 6: setFlag(OF, ((v & 0x8000) != 0) != flag(CF)); break;
        default: setFlag(OF, ((v ^ (v << 1)) & 0x8000) != 0); break;  // the top two bits differ
    }
    if (kind >= 4) {
        setSZP16(v);
        setFlag(AF, false);
    }
    return v;
}

bool V30MZ::condition(int cc) const {
    bool r = false;
    switch (cc >> 1) {
        case 0: r = flag(OF); break;
        case 1: r = flag(CF); break;
        case 2: r = flag(ZF); break;
        case 3: r = flag(CF) || flag(ZF); break;
        case 4: r = flag(SF); break;
        case 5: r = flag(PF); break;
        case 6: r = flag(SF) != flag(OF); break;
        default: r = flag(ZF) || flag(SF) != flag(OF); break;
    }
    return (cc & 1) ? !r : r;
}

void V30MZ::stringOp(uint8_t op) {
    if (rep_ && st_.r[CX] == 0) {
        cycles_ += 1;
        return;
    }
    const bool word = (op & 1) != 0;
    const int d = (flag(DF) ? -1 : 1) * (word ? 2 : 1);
    uint16_t& si = st_.r[SI];
    uint16_t& di = st_.r[DI];
    const uint16_t es = st_.seg[ES];
    bool compare = false;
    switch (op) {
        case 0x6C:  // INSB / INSW
        case 0x6D:
            if (word) write16(es, di, static_cast<uint16_t>(bus_.in(st_.r[DX]) | (bus_.in(static_cast<uint16_t>(st_.r[DX] + 1)) << 8)));
            else write8(es, di, bus_.in(st_.r[DX]));
            di = static_cast<uint16_t>(di + d);
            cycles_ += 5;
            break;
        case 0x6E:  // OUTSB / OUTSW
        case 0x6F:
            if (word) {
                const uint16_t v = read16(dataSeg(), si);
                bus_.out(st_.r[DX], static_cast<uint8_t>(v));
                bus_.out(static_cast<uint16_t>(st_.r[DX] + 1), static_cast<uint8_t>(v >> 8));
            } else {
                bus_.out(st_.r[DX], read8(dataSeg(), si));
            }
            si = static_cast<uint16_t>(si + d);
            cycles_ += 5;
            break;
        case 0xA4:  // MOVS
        case 0xA5:
            if (word) write16(es, di, read16(dataSeg(), si));
            else write8(es, di, read8(dataSeg(), si));
            si = static_cast<uint16_t>(si + d);
            di = static_cast<uint16_t>(di + d);
            cycles_ += 5;
            break;
        case 0xA6:  // CMPS
        case 0xA7:
            if (word) alu16(7, read16(dataSeg(), si), read16(es, di));
            else alu8(7, read8(dataSeg(), si), read8(es, di));
            si = static_cast<uint16_t>(si + d);
            di = static_cast<uint16_t>(di + d);
            compare = true;
            cycles_ += 6;
            break;
        case 0xAA:  // STOS
        case 0xAB:
            if (word) write16(es, di, st_.r[AX]);
            else write8(es, di, reg8(0));
            di = static_cast<uint16_t>(di + d);
            cycles_ += 3;
            break;
        case 0xAC:  // LODS
        case 0xAD:
            if (word) st_.r[AX] = read16(dataSeg(), si);
            else setReg8(0, read8(dataSeg(), si));
            si = static_cast<uint16_t>(si + d);
            cycles_ += 3;
            break;
        default:  // SCAS
            if (word) alu16(7, st_.r[AX], read16(es, di));
            else alu8(7, reg8(0), read8(es, di));
            di = static_cast<uint16_t>(di + d);
            compare = true;
            cycles_ += 4;
            break;
    }
    if (!rep_) return;
    st_.r[CX] = static_cast<uint16_t>(st_.r[CX] - 1);
    if (st_.r[CX] == 0) return;
    // REPE stops at a difference, REPNE at a match.
    if (compare && ((rep_ == 0xF3) != flag(ZF))) return;
    st_.ip = start_;  // the next round, after any interrupt
}

void V30MZ::group3(uint8_t op) {
    const ModRM m = modrm();
    const bool word = (op & 1) != 0;
    switch (m.reg) {
        case 0:
        case 1:  // TEST
            if (m.reg == 1 && m.mod == 3) {  // F6/F7 C8-CF: no flags change (FluBBa's WSCpuTest)
                if (word) fetch16();
                else fetch();
                cycles_ += 1;
                break;
            }
            if (word) alu16(4, getRM16(m), fetch16());
            else alu8(4, getRM8(m), fetch());
            cycles_ += m.mod == 3 ? 1 : 2;
            break;
        case 2:  // NOT
            if (word) setRM16(m, static_cast<uint16_t>(~getRM16(m)));
            else setRM8(m, static_cast<uint8_t>(~getRM8(m)));
            cycles_ += m.mod == 3 ? 1 : 3;
            break;
        case 3:  // NEG
            if (word) {
                const uint16_t v = getRM16(m);
                setRM16(m, alu16(5, 0, v));
                setFlag(CF, v != 0);
            } else {
                const uint8_t v = getRM8(m);
                setRM8(m, alu8(5, 0, v));
                setFlag(CF, v != 0);
            }
            cycles_ += m.mod == 3 ? 1 : 3;
            break;
        case 4:  // MUL: AF, PF and SF cleared, ZF set on the Color and cleared on the mono
            if (word) {
                const uint32_t r = static_cast<uint32_t>(st_.r[AX]) * getRM16(m);
                st_.r[AX] = static_cast<uint16_t>(r);
                st_.r[DX] = static_cast<uint16_t>(r >> 16);
                mul16Flags_ = st_.r[DX] != 0;
                setFlag(CF, mul16Flags_), setFlag(OF, mul16Flags_);
            } else {
                st_.r[AX] = static_cast<uint16_t>(reg8(0) * getRM8(m));
                mul8Flags_ = (st_.r[AX] >> 8) != 0;
                setFlag(CF, mul8Flags_), setFlag(OF, mul8Flags_);
            }
            setFlag(AF, false), setFlag(PF, false), setFlag(SF, false);
            setFlag(ZF, sphinx_);
            cycles_ += m.mod == 3 ? 3 : 4;
            break;
        case 5:  // IMUL: AF, PF and SF cleared, ZF set
            if (word) {
                const int32_t r = static_cast<int16_t>(st_.r[AX]) * static_cast<int16_t>(getRM16(m));
                st_.r[AX] = static_cast<uint16_t>(r);
                st_.r[DX] = static_cast<uint16_t>(static_cast<uint32_t>(r) >> 16);
                mul16Flags_ = r != static_cast<int16_t>(r);
                setFlag(CF, mul16Flags_), setFlag(OF, mul16Flags_);
            } else {
                const int16_t r = static_cast<int16_t>(static_cast<int8_t>(reg8(0)) * static_cast<int8_t>(getRM8(m)));
                st_.r[AX] = static_cast<uint16_t>(r);
                mul8Flags_ = r != static_cast<int8_t>(r);
                setFlag(CF, mul8Flags_), setFlag(OF, mul8Flags_);
            }
            setFlag(AF, false), setFlag(PF, false), setFlag(SF, false);
            setFlag(ZF, true);
            cycles_ += m.mod == 3 ? 3 : 4;
            break;
        // The divisions: the flags as FluBBa's WSCpuTest found them, ZF on an exception
        // from where the chip's divider stopped.
        case 6:  // DIV
            if (word) {
                const uint32_t n = (static_cast<uint32_t>(st_.r[DX]) << 16) | st_.r[AX];
                const uint32_t d = getRM16(m);
                divFlags(mul16Flags_);
                if (d == 0 || n / d > 0xFFFF) {
                    const uint32_t k = 0x10000 - d;
                    setFlag(ZF, d == 0 ? (n & 0x3FFFC000) == 0
                                       : ((n + (k << 14)) & 0xFFFFC000) == 0 || ((n + ((k * 3) << 14)) & 0xFFFFC000) == 0);
                    interrupt(0);
                } else {
                    st_.r[AX] = static_cast<uint16_t>(n / d);
                    st_.r[DX] = static_cast<uint16_t>(n % d);
                    setFlag(ZF, n % d == 0 && (n / d & 1));
                }
                cycles_ += 23;
            } else {
                const uint32_t n = st_.r[AX];
                const uint32_t d = getRM8(m);
                divFlags(mul8Flags_);
                if (d == 0 || n / d > 0xFF) {
                    const uint32_t k = 0x100 - d;
                    setFlag(ZF, d == 0 ? (n & 0x3FC0) == 0
                                       : ((n + (k << 6)) & 0xFFC0) == 0 || ((n + ((k * 3) << 6)) & 0xFFC0) == 0);
                    interrupt(0);
                } else {
                    st_.r[AX] = static_cast<uint16_t>(((n % d) << 8) | (n / d));
                    setFlag(ZF, n % d == 0 && (n / d & 1));
                }
                cycles_ += 15;
            }
            break;
        default:  // IDIV
            if (word) {
                const int32_t n = static_cast<int32_t>((static_cast<uint32_t>(st_.r[DX]) << 16) | st_.r[AX]);
                const int32_t d = static_cast<int16_t>(getRM16(m));
                divFlags(mul16Flags_);
                if (n == INT32_MIN && d == 0) {  // no exception: 0x00008001
                    st_.r[AX] = 0x8001, st_.r[DX] = 0;
                    setFlag(ZF, true);  // no remainder, an odd quotient
                    cycles_ += 24;
                    break;
                }
                const int64_t q = d == 0 ? 0 : static_cast<int64_t>(n) / d;
                if (d == 0 || q > 0x7FFF || q < -0x8000) {
                    const int64_t an = n < 0 ? -static_cast<int64_t>(n) : n, ad = d < 0 ? -d : d;
                    bool z = false;
                    if (ad == 0) {
                        z = (an & 0x0FFFF000) == 0;
                    } else {
                        for (int64_t c : {0x9, 0xB, 0xD, 0xF}) {
                            z = z || ((an - ((c * ad) << 12)) & 0xFFFFF000) == 0;
                            z = z || ((an - (-(c << 28) + ((c * ad) << 12))) & 0xFFFFF000) == 0;
                        }
                    }
                    setFlag(ZF, z);
                    interrupt(0);
                } else {
                    st_.r[AX] = static_cast<uint16_t>(q);
                    st_.r[DX] = static_cast<uint16_t>(n % d);
                    setFlag(ZF, n % d == 0 && (q & 1));
                }
                cycles_ += 24;
            } else {
                const int32_t n = static_cast<int16_t>(st_.r[AX]);
                const int32_t d = static_cast<int8_t>(getRM8(m));
                if (n == -0x8000 && d == 0) {  // no exception: 0x0081
                    st_.r[AX] = 0x0081;
                    setFlag(AF, false), setFlag(CF, false), setFlag(OF, false);
                    setSZP8(0x81);
                    cycles_ += 17;
                    break;
                }
                const int32_t q = d == 0 ? 0 : n / d;
                if (d == 0 || q > 0x7F || q < -0x7F) {  // -128 is out of range too
                    divFlags(mul8Flags_);
                    const int32_t an = n < 0 ? -n : n, ad = d < 0 ? -d : d;
                    bool z = false;
                    if (ad == 0) {
                        z = (an & 0x0FF0) == 0;
                    } else {
                        for (int32_t c : {0x9, 0xB, 0xD, 0xF}) {
                            z = z || ((an - ((c * ad) << 4)) & 0xFFF0) == 0;
                            z = z || ((an - (-(c << 12) + ((c * ad) << 4))) & 0xFFF0) == 0;
                        }
                    }
                    setFlag(ZF, z);
                    interrupt(0);
                } else {
                    st_.r[AX] = static_cast<uint16_t>(((static_cast<uint8_t>(n % d)) << 8) | static_cast<uint8_t>(q));
                    setFlag(AF, false), setFlag(CF, false), setFlag(OF, false);
                    setSZP8(static_cast<uint8_t>(q));
                }
                cycles_ += 17;
            }
            break;
    }
}

void V30MZ::execute(uint8_t op) {
    // ADD OR ADC SBB AND SUB XOR CMP, in their six forms.
    if (op < 0x40 && (op & 7) < 6) {
        const int kind = op >> 3;
        switch (op & 7) {
            case 0: {
                const ModRM m = modrm();
                const uint8_t r = alu8(kind, getRM8(m), reg8(m.reg));
                if (kind != 7) setRM8(m, r);
                cycles_ += m.mod == 3 ? 1 : kind == 7 ? 2 : 3;
                return;
            }
            case 1: {
                const ModRM m = modrm();
                const uint16_t r = alu16(kind, getRM16(m), st_.r[m.reg]);
                if (kind != 7) setRM16(m, r);
                cycles_ += m.mod == 3 ? 1 : kind == 7 ? 2 : 3;
                return;
            }
            case 2: {
                const ModRM m = modrm();
                setReg8(m.reg, alu8(kind, reg8(m.reg), getRM8(m)));
                cycles_ += m.mod == 3 ? 1 : 2;
                return;
            }
            case 3: {
                const ModRM m = modrm();
                st_.r[m.reg] = alu16(kind, st_.r[m.reg], getRM16(m));
                cycles_ += m.mod == 3 ? 1 : 2;
                return;
            }
            case 4: setReg8(0, alu8(kind, reg8(0), fetch())), cycles_ += 1; return;
            default: st_.r[AX] = alu16(kind, st_.r[AX], fetch16()), cycles_ += 1; return;
        }
    }
    if (op >= 0x40 && op < 0x50) {  // INC / DEC r16
        st_.r[op & 7] = inc16(st_.r[op & 7], op < 0x48 ? 1 : -1);
        cycles_ += 1;
        return;
    }
    if (op >= 0x50 && op < 0x58) {  // PUSH r16 (SP: its value after the decrement, as the 8086)
        if ((op & 7) == SP) {
            st_.r[SP] = static_cast<uint16_t>(st_.r[SP] - 2);
            write16(st_.seg[SS], st_.r[SP], st_.r[SP]);
        } else {
            push(st_.r[op & 7]);
        }
        cycles_ += 1;
        return;
    }
    if (op >= 0x58 && op < 0x60) {  // POP r16
        st_.r[op & 7] = pop();
        cycles_ += 1;
        return;
    }
    if (op >= 0x70 && op < 0x80) {  // Jcc
        const int8_t rel = static_cast<int8_t>(fetch());
        if (condition(op & 15)) {
            st_.ip = static_cast<uint16_t>(st_.ip + rel);
            cycles_ += 4;
        } else {
            cycles_ += 1;
        }
        return;
    }
    if (op >= 0x91 && op < 0x98) {  // XCHG AX, r16
        const uint16_t t = st_.r[AX];
        st_.r[AX] = st_.r[op & 7];
        st_.r[op & 7] = t;
        cycles_ += 3;
        return;
    }
    if (op >= 0xB0 && op < 0xB8) {  // MOV r8, imm8
        setReg8(op & 7, fetch());
        cycles_ += 1;
        return;
    }
    if (op >= 0xB8 && op < 0xC0) {  // MOV r16, imm16
        st_.r[op & 7] = fetch16();
        cycles_ += 1;
        return;
    }
    switch (op) {
        case 0x06: case 0x0E: case 0x16: case 0x1E:  // PUSH seg
            push(st_.seg[(op >> 3) & 3]);
            cycles_ += 2;
            return;
        case 0x07: case 0x17: case 0x1F:  // POP seg
            st_.seg[(op >> 3) & 3] = pop();
            if (op == 0x17) interruptsHeld_ = true;
            cycles_ += 3;
            return;
        case 0x27: {  // DAA
            const uint8_t al = reg8(0);
            const bool cf = flag(CF);
            uint8_t v = al;
            if ((al & 0x0F) > 9 || flag(AF)) v = static_cast<uint8_t>(v + 6), setFlag(AF, true);
            else setFlag(AF, false);
            if (al > 0x99 || cf) v = static_cast<uint8_t>(v + 0x60), setFlag(CF, true);
            else setFlag(CF, false);
            // Overflow as for the addition of the adjustment (FluBBa's WSCpuTest).
            setFlag(OF, ((al ^ v) & (static_cast<uint8_t>(v - al) ^ v) & 0x80) != 0);
            setReg8(0, v);
            setSZP8(v);
            cycles_ += 10;
            return;
        }
        case 0x2F: {  // DAS
            const uint8_t al = reg8(0);
            const bool cf = flag(CF);
            uint8_t v = al;
            if ((al & 0x0F) > 9 || flag(AF)) v = static_cast<uint8_t>(v - 6), setFlag(AF, true);
            else setFlag(AF, false);
            if (al > 0x99 || cf) v = static_cast<uint8_t>(v - 0x60), setFlag(CF, true);
            else setFlag(CF, false);
            setFlag(OF, ((al ^ static_cast<uint8_t>(al - v)) & (al ^ v) & 0x80) != 0);
            setReg8(0, v);
            setSZP8(v);
            cycles_ += 11;
            return;
        }
        case 0x37:  // AAA
        case 0x3F: {  // AAS
            const bool adjust = (reg8(0) & 0x0F) > 9 || flag(AF);
            if (adjust) {
                const int d = op == 0x37 ? 1 : -1;
                setReg8(0, static_cast<uint8_t>(reg8(0) + 6 * d));
                setReg8(4, static_cast<uint8_t>(reg8(4) + d));
            }
            // FluBBa's WSCpuTest: AF, CF and ZF say whether it adjusted, SF the opposite;
            // OF is cleared and PF set.
            setFlag(AF, adjust);
            setFlag(CF, adjust);
            setFlag(ZF, adjust);
            setFlag(SF, !adjust);
            setFlag(OF, false);
            setFlag(PF, true);
            setReg8(0, reg8(0) & 0x0F);
            cycles_ += 9;
            return;
        }
        case 0x60: {  // PUSHA
            const uint16_t sp = st_.r[SP];
            for (int i = 0; i < 8; ++i) push(i == SP ? sp : st_.r[i]);
            cycles_ += 9;
            return;
        }
        case 0x61:  // POPA (not SP)
            for (int i = 7; i >= 0; --i) {
                const uint16_t v = pop();
                if (i != SP) st_.r[i] = v;
            }
            cycles_ += 9;
            return;
        case 0x62: {  // BOUND
            const ModRM m = modrm();
            const int16_t v = static_cast<int16_t>(st_.r[m.reg]);
            const int16_t lo = static_cast<int16_t>(read16(m.seg, m.off));
            const int16_t hi = static_cast<int16_t>(read16(m.seg, static_cast<uint16_t>(m.off + 2)));
            cycles_ += 14;
            if (v < lo || v > hi) interrupt(5);
            return;
        }
        case 0x68:  // PUSH imm16
            push(fetch16());
            cycles_ += 1;
            return;
        case 0x6A:  // PUSH imm8, sign extended
            push(static_cast<uint16_t>(static_cast<int8_t>(fetch())));
            cycles_ += 1;
            return;
        case 0x69:  // IMUL r16, r/m16, imm
        case 0x6B: {
            const ModRM m = modrm();
            const int32_t a = static_cast<int16_t>(getRM16(m));
            const int32_t b = op == 0x69 ? static_cast<int16_t>(fetch16()) : static_cast<int8_t>(fetch());
            const int32_t r = a * b;
            st_.r[m.reg] = static_cast<uint16_t>(r);
            mul16Flags_ = r != static_cast<int16_t>(r);
            setFlag(CF, mul16Flags_), setFlag(OF, mul16Flags_);
            setFlag(AF, false), setFlag(PF, false), setFlag(SF, false);
            setFlag(ZF, true);
            cycles_ += 3;
            return;
        }
        case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        case 0xA4: case 0xA5: case 0xA6: case 0xA7:
        case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
            stringOp(op);
            return;
        case 0x80:
        case 0x82:
        case 0x81:
        case 0x83: {  // ALU r/m, imm
            const ModRM m = modrm();
            if (op == 0x81 || op == 0x83) {
                const uint16_t imm = op == 0x81 ? fetch16() : static_cast<uint16_t>(static_cast<int8_t>(fetch()));
                const uint16_t r = alu16(m.reg, getRM16(m), imm);
                if (m.reg != 7) setRM16(m, r);
            } else {
                const uint8_t imm = fetch();
                const uint8_t r = alu8(m.reg, getRM8(m), imm);
                if (m.reg != 7) setRM8(m, r);
            }
            cycles_ += m.mod == 3 ? 1 : m.reg == 7 ? 2 : 3;
            return;
        }
        case 0x84: {  // TEST
            const ModRM m = modrm();
            alu8(4, getRM8(m), reg8(m.reg));
            cycles_ += m.mod == 3 ? 1 : 2;
            return;
        }
        case 0x85: {
            const ModRM m = modrm();
            alu16(4, getRM16(m), st_.r[m.reg]);
            cycles_ += m.mod == 3 ? 1 : 2;
            return;
        }
        case 0x86: {  // XCHG
            const ModRM m = modrm();
            const uint8_t t = getRM8(m);
            setRM8(m, reg8(m.reg));
            setReg8(m.reg, t);
            cycles_ += m.mod == 3 ? 3 : 5;
            return;
        }
        case 0x87: {
            const ModRM m = modrm();
            const uint16_t t = getRM16(m);
            setRM16(m, st_.r[m.reg]);
            st_.r[m.reg] = t;
            cycles_ += m.mod == 3 ? 3 : 5;
            return;
        }
        case 0x88: {  // MOV
            const ModRM m = modrm();
            setRM8(m, reg8(m.reg));
            cycles_ += 1;
            return;
        }
        case 0x89: {
            const ModRM m = modrm();
            setRM16(m, st_.r[m.reg]);
            cycles_ += 1;
            return;
        }
        case 0x8A: {
            const ModRM m = modrm();
            setReg8(m.reg, getRM8(m));
            cycles_ += 1;
            return;
        }
        case 0x8B: {
            const ModRM m = modrm();
            st_.r[m.reg] = getRM16(m);
            cycles_ += 1;
            return;
        }
        case 0x8C: {  // MOV r/m16, seg
            const ModRM m = modrm();
            setRM16(m, st_.seg[m.reg & 3]);
            cycles_ += m.mod == 3 ? 1 : 3;
            return;
        }
        case 0x8D: {  // LEA
            const ModRM m = modrm();
            st_.r[m.reg] = m.off;
            cycles_ += 1;
            return;
        }
        case 0x8E: {  // MOV seg, r/m16
            const ModRM m = modrm();
            st_.seg[m.reg & 3] = getRM16(m);
            if ((m.reg & 3) == SS) interruptsHeld_ = true;
            cycles_ += m.mod == 3 ? 2 : 3;
            return;
        }
        case 0x8F: {  // POP r/m16
            const ModRM m = modrm();
            setRM16(m, pop());
            cycles_ += m.mod == 3 ? 1 : 3;
            return;
        }
        case 0x90: cycles_ += 1; return;  // NOP
        case 0x98: st_.r[AX] = static_cast<uint16_t>(static_cast<int8_t>(reg8(0))), cycles_ += 1; return;  // CBW
        case 0x99: st_.r[DX] = (st_.r[AX] & 0x8000) ? 0xFFFF : 0, cycles_ += 1; return;  // CWD
        case 0x9A: {  // CALL far
            const uint16_t ip = fetch16(), cs = fetch16();
            push(st_.seg[CS]);
            push(st_.ip);
            st_.seg[CS] = cs;
            st_.ip = ip;
            traceCall(true);
            cycles_ += 10;
            return;
        }
        case 0x9B: cycles_ += 1; return;  // WAIT (POLL): no coprocessor to wait for
        case 0x9C: push(static_cast<uint16_t>(st_.flags | kFixedFlags)), cycles_ += 2; return;  // PUSHF
        case 0x9D: setFlags(pop()), cycles_ += 3; return;  // POPF
        case 0x9E: setFlags(static_cast<uint16_t>((st_.flags & 0xFF00) | (reg8(4) & 0xD5))), cycles_ += 4; return;  // SAHF
        case 0x9F: setReg8(4, static_cast<uint8_t>(st_.flags | 0x02)), cycles_ += 2; return;  // LAHF
        case 0xA0: setReg8(0, read8(dataSeg(), fetch16())), cycles_ += 1; return;  // MOV AL, [moffs]
        case 0xA1: st_.r[AX] = read16(dataSeg(), fetch16()), cycles_ += 1; return;
        case 0xA2: write8(dataSeg(), fetch16(), reg8(0)), cycles_ += 1; return;
        case 0xA3: write16(dataSeg(), fetch16(), st_.r[AX]), cycles_ += 1; return;
        case 0xA8: alu8(4, reg8(0), fetch()), cycles_ += 1; return;  // TEST AL, imm
        case 0xA9: alu16(4, st_.r[AX], fetch16()), cycles_ += 1; return;
        case 0xC0:
        case 0xC1:
        case 0xD0:
        case 0xD1:
        case 0xD2:
        case 0xD3: {  // the shifts and rotations
            const ModRM m = modrm();
            const int count = op <= 0xC1 ? fetch() : op <= 0xD1 ? 1 : (st_.r[CX] & 0xFF);
            if (op & 1) setRM16(m, shift16(m.reg, getRM16(m), count));
            else setRM8(m, shift8(m.reg, getRM8(m), count));
            cycles_ += (m.mod == 3 ? 1 : 3) + (op >= 0xD2 || op <= 0xC1 ? 2 : 0);
            return;
        }
        case 0xC2:  // RET imm16
        case 0xC3: {
            const uint16_t n = op == 0xC2 ? fetch16() : 0;
            st_.ip = pop();
            st_.r[SP] = static_cast<uint16_t>(st_.r[SP] + n);
            cycles_ += 6;
            return;
        }
        case 0xC4:  // LES / LDS
        case 0xC5: {
            const ModRM m = modrm();
            st_.r[m.reg] = read16(m.seg, m.off);
            st_.seg[op == 0xC4 ? ES : DS] = read16(m.seg, static_cast<uint16_t>(m.off + 2));
            cycles_ += 6;
            return;
        }
        case 0xC6: {  // MOV r/m, imm
            const ModRM m = modrm();
            setRM8(m, fetch());
            cycles_ += 1;
            return;
        }
        case 0xC7: {
            const ModRM m = modrm();
            setRM16(m, fetch16());
            cycles_ += 1;
            return;
        }
        case 0xC8: {  // ENTER
            const uint16_t size = fetch16();
            const int level = fetch() & 0x1F;
            push(st_.r[BP]);
            const uint16_t frame = st_.r[SP];
            for (int i = 1; i < level; ++i) {
                st_.r[BP] = static_cast<uint16_t>(st_.r[BP] - 2);
                push(read16(st_.seg[SS], st_.r[BP]));
            }
            if (level > 0) push(frame);
            st_.r[BP] = frame;
            st_.r[SP] = static_cast<uint16_t>(st_.r[SP] - size);
            cycles_ += 8 + 4 * level;
            return;
        }
        case 0xC9:  // LEAVE
            st_.r[SP] = st_.r[BP];
            st_.r[BP] = pop();
            cycles_ += 2;
            return;
        case 0xCA:  // RETF imm16
        case 0xCB: {
            const uint16_t n = op == 0xCA ? fetch16() : 0;
            st_.ip = pop();
            st_.seg[CS] = pop();
            st_.r[SP] = static_cast<uint16_t>(st_.r[SP] + n);
            cycles_ += 9;
            return;
        }
        case 0xCC: interrupt(3), cycles_ += 9; return;  // INT3
        case 0xCD: interrupt(fetch()), cycles_ += 10; return;  // INT n
        case 0xCE:  // INTO
            if (flag(OF)) interrupt(4), cycles_ += 13;
            else cycles_ += 6;
            return;
        case 0xCF:  // IRET
            if (depth_ > 0) --depth_;
            if (tracer_) tracer_->returned();
            st_.ip = pop();
            st_.seg[CS] = pop();
            setFlags(pop());
            cycles_ += 10;
            return;
        case 0xD4: {  // AAM: a division by its byte (FluBBa's WSCpuTest)
            const uint8_t d = fetch(), al = reg8(0);
            if (d == 0) {
                divFlags(mul8Flags_);
                setFlag(ZF, (al & 0xC0) == 0);
                interrupt(0);
            } else {
                setReg8(4, static_cast<uint8_t>(al / d));
                setReg8(0, static_cast<uint8_t>(al % d));
                setFlag(AF, false), setFlag(CF, false), setFlag(OF, false);
                setSZP8(reg8(0));
            }
            cycles_ += 17;
            return;
        }
        case 0xD5: {  // AAD: AH times its byte, added to AL; the flags of that addition
            const uint16_t product = static_cast<uint16_t>(reg8(4) * fetch());
            mul16Flags_ = product >= 0x8000;
            const uint8_t v = alu8(0, reg8(0), static_cast<uint8_t>(product));
            st_.r[AX] = v;
            cycles_ += 6;
            return;
        }
        case 0xD6: setReg8(0, flag(CF) ? 0xFF : 0x00), cycles_ += 3; return;  // SALC
        case 0xD7: setReg8(0, read8(dataSeg(), static_cast<uint16_t>(st_.r[BX] + reg8(0)))), cycles_ += 5; return;  // XLAT
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            modrm();  // ESC: no coprocessor
            cycles_ += 1;
            return;
        case 0xE0:  // LOOPNZ / LOOPZ / LOOP
        case 0xE1:
        case 0xE2: {
            const int8_t rel = static_cast<int8_t>(fetch());
            st_.r[CX] = static_cast<uint16_t>(st_.r[CX] - 1);
            bool taken = st_.r[CX] != 0;
            if (op == 0xE0) taken = taken && !flag(ZF);
            if (op == 0xE1) taken = taken && flag(ZF);
            if (taken) st_.ip = static_cast<uint16_t>(st_.ip + rel);
            cycles_ += taken ? 5 : 2;
            return;
        }
        case 0xE3: {  // JCXZ
            const int8_t rel = static_cast<int8_t>(fetch());
            if (st_.r[CX] == 0) st_.ip = static_cast<uint16_t>(st_.ip + rel), cycles_ += 4;
            else cycles_ += 1;
            return;
        }
        case 0xE4: setReg8(0, bus_.in(fetch())), cycles_ += 7; return;  // IN AL, imm8
        case 0xE5: {
            const uint8_t p = fetch();
            st_.r[AX] = static_cast<uint16_t>(bus_.in(p) | (bus_.in(static_cast<uint16_t>(p + 1)) << 8));
            cycles_ += 6;
            return;
        }
        case 0xE6: bus_.out(fetch(), reg8(0)), cycles_ += 6; return;  // OUT imm8, AL
        case 0xE7: {
            const uint8_t p = fetch();
            bus_.out(p, static_cast<uint8_t>(st_.r[AX]));
            bus_.out(static_cast<uint16_t>(p + 1), static_cast<uint8_t>(st_.r[AX] >> 8));
            cycles_ += 6;
            return;
        }
        case 0xE8: {  // CALL near
            const uint16_t rel = fetch16();
            push(st_.ip);
            st_.ip = static_cast<uint16_t>(st_.ip + rel);
            traceCall(false);
            cycles_ += 5;
            return;
        }
        case 0xE9: {  // JMP near
            const uint16_t rel = fetch16();
            st_.ip = static_cast<uint16_t>(st_.ip + rel);
            cycles_ += 4;
            return;
        }
        case 0xEA: {  // JMP far
            const uint16_t ip = fetch16(), cs = fetch16();
            st_.ip = ip;
            st_.seg[CS] = cs;
            cycles_ += 7;
            return;
        }
        case 0xEB: {  // JMP short
            const int8_t rel = static_cast<int8_t>(fetch());
            st_.ip = static_cast<uint16_t>(st_.ip + rel);
            cycles_ += 4;
            return;
        }
        case 0xEC: setReg8(0, bus_.in(st_.r[DX])), cycles_ += 6; return;  // IN AL, DX
        case 0xED:
            st_.r[AX] = static_cast<uint16_t>(bus_.in(st_.r[DX]) | (bus_.in(static_cast<uint16_t>(st_.r[DX] + 1)) << 8));
            cycles_ += 6;
            return;
        case 0xEE: bus_.out(st_.r[DX], reg8(0)), cycles_ += 6; return;  // OUT DX, AL
        case 0xEF:
            bus_.out(st_.r[DX], static_cast<uint8_t>(st_.r[AX]));
            bus_.out(static_cast<uint16_t>(st_.r[DX] + 1), static_cast<uint8_t>(st_.r[AX] >> 8));
            cycles_ += 6;
            return;
        case 0xF4: st_.halted = 1, cycles_ += 9; return;  // HLT
        case 0xF5: setFlag(CF, !flag(CF)), cycles_ += 4; return;  // CMC
        case 0xF6:
        case 0xF7: group3(op); return;
        case 0xF8: setFlag(CF, false), cycles_ += 4; return;
        case 0xF9: setFlag(CF, true), cycles_ += 4; return;
        case 0xFA: setFlag(IF, false), cycles_ += 4; return;
        case 0xFB: setFlag(IF, true), interruptsHeld_ = true, cycles_ += 4; return;
        case 0xFC: setFlag(DF, false), cycles_ += 4; return;
        case 0xFD: setFlag(DF, true), cycles_ += 4; return;
        case 0xFE:  // INC / DEC r/m8; the rest as FF (FluBBa's WSCpuTest)
        case 0xFF: {
            const ModRM m = modrm();
            if (op == 0xFE && m.reg < 2) {
                setRM8(m, inc8(getRM8(m), m.reg == 0 ? 1 : -1));
                cycles_ += m.mod == 3 ? 1 : 3;
                return;
            }
            switch (m.reg) {
                case 0:
                case 1: setRM16(m, inc16(getRM16(m), m.reg == 0 ? 1 : -1)), cycles_ += m.mod == 3 ? 1 : 3; break;
                case 2: {  // CALL near r/m
                    const uint16_t to = getRM16(m);
                    push(st_.ip);
                    st_.ip = to;
                    traceCall(false);
                    cycles_ += m.mod == 3 ? 5 : 6;
                    break;
                }
                case 3: {  // CALL far m: the return address is pushed before the target is read
                    push(st_.seg[CS]);
                    push(st_.ip);
                    const uint16_t ip = read16(m.seg, m.off), cs = read16(m.seg, static_cast<uint16_t>(m.off + 2));
                    st_.ip = ip;
                    st_.seg[CS] = cs;
                    traceCall(true);
                    cycles_ += 12;
                    break;
                }
                case 4: st_.ip = getRM16(m), cycles_ += m.mod == 3 ? 4 : 5; break;  // JMP near r/m
                case 5:  // JMP far m
                    st_.ip = read16(m.seg, m.off);
                    st_.seg[CS] = read16(m.seg, static_cast<uint16_t>(m.off + 2));
                    cycles_ += 9;
                    break;
                case 6: push(getRM16(m)), cycles_ += m.mod == 3 ? 1 : 2; break;  // PUSH r/m
                default: cycles_ += 1; break;  // FF /7: nothing
            }
            return;
        }
        default:
            // What the V30MZ does not have (0x0F, 0x63-0x67, 0xF1...): a cycle and nothing.
            cycles_ += 1;
            return;
    }
}

}  // namespace plumws
