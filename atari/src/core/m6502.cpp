// The 6502's instructions, with every unofficial one, decimal mode and the dummy reads and
// writes the real one makes, which registers with side effects see. (From plumnin's NES
// 2A03, which has no decimal mode.)
#include "m6502.h"

namespace plumatari {

#define M M6502::Mode
const M6502::Mode M6502::kModes[256] = {
    M::Imp, M::IndX, M::None, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Acc, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,
    M::Special, M::IndX, M::None, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Acc, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,
    M::Imp, M::IndX, M::None, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Acc, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,
    M::Imp, M::IndX, M::None, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Acc, M::Imm, M::Ind, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,
    M::Imm, M::IndX, M::Imm, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Imp, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndYW, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroY, M::ZeroY, M::Imp, M::AbsYW, M::Imp, M::AbsYW, M::AbsXW, M::AbsXW, M::AbsYW, M::AbsYW,
    M::Imm, M::IndX, M::Imm, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Imp, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndY, M::ZeroX, M::ZeroX, M::ZeroY, M::ZeroY, M::Imp, M::AbsY, M::Imp, M::AbsY, M::AbsX, M::AbsX, M::AbsY, M::AbsY,
    M::Imm, M::IndX, M::Imm, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Imp, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,
    M::Imm, M::IndX, M::Imm, M::IndX, M::Zero, M::Zero, M::Zero, M::Zero, M::Imp, M::Imm, M::Imp, M::Imm, M::Abs, M::Abs, M::Abs, M::Abs,
    M::Rel, M::IndY, M::None, M::IndYW, M::ZeroX, M::ZeroX, M::ZeroX, M::ZeroX, M::Imp, M::AbsY, M::Imp, M::AbsYW, M::AbsX, M::AbsX, M::AbsXW, M::AbsXW,};
#undef M

uint16_t M6502::operand(Mode m) {
    switch (m) {
        case Mode::Imm:
        case Mode::Rel:
        case Mode::Zero: return fetch();
        case Mode::ZeroX:
        case Mode::ZeroY: {
            const uint8_t z = fetch();
            read(z);
            return static_cast<uint8_t>(z + (m == Mode::ZeroX ? s_.x : s_.y));
        }
        case Mode::Ind:
        case Mode::Abs: return fetch16();
        case Mode::IndX: {
            uint8_t z = fetch();
            read(z);
            z = static_cast<uint8_t>(z + s_.x);
            const uint8_t lo = read(z);
            return static_cast<uint16_t>(lo | read(static_cast<uint8_t>(z + 1)) << 8);
        }
        case Mode::IndY:
        case Mode::IndYW:
        case Mode::AbsX:
        case Mode::AbsXW:
        case Mode::AbsY:
        case Mode::AbsYW: {
            if (m == Mode::IndY || m == Mode::IndYW) {
                const uint8_t z = fetch();
                const uint8_t lo = read(z);
                base_ = static_cast<uint16_t>(lo | read(static_cast<uint8_t>(z + 1)) << 8);
            } else {
                base_ = fetch16();
            }
            const uint8_t index = m == Mode::AbsX || m == Mode::AbsXW ? s_.x : s_.y;
            const uint16_t address = static_cast<uint16_t>(base_ + index);
            const bool crossed = (base_ ^ address) & 0xFF00;
            // The first try at the address, before the carry reaches its high byte:
            // only when it is wrong, unless the instruction writes.
            if (crossed || m == Mode::IndYW || m == Mode::AbsXW || m == Mode::AbsYW)
                read(static_cast<uint16_t>((base_ & 0xFF00) | (address & 0xFF)));
            return address;
        }
        case Mode::Special: return 0;
        default: read(s_.pc); return 0;  // implied: the next byte is read and ignored
    }
}

void M6502::branch(uint16_t offset, bool taken) {
    if (!taken) return;
    read(s_.pc);
    const uint16_t target = static_cast<uint16_t>(s_.pc + static_cast<int8_t>(offset));
    if ((target ^ s_.pc) & 0xFF00) read(static_cast<uint16_t>((s_.pc & 0xFF00) | (target & 0xFF)));
    s_.pc = target;
}

void M6502::reset() {
    read(s_.pc);
    read(s_.pc);
    for (int i = 0; i < 3; ++i) read(static_cast<uint16_t>(0x100 | s_.sp--));
    s_.p |= I;
    s_.jammed = false;
    s_.nmiPending = false;
    const uint8_t lo = read(0xFFFC);
    s_.pc = static_cast<uint16_t>(lo | read(0xFFFD) << 8);
}

// BRK (its signature byte skipped), an IRQ or an NMI: an NMI arriving meanwhile takes the
// vector over.
void M6502::interrupt(bool brk) {
    if (brk) {
        ++s_.pc;
    } else {
        read(s_.pc);
        read(s_.pc);
    }
    push(static_cast<uint8_t>(s_.pc >> 8));
    push(static_cast<uint8_t>(s_.pc));
    const bool nmi = s_.nmiPending;
    if (nmi) s_.nmiPending = false;
    push(static_cast<uint8_t>(s_.p | U | (brk ? B : 0)));
    s_.p |= I;
    const uint16_t vector = nmi ? 0xFFFA : 0xFFFE;
    const uint8_t lo = read(vector);
    s_.pc = static_cast<uint16_t>(lo | read(static_cast<uint16_t>(vector + 1)) << 8);
}

void M6502::adc(uint8_t v) {
    const unsigned carry = s_.p & C;
    const unsigned sum = s_.a + v + carry;
    if (!(s_.p & D)) {
        flag(V, ~(s_.a ^ v) & (s_.a ^ sum) & 0x80);
        flag(C, sum > 0xFF);
        s_.a = static_cast<uint8_t>(sum);
        setZN(s_.a);
        return;
    }
    // Decimal: Z from the binary sum, N and V from the high digit before it is adjusted.
    unsigned lo = (s_.a & 0x0F) + (v & 0x0F) + carry;
    if (lo > 9) lo += 6;
    unsigned hi = (s_.a >> 4) + (v >> 4) + (lo > 0x0F);
    flag(Z, !(sum & 0xFF));
    flag(N, hi & 0x08);
    flag(V, ~(s_.a ^ v) & (s_.a ^ (hi << 4)) & 0x80);
    if (hi > 9) hi += 6;
    flag(C, hi > 0x0F);
    s_.a = static_cast<uint8_t>(hi << 4 | (lo & 0x0F));
}

void M6502::sbc(uint8_t v) {
    const unsigned borrow = (s_.p & C) ? 0 : 1;
    const unsigned diff = s_.a - v - borrow;
    const uint8_t a = s_.a;
    // The flags are the binary subtraction's, in both modes.
    flag(V, (a ^ v) & (a ^ diff) & 0x80);
    flag(C, diff < 0x100);
    s_.a = static_cast<uint8_t>(diff);
    setZN(s_.a);
    if (!(s_.p & D)) return;
    unsigned lo = (a & 0x0F) - (v & 0x0F) - borrow;
    unsigned hi = (a >> 4) - (v >> 4);
    if (lo & 0x10) {
        lo -= 6;
        --hi;
    }
    if (hi & 0x10) hi -= 6;
    s_.a = static_cast<uint8_t>(hi << 4 | (lo & 0x0F));
}

void M6502::compare(uint8_t reg, uint8_t v) {
    flag(C, reg >= v);
    setZN(static_cast<uint8_t>(reg - v));
}

uint8_t M6502::asl(uint8_t v) {
    flag(C, v & 0x80);
    v = static_cast<uint8_t>(v << 1);
    setZN(v);
    return v;
}

uint8_t M6502::lsr(uint8_t v) {
    flag(C, v & 1);
    v >>= 1;
    setZN(v);
    return v;
}

uint8_t M6502::rol(uint8_t v) {
    const bool carry = s_.p & C;
    flag(C, v & 0x80);
    v = static_cast<uint8_t>(v << 1 | static_cast<int>(carry));
    setZN(v);
    return v;
}

uint8_t M6502::ror(uint8_t v) {
    const bool carry = s_.p & C;
    flag(C, v & 1);
    v = static_cast<uint8_t>(v >> 1 | carry << 7);
    setZN(v);
    return v;
}

// SHA, SHX, SHY and TAS store a register ANDed with the address's high byte plus
// one; when indexing crossed a page, that value also becomes the high byte.
void M6502::storeHigh(uint8_t index, uint8_t reg) {
    const uint16_t address = static_cast<uint16_t>(base_ + index);
    const uint8_t v = static_cast<uint8_t>(reg & ((base_ >> 8) + 1));
    uint16_t target = address;
    if ((base_ ^ address) & 0xFF00) target = static_cast<uint16_t>((address & 0xFF) | v << 8);
    write(target, v);
}

void M6502::step() {
    if (s_.jammed) {
        read(s_.pc);
        return;
    }
    if (s_.nmiPending || (s_.irqLine && !(s_.p & I))) {
        interrupt(false);
        return;
    }
    execute(fetch());
}

void M6502::execute(uint8_t op) {
    const Mode m = kModes[op];
    const uint16_t addr = operand(m);
    switch (op) {
        case 0x00:
            interrupt(true);
            break;
        case 0x01: case 0x05: case 0x09: case 0x0D: case 0x11: case 0x15: case 0x19: case 0x1D:
            s_.a |= value(m, addr);
            setZN(s_.a);
            break;
        case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52: case 0x62: case 0x72: case 0x92: case 0xB2:
        case 0xD2: case 0xF2:
            // The processor locks up: it stays on this instruction.
            s_.jammed = true;
            --s_.pc;
            break;
        case 0x03: case 0x07: case 0x0F: case 0x13: case 0x17: case 0x1B: case 0x1F:
            rmw(addr, [&](uint8_t v) { v = asl(v); s_.a |= v; setZN(s_.a); return v; });
            break;
        case 0x04: case 0x0C: case 0x14: case 0x1A: case 0x1C: case 0x34: case 0x3A: case 0x3C: case 0x44: case 0x54:
        case 0x5A: case 0x5C: case 0x64: case 0x74: case 0x7A: case 0x7C: case 0x80: case 0x82: case 0x89: case 0xC2:
        case 0xD4: case 0xDA: case 0xDC: case 0xE2: case 0xEA: case 0xF4: case 0xFA: case 0xFC:
            if (m != Mode::Imp && m != Mode::Imm) read(addr);
            break;
        case 0x06: case 0x0E: case 0x16: case 0x1E:
            rmw(addr, [&](uint8_t v) { return asl(v); });
            break;
        case 0x08:
            push(static_cast<uint8_t>(s_.p | B | U));
            break;
        case 0x0A:
            s_.a = asl(s_.a);
            break;
        case 0x0B: case 0x2B:
            s_.a &= value(m, addr);
            setZN(s_.a);
            flag(C, s_.a & 0x80);
            break;
        case 0x10:
            branch(addr, !(s_.p & N));
            break;
        case 0x18:
            s_.p &= ~C;
            break;
        case 0x20: {
            const uint8_t lo = fetch();
            read(static_cast<uint16_t>(0x100 | s_.sp));
            push(static_cast<uint8_t>(s_.pc >> 8));
            push(static_cast<uint8_t>(s_.pc));
            s_.pc = static_cast<uint16_t>(lo | read(s_.pc) << 8);
            break;
        }
        case 0x21: case 0x25: case 0x29: case 0x2D: case 0x31: case 0x35: case 0x39: case 0x3D:
            s_.a &= value(m, addr);
            setZN(s_.a);
            break;
        case 0x23: case 0x27: case 0x2F: case 0x33: case 0x37: case 0x3B: case 0x3F:
            rmw(addr, [&](uint8_t v) { v = rol(v); s_.a &= v; setZN(s_.a); return v; });
            break;
        case 0x24: case 0x2C: {
            const uint8_t v = read(addr);
            s_.p = static_cast<uint8_t>((s_.p & 0x3D) | (v & 0xC0) | ((s_.a & v) ? 0 : Z));
            break;
        }
        case 0x26: case 0x2E: case 0x36: case 0x3E:
            rmw(addr, [&](uint8_t v) { return rol(v); });
            break;
        case 0x28:
            read(static_cast<uint16_t>(0x100 | s_.sp));
            s_.p = static_cast<uint8_t>((pop() & 0xCF) | U);
            break;
        case 0x2A:
            s_.a = rol(s_.a);
            break;
        case 0x30:
            branch(addr, s_.p & N);
            break;
        case 0x38:
            s_.p |= C;
            break;
        case 0x40: {
            read(static_cast<uint16_t>(0x100 | s_.sp));
            s_.p = static_cast<uint8_t>((pop() & 0xCF) | U);
            const uint8_t lo = pop();
            s_.pc = static_cast<uint16_t>(lo | pop() << 8);
            break;
        }
        case 0x41: case 0x45: case 0x49: case 0x4D: case 0x51: case 0x55: case 0x59: case 0x5D:
            s_.a ^= value(m, addr);
            setZN(s_.a);
            break;
        case 0x43: case 0x47: case 0x4F: case 0x53: case 0x57: case 0x5B: case 0x5F:
            rmw(addr, [&](uint8_t v) { v = lsr(v); s_.a ^= v; setZN(s_.a); return v; });
            break;
        case 0x46: case 0x4E: case 0x56: case 0x5E:
            rmw(addr, [&](uint8_t v) { return lsr(v); });
            break;
        case 0x48:
            push(s_.a);
            break;
        case 0x4A:
            s_.a = lsr(s_.a);
            break;
        case 0x4B:
            s_.a &= value(m, addr);
            s_.a = lsr(s_.a);
            break;
        case 0x4C:
            s_.pc = addr;
            break;
        case 0x50:
            branch(addr, !(s_.p & V));
            break;
        case 0x58:
            s_.p &= ~I;
            break;
        case 0x60: {
            read(static_cast<uint16_t>(0x100 | s_.sp));
            const uint8_t lo = pop();
            s_.pc = static_cast<uint16_t>(lo | pop() << 8);
            read(s_.pc++);
            break;
        }
        case 0x61: case 0x65: case 0x69: case 0x6D: case 0x71: case 0x75: case 0x79: case 0x7D:
            adc(value(m, addr));
            break;
        case 0x63: case 0x67: case 0x6F: case 0x73: case 0x77: case 0x7B: case 0x7F:
            rmw(addr, [&](uint8_t v) { v = ror(v); adc(v); return v; });
            break;
        case 0x66: case 0x6E: case 0x76: case 0x7E:
            rmw(addr, [&](uint8_t v) { return ror(v); });
            break;
        case 0x68:
            read(static_cast<uint16_t>(0x100 | s_.sp));
            s_.a = pop();
            setZN(s_.a);
            break;
        case 0x6A:
            s_.a = ror(s_.a);
            break;
        case 0x6B: {
            const uint8_t t = static_cast<uint8_t>(s_.a & value(m, addr));
            s_.a = static_cast<uint8_t>((t >> 1) | (s_.p & C ? 0x80 : 0));
            setZN(s_.a);
            if (!(s_.p & D)) {
                flag(C, s_.a & 0x40);
                flag(V, ((s_.a >> 6) ^ (s_.a >> 5)) & 1);
            } else {
                // Decimal: each digit of the AND is adjusted as ADC would.
                flag(V, (t ^ s_.a) & 0x40);
                if ((t & 0x0F) + (t & 0x01) > 5) s_.a = static_cast<uint8_t>((s_.a & 0xF0) | ((s_.a + 6) & 0x0F));
                const bool carry = ((t & 0xF0) + (t & 0x10)) > 0x50;
                flag(C, carry);
                if (carry) s_.a = static_cast<uint8_t>(s_.a + 0x60);
            }
            break;
        }
        case 0x6C: {
            const uint8_t lo = read(addr);
            s_.pc = static_cast<uint16_t>(lo | read(static_cast<uint16_t>((addr & 0xFF00) | ((addr + 1) & 0xFF))) << 8);
            break;
        }
        case 0x70:
            branch(addr, s_.p & V);
            break;
        case 0x78:
            s_.p |= I;
            break;
        case 0x81: case 0x85: case 0x8D: case 0x91: case 0x95: case 0x99: case 0x9D:
            write(addr, s_.a);
            break;
        case 0x83: case 0x87: case 0x8F: case 0x97:
            write(addr, static_cast<uint8_t>(s_.a & s_.x));
            break;
        case 0x84: case 0x8C: case 0x94:
            write(addr, s_.y);
            break;
        case 0x86: case 0x8E: case 0x96:
            write(addr, s_.x);
            break;
        case 0x88:
            setZN(--s_.y);
            break;
        case 0x8A:
            s_.a = s_.x;
            setZN(s_.a);
            break;
        case 0x8B:
            s_.a = static_cast<uint8_t>((s_.a | 0xEE) & s_.x & value(m, addr));
            setZN(s_.a);
            break;
        case 0x90:
            branch(addr, !(s_.p & C));
            break;
        case 0x93: case 0x9F:
            storeHigh(s_.y, static_cast<uint8_t>(s_.a & s_.x));
            break;
        case 0x98:
            s_.a = s_.y;
            setZN(s_.a);
            break;
        case 0x9A:
            s_.sp = s_.x;
            break;
        case 0x9B:
            s_.sp = static_cast<uint8_t>(s_.a & s_.x);
            storeHigh(s_.y, s_.sp);
            break;
        case 0x9C:
            storeHigh(s_.x, s_.y);
            break;
        case 0x9E:
            storeHigh(s_.y, s_.x);
            break;
        case 0xA0: case 0xA4: case 0xAC: case 0xB4: case 0xBC:
            s_.y = value(m, addr);
            setZN(s_.y);
            break;
        case 0xA1: case 0xA5: case 0xA9: case 0xAD: case 0xB1: case 0xB5: case 0xB9: case 0xBD:
            s_.a = value(m, addr);
            setZN(s_.a);
            break;
        case 0xA2: case 0xA6: case 0xAE: case 0xB6: case 0xBE:
            s_.x = value(m, addr);
            setZN(s_.x);
            break;
        case 0xA3: case 0xA7: case 0xAF: case 0xB3: case 0xB7: case 0xBF:
            s_.a = s_.x = value(m, addr);
            setZN(s_.a);
            break;
        case 0xA8:
            s_.y = s_.a;
            setZN(s_.y);
            break;
        case 0xAA:
            s_.x = s_.a;
            setZN(s_.x);
            break;
        case 0xAB:  // LXA: the unstable AND with A's "magic" bits
            s_.a = s_.x = static_cast<uint8_t>((s_.a | 0xEE) & value(m, addr));
            setZN(s_.a);
            break;
        case 0xB0:
            branch(addr, s_.p & C);
            break;
        case 0xB8:
            s_.p &= ~V;
            break;
        case 0xBA:
            s_.x = s_.sp;
            setZN(s_.x);
            break;
        case 0xBB:
            s_.a = s_.x = s_.sp = static_cast<uint8_t>(value(m, addr) & s_.sp);
            setZN(s_.a);
            break;
        case 0xC0: case 0xC4: case 0xCC:
            compare(s_.y, value(m, addr));
            break;
        case 0xC1: case 0xC5: case 0xC9: case 0xCD: case 0xD1: case 0xD5: case 0xD9: case 0xDD:
            compare(s_.a, value(m, addr));
            break;
        case 0xC3: case 0xC7: case 0xCF: case 0xD3: case 0xD7: case 0xDB: case 0xDF:
            rmw(addr, [&](uint8_t v) { v = static_cast<uint8_t>(v - 1); compare(s_.a, v); return v; });
            break;
        case 0xC6: case 0xCE: case 0xD6: case 0xDE:
            rmw(addr, [&](uint8_t v) { v = static_cast<uint8_t>(v - 1); setZN(v); return v; });
            break;
        case 0xC8:
            setZN(++s_.y);
            break;
        case 0xCA:
            setZN(--s_.x);
            break;
        case 0xCB: {
            const uint8_t v = value(m, addr), ax = static_cast<uint8_t>(s_.a & s_.x);
            flag(C, ax >= v);
            s_.x = static_cast<uint8_t>(ax - v);
            setZN(s_.x);
            break;
        }
        case 0xD0:
            branch(addr, !(s_.p & Z));
            break;
        case 0xD8:
            s_.p &= ~D;
            break;
        case 0xE0: case 0xE4: case 0xEC:
            compare(s_.x, value(m, addr));
            break;
        case 0xE1: case 0xE5: case 0xE9: case 0xEB: case 0xED: case 0xF1: case 0xF5: case 0xF9: case 0xFD:
            sbc(value(m, addr));
            break;
        case 0xE3: case 0xE7: case 0xEF: case 0xF3: case 0xF7: case 0xFB: case 0xFF:
            rmw(addr, [&](uint8_t v) { v = static_cast<uint8_t>(v + 1); sbc(v); return v; });
            break;
        case 0xE6: case 0xEE: case 0xF6: case 0xFE:
            rmw(addr, [&](uint8_t v) { v = static_cast<uint8_t>(v + 1); setZN(v); return v; });
            break;
        case 0xE8:
            setZN(++s_.x);
            break;
        case 0xF0:
            branch(addr, s_.p & Z);
            break;
        case 0xF8:
            s_.p |= D;
            break;
    }
}

}  // namespace plumatari
