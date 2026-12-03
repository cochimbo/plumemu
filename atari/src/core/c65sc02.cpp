// The 65SC02's instructions and their cycles.
#include "c65sc02.h"

namespace plumatari {

void C65SC02::reset() {
    s_.p = static_cast<uint8_t>((s_.p | I | U) & ~D);
    s_.nmiPending = false;
    s_.sp = static_cast<uint8_t>(s_.sp - 3);
    s_.pc = read16(0xFFFC);
    depth_ = 0;
}

int C65SC02::interrupt(uint16_t vector, bool brk) {
    ++depth_;  // (a BRK too: it returns by RTI)
    if (tracer_) tracer_->interrupt(vector);
    push(static_cast<uint8_t>(s_.pc >> 8));
    push(static_cast<uint8_t>(s_.pc));
    push(static_cast<uint8_t>(s_.p | U | (brk ? B : 0)));
    s_.p = static_cast<uint8_t>((s_.p | I) & ~D);
    s_.pc = read16(vector);
    return 7;
}

void C65SC02::adc(uint8_t v) {
    const unsigned carry = s_.p & C;
    if (!(s_.p & D)) {
        const unsigned sum = s_.a + v + carry;
        flag(V, ~(s_.a ^ v) & (s_.a ^ sum) & 0x80);
        flag(C, sum > 0xFF);
        s_.a = static_cast<uint8_t>(sum);
        setZN(s_.a);
        return;
    }
    // Decimal: the CMOS one sets N and Z from the result, and takes a cycle more.
    unsigned lo = (s_.a & 0x0F) + (v & 0x0F) + carry;
    unsigned hi = (s_.a & 0xF0) + (v & 0xF0);
    if (lo > 9) lo += 6;
    if (lo > 0x0F) hi += 0x10;
    flag(V, ~(s_.a ^ v) & (s_.a ^ hi) & 0x80);
    if (hi > 0x90) hi += 0x60;
    flag(C, hi > 0xFF);
    s_.a = static_cast<uint8_t>(hi | (lo & 0x0F));
    setZN(s_.a);
    ++extra_;
}

void C65SC02::sbc(uint8_t v) {
    const unsigned borrow = (s_.p & C) ? 0 : 1;
    const unsigned diff = s_.a - v - borrow;
    if (!(s_.p & D)) {
        flag(V, (s_.a ^ v) & (s_.a ^ diff) & 0x80);
        flag(C, diff < 0x100);
        s_.a = static_cast<uint8_t>(diff);
        setZN(s_.a);
        return;
    }
    // The 65C02's way (Bruce Clark's): the binary difference, less 60 if it went below
    // zero, less 6 if the low digit did.
    const int lo = (s_.a & 0x0F) - (v & 0x0F) - static_cast<int>(borrow);
    int r = static_cast<int>(s_.a) - v - static_cast<int>(borrow);
    if (r < 0) r -= 0x60;
    if (lo < 0) r -= 0x06;
    flag(V, (s_.a ^ v) & (s_.a ^ diff) & 0x80);
    flag(C, diff < 0x100);
    s_.a = static_cast<uint8_t>(r);
    setZN(s_.a);
    ++extra_;
}

void C65SC02::compare(uint8_t r, uint8_t v) {
    flag(C, r >= v);
    setZN(static_cast<uint8_t>(r - v));
}

int C65SC02::step() {
    if (s_.nmiPending) {
        s_.nmiPending = false;
        return interrupt(0xFFFA, false);
    }
    // (Out of the interrupts with only them running, the game's SEI no longer holds them
    // off: its program is not running to clear it.)
    if (s_.irqLine && (!(s_.p & I) || (interruptsOnly_ && depth_ == 0))) return interrupt(0xFFFE, false);
    if (interruptsOnly_ && depth_ == 0) return 2;  // waiting, out of the interrupts
    extra_ = 0;
    const uint8_t op = fetch();
    // The addresses of the modes; the indexed ones count a crossed page.
    auto zp = [&] { return static_cast<uint16_t>(fetch()); };
    auto zpx = [&] { return static_cast<uint16_t>(static_cast<uint8_t>(fetch() + s_.x)); };
    auto zpy = [&] { return static_cast<uint16_t>(static_cast<uint8_t>(fetch() + s_.y)); };
    auto abs = [&] { return fetch16(); };
    auto indexed = [&](uint16_t base, uint8_t i) {
        const uint16_t a = static_cast<uint16_t>(base + i);
        if ((a ^ base) & 0xFF00) ++extra_;
        return a;
    };
    auto absx = [&] { return indexed(fetch16(), s_.x); };
    auto absy = [&] { return indexed(fetch16(), s_.y); };
    auto indx = [&] { return readZp16(static_cast<uint8_t>(fetch() + s_.x)); };
    auto indy = [&] { return indexed(readZp16(fetch()), s_.y); };
    auto indz = [&] { return readZp16(fetch()); };
    auto branch = [&](bool taken) {
        const int8_t offset = static_cast<int8_t>(fetch());
        if (!taken) return 2;
        const uint16_t target = static_cast<uint16_t>(s_.pc + offset);
        const int c = ((target ^ s_.pc) & 0xFF00) ? 4 : 3;
        s_.pc = target;
        return c;
    };
    auto rmw = [&](uint16_t a, auto change) {
        const uint8_t v = change(rd(a));
        wr(a, v);
    };
    auto asl = [&](uint8_t v) { flag(C, v & 0x80); v = static_cast<uint8_t>(v << 1); setZN(v); return v; };
    auto lsr = [&](uint8_t v) { flag(C, v & 1); v = static_cast<uint8_t>(v >> 1); setZN(v); return v; };
    auto rol = [&](uint8_t v) { const bool c = s_.p & C; flag(C, v & 0x80); v = static_cast<uint8_t>(v << 1 | static_cast<int>(c)); setZN(v); return v; };
    auto ror = [&](uint8_t v) { const bool c = s_.p & C; flag(C, v & 1); v = static_cast<uint8_t>(v >> 1 | (c ? 0x80 : 0)); setZN(v); return v; };
    auto inc = [&](uint8_t v) { setZN(++v); return v; };
    auto dec = [&](uint8_t v) { setZN(--v); return v; };
    auto bit = [&](uint8_t v, bool imm) {
        flag(Z, !(s_.a & v));
        if (!imm) s_.p = static_cast<uint8_t>((s_.p & 0x3F) | (v & 0xC0));
    };
    auto ora = [&](uint8_t v) { setZN(s_.a |= v); };
    auto and_ = [&](uint8_t v) { setZN(s_.a &= v); };
    auto eor = [&](uint8_t v) { setZN(s_.a ^= v); };
    auto lda = [&](uint8_t v) { setZN(s_.a = v); };
    auto ldx = [&](uint8_t v) { setZN(s_.x = v); };
    auto ldy = [&](uint8_t v) { setZN(s_.y = v); };
    auto tsb = [&](uint16_t a) { const uint8_t v = rd(a); flag(Z, !(v & s_.a)); wr(a, v | s_.a); };
    auto trb = [&](uint16_t a) { const uint8_t v = rd(a); flag(Z, !(v & s_.a)); wr(a, static_cast<uint8_t>(v & ~s_.a)); };

    // The eight ALU instructions on their eight modes: x1, x5, x9, xD, x11, x15, x19, x1D, x12.
    const int group = op >> 5;
    if ((op & 0x03) == 0x01 || (op & 0x1F) == 0x12) {
        uint16_t a = 0;
        int cycles = 0;
        bool imm = false;
        switch (op & 0x1F) {
            case 0x01: a = indx(); cycles = 6; break;
            case 0x05: a = zp(); cycles = 3; break;
            case 0x09: imm = true; cycles = 2; break;
            case 0x0D: a = abs(); cycles = 4; break;
            case 0x11: a = indy(); cycles = 5; break;
            case 0x12: a = indz(); cycles = 5; break;
            case 0x15: a = zpx(); cycles = 4; break;
            case 0x19: a = absy(); cycles = 4; break;
            case 0x1D: a = absx(); cycles = 4; break;
        }
        if (group == 4) {  // STA: no immediate (89 is BIT #), a fixed cycle on indexes
            if (imm) {
                bit(fetch(), true);
                return 2;
            }
            if ((op & 0x1F) == 0x11 || (op & 0x1F) == 0x19 || (op & 0x1F) == 0x1D) extra_ = 1;
            wr(a, s_.a);
            return cycles + extra_;
        }
        const uint8_t v = imm ? fetch() : rd(a);
        switch (group) {
            case 0: ora(v); break;
            case 1: and_(v); break;
            case 2: eor(v); break;
            case 3: adc(v); break;
            case 5: lda(v); break;
            case 6: compare(s_.a, v); break;
            case 7: sbc(v); break;
        }
        return cycles + extra_;
    }

    switch (op) {
        // Shifts and the rest of the read-modify-writes.
        case 0x06: rmw(zp(), asl); return 5;
        case 0x16: rmw(zpx(), asl); return 6;
        case 0x0E: rmw(abs(), asl); return 6;
        case 0x1E: rmw(absx(), asl); return 6 + extra_;
        case 0x0A: s_.a = asl(s_.a); return 2;
        case 0x46: rmw(zp(), lsr); return 5;
        case 0x56: rmw(zpx(), lsr); return 6;
        case 0x4E: rmw(abs(), lsr); return 6;
        case 0x5E: rmw(absx(), lsr); return 6 + extra_;
        case 0x4A: s_.a = lsr(s_.a); return 2;
        case 0x26: rmw(zp(), rol); return 5;
        case 0x36: rmw(zpx(), rol); return 6;
        case 0x2E: rmw(abs(), rol); return 6;
        case 0x3E: rmw(absx(), rol); return 6 + extra_;
        case 0x2A: s_.a = rol(s_.a); return 2;
        case 0x66: rmw(zp(), ror); return 5;
        case 0x76: rmw(zpx(), ror); return 6;
        case 0x6E: rmw(abs(), ror); return 6;
        case 0x7E: rmw(absx(), ror); return 6 + extra_;
        case 0x6A: s_.a = ror(s_.a); return 2;
        case 0xE6: rmw(zp(), inc); return 5;
        case 0xF6: rmw(zpx(), inc); return 6;
        case 0xEE: rmw(abs(), inc); return 6;
        case 0xFE: { const uint16_t a = static_cast<uint16_t>(fetch16() + s_.x); rmw(a, inc); return 7; }
        case 0x1A: s_.a = inc(s_.a); return 2;
        case 0xC6: rmw(zp(), dec); return 5;
        case 0xD6: rmw(zpx(), dec); return 6;
        case 0xCE: rmw(abs(), dec); return 6;
        case 0xDE: { const uint16_t a = static_cast<uint16_t>(fetch16() + s_.x); rmw(a, dec); return 7; }
        case 0x3A: s_.a = dec(s_.a); return 2;
        case 0x04: tsb(zp()); return 5;
        case 0x0C: tsb(abs()); return 6;
        case 0x14: trb(zp()); return 5;
        case 0x1C: trb(abs()); return 6;
        // BIT.
        case 0x24: bit(rd(zp()), false); return 3;
        case 0x2C: bit(rd(abs()), false); return 4;
        case 0x34: bit(rd(zpx()), false); return 4;
        case 0x3C: bit(rd(absx()), false); return 4 + extra_;
        // Loads and stores of X and Y, STZ.
        case 0xA2: ldx(fetch()); return 2;
        case 0xA6: ldx(rd(zp())); return 3;
        case 0xB6: ldx(rd(zpy())); return 4;
        case 0xAE: ldx(rd(abs())); return 4;
        case 0xBE: ldx(rd(absy())); return 4 + extra_;
        case 0xA0: ldy(fetch()); return 2;
        case 0xA4: ldy(rd(zp())); return 3;
        case 0xB4: ldy(rd(zpx())); return 4;
        case 0xAC: ldy(rd(abs())); return 4;
        case 0xBC: ldy(rd(absx())); return 4 + extra_;
        case 0x86: wr(zp(), s_.x); return 3;
        case 0x96: wr(zpy(), s_.x); return 4;
        case 0x8E: wr(abs(), s_.x); return 4;
        case 0x84: wr(zp(), s_.y); return 3;
        case 0x94: wr(zpx(), s_.y); return 4;
        case 0x8C: wr(abs(), s_.y); return 4;
        case 0x64: wr(zp(), 0); return 3;
        case 0x74: wr(zpx(), 0); return 4;
        case 0x9C: wr(abs(), 0); return 4;
        case 0x9E: wr(static_cast<uint16_t>(fetch16() + s_.x), 0); return 5;
        // Compares of X and Y.
        case 0xE0: compare(s_.x, fetch()); return 2;
        case 0xE4: compare(s_.x, rd(zp())); return 3;
        case 0xEC: compare(s_.x, rd(abs())); return 4;
        case 0xC0: compare(s_.y, fetch()); return 2;
        case 0xC4: compare(s_.y, rd(zp())); return 3;
        case 0xCC: compare(s_.y, rd(abs())); return 4;
        // Branches.
        case 0x10: return branch(!(s_.p & N));
        case 0x30: return branch(s_.p & N);
        case 0x50: return branch(!(s_.p & V));
        case 0x70: return branch(s_.p & V);
        case 0x90: return branch(!(s_.p & C));
        case 0xB0: return branch(s_.p & C);
        case 0xD0: return branch(!(s_.p & Z));
        case 0xF0: return branch(s_.p & Z);
        case 0x80: return branch(true);
        // Jumps, calls, returns.
        case 0x4C: s_.pc = fetch16(); return 3;
        case 0x6C: s_.pc = read16(fetch16()); return 6;  // no page bug on the CMOS one
        case 0x7C: s_.pc = read16(static_cast<uint16_t>(fetch16() + s_.x)); return 6;
        case 0x20: {
            const uint16_t target = fetch16();
            if (tracer_) tracer_->call(target, s_.a, s_.x, s_.y);
            --s_.pc;
            push(static_cast<uint8_t>(s_.pc >> 8));
            push(static_cast<uint8_t>(s_.pc));
            s_.pc = target;
            return 6;
        }
        case 0x60: {
            const uint8_t lo = pop();
            s_.pc = static_cast<uint16_t>((lo | pop() << 8) + 1);
            return 6;
        }
        case 0x40: {
            if (depth_ > 0) --depth_;
            if (tracer_) tracer_->returned();
            s_.p = static_cast<uint8_t>((pop() | U) & ~B);
            const uint8_t lo = pop();
            s_.pc = static_cast<uint16_t>(lo | pop() << 8);
            return 6;
        }
        case 0x00: ++s_.pc; return interrupt(0xFFFE, true);
        // The stack.
        case 0x48: push(s_.a); return 3;
        case 0xDA: push(s_.x); return 3;
        case 0x5A: push(s_.y); return 3;
        case 0x08: push(static_cast<uint8_t>(s_.p | B | U)); return 3;
        case 0x68: setZN(s_.a = pop()); return 4;
        case 0xFA: setZN(s_.x = pop()); return 4;
        case 0x7A: setZN(s_.y = pop()); return 4;
        case 0x28: s_.p = static_cast<uint8_t>((pop() | U) & ~B); return 4;
        // Transfers, flags, increments.
        case 0xAA: setZN(s_.x = s_.a); return 2;
        case 0x8A: setZN(s_.a = s_.x); return 2;
        case 0xA8: setZN(s_.y = s_.a); return 2;
        case 0x98: setZN(s_.a = s_.y); return 2;
        case 0xBA: setZN(s_.x = s_.sp); return 2;
        case 0x9A: s_.sp = s_.x; return 2;
        case 0xE8: setZN(++s_.x); return 2;
        case 0xCA: setZN(--s_.x); return 2;
        case 0xC8: setZN(++s_.y); return 2;
        case 0x88: setZN(--s_.y); return 2;
        case 0x18: flag(C, false); return 2;
        case 0x38: flag(C, true); return 2;
        case 0x58: flag(I, false); return 2;
        case 0x78: flag(I, true); return 2;
        case 0xB8: flag(V, false); return 2;
        case 0xD8: flag(D, false); return 2;
        case 0xF8: flag(D, true); return 2;
        case 0xEA: return 2;
        // The undefined ones: NOPs of their lengths.
        case 0x02: case 0x22: case 0x42: case 0x62: case 0x82: case 0xC2: case 0xE2: ++s_.pc; return 2;
        case 0x44: ++s_.pc; return 3;
        case 0x54: case 0xD4: case 0xF4: ++s_.pc; return 4;
        case 0x5C: s_.pc = static_cast<uint16_t>(s_.pc + 2); return 4;
        case 0xDC: case 0xFC: s_.pc = static_cast<uint16_t>(s_.pc + 2); return 4;
        case 0xCB: return 2;
        case 0xDB: ++s_.pc; return 4;
        default:
            // xF: three bytes, x7 two, x3 and xB one; the odd rows' a cycle longer.
            if ((op & 0x0F) == 0x0F) return s_.pc = static_cast<uint16_t>(s_.pc + 2), (op & 0x10) ? 4 : 3;
            if ((op & 0x0F) == 0x07) return ++s_.pc, (op & 0x10) ? 4 : 3;
            return 1;
    }
}

}  // namespace plumatari
