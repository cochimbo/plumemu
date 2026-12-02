// The 6809's instructions, page by page (the opcodes alone, then those after 0x10 and 0x11).
#include "m6809.h"

namespace plumvec {

void M6809::reset() {
    dp = 0;
    cc = kI | kF;
    irq_ = firq_ = nmiPending_ = nmiArmed_ = false;
    cwai_ = sync_ = false;
    pc = rd16(0xFFFE);
}

uint16_t& M6809::indexReg(int r) {
    switch (r & 3) {
    case 0: return x;
    case 1: return y;
    case 2: return u;
    default: return s;
    }
}

uint16_t M6809::indexed(int& cycles) {
    const uint8_t post = fetch();
    uint16_t& r = indexReg(post >> 5);
    if (!(post & 0x80)) {  // a 5-bit offset
        int off = post & 0x1F;
        if (off & 0x10) off -= 32;
        cycles += 1;
        return static_cast<uint16_t>(r + off);
    }
    uint16_t ea;
    switch (post & 0x0F) {
    case 0x0: ea = r++, cycles += 2; break;
    case 0x1: ea = r, r = static_cast<uint16_t>(r + 2), cycles += 3; break;
    case 0x2: ea = --r, cycles += 2; break;
    case 0x3: r = static_cast<uint16_t>(r - 2), ea = r, cycles += 3; break;
    case 0x4: ea = r; break;
    case 0x5: ea = static_cast<uint16_t>(r + static_cast<int8_t>(b)), cycles += 1; break;
    case 0x6: ea = static_cast<uint16_t>(r + static_cast<int8_t>(a)), cycles += 1; break;
    case 0x8: ea = static_cast<uint16_t>(r + static_cast<int8_t>(fetch())), cycles += 1; break;
    case 0x9: ea = static_cast<uint16_t>(r + fetch16()), cycles += 4; break;
    case 0xB: ea = static_cast<uint16_t>(r + d()), cycles += 4; break;
    case 0xC: {
        const int8_t o = static_cast<int8_t>(fetch());
        ea = static_cast<uint16_t>(pc + o), cycles += 1;
        break;
    }
    case 0xD: {
        const uint16_t o = fetch16();
        ea = static_cast<uint16_t>(pc + o), cycles += 5;
        break;
    }
    case 0xF: ea = fetch16(), cycles += 2; break;
    default: ea = r; break;  // 7 and E: not used
    }
    if (post & 0x10) {  // indirect
        ea = rd16(ea);
        cycles += 3;
    }
    return ea;
}

uint8_t M6809::add8(uint8_t l, uint8_t r, int carry) {
    const unsigned t = static_cast<unsigned>(l) + r + static_cast<unsigned>(carry);
    cc &= static_cast<uint8_t>(~(kH | kV | kC));
    if ((l ^ r ^ t) & 0x10) cc |= kH;
    if (~(l ^ r) & (l ^ t) & 0x80) cc |= kV;
    if (t & 0x100) cc |= kC;
    const uint8_t v = static_cast<uint8_t>(t);
    flagsNZ8(v);
    return v;
}

uint8_t M6809::sub8(uint8_t l, uint8_t r, int borrow) {
    const unsigned t = static_cast<unsigned>(l) - r - static_cast<unsigned>(borrow);
    cc &= static_cast<uint8_t>(~(kV | kC));
    if ((l ^ r) & (l ^ t) & 0x80) cc |= kV;
    if (t & 0x100) cc |= kC;
    const uint8_t v = static_cast<uint8_t>(t);
    flagsNZ8(v);
    return v;
}

uint16_t M6809::add16(uint16_t l, uint16_t r) {
    const uint32_t t = static_cast<uint32_t>(l) + r;
    cc &= static_cast<uint8_t>(~(kV | kC));
    if (~(l ^ r) & (l ^ t) & 0x8000) cc |= kV;
    if (t & 0x10000) cc |= kC;
    const uint16_t v = static_cast<uint16_t>(t);
    flagsNZ16(v);
    return v;
}

uint16_t M6809::sub16(uint16_t l, uint16_t r) {
    const uint32_t t = static_cast<uint32_t>(l) - r;
    cc &= static_cast<uint8_t>(~(kV | kC));
    if ((l ^ r) & (l ^ t) & 0x8000) cc |= kV;
    if (t & 0x10000) cc |= kC;
    const uint16_t v = static_cast<uint16_t>(t);
    flagsNZ16(v);
    return v;
}

uint8_t M6809::rmw(int op, uint8_t v) {
    uint8_t r = v;
    const bool carry = (cc & kC) != 0;
    switch (op & 0x0F) {
    case 0x0:
    case 0x1:  // NEG
        r = static_cast<uint8_t>(-v);
        cc &= static_cast<uint8_t>(~(kV | kC));
        if (v == 0x80) cc |= kV;
        if (v) cc |= kC;
        break;
    case 0x2:
    case 0x3:  // COM
        r = static_cast<uint8_t>(~v);
        cc = static_cast<uint8_t>((cc & ~kV) | kC);
        break;
    case 0x4:
    case 0x5:  // LSR
        r = static_cast<uint8_t>(v >> 1);
        cc = static_cast<uint8_t>((cc & ~kC) | (v & 1 ? kC : 0));
        break;
    case 0x6:  // ROR
        r = static_cast<uint8_t>(v >> 1 | (carry ? 0x80 : 0));
        cc = static_cast<uint8_t>((cc & ~kC) | (v & 1 ? kC : 0));
        break;
    case 0x7:  // ASR
        r = static_cast<uint8_t>(v >> 1 | (v & 0x80));
        cc = static_cast<uint8_t>((cc & ~kC) | (v & 1 ? kC : 0));
        break;
    case 0x8:  // ASL
    case 0x9:  // ROL
        r = static_cast<uint8_t>(v << 1 | ((op & 0x0F) == 0x9 && carry ? 1 : 0));
        cc = static_cast<uint8_t>((cc & ~(kC | kV)) | (v & 0x80 ? kC : 0) | ((v ^ (v << 1)) & 0x80 ? kV : 0));
        break;
    case 0xA:
    case 0xB:  // DEC
        r = static_cast<uint8_t>(v - 1);
        cc = static_cast<uint8_t>((cc & ~kV) | (v == 0x80 ? kV : 0));
        break;
    case 0xC:  // INC
        r = static_cast<uint8_t>(v + 1);
        cc = static_cast<uint8_t>((cc & ~kV) | (v == 0x7F ? kV : 0));
        break;
    case 0xD:  // TST
        cc &= static_cast<uint8_t>(~kV);
        break;
    case 0xF:  // CLR
        r = 0;
        cc &= static_cast<uint8_t>(~(kV | kC));
        break;
    default: break;
    }
    flagsNZ8(r);
    return r;
}

bool M6809::condition(int c) const {
    const bool C = cc & kC, V = cc & kV, Z = cc & kZ, N = cc & kN;
    switch (c & 0x0F) {
    case 0x0: return true;
    case 0x1: return false;
    case 0x2: return !(C || Z);
    case 0x3: return C || Z;
    case 0x4: return !C;
    case 0x5: return C;
    case 0x6: return !Z;
    case 0x7: return Z;
    case 0x8: return !V;
    case 0x9: return V;
    case 0xA: return !N;
    case 0xB: return N;
    case 0xC: return N == V;
    case 0xD: return N != V;
    case 0xE: return !Z && N == V;
    default: return Z || N != V;
    }
}

uint16_t M6809::regValue(int code) const {
    switch (code & 0x0F) {
    case 0x0: return d();
    case 0x1: return x;
    case 0x2: return y;
    case 0x3: return u;
    case 0x4: return s;
    case 0x5: return pc;
    case 0x8: return static_cast<uint16_t>(0xFF00 | a);
    case 0x9: return static_cast<uint16_t>(0xFF00 | b);
    case 0xA: return static_cast<uint16_t>(0xFF00 | cc);
    case 0xB: return static_cast<uint16_t>(0xFF00 | dp);
    default: return 0xFFFF;
    }
}

void M6809::setReg(int code, uint16_t v) {
    switch (code & 0x0F) {
    case 0x0: setD(v); break;
    case 0x1: x = v; break;
    case 0x2: y = v; break;
    case 0x3: u = v; break;
    case 0x4: s = v, nmiArmed_ = true; break;
    case 0x5: pc = v; break;
    case 0x8: a = static_cast<uint8_t>(v); break;
    case 0x9: b = static_cast<uint8_t>(v); break;
    case 0xA: cc = static_cast<uint8_t>(v); break;
    case 0xB: dp = static_cast<uint8_t>(v); break;
    default: break;
    }
}

int M6809::pushRegs(uint16_t& sp, uint16_t& other, uint8_t list) {
    int n = 0;
    if (list & 0x80) push16(sp, pc), n += 2;
    if (list & 0x40) push16(sp, other), n += 2;
    if (list & 0x20) push16(sp, y), n += 2;
    if (list & 0x10) push16(sp, x), n += 2;
    if (list & 0x08) push8(sp, dp), n += 1;
    if (list & 0x04) push8(sp, b), n += 1;
    if (list & 0x02) push8(sp, a), n += 1;
    if (list & 0x01) push8(sp, cc), n += 1;
    return n;
}

int M6809::pullRegs(uint16_t& sp, uint16_t& other, uint8_t list) {
    int n = 0;
    if (list & 0x01) cc = pull8(sp), n += 1;
    if (list & 0x02) a = pull8(sp), n += 1;
    if (list & 0x04) b = pull8(sp), n += 1;
    if (list & 0x08) dp = pull8(sp), n += 1;
    if (list & 0x10) x = pull16(sp), n += 2;
    if (list & 0x20) y = pull16(sp), n += 2;
    if (list & 0x40) other = pull16(sp), n += 2;
    if (list & 0x80) pc = pull16(sp), n += 2;
    return n;
}

void M6809::pushAll() {
    push16(s, pc);
    push16(s, u);
    push16(s, y);
    push16(s, x);
    push8(s, dp);
    push8(s, b);
    push8(s, a);
    push8(s, cc);
}

int M6809::interrupt(uint16_t vector, bool all, uint8_t mask) {
    int cycles = all ? 19 : 10;
    if (cwai_) {  // CWAI pushed everything already
        cwai_ = false;
        cycles = 7;
    } else if (all) {
        cc |= kE;
        pushAll();
    } else {
        cc &= static_cast<uint8_t>(~kE);
        push16(s, pc);
        push8(s, cc);
    }
    cc |= mask;
    pc = rd16(vector);
    return cycles;
}

int M6809::step() {
    if (sync_) {
        if (!irq_ && !firq_ && !nmiPending_) return 1;
        sync_ = false;
    }
    if (nmiPending_ && nmiArmed_) {
        nmiPending_ = false;
        return interrupt(0xFFFC, true, kI | kF);
    }
    if (firq_ && !(cc & kF)) return interrupt(0xFFF6, cwai_, kI | kF);
    if (irq_ && !(cc & kI)) return interrupt(0xFFF8, true, kI);
    if (cwai_) return 1;
    return page0(fetch());
}

int M6809::page0(uint8_t op) {
    const int row = op >> 4;
    // The read-modify-write rows: direct, A, B, indexed, extended.
    if (row == 0x0 || row == 0x6 || row == 0x7) {
        int cycles = 0;
        const uint16_t ea = row == 0x0 ? direct() : row == 0x6 ? indexed(cycles) : fetch16();
        const int o = op & 0x0F;
        if (o == 0xE) {  // JMP
            pc = ea;
            return (row == 0x0 ? 3 : row == 0x6 ? 3 : 4) + cycles;
        }
        cycles += row == 0x7 ? 7 : 6;
        if (o == 0xD) rmw(o, rd(ea));
        else if (o == 0xF) {
            (void)rd(ea);
            wr(ea, rmw(o, 0));
        } else
            wr(ea, rmw(o, rd(ea)));
        return cycles;
    }
    if (row == 0x4 || row == 0x5) {
        uint8_t& r = row == 0x4 ? a : b;
        const int o = op & 0x0F;
        if (o != 0xE) r = rmw(o, r);
        return 2;
    }
    if (row == 0x2) {
        const int8_t o = static_cast<int8_t>(fetch());
        if (condition(op)) pc = static_cast<uint16_t>(pc + o);
        return 3;
    }
    if (row == 0x1) {
        switch (op) {
        case 0x10: return page2(fetch());
        case 0x11: return page3(fetch());
        case 0x13: sync_ = true; return 4;
        case 0x16: {
            const uint16_t o = fetch16();
            pc = static_cast<uint16_t>(pc + o);
            return 5;
        }
        case 0x17: {
            const uint16_t o = fetch16();
            push16(s, pc);
            pc = static_cast<uint16_t>(pc + o);
            return 9;
        }
        case 0x19: {  // DAA
            int fix = 0;
            const int msn = a & 0xF0, lsn = a & 0x0F;
            if (lsn > 9 || (cc & kH)) fix |= 0x06;
            if (msn > 0x80 && lsn > 9) fix |= 0x60;
            if (msn > 0x90 || (cc & kC)) fix |= 0x60;
            const unsigned t = static_cast<unsigned>(a) + static_cast<unsigned>(fix);
            a = static_cast<uint8_t>(t);
            cc &= static_cast<uint8_t>(~kV);
            if (t & 0x100) cc |= kC;
            flagsNZ8(a);
            return 2;
        }
        case 0x1A: cc |= fetch(); return 3;
        case 0x1C: cc &= fetch(); return 3;
        case 0x1D:
            a = b & 0x80 ? 0xFF : 0x00;
            flagsNZ16(d());
            return 2;
        case 0x1E: {
            const uint8_t post = fetch();
            const uint16_t v1 = regValue(post >> 4), v2 = regValue(post);
            setReg(post >> 4, v2);
            setReg(post, v1);
            return 8;
        }
        case 0x1F: {
            const uint8_t post = fetch();
            setReg(post, regValue(post >> 4));
            return 6;
        }
        default: return 2;  // NOP and the unused ones
        }
    }
    if (row == 0x3) {
        switch (op) {
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33: {
            int cycles = 4;
            const uint16_t ea = indexed(cycles);
            if (op == 0x30) x = ea;
            else if (op == 0x31) y = ea;
            else if (op == 0x32) s = ea, nmiArmed_ = true;
            else u = ea;
            if (op <= 0x31) cc = static_cast<uint8_t>((cc & ~kZ) | (ea ? 0 : kZ));
            return cycles;
        }
        case 0x34: return 5 + pushRegs(s, u, fetch());
        case 0x35: return 5 + pullRegs(s, u, fetch());
        case 0x36: return 5 + pushRegs(u, s, fetch());
        case 0x37: return 5 + pullRegs(u, s, fetch());
        case 0x39: pc = pull16(s); return 5;
        case 0x3A: x = static_cast<uint16_t>(x + b); return 3;
        case 0x3B:
            cc = pull8(s);
            if (cc & kE) {
                a = pull8(s);
                b = pull8(s);
                dp = pull8(s);
                x = pull16(s);
                y = pull16(s);
                u = pull16(s);
                pc = pull16(s);
                return 15;
            }
            pc = pull16(s);
            return 6;
        case 0x3C:
            cc &= fetch();
            cc |= kE;
            pushAll();
            cwai_ = true;
            return 20;
        case 0x3D: {
            const uint16_t r = static_cast<uint16_t>(a * b);
            setD(r);
            cc = static_cast<uint8_t>((cc & ~(kZ | kC)) | (r ? 0 : kZ) | (r & 0x80 ? kC : 0));
            return 11;
        }
        case 0x3F: return interrupt(0xFFFA, true, kI | kF);
        default: return 2;
        }
    }
    // Rows 8-F: A's (8-B) and B's (C-F), immediate, direct, indexed and extended.
    if (op == 0x8D) {  // BSR
        const int8_t o = static_cast<int8_t>(fetch());
        push16(s, pc);
        pc = static_cast<uint16_t>(pc + o);
        return 7;
    }
    const int mode = (op >> 4) & 3;
    const bool bSide = op >= 0xC0;
    const int o = op & 0x0F;
    int cycles = 0;
    uint16_t ea = 0;
    if (mode == 1) ea = direct();
    else if (mode == 2) ea = indexed(cycles);
    else if (mode == 3) ea = fetch16();
    auto get8 = [&]() { return mode == 0 ? fetch() : rd(ea); };
    auto get16 = [&]() { return mode == 0 ? fetch16() : rd16(ea); };
    static constexpr int kNarrow[4] = {2, 4, 4, 5}, kWideLoad[4] = {3, 5, 5, 6}, kWideMath[4] = {4, 6, 6, 7},
                         kJsr[4] = {7, 7, 7, 8};
    int base;
    if (!bSide && o == 0xD) base = kJsr[mode];
    else if (o == 3 || (!bSide && o == 0xC)) base = kWideMath[mode];
    else if (o >= 0xC) base = kWideLoad[mode];
    else base = kNarrow[mode];
    uint8_t& r = bSide ? b : a;
    switch (o) {
    case 0x0: r = sub8(r, get8(), 0); break;
    case 0x1: sub8(r, get8(), 0); break;
    case 0x2: r = sub8(r, get8(), cc & kC ? 1 : 0); break;
    case 0x3:
        if (bSide) setD(add16(d(), get16()));
        else setD(sub16(d(), get16()));
        break;
    case 0x4: r &= get8(), flagsNZ8(r), cc &= static_cast<uint8_t>(~kV); break;
    case 0x5: flagsNZ8(static_cast<uint8_t>(r & get8())), cc &= static_cast<uint8_t>(~kV); break;
    case 0x6: r = get8(), flagsNZ8(r), cc &= static_cast<uint8_t>(~kV); break;
    case 0x7:
        if (mode) wr(ea, r);
        flagsNZ8(r), cc &= static_cast<uint8_t>(~kV);
        break;
    case 0x8: r ^= get8(), flagsNZ8(r), cc &= static_cast<uint8_t>(~kV); break;
    case 0x9: r = add8(r, get8(), cc & kC ? 1 : 0); break;
    case 0xA: r |= get8(), flagsNZ8(r), cc &= static_cast<uint8_t>(~kV); break;
    case 0xB: r = add8(r, get8(), 0); break;
    case 0xC:
        if (bSide) {
            setD(get16());
            flagsNZ16(d()), cc &= static_cast<uint8_t>(~kV);
        } else
            sub16(x, get16());
        break;
    case 0xD:
        if (bSide) {
            if (mode) wr16(ea, d());
            flagsNZ16(d()), cc &= static_cast<uint8_t>(~kV);
        } else {
            push16(s, pc);
            pc = ea;
        }
        break;
    case 0xE: {
        uint16_t& w = bSide ? u : x;
        w = get16();
        flagsNZ16(w), cc &= static_cast<uint8_t>(~kV);
        break;
    }
    default: {
        const uint16_t w = bSide ? u : x;
        if (mode) wr16(ea, w);
        flagsNZ16(w), cc &= static_cast<uint8_t>(~kV);
        break;
    }
    }
    return base + cycles;
}

int M6809::page2(uint8_t op) {
    if (op >= 0x21 && op <= 0x2F) {
        const uint16_t o = fetch16();
        if (condition(op)) {
            pc = static_cast<uint16_t>(pc + o);
            return 6;
        }
        return 5;
    }
    if (op == 0x3F) return interrupt(0xFFF4, true, 0) + 1;
    const int mode = (op >> 4) & 3;
    const int o = op & 0x0F;
    if (op < 0x80 || (o != 0x3 && o != 0xC && o != 0xE && o != 0xF)) return page0(op) + 1;
    int cycles = 0;
    uint16_t ea = 0;
    if (mode == 1) ea = direct();
    else if (mode == 2) ea = indexed(cycles);
    else if (mode == 3) ea = fetch16();
    auto get16 = [&]() { return mode == 0 ? fetch16() : rd16(ea); };
    static constexpr int kCmp[4] = {5, 7, 7, 8}, kLoad[4] = {4, 6, 6, 7};
    const bool sSide = op >= 0xC0;
    uint16_t& w = sSide ? s : y;
    switch (o) {
    case 0x3:
        if (sSide) return page0(op) + 1;
        sub16(d(), get16());
        return kCmp[mode] + cycles;
    case 0xC:
        if (sSide) return page0(op) + 1;
        sub16(y, get16());
        return kCmp[mode] + cycles;
    case 0xE:
        w = get16();
        if (sSide) nmiArmed_ = true;
        flagsNZ16(w), cc &= static_cast<uint8_t>(~kV);
        return kLoad[mode] + cycles;
    default:
        if (mode) wr16(ea, w);
        flagsNZ16(w), cc &= static_cast<uint8_t>(~kV);
        return kLoad[mode] + cycles;
    }
}

int M6809::page3(uint8_t op) {
    if (op == 0x3F) return interrupt(0xFFF2, true, 0) + 1;
    const int o = op & 0x0F;
    if (op < 0x80 || op >= 0xC0 || (o != 0x3 && o != 0xC)) return page0(op) + 1;
    const int mode = (op >> 4) & 3;
    int cycles = 0;
    uint16_t ea = 0;
    if (mode == 1) ea = direct();
    else if (mode == 2) ea = indexed(cycles);
    else if (mode == 3) ea = fetch16();
    const uint16_t v = mode == 0 ? fetch16() : rd16(ea);
    sub16(o == 0x3 ? u : s, v);
    static constexpr int kCmp[4] = {5, 7, 7, 8};
    return kCmp[mode] + cycles;
}

}  // namespace plumvec
