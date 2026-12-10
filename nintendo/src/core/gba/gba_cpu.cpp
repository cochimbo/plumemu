#include "gba_cpu.h"

#include "gba_multiply_carry.h"

namespace plumnin::gba {

namespace {

inline uint32_t ror(uint32_t v, uint32_t n) {
    n &= 31;
    return n ? (v >> n) | (v << (32 - n)) : v;
}

inline int popcount16(uint32_t v) {
    int n = 0;
    for (v &= 0xFFFF; v; v &= v - 1) ++n;
    return n;
}

inline int lowestBit(uint32_t v) {
    int i = 0;
    while (!(v & 1)) v >>= 1, ++i;
    return i;
}

}  // namespace

int Arm7::bankOf(uint32_t mode) {
    switch (mode) {
        case Fiq: return 1;
        case Irq: return 2;
        case Supervisor: return 3;
        case Abort: return 4;
        case Undefined: return 5;
        default: return 0;
    }
}

void Arm7::reset() {
    for (uint32_t& r : r_) r = 0;
    for (int i = 0; i < 6; ++i) bankR13_[i] = bankR14_[i] = bankSpsr_[i] = 0;
    for (int i = 0; i < 5; ++i) fiqR8_[i] = usrR8_[i] = 0;
    spsr_ = 0;
    mode_ = Supervisor;
    n_ = z_ = c_ = v_ = t_ = false;
    i_ = f_ = true;
    next_ = current_ = 0;
    lastFetch_ = 0;
    seqFetch_ = false;
    refill_ = true;
}

void Arm7::skipBios(uint32_t entry) {
    reset();
    // The stacks the BIOS sets up, and System mode with interrupts on.
    switchMode(Supervisor);
    r_[13] = 0x03007FE0;
    switchMode(Irq);
    r_[13] = 0x03007FA0;
    switchMode(System);
    r_[13] = 0x03007F00;
    i_ = f_ = false;
    next_ = entry;
    lastFetch_ = 0xE129F000;
}

uint32_t Arm7::cpsr() const {
    return static_cast<uint32_t>(n_) << 31 | static_cast<uint32_t>(z_) << 30 | static_cast<uint32_t>(c_) << 29 |
           static_cast<uint32_t>(v_) << 28 | static_cast<uint32_t>(i_) << 7 | static_cast<uint32_t>(f_) << 6 |
           static_cast<uint32_t>(t_) << 5 | mode_;
}

void Arm7::setCpsrRaw(uint32_t v) {
    n_ = v >> 31 & 1;
    z_ = v >> 30 & 1;
    c_ = v >> 29 & 1;
    v_ = v >> 28 & 1;
    i_ = v >> 7 & 1;
    f_ = v >> 6 & 1;
    t_ = v >> 5 & 1;
    mode_ = (v & 0x1F) | 0x10;
}

void Arm7::setCpsr(uint32_t v) {
    switchMode((v & 0x1F) | 0x10);
    setCpsrRaw(v);
}

void Arm7::switchMode(uint32_t mode) {
    const int from = bankOf(mode_), to = bankOf(mode);
    if (from != to) {
        bankR13_[from] = r_[13];
        bankR14_[from] = r_[14];
        bankSpsr_[from] = spsr_;
        if (from == 1)
            for (int i = 0; i < 5; ++i) fiqR8_[i] = r_[8 + i], r_[8 + i] = usrR8_[i];
        else if (to == 1)
            for (int i = 0; i < 5; ++i) usrR8_[i] = r_[8 + i], r_[8 + i] = fiqR8_[i];
        r_[13] = bankR13_[to];
        r_[14] = bankR14_[to];
        spsr_ = bankSpsr_[to];
    }
    mode_ = mode;
}

void Arm7::exception(uint32_t mode, uint32_t vector, uint32_t returnAddress) {
    const uint32_t saved = cpsr();
    switchMode(mode);
    spsr_ = saved;
    r_[14] = returnAddress;
    t_ = false;
    i_ = true;
    if (mode == Fiq) f_ = true;
    next_ = vector;
    branched_ = true;
}

void Arm7::takeIrq() {
    exception(Irq, 0x18, next_ + 4);
    refill_ = true;
}

void Arm7::jump(uint32_t address, bool thumb) {
    t_ = thumb;
    next_ = address & (thumb ? ~1u : ~3u);
    refill_ = true;
}

bool Arm7::condition(uint32_t cond) const {
    switch (cond) {
        case 0: return z_;
        case 1: return !z_;
        case 2: return c_;
        case 3: return !c_;
        case 4: return n_;
        case 5: return !n_;
        case 6: return v_;
        case 7: return !v_;
        case 8: return c_ && !z_;
        case 9: return !c_ || z_;
        case 10: return n_ == v_;
        case 11: return n_ != v_;
        case 12: return !z_ && n_ == v_;
        case 13: return z_ || n_ != v_;
        case 14: return true;
        default: return false;
    }
}

void Arm7::writePc(uint32_t v) {
    next_ = v & (t_ ? ~1u : ~3u);
    branched_ = true;
}

void Arm7::refill() {
    // The pipeline starts again where the program goes: that instruction fetched
    // non-sequentially, the one after it sequentially.
    if (t_) {
        pipe_[0] = bus_->fetch16(next_, false);
        pipe_[1] = bus_->fetch16(next_ + 2, true);
    } else {
        pipe_[0] = bus_->fetch32(next_, false);
        pipe_[1] = bus_->fetch32(next_ + 4, true);
    }
    refill_ = false;
    seqFetch_ = true;
}

void Arm7::step(bool irq) {
    if (irq && !i_) {
        takeIrq();
        return;
    }
    if (refill_) refill();
    current_ = next_;
    branched_ = false;
    // The instruction runs while the one two ahead is fetched: a write to the next two
    // does not change what runs (games copied to RAM count on it).
    const uint32_t op = pipe_[0];
    pipe_[0] = pipe_[1];
    if (t_) {
        pipe_[1] = bus_->fetch16(current_ + 4, seqFetch_);
        lastFetch_ = pipe_[1] * 0x10001u;
        next_ = current_ + 2;
        r_[15] = current_ + 4;
        seqFetch_ = true;
        executeThumb(static_cast<uint16_t>(op));
    } else {
        pipe_[1] = bus_->fetch32(current_ + 8, seqFetch_);
        lastFetch_ = pipe_[1];
        next_ = current_ + 4;
        r_[15] = current_ + 8;
        seqFetch_ = true;
        if (condition(op >> 28)) executeArm(op);
    }
    if (branched_) refill_ = true;
    r_[15] = next_ + (t_ ? 4 : 8);
}

uint32_t Arm7::shiftImm(uint32_t type, uint32_t v, uint32_t amount, bool& carry) const {
    switch (type) {
        case 0:
            if (amount == 0) return v;
            carry = v >> (32 - amount) & 1;
            return v << amount;
        case 1:
            if (amount == 0) {
                carry = v >> 31;
                return 0;
            }
            carry = v >> (amount - 1) & 1;
            return v >> amount;
        case 2:
            if (amount == 0) {
                carry = v >> 31;
                return static_cast<uint32_t>(static_cast<int32_t>(v) >> 31);
            }
            carry = static_cast<uint32_t>(static_cast<int32_t>(v) >> (amount - 1)) & 1;
            return static_cast<uint32_t>(static_cast<int32_t>(v) >> amount);
        default:
            if (amount == 0) {  // RRX
                const bool out = v & 1;
                v = static_cast<uint32_t>(c_) << 31 | v >> 1;
                carry = out;
                return v;
            }
            carry = v >> (amount - 1) & 1;
            return ror(v, amount);
    }
}

uint32_t Arm7::shiftReg(uint32_t type, uint32_t v, uint32_t amount, bool& carry) const {
    if (amount == 0) return v;
    switch (type) {
        case 0:
            if (amount < 32) {
                carry = v >> (32 - amount) & 1;
                return v << amount;
            }
            carry = amount == 32 ? (v & 1) : 0;
            return 0;
        case 1:
            if (amount < 32) {
                carry = v >> (amount - 1) & 1;
                return v >> amount;
            }
            carry = amount == 32 ? v >> 31 : 0;
            return 0;
        case 2:
            if (amount < 32) {
                carry = static_cast<uint32_t>(static_cast<int32_t>(v) >> (amount - 1)) & 1;
                return static_cast<uint32_t>(static_cast<int32_t>(v) >> amount);
            }
            carry = v >> 31;
            return static_cast<uint32_t>(static_cast<int32_t>(v) >> 31);
        default:
            amount &= 31;
            if (amount == 0) {
                carry = v >> 31;
                return v;
            }
            carry = v >> (amount - 1) & 1;
            return ror(v, amount);
    }
}

uint32_t Arm7::add(uint32_t a, uint32_t b, bool setFlags, uint32_t carryIn) {
    const uint64_t r = static_cast<uint64_t>(a) + b + carryIn;
    const uint32_t res = static_cast<uint32_t>(r);
    if (setFlags) {
        setNz(res);
        c_ = r >> 32;
        v_ = (~(a ^ b) & (a ^ res)) >> 31;
    }
    return res;
}

uint32_t Arm7::sub(uint32_t a, uint32_t b, bool setFlags, uint32_t carryIn) {
    const uint64_t r = static_cast<uint64_t>(a) + static_cast<uint32_t>(~b) + carryIn;
    const uint32_t res = static_cast<uint32_t>(r);
    if (setFlags) {
        setNz(res);
        c_ = r >> 32;
        v_ = ((a ^ b) & (a ^ res)) >> 31;
    }
    return res;
}

void Arm7::multiplyCycles(uint32_t rs, bool signedOperand) {
    int m = 4;
    const uint32_t top24 = rs & 0xFFFFFF00, top16 = rs & 0xFFFF0000, top8 = rs & 0xFF000000;
    if (top24 == 0 || (signedOperand && top24 == 0xFFFFFF00)) m = 1;
    else if (top16 == 0 || (signedOperand && top16 == 0xFFFF0000)) m = 2;
    else if (top8 == 0 || (signedOperand && top8 == 0xFF000000)) m = 3;
    bus_->idle(m);
}

uint32_t Arm7::readWordRotated(uint32_t address, bool seq) {
    return ror(bus_->read32(address & ~3u, seq), (address & 3) * 8);
}

void Arm7::undefined() { exception(Undefined, 0x04, next_); }

// ---- ARM ----

void Arm7::executeArm(uint32_t op) {
    switch (op >> 25 & 7) {
        case 0:
            if ((op & 0x0FFFFFF0) == 0x012FFF10) {  // BX
                const uint32_t v = r_[op & 15];
                t_ = v & 1;
                writePc(v);
            } else if ((op & 0x90) == 0x90) {
                if ((op & 0x60) == 0) {
                    if (op & 0x01000000) swap(op);
                    else if (op & 0x00800000) multiplyLong(op);
                    else multiply(op);
                } else {
                    halfwordTransfer(op);
                }
            } else if ((op & 0x01900000) == 0x01000000) {
                psrTransfer(op);
            } else {
                dataProcessing(op);
            }
            break;
        case 1:
            if ((op & 0x01900000) == 0x01000000) {
                if (op & 0x00200000) psrTransfer(op);
                else undefined();
            } else {
                dataProcessing(op);
            }
            break;
        case 2: singleTransfer(op); break;
        case 3:
            if (op & 0x10) undefined();
            else singleTransfer(op);
            break;
        case 4: blockTransfer(op); break;
        case 5: {
            const int32_t offset = static_cast<int32_t>(op << 8) >> 6;
            if (op & 0x01000000) r_[14] = next_;
            writePc(r_[15] + static_cast<uint32_t>(offset));
            break;
        }
        case 6: undefined(); break;
        default:
            if (op & 0x01000000) {
                if (!bus_->softwareInterrupt(static_cast<uint8_t>(op >> 16))) exception(Supervisor, 0x08, next_);
            } else {
                undefined();
            }
            break;
    }
}

void Arm7::dataProcessing(uint32_t op) {
    const uint32_t opcode = op >> 21 & 15;
    const bool s = op & (1u << 20);
    const int rn = op >> 16 & 15, rd = op >> 12 & 15;
    bool carry = c_;
    uint32_t op2, a;
    if (op & (1u << 25)) {
        const uint32_t rot = (op >> 8 & 15) * 2;
        op2 = ror(op & 0xFF, rot);
        if (rot) carry = op2 >> 31;
        a = r_[rn];
    } else if (op & 0x10) {
        // A shift by a register: one more cycle, and r15 reads 12 ahead.
        r_[15] += 4;
        const uint32_t amount = r_[op >> 8 & 15] & 0xFF;
        op2 = shiftReg(op >> 5 & 3, r_[op & 15], amount, carry);
        a = r_[rn];
        r_[15] -= 4;
        bus_->idle(1);
    } else {
        op2 = shiftImm(op >> 5 & 3, r_[op & 15], op >> 7 & 31, carry);
        a = r_[rn];
    }
    uint32_t res = 0;
    bool write = true;
    switch (opcode) {
        case 0: res = a & op2; break;
        case 1: res = a ^ op2; break;
        case 2: res = sub(a, op2, s); break;
        case 3: res = sub(op2, a, s); break;
        case 4: res = add(a, op2, s); break;
        case 5: res = add(a, op2, s, c_); break;
        case 6: res = sub(a, op2, s, c_); break;
        case 7: res = sub(op2, a, s, c_); break;
        case 8: res = a & op2, write = false; break;
        case 9: res = a ^ op2, write = false; break;
        case 10: res = sub(a, op2, true), write = false; break;
        case 11: res = add(a, op2, true), write = false; break;
        case 12: res = a | op2; break;
        case 13: res = op2; break;
        case 14: res = a & ~op2; break;
        default: res = ~op2; break;
    }
    const bool isLogical = opcode <= 1 || (opcode >= 8 && opcode <= 9) || opcode >= 12;
    if (s && isLogical) {
        setNz(res);
        c_ = carry;
    }
    if (rd == 15) {
        if (s) {
            if (bankOf(mode_) != 0) setCpsr(spsr_);
        }
        if (write) writePc(res);
    } else if (write) {
        r_[rd] = res;
    }
}

void Arm7::multiply(uint32_t op) {
    const int rd = op >> 16 & 15, rn = op >> 12 & 15, rs = op >> 8 & 15, rm = op & 15;
    const bool accumulate = op & (1u << 21);
    uint32_t res = r_[rm] * r_[rs];
    multiplyCycles(r_[rs], true);
    if (accumulate) {
        res += r_[rn];
        bus_->idle(1);
    }
    if (op & (1u << 20)) {
        setNz(res);
        c_ = multiplyCarry(MultiplyKind::Short, r_[rm], r_[rs], accumulate ? r_[rn] : 0);
    }
    r_[rd] = res;
    seqFetch_ = false;
}

void Arm7::multiplyLong(uint32_t op) {
    const int hi = op >> 16 & 15, lo = op >> 12 & 15, rs = op >> 8 & 15, rm = op & 15;
    const bool isSigned = op & (1u << 22);
    uint64_t res = isSigned ? static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(r_[rm])) *
                                                    static_cast<int32_t>(r_[rs]))
                            : static_cast<uint64_t>(r_[rm]) * r_[rs];
    multiplyCycles(r_[rs], isSigned);
    bus_->idle(1);
    const uint64_t acc = (op & (1u << 21)) ? static_cast<uint64_t>(r_[hi]) << 32 | r_[lo] : 0;
    if (op & (1u << 21)) {
        res += acc;
        bus_->idle(1);
    }
    if (op & (1u << 20)) {
        n_ = res >> 63;
        z_ = res == 0;
        c_ = multiplyCarry(isSigned ? MultiplyKind::LongSigned : MultiplyKind::LongUnsigned, r_[rm], r_[rs], acc);
    }
    r_[lo] = static_cast<uint32_t>(res);
    r_[hi] = static_cast<uint32_t>(res >> 32);
    seqFetch_ = false;
}

