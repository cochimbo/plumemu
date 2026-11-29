// The Toshiba TLCS-900/H, the Neo Geo Pocket's processor: four banks of four 32-bit
// registers (XWA, XBC, XDE, XHL) and XIX, XIY, XIZ, XSP, a 24-bit address space, byte,
// word and long operations, and the control registers of its four micro DMA channels.
// The instruction set and its flags follow Toshiba's manual and ares (by Near and the
// ares team, ISC licence), which was read to check the corners the manual leaves open.
// The interrupt controller, the timers and the micro DMA's triggers are the machine's
// (ngpocket.cpp): they call interrupt() and the dma*() registers here.
#pragma once

#include <cstdint>

namespace plumngp {

class Tlcs900hBus {
public:
    virtual ~Tlcs900hBus() = default;
    virtual uint8_t read8(uint32_t address) = 0;
    virtual void write8(uint32_t address, uint8_t value) = 0;
    // Clocks a data access to `address` takes (the cartridge's are slower).
    virtual int accessClocks(uint32_t /*address*/) { return 2; }
    // An opcode the 900/H does not have (0x1F): true if the machine took it, as the
    // simulated BIOS does to run its routines. Otherwise it is a software interrupt.
    virtual bool trap(uint8_t /*opcode*/) { return false; }
};

class Tlcs900h {
public:
    explicit Tlcs900h(Tlcs900hBus& bus) : bus_(bus) { reset(); }

    // The registers as the chip starts them: XSP 0x100, interrupts masked (IFF 7).
    void reset();
    // Runs one instruction; returns the clocks (of the 6.144 MHz clock) it took.
    int step();
    // Takes an interrupt: PC and SR pushed, PC from the vector table at 0xFFFF00 +
    // `vector`, the mask raised over `level` (to 7 at most) and INTNEST counted.
    void interrupt(uint8_t vector, int level);

    // The registers.
    uint32_t bank[4][4] = {};  // [bank][XWA, XBC, XDE, XHL]
    uint32_t xix = 0, xiy = 0, xiz = 0, xsp = 0;
    uint32_t pc = 0;
    bool sf = false, zf = false, hf = false, vf = false, nf = false, cf = false;
    bool sa = false, za = false, ha = false, va = false, na = false, ca = false;  // F'
    uint8_t rfp = 0;  // register bank in use
    uint8_t iff = 7;  // interrupt mask: levels below it wait
    bool halted = false;
    // The control registers, as LDC sees them: DMAS0-3 (0x00), DMAD0-3 (0x10), DMAC0-3
    // and DMAM0-3 (0x20 + 4n and 0x22 + 4n), INTNEST (0x3C). Little-endian.
    uint8_t cr[0x40] = {};

    uint8_t flags() const;
    void setFlags(uint8_t f);
    uint16_t sr() const;
    void setSr(uint16_t v);

    // The registers by the 8-bit codes the instructions use (0xE0 is the bank's A...).
    uint32_t reg32(uint8_t id) const;
    void setReg32(uint8_t id, uint32_t v);
    uint16_t reg16(uint8_t id) const;
    void setReg16(uint8_t id, uint16_t v);
    uint8_t reg8(uint8_t id) const;
    void setReg8(uint8_t id, uint8_t v);

    uint32_t dmaSource(int ch) const { return crRead32(ch * 4); }
    uint32_t dmaTarget(int ch) const { return crRead32(0x10 + ch * 4); }
    uint16_t dmaCount(int ch) const { return static_cast<uint16_t>(cr[0x20 + ch * 4] | cr[0x21 + ch * 4] << 8); }
    uint8_t dmaMode(int ch) const { return cr[0x22 + ch * 4]; }
    void setDmaSource(int ch, uint32_t v) { crWrite32(ch * 4, v); }
    void setDmaTarget(int ch, uint32_t v) { crWrite32(0x10 + ch * 4, v); }
    void setDmaCount(int ch, uint16_t v) {
        cr[0x20 + ch * 4] = static_cast<uint8_t>(v);
        cr[0x21 + ch * 4] = static_cast<uint8_t>(v >> 8);
    }

