// The TLCS-900/H's instructions. The first byte says where the operand is (a register,
// memory addressed one of eight ways, or nothing), the next what to do with it; the
// clocks are ares's, which follow the manual's states.
#include "tlcs900h.h"

#include <cstddef>
#include <type_traits>

namespace plumngp {

namespace {

template <class T>
constexpr int bitsOf() {
    return static_cast<int>(sizeof(T) * 8);
}

template <class T>
constexpr T topBit() {
    return static_cast<T>(T(1) << (bitsOf<T>() - 1));
}

template <class T>
bool parity(T v) {
    uint32_t x = v;
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return (x & 1) == 0;
}

// The registers a 3-bit code in an instruction names, by size.
template <class T>
uint8_t reg3(int code) {
    if constexpr (sizeof(T) == 1) {
        static constexpr uint8_t ids[8] = {0xE1, 0xE0, 0xE5, 0xE4, 0xE9, 0xE8, 0xED, 0xEC};  // W A B C D E H L
        return ids[code & 7];
    } else {
        static constexpr uint8_t ids[8] = {0xE0, 0xE4, 0xE8, 0xEC, 0xF0, 0xF4, 0xF8, 0xFC};
        return ids[code & 7];
    }
}

constexpr uint8_t kA = 0xE0, kWA = 0xE0, kBC = 0xE4, kXDE = 0xE8, kXHL = 0xEC, kXIX = 0xF0, kXIY = 0xF4, kXSP = 0xFC;

using Opd = Tlcs900h::Opd;
using Kind = Tlcs900h::Kind;
constexpr Opd R(uint8_t id) { return Opd{Kind::Reg, id}; }
constexpr Opd M(uint32_t a) { return Opd{Kind::Mem, a & 0xFFFFFF}; }
constexpr Opd I(uint32_t v) { return Opd{Kind::Imm, v}; }

}  // namespace

void Tlcs900h::reset() {
    for (auto& b : bank)
        for (uint32_t& r : b) r = 0;
    xix = xiy = xiz = 0;
    xsp = 0x100;
    pc = 0;
    sf = zf = hf = vf = nf = cf = false;
    sa = za = ha = va = na = ca = false;
    rfp = 0;
    iff = 7;
    halted = false;
    for (uint8_t& c : cr) c = 0;
}

uint8_t Tlcs900h::flags() const {
    return static_cast<uint8_t>(static_cast<int>(cf) | nf << 1 | vf << 2 | hf << 4 | zf << 6 | sf << 7);
}

void Tlcs900h::setFlags(uint8_t f) {
    cf = f & 1;
    nf = f & 2;
    vf = f & 4;
    hf = f & 0x10;
    zf = f & 0x40;
    sf = f & 0x80;
}

uint16_t Tlcs900h::sr() const {
    return static_cast<uint16_t>(flags() | (rfp & 3) << 8 | 1 << 11 | (iff & 7) << 12 | 1 << 15);
}

void Tlcs900h::setSr(uint16_t v) {
    setFlags(static_cast<uint8_t>(v));
    rfp = (v >> 8) & 3;
    iff = (v >> 12) & 7;
}

uint32_t* Tlcs900h::regSlot(uint8_t id) {
    if (id < 0x40) return &bank[id >> 4][(id >> 2) & 3];
    if (id >= 0xF0) {
        switch ((id >> 2) & 3) {
            case 0: return &xix;
            case 1: return &xiy;
            case 2: return &xiz;
            default: return &xsp;
        }
    }
    if (id >= 0xE0) return &bank[rfp & 3][(id >> 2) & 3];
    if (id >= 0xD0) return &bank[(rfp - 1) & 3][(id >> 2) & 3];
    return nullptr;  // 0x40-0xCF: no register
}

const uint32_t* Tlcs900h::regSlot(uint8_t id) const { return const_cast<Tlcs900h*>(this)->regSlot(id); }

uint32_t Tlcs900h::reg32(uint8_t id) const {
    const uint32_t* r = regSlot(id);
    return r ? *r : 0;
}
void Tlcs900h::setReg32(uint8_t id, uint32_t v) {
    if (uint32_t* r = regSlot(id)) *r = v;
}
uint16_t Tlcs900h::reg16(uint8_t id) const {
    const uint32_t* r = regSlot(id);
    return r ? static_cast<uint16_t>(*r >> ((id & 2) * 8)) : 0;
}
void Tlcs900h::setReg16(uint8_t id, uint16_t v) {
    if (uint32_t* r = regSlot(id)) {
        const int s = (id & 2) * 8;
        *r = (*r & ~(0xFFFFu << s)) | static_cast<uint32_t>(v) << s;
    }
}
uint8_t Tlcs900h::reg8(uint8_t id) const {
    const uint32_t* r = regSlot(id);
    return r ? static_cast<uint8_t>(*r >> ((id & 3) * 8)) : 0;
}
void Tlcs900h::setReg8(uint8_t id, uint8_t v) {
    if (uint32_t* r = regSlot(id)) {
        const int s = (id & 3) * 8;
        *r = (*r & ~(0xFFu << s)) | static_cast<uint32_t>(v) << s;
    }
}

template <class T>
T Tlcs900h::fetchImm() {
    if constexpr (sizeof(T) == 1) return fetch8();
    else if constexpr (sizeof(T) == 2) return fetch16();
    else return fetch32();
}

template <class T>
T Tlcs900h::get(Opd o) {
    switch (o.kind) {
        case Kind::Reg:
            if constexpr (sizeof(T) == 1) return reg8(static_cast<uint8_t>(o.v));
            else if constexpr (sizeof(T) == 2) return reg16(static_cast<uint8_t>(o.v));
            else return reg32(static_cast<uint8_t>(o.v));
        case Kind::Mem:
            memAccess_ += bus_.accessClocks(o.v) * (sizeof(T) == 4 ? 2 : 1);
            if constexpr (sizeof(T) == 1) return read8(o.v);
            else if constexpr (sizeof(T) == 2) return read16(o.v);
            else return read32(o.v);
        case Kind::Imm: return static_cast<T>(o.v);
        case Kind::Cr: {
            const int base = (static_cast<int>(o.v) & 0x3F) & ~static_cast<int>(sizeof(T) - 1);
            uint32_t v = 0;
            for (size_t i = 0; i < sizeof(T); ++i) v |= static_cast<uint32_t>(cr[(base + static_cast<int>(i)) & 0x3F]) << (i * 8);
            return static_cast<T>(v);
        }
    }
    return 0;
}

template <class T>
void Tlcs900h::put(Opd o, T v) {
    switch (o.kind) {
        case Kind::Reg:
            if constexpr (sizeof(T) == 1) setReg8(static_cast<uint8_t>(o.v), v);
            else if constexpr (sizeof(T) == 2) setReg16(static_cast<uint8_t>(o.v), v);
            else setReg32(static_cast<uint8_t>(o.v), v);
            return;
        case Kind::Mem:
            memAccess_ += bus_.accessClocks(o.v) * (sizeof(T) == 4 ? 2 : 1);
            if constexpr (sizeof(T) == 1) write8(o.v, v);
            else if constexpr (sizeof(T) == 2) write16(o.v, v);
            else write32(o.v, v);
            return;
        case Kind::Imm: return;
        case Kind::Cr: {
            int base = (static_cast<int>(o.v) & 0x3F) & ~static_cast<int>(sizeof(T) - 1);
            uint32_t value = v;
            size_t n = sizeof(T);
            if (base == 0x3C) n = n > 2 ? 2 : n;  // INTNEST is 16 bits
            if (base == 0x3E) return;
            for (size_t i = 0; i < n; ++i) cr[(base + static_cast<int>(i)) & 0x3F] = static_cast<uint8_t>(value >> (i * 8));
            return;
        }
    }
}

template <class T>
void Tlcs900h::push(T v) {
    xsp -= sizeof(T);
    put<T>(M(xsp), v);
}

template <class T>
T Tlcs900h::pop() {
    const T v = get<T>(M(xsp));
    xsp += sizeof(T);
    return v;
}

bool Tlcs900h::condition(int code) const {
    switch (code & 15) {
        case 0: return false;
        case 1: return sf != vf;            // LT
        case 2: return zf || (sf != vf);    // LE
        case 3: return cf || zf;            // ULE
        case 4: return vf;                  // OV
        case 5: return sf;                  // MI
        case 6: return zf;                  // EQ
        case 7: return cf;                  // ULT
        case 8: return true;
        case 9: return sf == vf;            // GE
        case 10: return !(zf || sf != vf);  // GT
        case 11: return !(cf || zf);        // UGT
        case 12: return !vf;                // NOV
        case 13: return !sf;                // PL
        case 14: return !zf;                // NE
        default: return !cf;                // UGE
    }
}

void Tlcs900h::interrupt(uint8_t vector, int level) {
    halted = false;
    push<uint32_t>(pc);
    push<uint16_t>(sr());
    pc = read32(0xFFFF00u + vector) & 0xFFFFFF;
    const int next = level + 1;
    iff = static_cast<uint8_t>(next > 7 ? 7 : next);
    const uint16_t nest = static_cast<uint16_t>(cr[0x3C] | cr[0x3D] << 8) + 1;
    cr[0x3C] = static_cast<uint8_t>(nest);
    cr[0x3D] = static_cast<uint8_t>(nest >> 8);
    clocks_ += 36;
}

void Tlcs900h::swi(int n) {
    // A software interrupt keeps the mask as it is.
    push<uint32_t>(pc);
    push<uint16_t>(sr());
    pc = read32(0xFFFF00u + static_cast<uint32_t>(n) * 4) & 0xFFFFFF;
    const uint16_t nest = static_cast<uint16_t>(cr[0x3C] | cr[0x3D] << 8) + 1;
    cr[0x3C] = static_cast<uint8_t>(nest);
    cr[0x3D] = static_cast<uint8_t>(nest >> 8);
    clocks_ += 32;
}

void Tlcs900h::undefinedOp() { swi(2); }

// The arithmetic and its flags.
template <class T>
T Tlcs900h::add(T a, T b, bool carry) {
    const T r = static_cast<T>(a + b + (carry ? 1 : 0));
    const T carries = static_cast<T>(a ^ b ^ r);
    const T overflow = static_cast<T>((a ^ r) & (b ^ r));
    cf = ((carries ^ overflow) & topBit<T>()) != 0;
    nf = false;
    vf = (overflow & topBit<T>()) != 0;
    hf = (carries & 0x10) != 0;
    setSZ(r);
    return r;
}

template <class T>
T Tlcs900h::sub(T a, T b, bool carry) {
    const T r = static_cast<T>(a - b - (carry ? 1 : 0));
    const T carries = static_cast<T>(a ^ b ^ r);
    const T overflow = static_cast<T>((a ^ r) & (a ^ b));
    cf = ((carries ^ overflow) & topBit<T>()) != 0;
    nf = true;
    vf = (overflow & topBit<T>()) != 0;
    hf = (carries & 0x10) != 0;
    setSZ(r);
    return r;
}

template <class T>
T Tlcs900h::logic(T r, bool h) {
    cf = false;
    nf = false;
    vf = parity(r);
    hf = h;
    setSZ(r);
    return r;
}

template <class T>
T Tlcs900h::incr(T a, T b) {
    const T r = static_cast<T>(a + b);
    nf = false;
    vf = (((a ^ r) & (b ^ r)) & topBit<T>()) != 0;
    hf = ((a ^ b ^ r) & 0x10) != 0;
    setSZ(r);
    return r;
}

template <class T>
T Tlcs900h::decr(T a, T b) {
    const T r = static_cast<T>(a - b);
    nf = true;
    vf = (((a ^ b) & (a ^ r)) & topBit<T>()) != 0;
    hf = ((a ^ b ^ r) & 0x10) != 0;
    setSZ(r);
    return r;
}

template <class T>
void Tlcs900h::setSZ(T r) {
    zf = r == 0;
    sf = (r & topBit<T>()) != 0;
}

template <class T>
T Tlcs900h::shifted(T r) {
    nf = false;
    hf = false;
    vf = parity(r);
    setSZ(r);
    return r;
}

// RLC RRC RL RR SLA SRA SLL SRL by 1-16.
template <class T>
void Tlcs900h::shiftOp(int kind, Opd target, int amount) {
    T r = get<T>(target);
    amount &= 15;
    if (amount == 0) amount = 16;
    clocks_ += (amount >> 2) << 1;
    constexpr int bits = bitsOf<T>();
    for (int n = 0; n < amount; ++n) {
        const bool top = (r & topBit<T>()) != 0, low = (r & 1) != 0;
        switch (kind) {
            case 0: r = static_cast<T>(r << 1 | (top ? 1 : 0)); cf = top; break;
            case 1: r = static_cast<T>(r >> 1 | (low ? topBit<T>() : 0)); cf = low; break;
            case 2: r = static_cast<T>(r << 1 | (cf ? 1 : 0)); cf = top; break;
            case 3: r = static_cast<T>(r >> 1 | (cf ? topBit<T>() : 0)); cf = low; break;
            case 4:
            case 6: r = static_cast<T>(r << 1); cf = top; break;
            case 5: r = static_cast<T>(r >> 1 | (top ? topBit<T>() : 0)); cf = low; break;
            default: r = static_cast<T>(r >> 1); cf = low; break;
        }
    }
    (void)bits;
    put<T>(target, shifted(r));
}

// MUL and MULS: the register's low half times the source, in the whole register.
template <class T>
void Tlcs900h::mul(Opd target, T source, bool isSigned) {
    const T a = get<T>(target);
    if constexpr (sizeof(T) == 1) {
        const uint8_t id = static_cast<uint8_t>(target.v & ~1u);
        const uint16_t r = isSigned ? static_cast<uint16_t>(static_cast<int8_t>(a) * static_cast<int8_t>(source))
                                    : static_cast<uint16_t>(a * source);
        setReg16(id, r);
    } else {
        const uint8_t id = static_cast<uint8_t>(target.v & ~3u);
        const uint32_t r = isSigned ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(a)) * static_cast<int16_t>(source))
                                    : static_cast<uint32_t>(a) * source;
        setReg32(id, r);
    }
}

