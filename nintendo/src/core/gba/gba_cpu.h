#pragma once

#include <cstdint>

#include "core/state_io.h"

namespace plumnin::gba {

// What the processor reaches: the console's memory, which counts the cycles each access
// takes (`seq`: the access follows the last one, which is cheaper on the cartridge).
class Bus {
public:
    virtual ~Bus() = default;
    virtual uint32_t read32(uint32_t address, bool seq) = 0;
    virtual uint16_t read16(uint32_t address, bool seq) = 0;
    virtual uint8_t read8(uint32_t address, bool seq) = 0;
    virtual void write32(uint32_t address, uint32_t value, bool seq) = 0;
    virtual void write16(uint32_t address, uint16_t value, bool seq) = 0;
    virtual void write8(uint32_t address, uint8_t value, bool seq) = 0;
    // The instructions, read as the processor fetches them.
    virtual uint32_t fetch32(uint32_t address, bool seq) = 0;
    virtual uint16_t fetch16(uint32_t address, bool seq) = 0;
    // Cycles the processor spends inside itself (a multiply, a shift by a register).
    virtual void idle(int cycles) = 0;
    // A software interrupt, for the console to serve it itself when it has no BIOS
    // (true: served, the processor goes on after the instruction).
    virtual bool softwareInterrupt(uint8_t number) = 0;
};

// The ARM7TDMI: the 32-bit ARM instructions and the 16-bit Thumb ones, with its seven
// modes and their banked registers.
class Arm7 {
public:
    enum Mode : uint32_t { User = 0x10, Fiq = 0x11, Irq = 0x12, Supervisor = 0x13, Abort = 0x17, Undefined = 0x1B, System = 0x1F };

    void setBus(Bus* bus) { bus_ = bus; }
    // As the BIOS starts, at 0 in Supervisor mode with interrupts off.
    void reset();
    // As the BIOS leaves it before jumping to the cartridge (when there is no BIOS).
    void skipBios(uint32_t entry);

    // One instruction, or the interrupt taken if `irq` is raised and not masked.
    void step(bool irq);
    // Takes the IRQ exception now (the interrupt line is checked by step()).
    void takeIrq();

    uint32_t reg(int i) const { return r_[i]; }
    void setReg(int i, uint32_t v) { r_[i] = v; }
    uint32_t cpsr() const;
    void setCpsr(uint32_t v);
    bool thumb() const { return t_; }
    // The address of the instruction to run next.
    uint32_t pc() const { return next_; }
    void jump(uint32_t address, bool thumb);
    // Runs the instruction being run again next (a BIOS call answered by the console that
    // has to wait for an interrupt).
    void repeat() {
        next_ = current_;
        refill_ = true;
    }
    // For the processor's tests (gba-single-step): the current mode's SPSR, and the
    // pipeline as the test gives it (r15 as the instruction sees it, the instruction to run
    // and the one after it, fetched; `seq`: the next fetch is sequential).
    uint32_t spsr() const { return spsr_; }
    void setSpsr(uint32_t v) { spsr_ = v; }
    void setPipeline(uint32_t r15, uint32_t first, uint32_t second, bool seq) {
        current_ = next_ = r15 - (t_ ? 4 : 8);
        r_[15] = r15;
        pipe_[0] = first;
        pipe_[1] = second;
        refill_ = false;
        seqFetch_ = seq;
    }
    // Fetches again after a branch now rather than at the next instruction.
    void fillPipeline() {
        if (refill_) refill();
    }
    uint32_t pipeline(int i) const { return pipe_[i]; }
    // The last instruction fetched, which an unmapped or protected read gives back.
    uint32_t openBus() const { return lastFetch_; }
    // The address of the instruction being run (or the last one).
    uint32_t current() const { return current_; }

    template <class Ar>
    void state(Ar& ar) {
        uint32_t c = cpsr();
        ar(r_, c, spsr_, bankR13_, bankR14_, bankSpsr_, fiqR8_, usrR8_, next_, current_, lastFetch_, pipe_, refill_);
        if constexpr (Ar::kLoading) setCpsrRaw(c);
    }

private:
    // The bank of a mode: 0 user/system, 1 FIQ, 2 IRQ, 3 supervisor, 4 abort, 5 undefined.
    static int bankOf(uint32_t mode);
    void switchMode(uint32_t mode);
    void setCpsrRaw(uint32_t v);
    void exception(uint32_t mode, uint32_t vector, uint32_t returnAddress);
    bool condition(uint32_t cond) const;

    void executeArm(uint32_t op);
    void executeThumb(uint16_t op);
    void dataProcessing(uint32_t op);
    void multiply(uint32_t op);
    void multiplyLong(uint32_t op);
    void swap(uint32_t op);
    void halfwordTransfer(uint32_t op);
    void singleTransfer(uint32_t op);
    void blockTransfer(uint32_t op);
    void psrTransfer(uint32_t op);
    void undefined();
    void refill();

    uint32_t shiftImm(uint32_t type, uint32_t value, uint32_t amount, bool& carry) const;
    uint32_t shiftReg(uint32_t type, uint32_t value, uint32_t amount, bool& carry) const;
    uint32_t add(uint32_t a, uint32_t b, bool setFlags, uint32_t carryIn = 0);
    uint32_t sub(uint32_t a, uint32_t b, bool setFlags, uint32_t carryIn = 1);
    void setNz(uint32_t v) {
        n_ = v >> 31;
        z_ = v == 0;
    }
    void multiplyCycles(uint32_t rs, bool signedOperand);
    // The register as an operand (r15 reads ahead of the instruction).
    uint32_t operand(int i) const { return r_[i]; }
    void writePc(uint32_t v);
    uint32_t readWordRotated(uint32_t address, bool seq);

    Bus* bus_ = nullptr;
    uint32_t r_[16] = {};
    bool n_ = false, z_ = false, c_ = false, v_ = false, i_ = true, f_ = true, t_ = false;
    uint32_t mode_ = Supervisor;
    uint32_t spsr_ = 0;
    // The banked registers of each bank (bankOf), and r8-r12 of FIQ and of the rest.
    uint32_t bankR13_[6] = {}, bankR14_[6] = {}, bankSpsr_[6] = {};
    uint32_t fiqR8_[5] = {}, usrR8_[5] = {};
    uint32_t next_ = 0;     // the instruction to run next
    uint32_t current_ = 0;  // the one being run
    uint32_t lastFetch_ = 0;
    bool branched_ = false;
    bool seqFetch_ = false;
    // The two instructions fetched ahead of the one running; refill_: to be fetched again.
    uint32_t pipe_[2] = {};
    bool refill_ = true;
};

}  // namespace plumnin::gba