    // The bus, for the machine's micro DMA.
    uint8_t read8(uint32_t a) { return bus_.read8(a & 0xFFFFFF); }
    uint16_t read16(uint32_t a) { return static_cast<uint16_t>(read8(a) | read8(a + 1) << 8); }
    uint32_t read32(uint32_t a) { return read16(a) | static_cast<uint32_t>(read16(a + 2)) << 16; }
    void write8(uint32_t a, uint8_t v) { bus_.write8(a & 0xFFFFFF, v); }
    void write16(uint32_t a, uint16_t v) {
        write8(a, static_cast<uint8_t>(v));
        write8(a + 1, static_cast<uint8_t>(v >> 8));
    }
    void write32(uint32_t a, uint32_t v) {
        write16(a, static_cast<uint16_t>(v));
        write16(a + 2, static_cast<uint16_t>(v >> 16));
    }

    template <class Ar>
    void state(Ar& ar) {
        for (auto& b : bank) ar(b[0], b[1], b[2], b[3]);
        ar(xix, xiy, xiz, xsp, pc, sf, zf, hf, vf, nf, cf, sa, za, ha, va, na, ca, rfp, iff, halted);
        for (uint8_t& c : cr) ar(c);
    }

    // An operand: a register (by its code), a memory address or a constant.
    enum class Kind : uint8_t { Reg, Mem, Imm, Cr };
    struct Opd {
        Kind kind;
        uint32_t v;
    };

private:
    uint32_t* regSlot(uint8_t id);
    const uint32_t* regSlot(uint8_t id) const;
    uint32_t crRead32(int at) const {
        return static_cast<uint32_t>(cr[at]) | cr[at + 1] << 8 | cr[at + 2] << 16 | static_cast<uint32_t>(cr[at + 3]) << 24;
    }
    void crWrite32(int at, uint32_t v) {
        for (int i = 0; i < 4; ++i) cr[at + i] = static_cast<uint8_t>(v >> (i * 8));
    }

    uint8_t fetch8() { return read8(pc++); }
    uint16_t fetch16() {
        const uint16_t lo = fetch8();
        return static_cast<uint16_t>(lo | fetch8() << 8);
    }
    uint32_t fetch24() {
        const uint32_t lo = fetch16();
        return lo | static_cast<uint32_t>(fetch8()) << 16;
    }
    uint32_t fetch32() {
        const uint32_t lo = fetch16();
        return lo | static_cast<uint32_t>(fetch16()) << 16;
    }
    template <class T>
    T fetchImm();

    template <class T>
    T get(Opd o);
    template <class T>
    void put(Opd o, T v);
    template <class T>
    void push(T v);
    template <class T>
    T pop();

    bool condition(int code) const;
    void undefinedOp();
    void swi(int n);
    void jump(uint32_t a) { pc = a & 0xFFFFFF; }

    template <class T>
    T add(T a, T b, bool carry);
    template <class T>
    T sub(T a, T b, bool carry);
    template <class T>
    T logic(T r, bool h);
    template <class T>
    T incr(T a, T b);
    template <class T>
    T decr(T a, T b);
    template <class T>
    void setSZ(T r);
    template <class T>
    T shifted(T r);

    template <class T>
    void opRegister(Opd r);
    template <class T>
    void opSourceMemory(uint32_t address);
    void opTargetMemory(uint32_t address);

    template <class T>
    void shiftOp(int kind, Opd target, int amount);
    template <class T>
    void mul(Opd target, T source, bool isSigned);
    template <class T>
    void div(Opd target, T source, bool isSigned);
    template <class T>
    void blockLoad(int dir, bool repeat, bool ix);
    template <class T>
    void blockCompare(int dir, bool repeat, int reg);
    void bitCarry(int op, Opd source, int size, int bit);

    Tlcs900hBus& bus_;
    uint8_t op_ = 0;  // the first byte of the instruction
    int clocks_ = 0;
    int memAccess_ = 0;
};

}  // namespace plumngp