// DIV and DIVS: the whole register over the source, the quotient in its low half and the
// remainder in its high half; V when the quotient does not fit or the divisor is 0.
template <class T>
void Tlcs900h::div(Opd target, T source, bool isSigned) {
    if constexpr (sizeof(T) == 1) {
        const uint8_t id = static_cast<uint8_t>(target.v & ~1u);
        const uint16_t value = reg16(id);
        if (source == 0) {
            vf = true;
            setReg16(id, static_cast<uint16_t>(value << 8 | ((value >> 8) ^ 0xFF)));
            return;
        }
        if (isSigned) {
            const int q = static_cast<int16_t>(value) / static_cast<int8_t>(source);
            const int rem = static_cast<int16_t>(value) % static_cast<int8_t>(source);
            vf = q > 127 || q < -128;
            setReg16(id, static_cast<uint16_t>((q & 0xFF) | (rem & 0xFF) << 8));
        } else {
            const unsigned q = value / source, rem = value % source;
            vf = q > 0xFF;
            setReg16(id, static_cast<uint16_t>((q & 0xFF) | (rem & 0xFF) << 8));
        }
    } else {
        const uint8_t id = static_cast<uint8_t>(target.v & ~3u);
        const uint32_t value = reg32(id);
        if (source == 0) {
            vf = true;
            setReg32(id, value << 16 | ((value >> 16) ^ 0xFFFF));
            return;
        }
        if (isSigned) {
            const int64_t q = static_cast<int64_t>(static_cast<int32_t>(value)) / static_cast<int16_t>(source);
            const int64_t rem = static_cast<int64_t>(static_cast<int32_t>(value)) % static_cast<int16_t>(source);
            vf = q > 32767 || q < -32768;
            setReg32(id, static_cast<uint32_t>((q & 0xFFFF) | (rem & 0xFFFF) << 16));
        } else {
            const uint32_t q = value / source, rem = value % source;
            vf = q > 0xFFFF;
            setReg32(id, (q & 0xFFFF) | (rem & 0xFFFF) << 16);
        }
    }
}