void Arm7::swap(uint32_t op) {
    const int rn = op >> 16 & 15, rd = op >> 12 & 15, rm = op & 15;
    const uint32_t address = r_[rn];
    if (op & (1u << 22)) {
        const uint8_t v = bus_->read8(address, false);
        bus_->write8(address, static_cast<uint8_t>(r_[rm]), false);
        r_[rd] = v;
    } else {
        const uint32_t v = readWordRotated(address, false);
        bus_->write32(address, r_[rm], false);
        r_[rd] = v;
    }
    bus_->idle(1);
    seqFetch_ = false;
}

void Arm7::halfwordTransfer(uint32_t op) {
    const bool pre = op & (1u << 24), up = op & (1u << 23), load = op & (1u << 20);
    const bool writeback = !pre || (op & (1u << 21));
    const int rn = op >> 16 & 15, rd = op >> 12 & 15;
    const uint32_t offset = (op & (1u << 22)) ? ((op >> 4 & 0xF0) | (op & 0xF)) : r_[op & 15];
    const uint32_t base = r_[rn];
    const uint32_t moved = up ? base + offset : base - offset;
    const uint32_t address = pre ? moved : base;
    const uint32_t sh = op >> 5 & 3;
    seqFetch_ = false;
    if (load) {
        uint32_t v;
        if (sh == 1) {
            v = ror(bus_->read16(address & ~1u, false), (address & 1) * 8);
        } else if (sh == 2 || (address & 1)) {
            v = static_cast<uint32_t>(static_cast<int8_t>(bus_->read8(address, false)));
        } else {
            v = static_cast<uint32_t>(static_cast<int16_t>(bus_->read16(address, false)));
        }
        if (writeback) r_[rn] = moved;
        bus_->idle(1);
        if (rd == 15) writePc(v);
        else r_[rd] = v;
    } else {
        if (sh == 1) bus_->write16(address, static_cast<uint16_t>(r_[rd] + (rd == 15 ? 4 : 0)), false);
        if (writeback) r_[rn] = moved;
    }
}

