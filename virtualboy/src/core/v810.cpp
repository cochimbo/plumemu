// The V810's instructions.
#include "v810.h"

#include <cmath>
#include <cstring>

namespace plumvb {

namespace {

inline uint32_t sext(uint32_t v, int bits) {
    const uint32_t m = 1u << (bits - 1);
    v &= (bits == 32) ? 0xFFFFFFFFu : ((1u << bits) - 1);
    return (v ^ m) - m;
}

inline float asFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

inline uint32_t asBits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

}  // namespace

void V810::reset() {
    std::memset(r_, 0, sizeof r_);
    pc_ = 0xFFFFFFF0u;
    psw_ = kNP;
    ecr_ = 0x0000FFF0u;
    eipc_ = eipsw_ = fepc_ = fepsw_ = 0;
    chcw_ = 0;
    adtre_ = 0;
    halted_ = false;
}

uint32_t V810::sysReg(int n) const {
    switch (n & 31) {
    case EIPC: return eipc_;
    case EIPSW: return eipsw_;
    case FEPC: return fepc_;
    case FEPSW: return fepsw_;
    case ECR: return ecr_;
    case PSW: return psw_;
    case PIR: return 0x00005346u;  // the V810 of the Virtual Boy
    case TKCW: return 0x000000E0u;
    case CHCW: return chcw_;
    case ADTRE: return adtre_;
    default: return 0;
    }
}

void V810::setSysReg(int n, uint32_t v) {
    switch (n & 31) {
    case EIPC: eipc_ = v & ~1u; break;
    case EIPSW: eipsw_ = v & 0x000FF3FFu; break;
    case FEPC: fepc_ = v & ~1u; break;
    case FEPSW: fepsw_ = v & 0x000FF3FFu; break;
    case PSW: psw_ = v & 0x000FF3FFu; break;
    case CHCW: chcw_ = v & 2u; break;  // the cache: only whether it is on is kept
    case ADTRE: adtre_ = v & ~1u; break;
    default: break;  // ECR, PIR and TKCW are read-only
    }
}

void V810::exception(uint32_t code, uint32_t returnPc) {
    if (psw_ & kNP) {  // a fatal one: the processor stops
        halted_ = true;
        irq_ = -1;
        return;
    }
    if (psw_ & kEP) {  // during another exception: a duplexed one
        fepc_ = returnPc;
        fepsw_ = psw_;
        ecr_ = (ecr_ & 0xFFFFu) | code << 16;
        psw_ = (psw_ | kNP | kID) & ~kAE;
        pc_ = 0xFFFFFFD0u;
        return;
    }
    eipc_ = returnPc;
    eipsw_ = psw_;
    ecr_ = (ecr_ & 0xFFFF0000u) | (code & 0xFFFFu);
    psw_ = (psw_ | kEP | kID) & ~kAE;
    pc_ = 0xFFFF0000u | (code & 0xFFF0u);
}

bool V810::takeInterrupt() {
    if (psw_ & (kNP | kEP | kID)) return false;
    const int level = irq_;
    if (level < static_cast<int>((psw_ >> 16) & 15)) return false;
    halted_ = false;
    eipc_ = pc_;
    eipsw_ = psw_;
    ecr_ = (ecr_ & 0xFFFF0000u) | (0xFE00u | static_cast<uint32_t>(level) << 4);
    const uint32_t next = static_cast<uint32_t>(level < 15 ? level + 1 : 15);
    psw_ = ((psw_ | kEP | kID) & ~kAE & ~0xF0000u) | next << 16;
    pc_ = 0xFFFFFE00u | static_cast<uint32_t>(level) << 4;
    return true;
}

bool V810::cond(int c) const {
    const bool z = psw_ & kZ, s = psw_ & kS, ov = psw_ & kOV, cy = psw_ & kCY;
    bool r;
    switch (c & 7) {
    case 0: r = ov; break;
    case 1: r = cy; break;
    case 2: r = z; break;
    case 3: r = cy || z; break;
    case 4: r = s; break;
    case 5: r = true; break;
    case 6: r = s != ov; break;
    default: r = (s != ov) || z; break;
    }
    return (c & 8) ? !r : r;
}

uint32_t V810::add(uint32_t a, uint32_t b) {
    const uint32_t r = a + b;
    psw_ &= ~(kOV | kCY);
    if (r < a) psw_ |= kCY;
    if (((a ^ r) & (b ^ r)) >> 31) psw_ |= kOV;
    flagsZS(r);
    return r;
}

uint32_t V810::sub(uint32_t a, uint32_t b) {
    const uint32_t r = a - b;
    psw_ &= ~(kOV | kCY);
    if (a < b) psw_ |= kCY;
    if (((a ^ b) & (a ^ r)) >> 31) psw_ |= kOV;
    flagsZS(r);
    return r;
}

void V810::floatFlags(float f) {
    psw_ &= ~(kZ | kS | kOV | kCY);
    if (f == 0.0f) psw_ |= kZ;
    else if (f < 0.0f) psw_ |= kS | kCY;
}

int V810::floatOp(int op, int r1, int r2) {
    const uint32_t a = r_[r2], b = r_[r1];
    switch (op) {
    case 0x00: {  // CMPF.S
        floatFlags(asFloat(a) - asFloat(b));
        return 10;
    }
    case 0x02: {  // CVT.WS
        const float f = static_cast<float>(static_cast<int32_t>(b));
        setReg(r2, asBits(f));
        floatFlags(f);
        return 16;
    }
    case 0x03:    // CVT.SW
    case 0x0B: {  // TRNC.SW
        const float f = asFloat(b);
        int32_t v;
        if (!std::isfinite(f) || f >= 2147483648.0f || f < -2147483648.0f) {
            psw_ |= kFIV;
            v = static_cast<int32_t>(0x80000000u);
        } else {
            v = static_cast<int32_t>(op == 0x03 ? std::nearbyint(f) : std::trunc(f));
        }
        setReg(r2, static_cast<uint32_t>(v));
        psw_ &= ~kOV;
        flagsZS(static_cast<uint32_t>(v));
        return op == 0x03 ? 14 : 14;
    }
    case 0x04:
    case 0x05:
    case 0x06:
    case 0x07: {  // ADDF.S, SUBF.S, MULF.S, DIVF.S
        const float x = asFloat(a), y = asFloat(b);
        float f;
        if (op == 0x04) f = x + y;
        else if (op == 0x05) f = x - y;
        else if (op == 0x06) f = x * y;
        else {
            if (y == 0.0f) {
                psw_ |= kFZD;
                f = x == 0.0f ? 0.0f : (std::signbit(x) != std::signbit(y) ? -INFINITY : INFINITY);
            } else f = x / y;
        }
        if (std::isinf(f)) psw_ |= kFOV;
        if (f != 0.0f && std::fabs(f) < 1.17549435e-38f) {  // too small: the V810 makes it 0
            psw_ |= kFUD;
            f = 0.0f;
        }
        setReg(r2, asBits(f));
        floatFlags(f);
        return op == 0x07 ? 44 : 28;
    }
    case 0x08:  // XB
        setReg(r2, (a & 0xFFFF0000u) | (a & 0xFFu) << 8 | ((a >> 8) & 0xFFu));
        return 6;
    case 0x09:  // XH
        setReg(r2, a << 16 | a >> 16);
        return 1;
    case 0x0A: {  // REV
        uint32_t v = b, out = 0;
        for (int i = 0; i < 32; ++i, v >>= 1) out = out << 1 | (v & 1);
        setReg(r2, out);
        return 22;
    }
    case 0x0C:  // MPYHW
        setReg(r2, static_cast<uint32_t>(static_cast<int32_t>(a) * static_cast<int32_t>(sext(b, 17))));
        return 9;
    default:
        return -1;
    }
}

int V810::bitString(int op) {
    // r30 and r27: the source's word and bit; r29 and r26: the destination's; r28: how many.
    if (op < 4) {
        // SCH0BSU, SCH0BSD, SCH1BSU, SCH1BSD: the first bit that is 0 (or 1), up or down.
        const uint32_t want = (op & 2) ? 1 : 0;
        const bool down = op & 1;
        uint32_t addr = r_[30] & ~3u;
        int off = static_cast<int>(r_[27] & 31);
        uint32_t len = r_[28];
        uint32_t skipped = 0;
        uint32_t word = bus_.read32(addr);
        psw_ |= kZ;
        int cycles = 15;
        while (len) {
            if (((word >> off) & 1) == want) {
                psw_ &= ~kZ;
                break;
            }
            ++skipped;
            --len;
            if (down) {
                if (--off < 0) {
                    off = 31;
                    addr -= 4;
                    word = bus_.read32(addr);
                }
            } else if (++off > 31) {
                off = 0;
                addr += 4;
                word = bus_.read32(addr);
            }
            ++cycles;
        }
        r_[30] = addr;
        r_[27] = static_cast<uint32_t>(off);
        r_[28] = len;
        r_[29] += skipped;
        return cycles;
    }
    if (op < 8) return -1;
    // ORBSU, ANDBSU, XORBSU, MOVBSU and their NOT-source forms: bit by bit, upwards.
    uint32_t src = r_[30] & ~3u, dst = r_[29] & ~3u;
    int soff = static_cast<int>(r_[27] & 31), doff = static_cast<int>(r_[26] & 31);
    uint32_t len = r_[28];
    uint32_t sword = bus_.read32(src), dword = bus_.read32(dst);
    int cycles = 20;
    while (len) {
        uint32_t s = (sword >> soff) & 1;
        const uint32_t d = (dword >> doff) & 1;
        if (op & 4) s ^= 1;
        uint32_t r;
        switch (op & 3) {
        case 0: r = d | s; break;
        case 1: r = d & s; break;
        case 2: r = d ^ s; break;
        default: r = s; break;
        }
        dword = (dword & ~(1u << doff)) | r << doff;
        --len;
        ++cycles;
        if (++soff > 31) {
            soff = 0;
            src += 4;
            if (len) sword = bus_.read32(src);
        }
        if (++doff > 31) {
            bus_.write32(dst, dword);
            doff = 0;
            dst += 4;
            if (len) dword = bus_.read32(dst);
        }
    }
    if (doff) bus_.write32(dst, dword);
    r_[30] = src;
    r_[27] = static_cast<uint32_t>(soff);
    r_[29] = dst;
    r_[26] = static_cast<uint32_t>(doff);
    r_[28] = 0;
    return cycles;
}

int V810::step() {
    if (irq_ >= 0 && takeInterrupt()) return 8;
    if (halted_) return 1;
    const uint32_t at = pc_;
    const uint16_t op = bus_.read16(at);
    pc_ = at + 2;
    const int opc = op >> 10;
    const int r1 = op & 31, r2 = (op >> 5) & 31;
    int cycles = 1;
    auto imm16 = [&]() {
        const uint16_t v = bus_.read16(pc_);
        pc_ += 2;
        return v;
    };
    switch (opc) {
    // Format I: register and register.
    case 0x00: setReg(r2, r_[r1]); break;                    // MOV
    case 0x01: setReg(r2, add(r_[r2], r_[r1])); break;       // ADD
    case 0x02: setReg(r2, sub(r_[r2], r_[r1])); break;       // SUB
    case 0x03: sub(r_[r2], r_[r1]); break;                   // CMP
    case 0x04:                                               // SHL
    case 0x05:                                               // SHR
    case 0x07:                                               // SAR
    case 0x14:                                               // SHL imm5
    case 0x15:                                               // SHR imm5
    case 0x17: {                                             // SAR imm5
        const int n = static_cast<int>((opc >= 0x14 ? static_cast<uint32_t>(r1) : r_[r1]) & 31);
        uint32_t v = r_[r2];
        const int kind = opc & 3;  // 0 SHL, 1 SHR, 3 SAR
        psw_ &= ~(kOV | kCY);
        if (n) {
            if (kind == 0) {
                if ((v >> (32 - n)) & 1) psw_ |= kCY;
                v <<= n;
            } else if (kind == 1) {
                if ((v >> (n - 1)) & 1) psw_ |= kCY;
                v >>= n;
            } else {
                if ((v >> (n - 1)) & 1) psw_ |= kCY;
                v = static_cast<uint32_t>(static_cast<int32_t>(v) >> n);
            }
        }
        flagsZS(v);
        setReg(r2, v);
        break;
    }
    case 0x06: pc_ = r_[r1] & ~1u, cycles = 3; break;  // JMP [reg1]
    case 0x08:                                           // MUL
    case 0x0A: {                                         // MULU
        const uint64_t p = opc == 0x08
                               ? static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(r_[r2])) * static_cast<int32_t>(r_[r1]))
                               : static_cast<uint64_t>(r_[r2]) * r_[r1];
        const uint32_t lo = static_cast<uint32_t>(p), hi = static_cast<uint32_t>(p >> 32);
        psw_ &= ~kOV;
        if (opc == 0x08 ? static_cast<int64_t>(p) != static_cast<int32_t>(lo) : hi != 0) psw_ |= kOV;
        r_[30] = hi;
        setReg(r2, lo);
        flagsZS(lo);
        cycles = 13;
        break;
    }
    case 0x09:    // DIV
    case 0x0B: {  // DIVU
        const uint32_t d = r_[r1], n = r_[r2];
        if (!d) {
            exception(0xFF80, at);
            return 1;
        }
        uint32_t q, rem;
        psw_ &= ~kOV;
        if (opc == 0x09) {
            if (n == 0x80000000u && d == 0xFFFFFFFFu) {
                q = n;
                rem = 0;
                psw_ |= kOV;
            } else {
                q = static_cast<uint32_t>(static_cast<int32_t>(n) / static_cast<int32_t>(d));
                rem = static_cast<uint32_t>(static_cast<int32_t>(n) % static_cast<int32_t>(d));
            }
            cycles = 38;
        } else {
            q = n / d;
            rem = n % d;
            cycles = 36;
        }
        r_[30] = rem;
        setReg(r2, q);
        flagsZS(q);
        break;
    }
    case 0x0C: { const uint32_t v = r_[r2] | r_[r1]; setReg(r2, v), logic(v); break; }  // OR
    case 0x0D: { const uint32_t v = r_[r2] & r_[r1]; setReg(r2, v), logic(v); break; }  // AND
    case 0x0E: { const uint32_t v = r_[r2] ^ r_[r1]; setReg(r2, v), logic(v); break; }  // XOR
    case 0x0F: setReg(r2, ~r_[r1]), logic(~r_[r1]); break;         // NOT
    // Format II: a 5-bit immediate.
    case 0x10: setReg(r2, sext(static_cast<uint32_t>(r1), 5)); break;                   // MOV imm5
    case 0x11: setReg(r2, add(r_[r2], sext(static_cast<uint32_t>(r1), 5))); break;      // ADD imm5
    case 0x12: setReg(r2, cond(r1 & 15) ? 1 : 0); break;                                 // SETF
    case 0x13: sub(r_[r2], sext(static_cast<uint32_t>(r1), 5)); break;                   // CMP imm5
    case 0x16: psw_ &= ~kID, cycles = 12; break;                                         // CLI
    case 0x18: exception(0xFFA0u + static_cast<uint32_t>(r1), pc_); return 15;           // TRAP
    case 0x19:                                                                           // RETI
        if (psw_ & kNP) {
            pc_ = fepc_;
            psw_ = fepsw_;
        } else {
            pc_ = eipc_;
            psw_ = eipsw_;
        }
        cycles = 10;
        break;
    case 0x1A: halted_ = true; break;                                                    // HALT
    case 0x1C: setSysReg(r1, r_[r2]), cycles = 8; break;                                 // LDSR
    case 0x1D: setReg(r2, sysReg(r1)), cycles = 8; break;                                // STSR
    case 0x1E: psw_ |= kID, cycles = 12; break;                                          // SEI
    case 0x1F: {                                                                         // bit strings
        const int c = bitString(r1);
        if (c < 0) {
            exception(0xFF90, at);
            return 1;
        }
        cycles = c;
        break;
    }
    // Format III: branches.
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: {
        const int c = (op >> 9) & 15;
        if (c == 13) break;  // NOP
        if (cond(c)) {
            pc_ = at + sext(op & 0x1FFu, 9);
            cycles = 3;
        }
        break;
    }
    // Formats IV and V: a 16- or 26-bit immediate.
    case 0x28: setReg(r2, r_[r1] + sext(imm16(), 16)); break;            // MOVEA
    case 0x29: setReg(r2, add(r_[r1], sext(imm16(), 16))); break;        // ADDI
    case 0x2A:                                                           // JR
    case 0x2B: {                                                         // JAL
        const uint32_t disp = sext(static_cast<uint32_t>(op & 0x3FF) << 16 | imm16(), 26);
        if (opc == 0x2B) r_[31] = at + 4;
        pc_ = (at + disp) & ~1u;
        cycles = 3;
        break;
    }
    case 0x2C: { const uint32_t v = r_[r1] | imm16(); setReg(r2, v), logic(v); break; }  // ORI
    case 0x2D: { const uint32_t v = r_[r1] & imm16(); setReg(r2, v), logic(v); break; }  // ANDI
    case 0x2E: { const uint32_t v = r_[r1] ^ imm16(); setReg(r2, v), logic(v); break; }  // XORI
    case 0x2F: setReg(r2, r_[r1] + (static_cast<uint32_t>(imm16()) << 16)); break;       // MOVHI
    // Format VI: memory.
    case 0x30: case 0x31: case 0x33: case 0x38: case 0x39: case 0x3B: {  // LD.x, IN.x
        const uint32_t a = r_[r1] + sext(imm16(), 16);
        uint32_t v;
        switch (opc & 3) {
        case 0: v = bus_.read8(a); if (opc == 0x30) v = sext(v, 8); break;
        case 1: v = bus_.read16(a & ~1u); if (opc == 0x31) v = sext(v, 16); break;
        default: v = bus_.read32(a & ~3u); break;
        }
        setReg(r2, v);
        cycles = 5 + bus_.waits(a);
        break;
    }
    case 0x34: case 0x35: case 0x37: case 0x3C: case 0x3D: case 0x3F: {  // ST.x, OUT.x
        const uint32_t a = r_[r1] + sext(imm16(), 16);
        switch (opc & 3) {
        case 0: bus_.write8(a, static_cast<uint8_t>(r_[r2])); break;
        case 1: bus_.write16(a & ~1u, static_cast<uint16_t>(r_[r2])); break;
        default: bus_.write32(a & ~3u, r_[r2]); break;
        }
        cycles = 4 + bus_.waits(a);
        break;
    }
    case 0x3A: {  // CAXI
        const uint32_t a = (r_[r1] + sext(imm16(), 16)) & ~3u;
        const uint32_t old = bus_.read32(a);
        sub(r_[r2], old);
        bus_.write32(a, r_[r2] == old ? r_[30] : old);
        setReg(r2, old);
        cycles = 26;
        break;
    }
    case 0x3E: {  // Format VII: floating point and the Virtual Boy's own
        const uint16_t second = imm16();
        const int c = floatOp(second >> 10, r1, r2);
        if (c < 0) {
            exception(0xFF90, at);
            return 1;
        }
        cycles = c;
        break;
    }
    default:  // 0x1B, 0x32, 0x36: no instruction
        exception(0xFF90, at);
        return 1;
    }
    return cycles;
}

}  // namespace plumvb