// LDI LDIR LDD LDDR: (XDE) <- (XHL), or (XIX) <- (XIY).
template <class T>
void Tlcs900h::blockLoad(int dir, bool repeat, bool ix) {
    const uint8_t target = ix ? kXIX : kXDE, source = ix ? kXIY : kXHL;
    do {
        put<T>(M(reg32(target)), get<T>(M(reg32(source))));
        setReg32(source, reg32(source) + static_cast<uint32_t>(dir * static_cast<int>(sizeof(T))));
        setReg32(target, reg32(target) + static_cast<uint32_t>(dir * static_cast<int>(sizeof(T))));
        setReg16(kBC, static_cast<uint16_t>(reg16(kBC) - 1));
        clocks_ += 14;
    } while (repeat && reg16(kBC) != 0);
    nf = false;
    hf = false;
    vf = reg16(kBC) != 0;
}

// CPI CPIR CPD CPDR: A (or WA) with (the prefix's register).
template <class T>
void Tlcs900h::blockCompare(int dir, bool repeat, int reg) {
    const uint8_t pointer = reg3<uint32_t>(reg);
    const uint8_t accumulator = sizeof(T) == 1 ? kA : kWA;
    do {
        const bool keep = cf;
        sub<T>(get<T>(R(accumulator)), get<T>(M(reg32(pointer))), false);
        cf = keep;
        setReg32(pointer, reg32(pointer) + static_cast<uint32_t>(dir * static_cast<int>(sizeof(T))));
        setReg16(kBC, static_cast<uint16_t>(reg16(kBC) - 1));
        vf = reg16(kBC) != 0;
        clocks_ += 14;
    } while (repeat && reg16(kBC) != 0 && !zf);
}

// ANDCF ORCF XORCF LDCF STCF on bit `bit` of the source.
void Tlcs900h::bitCarry(int op, Opd source, int size, int bit) {
    if (size == 1 && (bit & 8)) return;  // past a byte: nothing
    bit &= size * 8 - 1;
    uint32_t v = size == 1 ? get<uint8_t>(source) : get<uint16_t>(source);
    const bool b = (v >> bit) & 1;
    switch (op) {
        case 0: cf = cf && b; break;
        case 1: cf = cf || b; break;
        case 2: cf = cf != b; break;
        case 3: cf = b; break;
        default:
            v = (v & ~(1u << bit)) | (cf ? 1u << bit : 0u);
            if (size == 1) put<uint8_t>(source, static_cast<uint8_t>(v));
            else put<uint16_t>(source, static_cast<uint16_t>(v));
            break;
    }
}