void Arm7::singleTransfer(uint32_t op) {
    const bool pre = op & (1u << 24), up = op & (1u << 23), byte = op & (1u << 22), load = op & (1u << 20);
    const bool writeback = !pre || (op & (1u << 21));
    const int rn = op >> 16 & 15, rd = op >> 12 & 15;
    uint32_t offset;
    if (op & (1u << 25)) {
        bool carry = c_;
        offset = shiftImm(op >> 5 & 3, r_[op & 15], op >> 7 & 31, carry);
    } else {
        offset = op & 0xFFF;
    }
    const uint32_t base = r_[rn];
    const uint32_t moved = up ? base + offset : base - offset;
    const uint32_t address = pre ? moved : base;
    seqFetch_ = false;
    if (load) {
        const uint32_t v = byte ? bus_->read8(address, false) : readWordRotated(address, false);
        if (writeback) r_[rn] = moved;
        bus_->idle(1);
        if (rd == 15) writePc(v);
        else r_[rd] = v;
    } else {
        const uint32_t v = r_[rd] + (rd == 15 ? 4 : 0);
        if (byte) bus_->write8(address, static_cast<uint8_t>(v), false);
        else bus_->write32(address, v, false);
        if (writeback) r_[rn] = moved;
    }
}

void Arm7::blockTransfer(uint32_t op) {
    const bool pre = op & (1u << 24), up = op & (1u << 23), s = op & (1u << 22), writeback = op & (1u << 21),
               load = op & (1u << 20);
    const int rn = op >> 16 & 15;
    const uint32_t list = op & 0xFFFF;
    const int count = popcount16(list);
    const uint32_t base = r_[rn];
    const uint32_t size = count ? static_cast<uint32_t>(count) * 4 : 0x40;
    uint32_t address = up ? (pre ? base + 4 : base) : (pre ? base - size : base - size + 4);
    const uint32_t newBase = up ? base + size : base - size;
    seqFetch_ = false;
    if (list == 0) {
        if (load) {
            const uint32_t v = bus_->read32(address & ~3u, false);
            if (writeback) r_[rn] = newBase;
            writePc(v);
        } else {
            bus_->write32(address & ~3u, r_[15] + 4, false);
            if (writeback) r_[rn] = newBase;
        }
        return;
    }
    // S: the user mode's registers, unless it is a load with r15 (which restores the CPSR).
    const bool userBank = s && !(load && (list & 0x8000)) && bankOf(mode_) != 0;
    const uint32_t savedMode = mode_;
    if (userBank) switchMode(User);
    bool seq = false;
    if (load) {
        if (writeback) r_[rn] = newBase;
        for (int i = 0; i < 16; ++i) {
            if (!(list & (1u << i))) continue;
            const uint32_t v = bus_->read32(address & ~3u, seq);
            seq = true;
            address += 4;
            if (i == 15) {
                if (s && bankOf(mode_) != 0) setCpsr(spsr_);
                writePc(v);
            } else {
                r_[i] = v;
            }
        }
        bus_->idle(1);
    } else {
        const int first = lowestBit(list);
        for (int i = 0; i < 16; ++i) {
            if (!(list & (1u << i))) continue;
            uint32_t v = r_[i];
            if (i == 15) v += 4;
            if (i == rn && i != first && writeback) v = newBase;
            bus_->write32(address & ~3u, v, seq);
            seq = true;
            address += 4;
        }
        if (writeback) r_[rn] = newBase;
    }
    if (userBank) switchMode(savedMode);
}

