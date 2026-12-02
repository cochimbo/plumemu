// NEC's V810, the Virtual Boy's processor: 32 registers of 32 bits, the system registers,
// the floating point of single precision and the Virtual Boy's own instructions (XB, XH,
// REV, MPYHW), the bit-string instructions, interrupts of 16 levels and the exceptions.
// One instruction a step(), with the cycles it takes, about as the real one does.
#pragma once

#include <cstdint>

namespace plumvb {

// What the processor reads and writes: the console's bus, 27 bits of address.
class V810Bus {
public:
    virtual ~V810Bus() = default;
    virtual uint8_t read8(uint32_t address) = 0;
    virtual uint16_t read16(uint32_t address) = 0;
    virtual uint32_t read32(uint32_t address) = 0;
    virtual void write8(uint32_t address, uint8_t value) = 0;
    virtual void write16(uint32_t address, uint16_t value) = 0;
    virtual void write32(uint32_t address, uint32_t value) = 0;
    // Extra cycles an access to that address costs (the cartridge's wait states).
    virtual int waits(uint32_t /*address*/) const { return 0; }
};

class V810 {
public:
    // The PSW's bits.
    static constexpr uint32_t kZ = 1u << 0, kS = 1u << 1, kOV = 1u << 2, kCY = 1u << 3;
    static constexpr uint32_t kFPR = 1u << 4, kFUD = 1u << 5, kFOV = 1u << 6, kFZD = 1u << 7, kFIV = 1u << 8, kFRO = 1u << 9;
    static constexpr uint32_t kID = 1u << 12, kAE = 1u << 13, kEP = 1u << 14, kNP = 1u << 15;
    // The system registers by number (LDSR, STSR).
    enum Sys { EIPC = 0, EIPSW = 1, FEPC = 2, FEPSW = 3, ECR = 4, PSW = 5, PIR = 6, TKCW = 7, CHCW = 24, ADTRE = 25 };

    explicit V810(V810Bus& bus) : bus_(bus) {}

    void reset();
    // Runs one instruction (or takes an interrupt); the cycles it took. Halted, it returns
    // 1 without doing anything until an interrupt comes.
    int step();
    // The interrupt the console asks for now: its level (0-15), -1 for none.
    void setIrq(int level) { irq_ = level; }
    bool halted() const { return halted_; }

    uint32_t reg(int n) const { return r_[n & 31]; }
    void setReg(int n, uint32_t v) {
        if (n & 31) r_[n & 31] = v;
    }
    uint32_t pc() const { return pc_; }
    void setPc(uint32_t pc) { pc_ = pc & ~1u; }
    uint32_t psw() const { return psw_; }
    uint32_t sysReg(int n) const;
    void setSysReg(int n, uint32_t v);

    template <class Ar>
    void state(Ar& ar) {
        ar(r_, pc_, psw_, eipc_, eipsw_, fepc_, fepsw_, ecr_, chcw_, adtre_, halted_, irq_);
    }

private:
    void exception(uint32_t code, uint32_t returnPc);
    bool takeInterrupt();
    bool cond(int c) const;
    void flagsZS(uint32_t v) {
        psw_ = (psw_ & ~(kZ | kS)) | (v ? 0 : kZ) | ((v >> 31) ? kS : 0);
    }
    uint32_t add(uint32_t a, uint32_t b);
    uint32_t sub(uint32_t a, uint32_t b);
    void logic(uint32_t v) {
        psw_ &= ~kOV;
        flagsZS(v);
    }
    void floatFlags(float f);
    int floatOp(int sub, int r1, int r2);
    int bitString(int sub);

    V810Bus& bus_;
    uint32_t r_[32] = {};
    uint32_t pc_ = 0;
    uint32_t psw_ = 0;
    uint32_t eipc_ = 0, eipsw_ = 0, fepc_ = 0, fepsw_ = 0, ecr_ = 0, chcw_ = 0, adtre_ = 0;
    bool halted_ = false;
    int32_t irq_ = -1;
};

}  // namespace plumvb