int Tlcs900h::step() {
    clocks_ = 0;
    memAccess_ = 0;
    if (halted) return 8;
    const uint8_t op = fetch8();
    op_ = op;
    switch (op) {
        case 0x00: clocks_ += 4; break;  // NOP
        case 0x02: clocks_ += 4; push<uint16_t>(sr()); break;
        case 0x03: clocks_ += 6; setSr(pop<uint16_t>()); break;
        case 0x05: clocks_ += 12; halted = true; break;
        case 0x06: iff = fetch8() & 7; clocks_ += 6; break;  // EI n (DI is EI 7)
        case 0x07: {                                          // RETI
            clocks_ += 20;
            setSr(pop<uint16_t>());
            jump(pop<uint32_t>());
            const uint16_t nest = static_cast<uint16_t>((cr[0x3C] | cr[0x3D] << 8) - 1);
            cr[0x3C] = static_cast<uint8_t>(nest);
            cr[0x3D] = static_cast<uint8_t>(nest >> 8);
            break;
        }
        case 0x08: {  // LD (n),n
            const uint32_t a = fetch8();
            put<uint8_t>(M(a), fetch8());
            clocks_ += 8;
            break;
        }
        case 0x09: push<uint8_t>(fetch8()); clocks_ += 6; break;
        case 0x0A: {  // LDW (n),nn
            const uint32_t a = fetch8();
            put<uint16_t>(M(a), fetch16());
            clocks_ += 10;
            break;
        }
        case 0x0B: push<uint16_t>(fetch16()); clocks_ += 8; break;
        case 0x0C: rfp = (rfp + 1) & 3; clocks_ += 4; break;
        case 0x0D: rfp = (rfp - 1) & 3; clocks_ += 4; break;
        case 0x0E: jump(pop<uint32_t>()); clocks_ += 16; break;  // RET
        case 0x0F: {                                              // RETD dd
            const int16_t d = static_cast<int16_t>(fetch16());
            jump(pop<uint32_t>());
            xsp += static_cast<uint32_t>(d);
            clocks_ += 20;
            break;
        }
        case 0x10: cf = false; nf = false; hf = false; clocks_ += 4; break;  // RCF
        case 0x11: cf = true; nf = false; hf = false; clocks_ += 4; break;   // SCF
        case 0x12: cf = !cf; nf = false; clocks_ += 4; break;                // CCF
        case 0x13: cf = !zf; nf = false; clocks_ += 4; break;                // ZCF
        case 0x14: push<uint8_t>(reg8(kA)); clocks_ += 4; break;
        case 0x15: setReg8(kA, pop<uint8_t>()); clocks_ += 6; break;
        case 0x16: {  // EX F,F'
            const uint8_t f = flags();
            const uint8_t g = static_cast<uint8_t>(static_cast<int>(ca) | na << 1 | va << 2 | ha << 4 | za << 6 | sa << 7);
            setFlags(g);
            ca = f & 1;
            na = f & 2;
            va = f & 4;
            ha = f & 0x10;
            za = f & 0x40;
            sa = f & 0x80;
            clocks_ += 4;
            break;
        }
        case 0x17: rfp = fetch8() & 3; clocks_ += 4; break;  // LDF n
        case 0x18: push<uint8_t>(flags()); clocks_ += 4; break;
        case 0x19: setFlags(pop<uint8_t>()); clocks_ += 6; break;
        case 0x1A: jump(fetch16()); clocks_ += 10; break;
        case 0x1B: jump(fetch24()); clocks_ += 10; break;
        case 0x1C: {
            const uint32_t a = fetch16();
            push<uint32_t>(pc);
            jump(a);
            clocks_ += 16;
            break;
        }
        case 0x1D: {
            const uint32_t a = fetch24();
            push<uint32_t>(pc);
            jump(a);
            clocks_ += 18;
            break;
        }
        case 0x1E: {  // CALR
            const int16_t d = static_cast<int16_t>(fetch16());
            push<uint32_t>(pc);
            jump(pc + static_cast<uint32_t>(d));
            clocks_ += 18;
            break;
        }
        case 0x1F:
            if (bus_.trap(op)) {
                clocks_ += 8;
                break;
            }
            undefinedOp();
            break;
        default:
            if (op >= 0x20 && op <= 0x27) {
                setReg8(reg3<uint8_t>(op), fetch8());
                clocks_ += 4;
            } else if (op >= 0x28 && op <= 0x2F) {
                push<uint16_t>(reg16(reg3<uint16_t>(op)));
                clocks_ += 4;
            } else if (op >= 0x30 && op <= 0x37) {
                setReg16(reg3<uint16_t>(op), fetch16());
                clocks_ += 6;
            } else if (op >= 0x38 && op <= 0x3F) {
                push<uint32_t>(reg32(reg3<uint32_t>(op)));
                clocks_ += 6;
            } else if (op >= 0x40 && op <= 0x47) {
                setReg32(reg3<uint32_t>(op), fetch32());
                clocks_ += 10;
            } else if (op >= 0x48 && op <= 0x4F) {
                setReg16(reg3<uint16_t>(op), pop<uint16_t>());
                clocks_ += 6;
            } else if (op >= 0x50 && op <= 0x57) {
                undefinedOp();
            } else if (op >= 0x58 && op <= 0x5F) {
                setReg32(reg3<uint32_t>(op), pop<uint32_t>());
                clocks_ += 8;
            } else if (op >= 0x60 && op <= 0x6F) {  // JR cc
                const int8_t d = static_cast<int8_t>(fetch8());
                clocks_ += 4;
                if (condition(op)) {
                    jump(pc + static_cast<uint32_t>(d));
                    clocks_ += 6;
                }
            } else if (op >= 0x70 && op <= 0x7F) {  // JRL cc
                const int16_t d = static_cast<int16_t>(fetch16());
                clocks_ += 4;
                if (condition(op)) {
                    jump(pc + static_cast<uint32_t>(d));
                    clocks_ += 6;
                }
            } else if (op >= 0x80 && op <= 0xBF) {  // (xrr) and (xrr+d)
                uint32_t a = reg32(reg3<uint32_t>(op));
                if (op & 8) {
                    a += static_cast<uint32_t>(static_cast<int8_t>(fetch8()));
                    clocks_ += 2;
                }
                switch (op & 0x30) {
                    case 0x00: opSourceMemory<uint8_t>(a); break;
                    case 0x10: opSourceMemory<uint16_t>(a); break;
                    case 0x20: opSourceMemory<uint32_t>(a); break;
                    default: opTargetMemory(a); break;
                }
            } else {
                // 0xC0-0xFF: the other addressing modes, by size (0xC0 byte, 0xD0 word,
                // 0xE0 long, 0xF0 destination), and the registers.
                const int size = (op >> 4) & 3;  // 0 byte, 1 word, 2 long, 3 destination
                const int mode = op & 0x0F;
                if (op == 0xF7) {  // LDX (n),n
                    fetch8();
                    const uint32_t a = fetch8();
                    fetch8();
                    const uint8_t v = fetch8();
                    fetch8();
                    put<uint8_t>(M(a), v);
                    clocks_ += 14;
                    break;
                }
                if (op >= 0xF8) {
                    swi(op & 7);
                    break;
                }
                if (mode >= 8 || mode == 7) {
                    if (size == 3) {
                        undefinedOp();
                        break;
                    }
                    uint8_t id;
                    if (mode == 7) {
                        id = fetch8();
                        clocks_ += 2;
                    } else {
                        id = size == 0 ? reg3<uint8_t>(op) : reg3<uint32_t>(op);
                    }
                    if (size == 0) opRegister<uint8_t>(R(id));
                    else if (size == 1) opRegister<uint16_t>(R(id));
                    else opRegister<uint32_t>(R(id));
                    break;
                }
                uint32_t a = 0;
                bool ok = true;
                switch (mode) {
                    case 0: a = fetch8(); clocks_ += 2; break;
                    case 1: a = fetch16(); clocks_ += 4; break;
                    case 2: a = fetch24(); clocks_ += 6; break;
                    case 3: {
                        const uint8_t d = fetch8();
                        if ((d & 3) == 0) {
                            a = reg32(d);
                            clocks_ += 2;
                        } else if ((d & 3) == 1) {
                            a = reg32(d) + static_cast<uint32_t>(static_cast<int16_t>(fetch16()));
                            clocks_ += 6;
                        } else if (d == 0x03) {
                            const uint8_t base = fetch8(), index = fetch8();
                            a = reg32(base) + static_cast<uint32_t>(static_cast<int8_t>(reg8(index)));
                            clocks_ += 6;
                        } else if (d == 0x07) {
                            const uint8_t base = fetch8(), index = fetch8();
                            a = reg32(base) + static_cast<uint32_t>(static_cast<int16_t>(reg16(index)));
                            clocks_ += 6;
                        } else if (d == 0x13 && size == 3) {  // LDAR R,PC+dd
                            const int16_t disp = static_cast<int16_t>(fetch16());
                            const uint32_t at = pc + static_cast<uint32_t>(disp);
                            const uint8_t o2 = fetch8();
                            clocks_ += 14;
                            if (o2 >= 0x20 && o2 <= 0x27) setReg16(reg3<uint16_t>(o2), static_cast<uint16_t>(at));
                            else if (o2 >= 0x30 && o2 <= 0x37) setReg32(reg3<uint32_t>(o2), at & 0xFFFFFF);
                            else undefinedOp();
                            return clocks_ + memAccess_;
                        } else {
                            ok = false;
                        }
                        break;
                    }
                    case 4:
                    case 5: {  // pre-decrement, post-increment
                        const uint8_t d = fetch8();
                        const uint32_t steps[4] = {1, 2, 4, 0};
                        const uint32_t s = steps[d & 3];
                        const uint32_t r = reg32(d);
                        clocks_ += 2;
                        if (mode == 4) {
                            a = r - s;
                            setReg32(d, a);
                        } else {
                            a = r;
                            setReg32(d, r + s);
                        }
                        break;
                    }
                    default: ok = false; break;
                }
                if (!ok) {
                    undefinedOp();
                    break;
                }
                switch (size) {
                    case 0: opSourceMemory<uint8_t>(a); break;
                    case 1: opSourceMemory<uint16_t>(a); break;
                    case 2: opSourceMemory<uint32_t>(a); break;
                    default: opTargetMemory(a); break;
                }
            }
            break;
    }
    return clocks_ + memAccess_;
}