void Arm7::psrTransfer(uint32_t op) {
    const bool spsr = op & (1u << 22);
    if (!(op & (1u << 21))) {  // MRS
        r_[op >> 12 & 15] = spsr ? (bankOf(mode_) ? spsr_ : cpsr()) : cpsr();
        return;
    }
    uint32_t v;
    if (op & (1u << 25)) v = ror(op & 0xFF, (op >> 8 & 15) * 2);
    else v = r_[op & 15];
    uint32_t mask = 0;
    if (op & (1u << 19)) mask |= 0xFF000000;
    if (op & (1u << 18)) mask |= 0x00FF0000;
    if (op & (1u << 17)) mask |= 0x0000FF00;
    if (op & (1u << 16)) mask |= 0x000000FF;
    if (spsr) {
        if (bankOf(mode_)) spsr_ = (spsr_ & ~mask) | (v & mask);
        return;
    }
    if (mode_ == User) mask &= 0xFF000000;
    const uint32_t old = cpsr();
    uint32_t nv = (old & ~mask) | (v & mask);
    nv = (nv & ~0x20u) | (old & 0x20u);  // the T bit stays
    setCpsr(nv);
}

// ---- Thumb ----

void Arm7::executeThumb(uint16_t op) {
    switch (op >> 13) {
        case 0: {
            const int rs = op >> 3 & 7, rd = op & 7;
            if ((op >> 11) == 3) {
                const uint32_t v = (op & 0x400) ? (op >> 6 & 7) : r_[op >> 6 & 7];
                r_[rd] = (op & 0x200) ? sub(r_[rs], v, true) : add(r_[rs], v, true);
            } else {
                bool carry = c_;
                const uint32_t res = shiftImm(op >> 11 & 3, r_[rs], op >> 6 & 31, carry);
                r_[rd] = res;
                setNz(res);
                c_ = carry;
            }
            break;
        }
        case 1: {
            const int rd = op >> 8 & 7;
            const uint32_t imm = op & 0xFF;
            switch (op >> 11 & 3) {
                case 0: r_[rd] = imm, setNz(imm); break;
                case 1: sub(r_[rd], imm, true); break;
                case 2: r_[rd] = add(r_[rd], imm, true); break;
                default: r_[rd] = sub(r_[rd], imm, true); break;
            }
            break;
        }
        case 2:
            if ((op >> 10) == 0x10) {
                const int rs = op >> 3 & 7, rd = op & 7;
                const uint32_t a = r_[rd], b = r_[rs];
                bool carry = c_;
                uint32_t res = 0;
                switch (op >> 6 & 15) {
                    case 0: r_[rd] = res = a & b, setNz(res); break;
                    case 1: r_[rd] = res = a ^ b, setNz(res); break;
                    case 2:
                    case 3:
                    case 4:
                    case 7: {
                        static constexpr uint32_t kType[8] = {0, 0, 0, 1, 2, 0, 0, 3};
                        res = shiftReg(kType[op >> 6 & 7], a, b & 0xFF, carry);
                        r_[rd] = res;
                        setNz(res);
                        c_ = carry;
                        bus_->idle(1);
                        seqFetch_ = false;
                        break;
                    }
                    case 5: r_[rd] = add(a, b, true, c_); break;
                    case 6: r_[rd] = sub(a, b, true, c_); break;
                    case 8: setNz(a & b); break;
                    case 9: r_[rd] = sub(0, b, true); break;
                    case 10: sub(a, b, true); break;
                    case 11: add(a, b, true); break;
                    case 12: r_[rd] = res = a | b, setNz(res); break;
                    case 13:
                        multiplyCycles(a, true);
                        r_[rd] = res = a * b;
                        setNz(res);
                        c_ = multiplyCarry(MultiplyKind::Short, b, a, 0);
                        seqFetch_ = false;
                        break;
                    case 14: r_[rd] = res = a & ~b, setNz(res); break;
                    default: r_[rd] = res = ~b, setNz(res); break;
                }
            } else if ((op >> 10) == 0x11) {
                const int rd = (op & 7) | (op >> 4 & 8), rs = op >> 3 & 15;
                switch (op >> 8 & 3) {
                    case 0: {
                        const uint32_t res = r_[rd] + r_[rs];
                        if (rd == 15) writePc(res);
                        else r_[rd] = res;
                        break;
                    }
                    case 1: sub(r_[rd], r_[rs], true); break;
                    case 2:
                        if (rd == 15) writePc(r_[rs]);
                        else r_[rd] = r_[rs];
                        break;
                    default: {
                        const uint32_t v = r_[rs];
                        t_ = v & 1;
                        writePc(v);
                        break;
                    }
                }
            } else if ((op >> 11) == 9) {
                const uint32_t address = (r_[15] & ~2u) + (op & 0xFF) * 4u;
                r_[op >> 8 & 7] = bus_->read32(address, false);
                bus_->idle(1);
                seqFetch_ = false;
            } else {
                const int ro = op >> 6 & 7, rb = op >> 3 & 7, rd = op & 7;
                const uint32_t address = r_[rb] + r_[ro];
                seqFetch_ = false;
                if (!(op & 0x200)) {
                    switch (op >> 10 & 3) {
                        case 0: bus_->write32(address, r_[rd], false); break;
                        case 1: bus_->write8(address, static_cast<uint8_t>(r_[rd]), false); break;
                        case 2: r_[rd] = readWordRotated(address, false), bus_->idle(1); break;
                        default: r_[rd] = bus_->read8(address, false), bus_->idle(1); break;
                    }
                } else {
                    switch (op >> 10 & 3) {
                        case 0: bus_->write16(address, static_cast<uint16_t>(r_[rd]), false); break;
                        case 1:
                            r_[rd] = static_cast<uint32_t>(static_cast<int8_t>(bus_->read8(address, false)));
                            bus_->idle(1);
                            break;
                        case 2:
                            r_[rd] = ror(bus_->read16(address & ~1u, false), (address & 1) * 8);
                            bus_->idle(1);
                            break;
                        default:
                            r_[rd] = (address & 1) ? static_cast<uint32_t>(static_cast<int8_t>(bus_->read8(address, false)))
                                                   : static_cast<uint32_t>(static_cast<int16_t>(bus_->read16(address, false)));
                            bus_->idle(1);
                            break;
                    }
                }
            }
            break;
        case 3: {
            const int rb = op >> 3 & 7, rd = op & 7;
            const uint32_t imm = op >> 6 & 31;
            const bool byte = op & 0x1000, load = op & 0x800;
            const uint32_t address = r_[rb] + (byte ? imm : imm * 4);
            seqFetch_ = false;
            if (load) {
                r_[rd] = byte ? bus_->read8(address, false) : readWordRotated(address, false);
                bus_->idle(1);
            } else if (byte) {
                bus_->write8(address, static_cast<uint8_t>(r_[rd]), false);
            } else {
                bus_->write32(address, r_[rd], false);
            }
            break;
        }
        case 4: {
            seqFetch_ = false;
            if (!(op & 0x1000)) {
                const int rb = op >> 3 & 7, rd = op & 7;
                const uint32_t address = r_[rb] + (op >> 6 & 31) * 2u;
                if (op & 0x800) {
                    r_[rd] = ror(bus_->read16(address & ~1u, false), (address & 1) * 8);
                    bus_->idle(1);
                } else {
                    bus_->write16(address, static_cast<uint16_t>(r_[rd]), false);
                }
            } else {
                const int rd = op >> 8 & 7;
                const uint32_t address = r_[13] + (op & 0xFF) * 4u;
                if (op & 0x800) {
                    r_[rd] = readWordRotated(address, false);
                    bus_->idle(1);
                } else {
                    bus_->write32(address, r_[rd], false);
                }
            }
            break;
        }
        case 5:
            if (!(op & 0x1000)) {
                const uint32_t base = (op & 0x800) ? r_[13] : (r_[15] & ~2u);
                r_[op >> 8 & 7] = base + (op & 0xFF) * 4u;
            } else if ((op & 0x0F00) == 0x0000) {
                const uint32_t offset = (op & 0x7F) * 4u;
                r_[13] = (op & 0x80) ? r_[13] - offset : r_[13] + offset;
            } else if ((op & 0x0600) == 0x0400) {
                const bool load = op & 0x800, extra = op & 0x100;
                const uint32_t list = op & 0xFF;
                seqFetch_ = false;
                bool seq = false;
                if (!load) {
                    const int count = popcount16(list) + (extra ? 1 : 0);
                    uint32_t address = r_[13] - static_cast<uint32_t>(count) * 4;
                    if (count == 0) {
                        r_[13] -= 0x40;
                        bus_->write32(r_[13] & ~3u, r_[15] + 2, false);
                        break;
                    }
                    r_[13] = address;
                    for (int i = 0; i < 8; ++i)
                        if (list & (1u << i)) bus_->write32(address & ~3u, r_[i], seq), seq = true, address += 4;
                    if (extra) bus_->write32(address & ~3u, r_[14], seq);
                } else {
                    uint32_t address = r_[13];
                    if (list == 0 && !extra) {
                        writePc(bus_->read32(address & ~3u, false));
                        r_[13] += 0x40;
                        break;
                    }
                    for (int i = 0; i < 8; ++i)
                        if (list & (1u << i)) r_[i] = bus_->read32(address & ~3u, seq), seq = true, address += 4;
                    if (extra) {
                        writePc(bus_->read32(address & ~3u, seq));
                        address += 4;
                    }
                    r_[13] = address;
                    bus_->idle(1);
                }
            } else {
                undefined();
            }
            break;
        case 6:
            if (!(op & 0x1000)) {
                const int rb = op >> 8 & 7;
                const uint32_t list = op & 0xFF;
                uint32_t address = r_[rb];
                seqFetch_ = false;
                if (list == 0) {
                    if (op & 0x800) writePc(bus_->read32(address & ~3u, false));
                    else bus_->write32(address & ~3u, r_[15] + 2, false);
                    r_[rb] += 0x40;
                    break;
                }
                const uint32_t newBase = address + static_cast<uint32_t>(popcount16(list)) * 4;
                bool seq = false;
                if (op & 0x800) {
                    r_[rb] = newBase;
                    for (int i = 0; i < 8; ++i)
                        if (list & (1u << i)) r_[i] = bus_->read32(address & ~3u, seq), seq = true, address += 4;
                    bus_->idle(1);
                } else {
                    const int first = lowestBit(list);
                    for (int i = 0; i < 8; ++i) {
                        if (!(list & (1u << i))) continue;
                        bus_->write32(address & ~3u, (i == rb && i != first) ? newBase : r_[i], seq);
                        seq = true;
                        address += 4;
                    }
                    r_[rb] = newBase;
                }
            } else {
                const uint32_t cond = op >> 8 & 15;
                if (cond == 15) {
                    if (!bus_->softwareInterrupt(static_cast<uint8_t>(op))) exception(Supervisor, 0x08, next_);
                } else if (cond == 14) {
                    undefined();
                } else if (condition(cond)) {
                    writePc(r_[15] + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op & 0xFF)) * 2));
                }
            }
            break;
        default:
            switch (op >> 11 & 3) {
                case 0: writePc(r_[15] + static_cast<uint32_t>(static_cast<int32_t>(static_cast<uint32_t>(op) << 21) >> 20)); break;
                case 1: undefined(); break;
                case 2: r_[14] = r_[15] + static_cast<uint32_t>(static_cast<int32_t>(static_cast<uint32_t>(op) << 21) >> 9); break;
                default: {
                    const uint32_t ret = next_ | 1;
                    writePc(r_[14] + (op & 0x7FFu) * 2);
                    r_[14] = ret;
                    break;
                }
            }
            break;
    }
}

}  // namespace plumnin::gba