template <class T>
void Tlcs900h::opRegister(Opd r) {
    constexpr bool B = sizeof(T) == 1, W = sizeof(T) == 2, L = sizeof(T) == 4;
    const uint8_t data = fetch8();
    auto c = [&](int b, int w, int l) { clocks_ += B ? b : W ? w : l; };
    switch (data) {
        case 0x03: put<T>(r, fetchImm<T>()); c(6, 8, 12); return;  // LD r,#
        case 0x04: push<T>(get<T>(r)); c(6, 6, 8); return;
        case 0x05: put<T>(r, pop<T>()); c(8, 8, 12); return;
        case 0x06:  // CPL
            if (L) break;
            put<T>(r, static_cast<T>(~get<T>(r)));
            nf = true;
            hf = true;
            c(4, 4, 4);
            return;
        case 0x07:  // NEG
            if (L) break;
            put<T>(r, sub<T>(0, get<T>(r), false));
            c(4, 4, 4);
            return;
        case 0x08:
        case 0x09:  // MUL rr,# / MULS rr,#
            if constexpr (!L) {
                const T imm = fetchImm<T>();
                mul<T>(r, imm, data == 0x09);
                c(24, 30, 0);
                return;
            }
            break;
        case 0x0A:
        case 0x0B:  // DIV rr,# / DIVS rr,#
            if constexpr (!L) {
                const T imm = fetchImm<T>();
                div<T>(r, imm, data == 0x0B);
                c(30, 46, 0);
                return;
            }
            break;
        case 0x0C:  // LINK r,dd
            if constexpr (L) {
                const int16_t d = static_cast<int16_t>(fetch16());
                push<uint32_t>(get<uint32_t>(r));
                put<uint32_t>(r, xsp);
                xsp += static_cast<uint32_t>(d);
                clocks_ += 12;
                return;
            }
            break;
        case 0x0D:  // UNLK r
            if constexpr (L) {
                xsp = get<uint32_t>(r);
                put<uint32_t>(r, pop<uint32_t>());
                clocks_ += 10;
                return;
            }
            break;
        case 0x0E:
        case 0x0F:  // BS1F / BS1B A,r
            if constexpr (W) {
                const uint16_t v = get<uint16_t>(r);
                vf = v == 0;
                if (v) {
                    int i;
                    if (data == 0x0E) {
                        for (i = 0; i < 16 && !((v >> i) & 1); ++i) {
                        }
                    } else {
                        for (i = 15; i >= 0 && !((v >> i) & 1); --i) {
                        }
                    }
                    setReg8(kA, static_cast<uint8_t>(i));
                }
                clocks_ += 6;
                return;
            }
            break;
        case 0x10:  // DAA
            if constexpr (B) {
                const uint8_t input = get<uint8_t>(r);
                uint8_t v = input;
                if (cf || v > 0x99) v = static_cast<uint8_t>(v + (nf ? -0x60 : 0x60));
                if (hf || (v & 0x0F) > 0x09) v = static_cast<uint8_t>(v + (nf ? -0x06 : 0x06));
                if (!nf) cf = cf || v < input || input > 0x99;
                else cf = cf || v > input;
                vf = parity(v);
                hf = ((v ^ input) & 0x10) != 0;
                setSZ(v);
                put<uint8_t>(r, v);
                clocks_ += 8;
                return;
            }
            break;
        case 0x12:  // EXTZ
            if constexpr (!B) {
                if constexpr (W) put<uint16_t>(r, get<uint8_t>(r));
                else put<uint32_t>(r, get<uint16_t>(r));
                clocks_ += 6;
                return;
            }
            break;
        case 0x13:  // EXTS
            if constexpr (!B) {
                if constexpr (W) put<uint16_t>(r, static_cast<uint16_t>(static_cast<int8_t>(get<uint8_t>(r))));
                else put<uint32_t>(r, static_cast<uint32_t>(static_cast<int16_t>(get<uint16_t>(r))));
                clocks_ += 6;
                return;
            }
            break;
        case 0x14:  // PAA
            if constexpr (!B) {
                const T v = get<T>(r);
                put<T>(r, static_cast<T>(v + (v & 1)));
                clocks_ += 8;
                return;
            }
            break;
        case 0x16:  // MIRR
            if constexpr (W) {
                const uint16_t v = get<uint16_t>(r);
                uint16_t m = 0;
                for (int i = 0; i < 16; ++i)
                    if ((v >> i) & 1) m = static_cast<uint16_t>(m | 1 << (15 - i));
                put<uint16_t>(r, m);
                clocks_ += 6;
                return;
            }
            break;
        case 0x19:  // MULA rr
            if constexpr (W) {
                const uint8_t id = static_cast<uint8_t>(r.v & ~3u);
                const int32_t product = static_cast<int16_t>(read16(reg32(kXDE))) * static_cast<int16_t>(read16(reg32(kXHL)));
                const uint32_t source = reg32(id);
                const uint32_t result = source + static_cast<uint32_t>(product);
                setReg32(id, result);
                setReg32(kXHL, reg32(kXHL) - 2);
                vf = (((static_cast<uint32_t>(product) ^ result) & (source ^ result)) >> 31) != 0;
                zf = result == 0;
                sf = (result >> 31) != 0;
                memAccess_ += 4;
                clocks_ += 38;
                return;
            }
            break;
        case 0x1C:  // DJNZ r,d
            if constexpr (!L) {
                const int8_t d = static_cast<int8_t>(fetch8());
                const T v = static_cast<T>(get<T>(r) - 1);
                put<T>(r, v);
                clocks_ += 8;
                if (v) {
                    jump(pc + static_cast<uint32_t>(d));
                    clocks_ += 4;
                }
                return;
            }
            break;
        case 0x20:
        case 0x21:
        case 0x22:
        case 0x23:
        case 0x24:  // ANDCF ORCF XORCF LDCF STCF #,r
            if constexpr (!L) {
                const int bit = fetch8();
                bitCarry(data - 0x20, r, sizeof(T), bit & 15);
                clocks_ += 6;
                return;
            }
            break;
        case 0x28:
        case 0x29:
        case 0x2A:
        case 0x2B:
        case 0x2C:  // ... A,r
            if constexpr (!L) {
                bitCarry(data - 0x28, r, sizeof(T), reg8(kA) & 15);
                clocks_ += 6;
                return;
            }
            break;
        case 0x2E: {  // LDC cr,r
            const uint8_t id = fetch8();
            put<T>(Opd{Kind::Cr, id}, get<T>(r));
            clocks_ += 6;
            return;
        }
        case 0x2F: {  // LDC r,cr
            const uint8_t id = fetch8();
            put<T>(r, get<T>(Opd{Kind::Cr, id}));
            clocks_ += 6;
            return;
        }
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:  // RES SET CHG BIT TSET #,r
            if constexpr (!L) {
                const int bit = fetch8() & (bitsOf<T>() - 1);
                const T v = get<T>(r);
                const T m = static_cast<T>(T(1) << bit);
                switch (data) {
                    case 0x30: put<T>(r, static_cast<T>(v & ~m)); break;
                    case 0x31: put<T>(r, static_cast<T>(v | m)); break;
                    case 0x32: put<T>(r, static_cast<T>(v ^ m)); break;
                    case 0x33:
                        zf = !(v & m);
                        hf = true;
                        nf = false;
                        break;
                    default:
                        zf = !(v & m);
                        hf = true;
                        nf = false;
                        put<T>(r, static_cast<T>(v | m));
                        break;
                }
                clocks_ += data == 0x34 ? 8 : 6;
                return;
            }
            break;
        case 0x38:
        case 0x39:
        case 0x3A:
        case 0x3C:
        case 0x3D:
        case 0x3E:  // MINC1/2/4, MDEC1/2/4
            if constexpr (W) {
                const uint16_t number = fetch16();
                const uint16_t stepSize = static_cast<uint16_t>(1 << (data & 3));
                uint16_t v = get<uint16_t>(r);
                if (data < 0x3C) {
                    if ((v & number) == number) v = static_cast<uint16_t>(v - number);
                    else v = static_cast<uint16_t>(v + stepSize);
                } else {
                    if ((v & number) == 0) v = static_cast<uint16_t>(v + number);
                    else v = static_cast<uint16_t>(v - stepSize);
                }
                put<uint16_t>(r, v);
                clocks_ += 10;
                return;
            }
            break;
        default: break;
    }
    if (data >= 0x40 && data <= 0x5F) {  // MUL MULS DIV DIVS R,r
        if constexpr (!L) {
            const Opd target = R(reg3<T>(data));
            const T source = get<T>(r);
            if (data < 0x48) mul<T>(target, source, false), c(22, 28, 0);
            else if (data < 0x50) mul<T>(target, source, true), c(18, 24, 0);
            else if (data < 0x58) div<T>(target, source, false), c(30, 46, 0);
            else div<T>(target, source, true), c(36, 52, 0);
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x60 && data <= 0x6F) {  // INC / DEC #3,r
        T n = static_cast<T>(data & 7);
        if (n == 0) n = 8;
        if constexpr (B) {
            put<T>(r, data < 0x68 ? incr<T>(get<T>(r), n) : decr<T>(get<T>(r), n));
        } else {
            // A word or long register changes without its flags.
            put<T>(r, static_cast<T>(data < 0x68 ? get<T>(r) + n : get<T>(r) - n));
        }
        clocks_ += 4;
        return;
    }
    if (data >= 0x70 && data <= 0x7F) {  // SCC cc,r
        if constexpr (!L) {
            put<T>(r, static_cast<T>(condition(data) ? 1 : 0));
            clocks_ += 4;
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x80) {
        const Opd R3 = R(reg3<T>(data));
        switch (data & 0xF8) {
            case 0x80: put<T>(R3, add<T>(get<T>(R3), get<T>(r), false)); clocks_ += 4; return;
            case 0x88: put<T>(R3, get<T>(r)); clocks_ += 4; return;
            case 0x90: put<T>(R3, add<T>(get<T>(R3), get<T>(r), cf)); clocks_ += 4; return;
            case 0x98: put<T>(r, get<T>(R3)); clocks_ += 4; return;
            case 0xA0: put<T>(R3, sub<T>(get<T>(R3), get<T>(r), false)); clocks_ += 4; return;
            case 0xA8: put<T>(r, static_cast<T>(data & 7)); clocks_ += 4; return;
            case 0xB0: put<T>(R3, sub<T>(get<T>(R3), get<T>(r), cf)); clocks_ += 4; return;
            case 0xB8:
                if constexpr (!L) {
                    const T a = get<T>(R3);
                    put<T>(R3, get<T>(r));
                    put<T>(r, a);
                    clocks_ += 6;
                    return;
                }
                undefinedOp();
                return;
            case 0xC0: put<T>(R3, logic<T>(static_cast<T>(get<T>(R3) & get<T>(r)), true)); clocks_ += 4; return;
            case 0xC8: {
                const T imm = fetchImm<T>();
                const T v = get<T>(r);
                switch (data & 7) {
                    case 0: put<T>(r, add<T>(v, imm, false)); break;
                    case 1: put<T>(r, add<T>(v, imm, cf)); break;
                    case 2: put<T>(r, sub<T>(v, imm, false)); break;
                    case 3: put<T>(r, sub<T>(v, imm, cf)); break;
                    case 4: put<T>(r, logic<T>(static_cast<T>(v & imm), true)); break;
                    case 5: put<T>(r, logic<T>(static_cast<T>(v ^ imm), false)); break;
                    case 6: put<T>(r, logic<T>(static_cast<T>(v | imm), false)); break;
                    default: sub<T>(v, imm, false); break;
                }
                c(6, 8, 12);
                return;
            }
            case 0xD0: put<T>(R3, logic<T>(static_cast<T>(get<T>(R3) ^ get<T>(r)), false)); clocks_ += 4; return;
            case 0xD8:
                if constexpr (!L) {
                    sub<T>(get<T>(r), static_cast<T>(data & 7), false);
                    clocks_ += 4;
                    return;
                }
                undefinedOp();
                return;
            case 0xE0: put<T>(R3, logic<T>(static_cast<T>(get<T>(R3) | get<T>(r)), false)); clocks_ += 4; return;
            case 0xE8: shiftOp<T>(data & 7, r, fetch8()); clocks_ += 6; return;
            case 0xF0: sub<T>(get<T>(R3), get<T>(r), false); clocks_ += 4; return;
            default: shiftOp<T>(data & 7, r, reg8(kA)); clocks_ += 6; return;
        }
    }
    undefinedOp();
}

template <class T>
void Tlcs900h::opSourceMemory(uint32_t address) {
    constexpr bool B = sizeof(T) == 1, L = sizeof(T) == 4;
    const Opd m = M(address);
    const uint8_t data = fetch8();
    auto c = [&](int b, int w, int l) { clocks_ += B ? b : sizeof(T) == 2 ? w : l; };
    switch (data) {
        case 0x04:  // PUSH (mem)
            if constexpr (!L) {
                push<T>(get<T>(m));
                clocks_ += 8;
                return;
            }
            break;
        case 0x06:
        case 0x07:  // RLD / RRD A,(mem)
            if constexpr (B) {
                uint8_t a = reg8(kA);
                uint8_t v = get<uint8_t>(m);
                if (data == 0x06) {
                    const uint8_t low = a & 0x0F;
                    a = static_cast<uint8_t>((a & 0xF0) | v >> 4);
                    v = static_cast<uint8_t>(v << 4 | low);
                } else {
                    const uint8_t low = a & 0x0F;
                    a = static_cast<uint8_t>((a & 0xF0) | (v & 0x0F));
                    v = static_cast<uint8_t>(v >> 4 | low << 4);
                }
                setReg8(kA, a);
                put<uint8_t>(m, v);
                nf = false;
                hf = false;
                vf = parity(a);
                setSZ(a);
                clocks_ += 24;
                return;
            }
            break;
        case 0x10:
        case 0x11:
        case 0x12:
        case 0x13:  // LDI LDIR LDD LDDR
            if constexpr (!L) {
                blockLoad<T>(data < 0x12 ? 1 : -1, data & 1, (op_ & 7) == 5);
                clocks_ += 2;
                return;
            }
            break;
        case 0x14:
        case 0x15:
        case 0x16:
        case 0x17:  // CPI CPIR CPD CPDR
            if constexpr (!L) {
                blockCompare<T>(data < 0x16 ? 1 : -1, data & 1, op_ & 7);
                clocks_ += 2;
                return;
            }
            break;
        case 0x19:  // LD (nn),(m)
            if constexpr (!L) {
                const uint32_t target = fetch16();
                const T v = get<T>(m);
                put<T>(M(target), v);
                clocks_ += 12;
                return;
            }
            break;
        default: break;
    }
    if (data >= 0x20 && data <= 0x27) {
        put<T>(R(reg3<T>(data)), get<T>(m));
        c(6, 6, 8);
        return;
    }
    if (data >= 0x30 && data <= 0x37) {  // EX (mem),R
        if constexpr (!L) {
            const Opd r = R(reg3<T>(data));
            const T v = get<T>(m);
            put<T>(m, get<T>(r));
            put<T>(r, v);
            clocks_ += 8;
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x38 && data <= 0x3F) {  // op (mem),#
        if constexpr (!L) {
            const T imm = fetchImm<T>();
            const T v = get<T>(m);
            switch (data & 7) {
                case 0: put<T>(m, add<T>(v, imm, false)); break;
                case 1: put<T>(m, add<T>(v, imm, cf)); break;
                case 2: put<T>(m, sub<T>(v, imm, false)); break;
                case 3: put<T>(m, sub<T>(v, imm, cf)); break;
                case 4: put<T>(m, logic<T>(static_cast<T>(v & imm), true)); break;
                case 5: put<T>(m, logic<T>(static_cast<T>(v ^ imm), false)); break;
                case 6: put<T>(m, logic<T>(static_cast<T>(v | imm), false)); break;
                default: sub<T>(v, imm, false); break;
            }
            c(10, 12, 0);
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x40 && data <= 0x5F) {  // MUL MULS DIV DIVS R,(mem)
        if constexpr (!L) {
            const Opd target = R(reg3<T>(data));
            const T source = get<T>(m);
            if (data < 0x48) mul<T>(target, source, false), c(24, 30, 0);
            else if (data < 0x50) mul<T>(target, source, true), c(20, 26, 0);
            else if (data < 0x58) div<T>(target, source, false), c(30, 46, 0);
            else div<T>(target, source, true), c(36, 52, 0);
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x60 && data <= 0x6F) {  // INC / DEC #3,(mem)
        if constexpr (!L) {
            T n = static_cast<T>(data & 7);
            if (n == 0) n = 8;
            const T v = get<T>(m);
            put<T>(m, data < 0x68 ? incr<T>(v, n) : decr<T>(v, n));
            clocks_ += 8;
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x78 && data <= 0x7F) {  // shifts of (mem) by one
        if constexpr (!L) {
            shiftOp<T>(data & 7, m, 1);
            clocks_ += 8;
            return;
        }
        undefinedOp();
        return;
    }
    if (data >= 0x80) {
        const Opd r = R(reg3<T>(data));
        const bool toMemory = data & 8;
        const T a = toMemory ? get<T>(m) : get<T>(r);
        const T b = toMemory ? get<T>(r) : get<T>(m);
        const Opd target = toMemory ? m : r;
        T result = 0;
        bool store = true;
        switch (data & 0xF0) {
            case 0x80: result = add<T>(a, b, false); break;
            case 0x90: result = add<T>(a, b, cf); break;
            case 0xA0: result = sub<T>(a, b, false); break;
            case 0xB0: result = sub<T>(a, b, cf); break;
            case 0xC0: result = logic<T>(static_cast<T>(a & b), true); break;
            case 0xD0: result = logic<T>(static_cast<T>(a ^ b), false); break;
            case 0xE0: result = logic<T>(static_cast<T>(a | b), false); break;
            default: sub<T>(a, b, false); store = false; break;
        }
        if (store) put<T>(target, result);
        if (!store) c(6, 6, 8);
        else if (toMemory) c(8, 8, 12);
        else c(6, 6, 8);
        return;
    }
    undefinedOp();
}

void Tlcs900h::opTargetMemory(uint32_t address) {
    const Opd m = M(address);
    const uint8_t data = fetch8();
    switch (data) {
        case 0x00: put<uint8_t>(m, fetch8()); clocks_ += 8; return;
        case 0x02: put<uint16_t>(m, fetch16()); clocks_ += 10; return;
        case 0x04: put<uint8_t>(m, pop<uint8_t>()); clocks_ += 10; return;
        case 0x06: put<uint16_t>(m, pop<uint16_t>()); clocks_ += 10; return;
        case 0x14: {  // LD.B (m),(nn)
            const uint32_t source = fetch16();
            put<uint8_t>(m, get<uint8_t>(M(source)));
            clocks_ += 12;
            return;
        }
        case 0x16: {  // LD.W (m),(nn)
            const uint32_t source = fetch16();
            put<uint16_t>(m, get<uint16_t>(M(source)));
            clocks_ += 12;
            return;
        }
        case 0x28:
        case 0x29:
        case 0x2A:
        case 0x2B:
        case 0x2C:  // ANDCF ... A,(mem)
            bitCarry(data - 0x28, m, 1, reg8(kA) & 15);
            clocks_ += 10;
            return;
        default: break;
    }
    if (data >= 0x20 && data <= 0x27) {  // LDA.W
        setReg16(reg3<uint16_t>(data), static_cast<uint16_t>(address));
        clocks_ += 8;
        return;
    }
    if (data >= 0x30 && data <= 0x37) {  // LDA.L
        setReg32(reg3<uint32_t>(data), address & 0xFFFFFF);
        clocks_ += 8;
        return;
    }
    if (data >= 0x40 && data <= 0x47) {
        put<uint8_t>(m, reg8(reg3<uint8_t>(data)));
        clocks_ += 6;
        return;
    }
    if (data >= 0x50 && data <= 0x57) {
        put<uint16_t>(m, reg16(reg3<uint16_t>(data)));
        clocks_ += 6;
        return;
    }
    if (data >= 0x60 && data <= 0x67) {
        put<uint32_t>(m, reg32(reg3<uint32_t>(data)));
        clocks_ += 8;
        return;
    }
    if (data >= 0x80 && data <= 0xA7) {  // ANDCF ORCF XORCF LDCF STCF #3,(mem)
        bitCarry((data - 0x80) >> 3, m, 1, data & 7);
        clocks_ += 10;
        return;
    }
    if (data >= 0xA8 && data <= 0xCF) {  // TSET RES SET CHG BIT #3,(mem)
        const uint8_t bit = static_cast<uint8_t>(1 << (data & 7));
        const uint8_t v = get<uint8_t>(m);
        switch (data & 0xF8) {
            case 0xA8:
                zf = !(v & bit);
                hf = true;
                nf = false;
                put<uint8_t>(m, static_cast<uint8_t>(v | bit));
                break;
            case 0xB0: put<uint8_t>(m, static_cast<uint8_t>(v & ~bit)); break;
            case 0xB8: put<uint8_t>(m, static_cast<uint8_t>(v | bit)); break;
            case 0xC0: put<uint8_t>(m, static_cast<uint8_t>(v ^ bit)); break;
            default:
                zf = !(v & bit);
                hf = true;
                nf = false;
                break;
        }
        clocks_ += 10;
        return;
    }
    if (data >= 0xD0 && data <= 0xDF) {  // JP cc,mem
        clocks_ += 8;
        if (condition(data)) {
            jump(address);
            clocks_ += 6;
        }
        return;
    }
    if (data >= 0xE0 && data <= 0xEF) {  // CALL cc,mem
        if (!condition(data)) {
            clocks_ += 8;
            return;
        }
        push<uint32_t>(pc);
        jump(address);
        clocks_ += 22;
        return;
    }
    if (data >= 0xF0) {  // RET cc
        if (!condition(data)) {
            clocks_ += 8;
            return;
        }
        jump(pop<uint32_t>());
        clocks_ += 22;
        return;
    }
    undefinedOp();
}

}  // namespace plumngp
