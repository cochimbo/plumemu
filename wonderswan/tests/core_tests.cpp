// The WonderSwan core's tests. No game is needed: the processor runs short programs
// written here, on a bus that is 1 MB of plain memory and 256 ports that remember what
// was written to them, and the display draws what the tests put in its RAM and ports.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <memory>

#include "core/state_io.h"
#include "core/video_frame.h"
#include "display.h"
#include "eeprom.h"
#include "songs.h"
#include "sound.h"
#include "v30mz.h"
#include "vgm.h"
#include "wonderswan.h"

using namespace plumws;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

struct FlatBus : V30MZBus {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x100000, 0);
    uint8_t ports[256] = {};
    std::vector<std::pair<uint16_t, uint8_t>> outs;
    uint8_t read(uint32_t address) override { return memory[address & 0xFFFFF]; }
    void write(uint32_t address, uint8_t value) override { memory[address & 0xFFFFF] = value; }
    uint8_t in(uint16_t port) override { return ports[port & 0xFF]; }
    void out(uint16_t port, uint8_t value) override {
        ports[port & 0xFF] = value;
        outs.emplace_back(port, value);
    }
};

// A program at 0000:0100, the stack at 0000:FFFE, DS and ES at 0x2000 (physical 0x20000).
struct Rig {
    FlatBus bus;
    V30MZ cpu{bus};
    explicit Rig(const std::vector<uint8_t>& code) {
        cpu.reset();
        uint32_t at = 0x100;
        for (uint8_t b : code) bus.memory[at++] = b;
        V30MZ::State& s = cpu.state();
        s.seg[V30MZ::CS] = 0;
        s.ip = 0x100;
        s.seg[V30MZ::SS] = 0;
        s.r[V30MZ::SP] = 0xFFFE;
        s.seg[V30MZ::DS] = 0x2000;
        s.seg[V30MZ::ES] = 0x2000;
    }
    V30MZ::State& st() { return cpu.state(); }
    uint16_t r(int n) { return cpu.state().r[n]; }
    bool f(uint16_t flag) { return (cpu.state().flags & flag) != 0; }
    int steps(int n) {
        int cycles = 0;
        for (int i = 0; i < n; ++i) cycles += cpu.step();
        return cycles;
    }
    uint8_t& data(uint16_t off) { return bus.memory[0x20000 + off]; }
};

void testReset() {
    FlatBus bus;
    V30MZ cpu(bus);
    cpu.state().r[V30MZ::AX] = 0x1234;
    cpu.reset();
    check(cpu.state().seg[V30MZ::CS] == 0xFFFF && cpu.state().ip == 0, "reset: CS:IP at FFFF:0000");
    check(cpu.state().flags == V30MZ::kFixedFlags, "reset: the flags cleared (their fixed bits set)");
    // A far jump at FFFF0, as a WonderSwan's boot does.
    bus.memory[0xFFFF0] = 0xEA;
    bus.memory[0xFFFF1] = 0x34;
    bus.memory[0xFFFF2] = 0x12;
    bus.memory[0xFFFF3] = 0x00;
    bus.memory[0xFFFF4] = 0x40;
    const int c = cpu.step();
    check(cpu.state().seg[V30MZ::CS] == 0x4000 && cpu.state().ip == 0x1234, "reset: the first instruction from FFFF0 (JMP far)");
    check(c == 7, "reset: JMP far takes 7 cycles (" + std::to_string(c) + ")");
}

void testMoves() {
    // MOV AX,1234; MOV BL,AH; MOV [0010],AX; MOV CX,[0010]; MOV BYTE [BX+SI+2],77; MOV DH,[BX+SI+2]
    Rig r({0xB8, 0x34, 0x12, 0x88, 0xE3, 0xA3, 0x10, 0x00, 0x8B, 0x0E, 0x10, 0x00, 0xBE, 0x01, 0x00,
           0xC6, 0x40, 0x02, 0x77, 0x8A, 0x70, 0x02});
    r.steps(2);
    check(r.r(V30MZ::AX) == 0x1234 && (r.r(V30MZ::BX) & 0xFF) == 0x12, "MOV: an immediate, and AH to BL");
    r.steps(2);
    check(r.data(0x10) == 0x34 && r.data(0x11) == 0x12 && r.r(V30MZ::CX) == 0x1234, "MOV: to memory in DS and back, little-endian");
    r.steps(3);
    // BX = 0x0012, SI = 1: [BX+SI+2] is DS:0015.
    check(r.data(0x15) == 0x77 && (r.r(V30MZ::DX) >> 8) == 0x77, "MOV: [BX+SI+disp8] both ways");
}

void testAddressing() {
    // MOV BP,0020; MOV AL,[BP+0] (SS); MOV AL,ES:[0030]; LEA DI,[BX+DI+1234]; XCHG AX,CX
    Rig r({0xBD, 0x20, 0x00, 0x8A, 0x46, 0x00, 0x26, 0xA0, 0x30, 0x00, 0x8A, 0xE0, 0xBB, 0x01, 0x00, 0xBF, 0x02, 0x00,
           0x8D, 0xB9, 0x34, 0x12});
    r.bus.memory[0x20] = 0x5A;  // SS = 0
    r.st().seg[V30MZ::ES] = 0x3000;
    r.bus.memory[0x30030] = 0xA5;
    r.steps(2);
    check((r.r(V30MZ::AX) & 0xFF) == 0x5A, "addressing: [BP+disp] is in SS");
    r.steps(2);
    check((r.r(V30MZ::AX) >> 8) == 0xA5, "addressing: an ES: prefix");
    r.steps(3);
    check(r.r(V30MZ::DI) == 0x1237, "LEA: the offset, not what is there");
    // The offset wraps in its segment: a word at FFFF takes its high byte from 0000.
    Rig w({0x8B, 0x1E, 0xFF, 0xFF});
    w.data(0xFFFF) = 0x11;
    w.data(0x0000) = 0x22;
    w.steps(1);
    check(w.r(V30MZ::BX) == 0x2211, "addressing: a word at offset FFFF wraps to 0000");
}

void testArithmetic() {
    // MOV AL,7F; ADD AL,1 -> 80, OF SF AF; ADD AL,80 -> 0, CF ZF OF
    Rig r({0xB0, 0x7F, 0x04, 0x01, 0x04, 0x80, 0xB0, 0x00, 0x2C, 0x01, 0x1C, 0x00});
    r.steps(2);
    check((r.r(V30MZ::AX) & 0xFF) == 0x80 && r.f(V30MZ::OF) && r.f(V30MZ::SF) && r.f(V30MZ::AF) && !r.f(V30MZ::CF),
          "ADD: 7F+1 overflows (OF, SF, AF; no carry)");
    r.steps(1);
    check((r.r(V30MZ::AX) & 0xFF) == 0x00 && r.f(V30MZ::CF) && r.f(V30MZ::ZF) && r.f(V30MZ::OF) && r.f(V30MZ::PF),
          "ADD: 80+80 carries out to 0 (CF, ZF, OF, PF)");
    r.steps(2);
    check((r.r(V30MZ::AX) & 0xFF) == 0xFF && r.f(V30MZ::CF) && !r.f(V30MZ::OF), "SUB: 0-1 borrows (CF)");
    r.steps(1);
    check((r.r(V30MZ::AX) & 0xFF) == 0xFE && !r.f(V30MZ::CF), "SBB: takes the borrow");
    // 16 bits: MOV AX,FFFF; ADD AX,1; ADC DX,0; CMP AX,0 leaves AX
    Rig w({0xB8, 0xFF, 0xFF, 0x05, 0x01, 0x00, 0x83, 0xD2, 0x00, 0x3D, 0x00, 0x00, 0x83, 0xE8, 0x01});
    w.steps(3);
    check(w.r(V30MZ::AX) == 0 && w.r(V30MZ::DX) == 1, "ADD/ADC: a 32-bit add across AX and DX");
    w.steps(1);
    check(w.r(V30MZ::AX) == 0 && w.f(V30MZ::ZF), "CMP: sets the flags, keeps AX");
    w.steps(1);
    check(w.r(V30MZ::AX) == 0xFFFF && w.f(V30MZ::CF) && w.f(V30MZ::SF), "SUB r16, imm8: the byte sign-extended");
    // INC and DEC leave CF.
    Rig i({0xF9, 0xB3, 0xFF, 0xFE, 0xC3, 0x4E});
    i.steps(3);
    check((i.r(V30MZ::BX) & 0xFF) == 0 && i.f(V30MZ::ZF) && i.f(V30MZ::CF), "INC: wraps to 0, CF as it was");
    i.steps(1);
    check(i.r(V30MZ::SI) == 0xFFFF && i.f(V30MZ::SF) && i.f(V30MZ::CF), "DEC r16: to FFFF");
    // The logic instructions clear CF and OF.
    Rig l({0xF9, 0xB0, 0xF0, 0x24, 0x3C, 0x0C, 0x01, 0x34, 0xFF, 0xA8, 0x00});
    l.steps(3);
    check((l.r(V30MZ::AX) & 0xFF) == 0x30 && !l.f(V30MZ::CF) && !l.f(V30MZ::OF) && l.f(V30MZ::PF), "AND: clears CF and OF");
    l.steps(2);
    check((l.r(V30MZ::AX) & 0xFF) == 0xCE && l.f(V30MZ::SF), "OR and XOR");
    l.steps(1);
    check((l.r(V30MZ::AX) & 0xFF) == 0xCE && l.f(V30MZ::ZF), "TEST: the flags only");
}

void testMultiplyDivide() {
    // MOV AL,10; MOV BL,20; MUL BL -> 0200; MOV AX,-3; MOV CX,7; IMUL CX -> -21
    Rig r({0xB0, 0x10, 0xB3, 0x20, 0xF6, 0xE3, 0xB8, 0xFD, 0xFF, 0xB9, 0x07, 0x00, 0xF7, 0xE9});
    r.steps(3);
    check(r.r(V30MZ::AX) == 0x0200 && r.f(V30MZ::CF) && r.f(V30MZ::OF), "MUL r8: AX = AL * r8, CF and OF as AH is not 0");
    r.steps(3);
    check(r.r(V30MZ::AX) == static_cast<uint16_t>(-21) && r.r(V30MZ::DX) == 0xFFFF && !r.f(V30MZ::CF),
          "IMUL r16: DX:AX signed, no CF while it fits in AX");
    // MOV DX,1; MOV AX,0005; MOV BX,0010; DIV BX -> 0x10005/0x10 = 0x1000 r 5
    Rig d({0xBA, 0x01, 0x00, 0xB8, 0x05, 0x00, 0xBB, 0x10, 0x00, 0xF7, 0xF3, 0xB8, 0xF9, 0xFF, 0xB1, 0x02, 0xF6, 0xF9});
    d.steps(4);
    check(d.r(V30MZ::AX) == 0x1000 && d.r(V30MZ::DX) == 5, "DIV r16: DX:AX / r16, the rest in DX");
    d.steps(3);
    // AX = -7, IDIV CL (2): AL = -3, AH = -1.
    check(d.r(V30MZ::AX) == 0xFFFD, "IDIV r8: rounds towards 0, the rest takes the sign (" + std::to_string(d.r(V30MZ::AX)) + ")");
    // Dividing by 0: INT 0, the vector at 0000:0000.
    Rig z({0xB3, 0x00, 0xF6, 0xF3});
    z.bus.memory[0] = 0x00;
    z.bus.memory[1] = 0x05;
    z.bus.memory[2] = 0x00;
    z.bus.memory[3] = 0x00;
    z.steps(2);
    check(z.st().ip == 0x0500 && z.st().seg[V30MZ::CS] == 0 && z.r(V30MZ::SP) == 0xFFF8, "DIV: by 0 takes INT 0");
    // IMUL r16, r/m16, imm8 (80186).
    Rig m({0xBB, 0x06, 0x00, 0x6B, 0xC3, 0xF9});
    m.steps(2);
    check(m.r(V30MZ::AX) == static_cast<uint16_t>(-42), "IMUL r16, r/m16, imm8");
}

void testShifts() {
    // MOV AL,81; SHL AL,1 -> 02 CF OF; SAR AL... MOV AL,82; SAR AL,1 -> C1; ROR AL,1 ; RCL
    Rig r({0xB0, 0x81, 0xD0, 0xE0, 0xB0, 0x82, 0xD0, 0xF8, 0xD0, 0xC8, 0xF8, 0xB0, 0x80, 0xD0, 0xD0, 0xB1, 0x04,
           0xBB, 0x34, 0x12, 0xD3, 0xEB, 0xC1, 0xE3, 0x08});
    r.steps(2);
    check((r.r(V30MZ::AX) & 0xFF) == 0x02 && r.f(V30MZ::CF) && r.f(V30MZ::OF), "SHL: the top bit to CF, OF as the sign changed");
    r.steps(2);
    check((r.r(V30MZ::AX) & 0xFF) == 0xC1 && !r.f(V30MZ::CF) && !r.f(V30MZ::OF), "SAR: keeps the sign");
    r.steps(1);
    check((r.r(V30MZ::AX) & 0xFF) == 0xE0 && r.f(V30MZ::CF), "ROR: the low bit round to the top and CF");
    r.steps(3);
    check((r.r(V30MZ::AX) & 0xFF) == 0x00 && r.f(V30MZ::CF), "RCL: through CF");
    r.steps(3);
    check(r.r(V30MZ::BX) == 0x0123, "SHR r16, CL");
    r.steps(1);
    check(r.r(V30MZ::BX) == 0x2300, "SHL r16, imm8 (80186)");
}

void testBcd() {
    // MOV AL,19; ADD AL,28 -> 41, DAA -> 47; MOV AL,10; SUB AL,1 -> 0F, DAS -> 09; AAM; AAD
    Rig r({0xB0, 0x19, 0x04, 0x28, 0x27, 0xB0, 0x10, 0x2C, 0x01, 0x2F, 0xB0, 0x4F, 0xD4, 0x0A, 0xD5, 0x0A});
    r.steps(3);
    check((r.r(V30MZ::AX) & 0xFF) == 0x47, "DAA: 19 + 28 = 47");
    r.steps(3);
    check((r.r(V30MZ::AX) & 0xFF) == 0x09, "DAS: 10 - 1 = 09");
    r.steps(2);
    check(r.r(V30MZ::AX) == 0x0709, "AAM: 79 is 07 09");
    r.steps(1);
    check(r.r(V30MZ::AX) == 0x004F, "AAD: and back");
}

void testStack() {
    // PUSH AX; PUSH 1234; POP BX; POP CX; PUSHA; POPA; PUSHF; POPF
    Rig r({0xB8, 0xCD, 0xAB, 0x50, 0x68, 0x34, 0x12, 0x5B, 0x59, 0xBE, 0x77, 0x00, 0x60, 0x31, 0xF6, 0x61});
    r.steps(5);
    check(r.r(V30MZ::BX) == 0x1234 && r.r(V30MZ::CX) == 0xABCD && r.r(V30MZ::SP) == 0xFFFE, "PUSH/POP, PUSH imm16");
    r.steps(2);
    check(r.r(V30MZ::SP) == 0xFFFE - 16 && r.bus.memory[0xFFFE - 14] == 0x77, "PUSHA: the eight registers, SI just above DI");
    r.steps(2);
    check(r.r(V30MZ::SI) == 0x77 && r.r(V30MZ::SP) == 0xFFFE, "POPA: back");
    // PUSH SP pushes its value after the decrement, as the 8086.
    Rig s({0x54});
    s.steps(1);
    check(s.bus.memory[0xFFFC] == 0xFC && s.bus.memory[0xFFFD] == 0xFF, "PUSH SP: SP after the decrement");
    // ENTER 4,0 and LEAVE.
    Rig e({0xBD, 0x11, 0x11, 0xC8, 0x04, 0x00, 0x00, 0xC9});
    e.steps(2);
    check(e.r(V30MZ::BP) == 0xFFFC && e.r(V30MZ::SP) == 0xFFF8, "ENTER: the frame and its room");
    e.steps(1);
    check(e.r(V30MZ::BP) == 0x1111 && e.r(V30MZ::SP) == 0xFFFE, "LEAVE");
}

void testJumps() {
    // CALL +3; HLT...; the routine: MOV AX,1; RET
    Rig r({0xE8, 0x01, 0x00, 0xF4, 0xB8, 0x01, 0x00, 0xC3});
    int c = r.steps(1);
    check(r.st().ip == 0x104 && r.bus.memory[0xFFFC] == 0x03 && r.bus.memory[0xFFFD] == 0x01 && c == 5, "CALL near: pushes the next IP");
    r.steps(2);
    check(r.st().ip == 0x103 && r.r(V30MZ::AX) == 1, "RET");
    // Jcc: CMP AX,5 / JL taken; JZ not.
    Rig j({0xB8, 0x03, 0x00, 0x3D, 0x05, 0x00, 0x7C, 0x02, 0x90, 0x90, 0x74, 0x10});
    j.steps(2);
    c = j.steps(1);
    check(j.st().ip == 0x10A && c == 4, "JL: taken (3 < 5), 4 cycles");
    c = j.steps(1);
    check(j.st().ip == 0x10C && c == 1, "JZ: not taken, 1 cycle");
    // LOOP three times.
    Rig l({0xB9, 0x03, 0x00, 0x40, 0xE2, 0xFD, 0x90});
    l.steps(1 + 2 * 3);
    check(l.r(V30MZ::AX) == 3 && l.r(V30MZ::CX) == 0 && l.st().ip == 0x106, "LOOP: CX times");
    // CALL far through memory and RETF.
    Rig f({0xFF, 0x1E, 0x00, 0x00, 0x90});
    f.data(0) = 0x00;
    f.data(1) = 0x02;
    f.data(2) = 0x00;
    f.data(3) = 0x10;
    f.bus.memory[0x10200] = 0xCB;
    f.steps(1);
    check(f.st().seg[V30MZ::CS] == 0x1000 && f.st().ip == 0x200, "CALL far [mem]");
    f.steps(1);
    check(f.st().seg[V30MZ::CS] == 0 && f.st().ip == 0x104, "RETF");
}

void testStrings() {
    // CLD; MOV SI,0; MOV DI,100; MOV CX,4; REP MOVSB
    Rig r({0xFC, 0xBE, 0x00, 0x00, 0xBF, 0x00, 0x01, 0xB9, 0x04, 0x00, 0xF3, 0xA4, 0x90});
    for (int i = 0; i < 4; ++i) r.data(static_cast<uint16_t>(i)) = static_cast<uint8_t>(0x10 + i);
    r.steps(4);
    r.steps(1);
    check(r.r(V30MZ::CX) == 3 && r.st().ip == 0x10A, "REP MOVSB: one byte a step, IP back on the prefix");
    r.steps(3);
    check(r.r(V30MZ::CX) == 0 && r.st().ip == 0x10C && r.data(0x100) == 0x10 && r.data(0x103) == 0x13 && r.r(V30MZ::DI) == 0x104,
          "REP MOVSB: all four, then on");
    // REPE CMPSB stops at the first difference.
    Rig c({0xBE, 0x00, 0x00, 0xBF, 0x10, 0x00, 0xB9, 0x08, 0x00, 0xF3, 0xA6});
    for (int i = 0; i < 8; ++i) c.data(static_cast<uint16_t>(i)) = c.data(static_cast<uint16_t>(0x10 + i)) = static_cast<uint8_t>(i);
    c.data(0x13) = 0xEE;
    c.steps(3 + 4);
    check(c.r(V30MZ::CX) == 4 && !c.f(V30MZ::ZF) && c.st().ip == 0x10B, "REPE CMPSB: stops at the difference");
    // STOSW backwards, LODSB with a segment prefix.
    Rig s({0xFD, 0xBF, 0x10, 0x00, 0xB8, 0x22, 0x11, 0xAB, 0xFC, 0xBE, 0x40, 0x00, 0x2E, 0xAC});
    s.bus.memory[0x40] = 0x99;  // CS = 0
    s.steps(4);
    check(s.data(0x10) == 0x22 && s.data(0x11) == 0x11 && s.r(V30MZ::DI) == 0x0E, "STOSW: with DF, DI goes down by 2");
    s.steps(3);
    check((s.r(V30MZ::AX) & 0xFF) == 0x99 && s.r(V30MZ::SI) == 0x41, "LODSB: CS: prefix");
    // REP with CX = 0 does nothing.
    Rig n({0xB9, 0x00, 0x00, 0xF3, 0xAA, 0x90});
    n.steps(2);
    check(n.st().ip == 0x105 && n.r(V30MZ::DI) == 0, "REP: nothing with CX = 0");
}

void testPorts() {
    // MOV AL,5A; OUT 10,AL; IN AL,20; MOV DX,00B5; OUT DX,AX (two ports)
    Rig r({0xB0, 0x5A, 0xE6, 0x10, 0xE4, 0x20, 0xBA, 0xB5, 0x00, 0xB4, 0x77, 0xEF});
    r.bus.ports[0x20] = 0xC3;
    const int c = r.steps(2);
    check(r.bus.ports[0x10] == 0x5A && c == 7, "OUT imm8, AL (6 cycles)");
    r.steps(1);
    check((r.r(V30MZ::AX) & 0xFF) == 0xC3, "IN AL, imm8");
    r.steps(3);
    check(r.bus.ports[0xB5] == 0xC3 && r.bus.ports[0xB6] == 0x77, "OUT DX, AX: the low byte, then the high one at the next port");
}

void testInterrupts() {
    // STI; HLT; then the handler at 0000:0400 does INC BX; IRET.
    Rig r({0xFB, 0xF4, 0x90, 0x90});
    r.bus.memory[0x10 * 4] = 0x00;
    r.bus.memory[0x10 * 4 + 1] = 0x04;
    r.bus.memory[0x400] = 0x43;
    r.bus.memory[0x401] = 0xCF;
    r.steps(2);
    check(r.st().halted == 1, "HLT: halts");
    r.steps(3);
    check(r.st().halted == 1 && r.st().ip == 0x102, "HLT: stays halted without an interrupt");
    r.cpu.setIrq(true, 0x10);
    r.steps(1);
    check(r.st().ip == 0x400 && !r.f(V30MZ::IF) && r.st().halted == 0, "interrupt: wakes it, to the vector, IF off");
    r.cpu.setIrq(false);
    r.steps(2);
    check(r.st().ip == 0x102 && r.f(V30MZ::IF) && r.r(V30MZ::BX) == 1, "IRET: back after the HLT, IF on again");
    // Not taken with IF off; STI lets one more instruction run first.
    Rig s({0x90, 0xFB, 0x41, 0x42});
    s.bus.memory[0x20 * 4 + 1] = 0x05;
    s.cpu.setIrq(true, 0x20);
    s.steps(1);
    check(s.st().ip == 0x101, "interrupt: not while IF is off");
    s.steps(2);
    check(s.r(V30MZ::CX) == 1 && s.st().ip == 0x103, "STI: one more instruction before the interrupt");
    s.steps(1);
    check(s.st().ip == 0x500, "then the interrupt");
    // INT n with a software vector.
    Rig i({0xCD, 0x21});
    i.bus.memory[0x21 * 4] = 0x34;
    i.bus.memory[0x21 * 4 + 1] = 0x12;
    i.bus.memory[0x21 * 4 + 2] = 0x00;
    i.bus.memory[0x21 * 4 + 3] = 0x30;
    i.steps(1);
    check(i.st().seg[V30MZ::CS] == 0x3000 && i.st().ip == 0x1234 && i.bus.memory[0xFFF8] == 0x02, "INT n: the return after it");
}

void testMisc() {
    // XLAT; LES; CBW; CWD; SAHF/LAHF
    Rig r({0xBB, 0x10, 0x00, 0xB0, 0x02, 0xD7, 0xC4, 0x3E, 0x20, 0x00, 0xB0, 0x80, 0x98, 0x99, 0xB4, 0xD5, 0x9E, 0x9F});
    r.data(0x12) = 0x66;
    r.data(0x20) = 0x78;
    r.data(0x21) = 0x56;
    r.data(0x22) = 0x34;
    r.data(0x23) = 0x12;
    r.steps(3);
    check((r.r(V30MZ::AX) & 0xFF) == 0x66, "XLAT: [BX+AL]");
    r.steps(1);
    check(r.r(V30MZ::DI) == 0x5678 && r.st().seg[V30MZ::ES] == 0x1234, "LES");
    r.steps(3);
    check(r.r(V30MZ::AX) == 0xFF80 && r.r(V30MZ::DX) == 0xFFFF, "CBW, CWD");
    r.steps(3);
    check((r.st().flags & 0xD5) == 0xD5 && (r.r(V30MZ::AX) >> 8) == 0xD7, "SAHF, LAHF (bit 1 always set)");
    // BOUND out of its bounds: INT 5.
    Rig b({0xBE, 0x09, 0x00, 0x62, 0x36, 0x00, 0x00});
    b.data(0) = 0;
    b.data(2) = 8;
    b.bus.memory[5 * 4 + 1] = 0x07;
    b.steps(2);
    check(b.st().ip == 0x700, "BOUND: INT 5 out of its bounds");
    // An opcode the V30MZ lacks: one cycle, nothing else.
    Rig u({0x0F, 0x90});
    const int c = u.steps(1);
    check(u.st().ip == 0x101 && c == 1, "0x0F: nothing, 1 cycle");
}

void testSavestate() {
    Rig r({0xB8, 0x34, 0x12, 0x40, 0x40, 0x40});
    r.steps(2);
    plum::StateWriter w;
    r.cpu.serialize(w);
    r.steps(2);
    const uint16_t ax = r.r(V30MZ::AX);
    plum::StateReader rd(w.data().data(), w.data().size());
    r.cpu.serialize(rd);
    check(rd.ok() && rd.atEnd() && r.r(V30MZ::AX) == 0x1235 && r.st().ip == 0x104, "savestate: back where it was saved");
    r.steps(2);
    check(r.r(V30MZ::AX) == ax, "savestate: and on the same way");
}

// A display with its own 64 KB of RAM, the LCD on and a frame to draw in.
struct Screen {
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    Display display;
    std::unique_ptr<plum::VideoFrame> frame = std::make_unique<plum::VideoFrame>();
    explicit Screen(bool color) : display(ram.data(), color) {}
    void map(uint32_t base, int col, int row, uint16_t entry) {
        const uint32_t at = base + static_cast<uint32_t>((row * 32 + col) * 2);
        ram[at] = static_cast<uint8_t>(entry);
        ram[at + 1] = static_cast<uint8_t>(entry >> 8);
    }
    // A 2-bit tile all of colour `c`.
    void tile2(int tile, int c) {
        for (int row = 0; row < 8; ++row) {
            ram[0x2000 + tile * 16 + row * 2] = (c & 1) ? 0xFF : 0;
            ram[0x2000 + tile * 16 + row * 2 + 1] = (c & 2) ? 0xFF : 0;
        }
    }
    uint32_t at(int x, int y) {
        display.renderLine(y, *frame);
        return frame->pixel(x, y);
    }
};

constexpr uint32_t grey(int shade) {
    const uint32_t v = static_cast<uint32_t>(255 - shade * 17);
    return 0xFF000000u | (v << 16) | (v << 8) | v;
}

void testMonoScreens() {
    Screen s(false);
    // The shades: pool 0 white, 1 grey 7, 2 grey 10, 3 black. Palettes 0 and 4: colours 0-3 to pools 0-3.
    s.display.write(0x1C, 0x70);
    s.display.write(0x1D, 0xFA);
    s.display.write(0x20, 0x10);
    s.display.write(0x21, 0x32);
    s.display.write(0x28, 0x10);
    s.display.write(0x29, 0x32);
    s.display.write(Display::BackColor, 3);
    s.tile2(1, 1);
    s.map(0, 0, 0, 0x0001);
    s.map(0, 1, 0, 0x0800);  // tile 0, palette 4
    s.display.write(Display::DispCtrl, 0x01);
    check(s.at(0, 0) == grey(7) && s.frame->width == 224 && s.frame->height == 144, "display: SCR1's tile in its shade, 224x144");
    check(s.at(16, 0) == grey(0), "display: colour 0 of palettes 0-3 is white, not see-through");
    check(s.at(8, 0) == grey(15), "display: colour 0 of palettes 4-7 shows the backdrop");
    check(s.frame->planeBInfo[0].layer == plum::Layer::Back && s.frame->planeBInfo[0].source == 1, "display: SCR1 is the back layer, with its tile");
    s.display.write(Display::Scr1X, 4);
    check(s.at(3, 0) == grey(7) && s.at(4, 0) == grey(15), "display: SCR1 scrolls");
    s.display.write(Display::Scr1X, 0);
    s.display.write(Display::Scr1Y, 0xFC);  // line 4 shows the map's row 0
    check(s.at(0, 4) == grey(7) && s.at(0, 3) == grey(0), "display: and wraps at 256 lines");
    s.display.write(Display::Scr1Y, 0);

    // SCR2 (its map at 0x0800) in a window, inside then outside.
    for (int c = 0; c < 32; ++c) s.map(0x800, c, 0, 0x0001);
    s.display.write(Display::MapBase, 0x10);
    s.display.write(Display::Scr2WinX0, 40);
    s.display.write(Display::Scr2WinX1, 47);
    s.display.write(Display::Scr2WinY0, 0);
    s.display.write(Display::Scr2WinY1, 7);
    s.display.write(Display::DispCtrl, 0x22);
    check(s.at(40, 0) == grey(7) && s.at(39, 0) == grey(15) && s.at(48, 0) == grey(15), "display: SCR2 inside its window");
    s.display.write(Display::DispCtrl, 0x32);
    check(s.at(40, 0) == grey(15) && s.at(39, 0) == grey(7), "display: and outside it");
    check(s.frame->planeAInfo[39].layer == plum::Layer::Front, "display: SCR2 is the front layer");
    // The LCD off: all blank.
    s.display.write(Display::LcdCtrl, 0);
    check(s.at(39, 0) == 0xFFFFFFFFu, "display: the LCD off shows nothing");
    s.display.write(Display::LcdCtrl, 1);
    // A WonderSwan has no colour modes.
    s.display.write(Display::DispMode, 0xE0);
    check(s.display.read(Display::DispMode) == 0 && !s.display.colorMode(), "display: no colour mode on a WonderSwan");
}

void testSprites() {
    Screen s(false);
    s.display.write(0x1C, 0x70);
    s.display.write(0x1D, 0xFA);
    for (int pal : {0, 8, 9}) {
        s.display.write(static_cast<uint8_t>(0x20 + pal * 2), 0x10);
        s.display.write(static_cast<uint8_t>(0x21 + pal * 2), 0x32);
    }
    s.display.write(0x33, 0x00);  // palette 9: colours 2 and 3 white
    s.display.write(0x32, 0x00);  // and 0 and 1 too
    s.tile2(1, 1);
    s.tile2(2, 3);
    // The table at 0x0400: sprite 0 (tile 1, palette 8) at 20,10; sprite 1 (tile 2, palette 8,
    // in front of SCR2) at 24,10; sprite 2 at 100,10 behind SCR2.
    const uint8_t table[] = {0x01, 0x00, 10, 20, 0x02, 0x20, 10, 24, 0x01, 0x00, 10, 100};
    for (size_t i = 0; i < sizeof table; ++i) s.ram[0x400 + i] = table[i];
    s.display.write(Display::SprBase, 0x02);
    s.display.write(Display::SprFirst, 0);
    s.display.write(Display::SprCount, 3);
    s.display.latchSprites();
    s.display.write(Display::BackColor, 2);
    s.display.write(Display::DispCtrl, 0x04);
    check(s.at(20, 12) == grey(7) && s.at(19, 12) == grey(10), "sprites: drawn at their place");
    check(s.at(24, 12) == grey(7) && s.at(28, 12) == grey(15), "sprites: the lower one in front where they meet");
    check(s.at(20, 9) == grey(10) && s.at(20, 18) == grey(10), "sprites: 8 lines high");
    s.at(20, 12);
    check(s.frame->spriteInfo[static_cast<size_t>(12) * plum::VideoFrame::kMaxWidth + 20].layer == plum::Layer::Sprite &&
              s.frame->spriteInfo[static_cast<size_t>(12) * plum::VideoFrame::kMaxWidth + 20].source == 0,
          "sprites: their own layer, with their number");
    // SCR2 (palette 9, all white) over the ones without the priority bit.
    for (int c = 0; c < 32; ++c) s.map(0x800, c, 1, 0x1201);
    s.display.write(Display::MapBase, 0x10);
    s.display.write(Display::DispCtrl, 0x06);
    check(s.at(100, 12) == grey(0) && s.at(28, 12) == grey(15), "sprites: behind SCR2, or in front with their bit 13");
    // A table changed after the latch shows next frame.
    s.ram[0x400 + 3] = 60;
    check(s.at(20, 12) == grey(0), "sprites: the copy made at the latch");
    s.display.latchSprites();
    s.display.write(Display::DispCtrl, 0x04);
    check(s.at(60, 12) == grey(7), "sprites: the new table after the next latch");
}

void testColorModes() {
    Screen s(true);
    auto color = [&](int pal, int idx, uint16_t rgb) {
        const int at = 0xFE00 + pal * 32 + idx * 2;
        s.ram[static_cast<size_t>(at)] = static_cast<uint8_t>(rgb);
        s.ram[static_cast<size_t>(at + 1)] = static_cast<uint8_t>(rgb >> 8);
    };
    color(2, 5, 0x0F80);
    color(0, 0, 0x000F);  // the backdrop: palette 0, colour 0
    // A 4-bit packed tile 3, all colour 5 (0x4000 + 3 * 32).
    for (int i = 0; i < 32; ++i) s.ram[0x4000 + 3 * 32 + i] = 0x55;
    s.map(0, 0, 0, 0x0403);  // tile 3, palette 2
    s.display.write(Display::DispMode, 0xE0);
    s.display.write(Display::DispCtrl, 0x01);
    check(s.display.packed() && s.at(0, 0) == 0xFFFF8800u, "colour: 4-bit packed tiles, 12-bit colours");
    check(s.at(8, 0) == 0xFF0000FFu, "colour: colour 0 is always see-through in 4 bits (the backdrop)");
    // Planar: planes 0 and 2 set make colour 5 too.
    for (int row = 0; row < 8; ++row) {
        s.ram[static_cast<size_t>(0x4000 + 3 * 32 + row * 4)] = 0xFF;
        s.ram[static_cast<size_t>(0x4000 + 3 * 32 + row * 4 + 1)] = 0x00;
        s.ram[static_cast<size_t>(0x4000 + 3 * 32 + row * 4 + 2)] = 0xFF;
        s.ram[static_cast<size_t>(0x4000 + 3 * 32 + row * 4 + 3)] = 0x00;
    }
    s.display.write(Display::DispMode, 0xC0);
    check(!s.display.packed() && s.at(0, 0) == 0xFFFF8800u, "colour: 4-bit planar tiles");
    // The second bank of tiles (bit 13): tile 512 + 3.
    for (int i = 0; i < 32; ++i) s.ram[static_cast<size_t>(0x4000 + 515 * 32 + i)] = 0;
    s.map(0, 0, 0, 0x2403);
    check(s.at(0, 0) == 0xFF0000FFu, "colour: bit 13 picks the second bank of tiles");
    // 2 bits in colour: the palettes from RAM.
    s.tile2(1, 1);
    color(1, 1, 0x00F0);
    s.map(0, 0, 0, 0x0201);
    s.display.write(Display::DispMode, 0x80);
    check(s.at(0, 0) == 0xFF00FF00u, "colour: 2-bit tiles with RAM palettes");
}

int risingEdges(const std::vector<int16_t>& stereo) {
    int n = 0;
    for (size_t i = 2; i < stereo.size(); i += 2)
        if (stereo[i - 2] < 0 && stereo[i] >= 0) ++n;
    return n;
}

void testSound() {
    std::vector<uint8_t> ram(0x10000, 0);
    Sound s(ram.data());
    // Channel 1's waveform at 0x0400 (port 0x8F = 0x10): 16 samples of 15, 16 of 0.
    for (int i = 0; i < 8; ++i) ram[0x400 + i] = 0xFF;
    s.write(0x8F, 0x10);
    s.write(0x80, 0x00);
    s.write(0x81, 0x07);  // 2048 - 0x700 = 256 cycles a step: 375 Hz
    s.write(0x88, 0xF8);
    s.write(0x90, 0x01);
    s.setSampleRate(48000);
    s.run(3072000);
    const int edges = risingEdges(s.samples());
    check(edges >= 370 && edges <= 380, "sound: a 32-step waveform at 3072000 / 32 / (2048 - f) Hz (" + std::to_string(edges) + ")");
    check(s.samples().size() >= 2 * 47990 && s.samples().size() <= 2 * 48010, "sound: 48000 stereo samples a second");
    int maxL = 0, maxR = 0;
    for (size_t i = 0; i < s.samples().size(); i += 2) {
        maxL = std::max(maxL, static_cast<int>(s.samples()[i]));
        maxR = std::max(maxR, static_cast<int>(s.samples()[i + 1]));
    }
    check(maxL > maxR && maxR > 0, "sound: louder on the left with volume F8");
    check(s.channelSample(2) == 0 && s.frequency(0) == 0x700, "sound: an off channel plays nothing");
    // Channel 4's noise: the shift register moves.
    s.write(0x86, 0x00);
    s.write(0x87, 0x07);
    s.write(0x8E, 0x18);
    s.write(0x90, 0x88);
    s.run(10000);
    check((s.read(0x92) | s.read(0x93)) != 0, "sound: channel 4's noise runs its shift register");
    // Channel 3's sweep: its frequency goes up by its amount.
    s.write(0x84, 0x00);
    s.write(0x85, 0x01);
    s.write(0x8C, 0x10);
    s.write(0x8D, 0x00);
    s.write(0x8D, 0x01);
    s.write(0x90, 0x44);
    s.run(8192 * 2 * 3);
    check(s.frequency(2) == 0x130, "sound: channel 3's sweep (" + std::to_string(s.frequency(2)) + ")");
    // Channel 2's voice: the byte written as its volume is the sample.
    s.write(0x89, 0xC0);
    s.write(0x90, 0x22);
    check(s.channelSample(1) == 0xC0, "sound: channel 2 plays its voice byte");
}

void testEeprom() {
    Eeprom e(128);
    auto command = [&](int cmd, uint8_t control) {
        e.write(2, static_cast<uint8_t>(cmd));
        e.write(3, static_cast<uint8_t>(cmd >> 8));
        e.write(4, control);
    };
    e.write(0, 0x34);
    e.write(1, 0x12);
    command(0x100 | (1 << 6) | 5, 0x20);  // WRITE 5, not yet enabled
    command(0x100 | (2 << 6) | 5, 0x10);
    check(e.read(0) == 0xFF && e.read(1) == 0xFF, "EEPROM: writes need EWEN first");
    command(0x100 | 0x30, 0x40);  // EWEN
    e.write(0, 0x34);
    e.write(1, 0x12);
    command(0x100 | (1 << 6) | 5, 0x20);
    e.write(0, 0);
    e.write(1, 0);
    command(0x100 | (2 << 6) | 5, 0x10);
    check(e.read(0) == 0x34 && e.read(1) == 0x12 && e.data()[10] == 0x34, "EEPROM: a word written and read back");
    check((e.read(4) & 0x03) == 0x03, "EEPROM: ready");
    command(0x100 | (3 << 6) | 5, 0x40);  // ERASE 5
    check(e.data()[10] == 0xFF, "EEPROM: ERASE");
    Eeprom big(2048);
    big.write(2, 0x00);
    big.write(3, 0x13);  // 1 00 11xxxxxxxx (10 bits of address): EWEN
    big.write(4, 0x40);
    big.write(0, 0xAA);
    big.write(1, 0x55);
    big.write(2, 0xFF);
    big.write(3, 0x17);  // 1 01 1111111111: WRITE 1023
    big.write(4, 0x20);
    check(big.data()[2046] == 0xAA && big.data()[2047] == 0x55, "EEPROM: 2 KB, 10 bits of address");
}

// A cartridge of 64 KB that sets the interrupt base and the vertical blank interrupt, whose
// handler counts frames at 0000:1000 and makes the count the backdrop's shade, and plays a
// square wave on channel 1.
std::vector<uint8_t> countingCartridge() {
    std::vector<uint8_t> rom(0x10000, 0xFF);
    const std::vector<uint8_t> code = {
        0xFA, 0x31, 0xC0, 0x8E, 0xD8, 0x8E, 0xC0,
        0xC7, 0x06, 0x38, 0x00, 0x00, 0x01, 0xC7, 0x06, 0x3A, 0x00, 0x00, 0xF0,
        0xB0, 0x08, 0xE6, 0xB0, 0xB0, 0x40, 0xE6, 0xB2,
        0xBF, 0x00, 0x04, 0xB9, 0x08, 0x00, 0xB0, 0xFF, 0xF3, 0xAA, 0xB9, 0x08, 0x00, 0xB0, 0x00, 0xF3, 0xAA,
        0xB0, 0x10, 0xE6, 0x8F, 0xB8, 0x00, 0x07, 0xE7, 0x80, 0xB0, 0xFF, 0xE6, 0x88, 0xB0, 0x01, 0xE6, 0x90,
        0xFB, 0xF4, 0xEB, 0xFD};
    std::copy(code.begin(), code.end(), rom.begin());
    const std::vector<uint8_t> handler = {0x50, 0xFE, 0x06, 0x00, 0x10, 0xA0, 0x00, 0x10, 0x24, 0x07, 0xE6, 0x01,
                                          0xB0, 0x40, 0xE6, 0xB6, 0x58, 0xCF};
    std::copy(handler.begin(), handler.end(), rom.begin() + 0x100);
    // The reset jump to F000:0000 and the header: a Color game, 1 Kbit of EEPROM.
    const uint8_t footer[16] = {0xEA, 0x00, 0x00, 0x00, 0xF0, 0x00, 0x01, 0x01, 0x23, 0x00, 0x01, 0x10, 0x04, 0x00, 0x00, 0x00};
    std::copy(footer, footer + 16, rom.end() - 16);
    return rom;
}

// A cartridge with a sound program, for Sacar canciones: its vertical blank interrupt plays
// the song asked for in RAM (0000:1001) on channel 1 (a note a second), with a drone on
// channel 2. Songs 1 and 2 loop (8 and 6 notes), 3 ends after 10, 4 is a short effect and 5
// is song 1 again. The game asks for them through a routine (CALL with the song in AL): 1 at
// frame 120, 2 when its 8-bit frame count wraps.
std::vector<uint8_t> musicCartridge() {
    std::vector<uint8_t> rom(0x10000, 0xFF);
    const std::vector<uint8_t> code = {
        0xFA, 0x31, 0xC0, 0x8E, 0xD8, 0x8E, 0xC0, 0x8E, 0xD0, 0xBC, 0x00, 0xFF, 0xC6, 0x06, 0x00, 0x10,
        0x00, 0xC6, 0x06, 0x01, 0x10, 0x00, 0xC6, 0x06, 0x02, 0x10, 0x00, 0xC6, 0x06, 0x06, 0x10, 0x00,
        0xC7, 0x06, 0x38, 0x00, 0x7A, 0x00, 0xC7, 0x06, 0x3A, 0x00, 0x00, 0xF0, 0xBF, 0x00, 0x04, 0xB9,
        0x08, 0x00, 0xB0, 0xFF, 0xF3, 0xAA, 0xB9, 0x08, 0x00, 0xB0, 0x00, 0xF3, 0xAA, 0xB9, 0x10, 0x00,
        0xB0, 0x73, 0xF3, 0xAA, 0xB0, 0x10, 0xE6, 0x8F, 0xB0, 0x00, 0xE6, 0x90, 0xB0, 0x0F, 0xE6, 0x91,
        0xB0, 0x08, 0xE6, 0xB0, 0xB0, 0x40, 0xE6, 0xB2, 0xFB, 0xF4, 0x80, 0x3E, 0x00, 0x10, 0x78, 0x72,
        0xF8, 0xB0, 0x01, 0xE8, 0x10, 0x00, 0xF4, 0x80, 0x3E, 0x00, 0x10, 0x00, 0x75, 0xF8, 0xB0, 0x02,
        0xE8, 0x03, 0x00, 0xF4, 0xEB, 0xFD, 0xA2, 0x01, 0x10, 0xC3, 0x50, 0x53, 0x56, 0xFE, 0x06, 0x00,
        0x10, 0xA0, 0x01, 0x10, 0x3A, 0x06, 0x02, 0x10, 0x74, 0x06, 0xA2, 0x02, 0x10, 0xE8, 0x18, 0x00,
        0x80, 0x3E, 0x02, 0x10, 0x00, 0x74, 0x09, 0xFE, 0x0E, 0x06, 0x10, 0x75, 0x03, 0xE8, 0x43, 0x00,
        0xB0, 0x40, 0xE6, 0xB6, 0x5E, 0x5B, 0x58, 0xCF, 0x3C, 0x06, 0x73, 0x28, 0x3C, 0x00, 0x74, 0x24,
        0x30, 0xFF, 0x88, 0xC3, 0xD1, 0xE3, 0x2E, 0x8B, 0xB7, 0x6E, 0x01, 0x89, 0x36, 0x04, 0x10, 0xC6,
        0x06, 0x06, 0x10, 0x01, 0x2E, 0x8B, 0x87, 0x7A, 0x01, 0xE7, 0x82, 0xB0, 0x88, 0xE6, 0x89, 0xB0,
        0x03, 0xE6, 0x90, 0xC3, 0xC6, 0x06, 0x02, 0x10, 0x00, 0xC6, 0x06, 0x01, 0x10, 0x00, 0xB0, 0x00,
        0xE6, 0x90, 0xC3, 0x8B, 0x36, 0x04, 0x10, 0x2E, 0x8B, 0x04, 0x3D, 0xFF, 0xFF, 0x75, 0x10, 0x8A,
        0x1E, 0x02, 0x10, 0x30, 0xFF, 0xD1, 0xE3, 0x2E, 0x8B, 0xB7, 0x6E, 0x01, 0x2E, 0x8B, 0x04, 0x3D,
        0xFE, 0xFF, 0x75, 0x02, 0xEB, 0xCE, 0xE7, 0x80, 0x2E, 0x8A, 0x44, 0x02, 0xA2, 0x06, 0x10, 0xB0,
        0xFF, 0xE6, 0x88, 0x83, 0xC6, 0x03, 0x89, 0x36, 0x04, 0x10, 0xC3, 0xA4, 0x06, 0x4B, 0xD6, 0x06,
        0x4B, 0x08, 0x07, 0x4B, 0x3A, 0x07, 0x4B, 0x08, 0x07, 0x4B, 0xD6, 0x06, 0x4B, 0xA4, 0x06, 0x4B,
        0x72, 0x06, 0x4B, 0xFF, 0xFF, 0x40, 0x06, 0x4B, 0x72, 0x06, 0x4B, 0xA4, 0x06, 0x4B, 0xD6, 0x06,
        0x4B, 0x08, 0x07, 0x4B, 0x3A, 0x07, 0x4B, 0xFF, 0xFF, 0xDC, 0x05, 0x4B, 0x0E, 0x06, 0x4B, 0x40,
        0x06, 0x4B, 0x72, 0x06, 0x4B, 0xA4, 0x06, 0x4B, 0xD6, 0x06, 0x4B, 0x08, 0x07, 0x4B, 0x3A, 0x07,
        0x4B, 0x6C, 0x07, 0x4B, 0x9E, 0x07, 0x4B, 0xFE, 0xFF, 0x08, 0x07, 0x26, 0xFE, 0xFF, 0x00, 0x00,
        0x1B, 0x01, 0x35, 0x01, 0x49, 0x01, 0x69, 0x01, 0x1B, 0x01, 0x00, 0x00, 0xB0, 0x04, 0x14, 0x05,
        0x78, 0x05, 0xDC, 0x05, 0xB0, 0x04};
    std::copy(code.begin(), code.end(), rom.begin());
    const uint8_t footer[16] = {0xEA, 0x00, 0x00, 0x00, 0xF0, 0x00, 0x01, 0x01, 0x23, 0x00, 0x01, 0x10, 0x04, 0x00, 0x00, 0x00};
    std::copy(footer, footer + 16, rom.end() - 16);
    return rom;
}

void testSongs() {
    SongRipper::Options options;
    options.watchSeconds = 12;
    options.game = "prueba";
    SongRipper::Progress progress;
    std::vector<SongRipper::Song> songs;
    std::string error, report;
    const bool ok = SongRipper::run(musicCartridge(), options, &progress, &songs, &error, &report);
    check(ok && songs.size() == 3, "songs: the three songs of the cartridge (" + std::to_string(songs.size()) + "; " + error + ")\n" + report);
    if (songs.size() != 3) return;
    check(songs[0].number == 1 && songs[1].number == 2 && songs[2].number == 3, "songs: by the numbers that ask for them");
    check(std::abs(songs[0].loopSeconds - 8 * 75 / 75.47) < 0.1 && std::abs(songs[1].loopSeconds - 6 * 75 / 75.47) < 0.1 &&
              songs[2].loopSeconds == 0,
          "songs: the first two loop (8 and 6 notes), the third ends (" + std::to_string(songs[0].loopSeconds) + ", " +
              std::to_string(songs[1].loopSeconds) + ")");
    check(songs[2].seconds > 9.5 && songs[2].seconds < 11.5, "songs: the third lasts its 10 notes (" + std::to_string(songs[2].seconds) + ")");
    check(isWonderSwanVgm(songs[0].vgz), "songs: each a WonderSwan VGM");
    std::vector<int16_t> pcm;
    const bool played = renderVgm(songs[0].vgz, 20, 44100, &pcm, &error);
    check(played && pcm.size() / 2 > 19 * 44100 && pcm.size() / 2 < 21 * 44100 && risingEdges(pcm) > 1000,
          "songs: which plays, round its loop (" + std::to_string(pcm.size() / 2) + " samples, " +
              std::to_string(risingEdges(pcm)) + " rises " + error + ")");
}

void testMachine() {
    WonderSwan ws;
    std::string error;
    check(!ws.loadRom(std::vector<uint8_t>(16, 0), &error) && !error.empty(), "machine: too small to be a cartridge");
    check(ws.loadRom(countingCartridge(), &error), "machine: a cartridge loads");
    check(ws.info().color && ws.info().eepromBytes == 128 && ws.hasSave() && ws.info().vertical == false,
          "machine: its header (a Color game, 1 Kbit of EEPROM)");
    ws.setSampleRate(48000);
    for (int i = 0; i < 10; ++i) ws.runFrame();
    check(ws.ram()[0x1000] >= 9 && ws.ram()[0x1000] <= 10,
          "machine: the vertical blank interrupt once a frame (" + std::to_string(ws.ram()[0x1000]) + ")");
    // The frame was drawn before the last count: it shows the one before.
    const int shade = (ws.ram()[0x1000] - 1) & 7;
    const uint32_t expect = [&] {
        const int pools[8] = {0, 2, 4, 6, 8, 10, 12, 15};
        const uint32_t v = static_cast<uint32_t>(255 - pools[shade] * 17);
        return 0xFF000000u | (v << 16) | (v << 8) | v;
    }();
    check(ws.frame().pixel(100, 50) == expect && ws.frame().width == 224, "machine: the count as the backdrop's shade");
    const double rate = ws.refreshRate();
    check(rate > 75.4 && rate < 75.5, "machine: 75.47 frames a second (" + std::to_string(rate) + ")");
    check(risingEdges(ws.audioSamples()) > 40, "machine: and its square wave (" + std::to_string(risingEdges(ws.audioSamples())) + " rises)");

    // The keys: A in the button group, the cross in the X group; a press interrupts.
    plum::PadState pad;
    pad.a = true;
    pad.left = true;
    ws.portWrite(0xB2, 0x42);
    ws.setPads(pad, plum::PadState{});
    check((ws.portRead(0xB4) & 0x02) != 0, "machine: a key pressed raises the key interrupt");
    ws.portWrite(0xB5, 0x40);
    check((ws.portRead(0xB5) & 0x0F) == 0x04, "machine: A in the button group");
    ws.portWrite(0xB5, 0x20);
    check((ws.portRead(0xB5) & 0x0F) == 0x08, "machine: Left is X4");
    ws.portWrite(0xB6, 0x02);
    check((ws.portRead(0xB4) & 0x02) == 0, "machine: and the interrupt acknowledged");

    // The banks: ROM bank 0 at 0x20000, the linear one above 0x40000.
    std::vector<uint8_t> big(0x80000, 0);
    for (size_t b = 0; b < big.size() / 0x10000; ++b) big[b * 0x10000] = static_cast<uint8_t>(0x40 + b);
    const std::vector<uint8_t> card = countingCartridge();
    std::copy(card.end() - 16, card.end(), big.end() - 16);
    WonderSwan banks;
    banks.loadRom(big);
    banks.portWrite(0xC2, 3);
    banks.portWrite(0xC0, 0);
    check(banks.busRead(0x20000) == 0x43 && banks.busRead(0x50000) == 0x45 && banks.busRead(0xF0000) == 0x47,
          "machine: ROM bank 0, and the linear banks mirrored to the cartridge's size");
    check(banks.busRead(0xFFFF0) == 0xEA, "machine: the reset jump at the top");

    // A WonderSwan (not Color) has 16 KB of RAM and no colour modes.
    WonderSwan mono;
    mono.setColor(false);
    mono.loadRom(countingCartridge());
    mono.ram()[0x5000] = 0x12;
    check(mono.busRead(0x5000) == 0x90 && (mono.portRead(0xA0) & 0x02) == 0, "machine: a WonderSwan's 16 KB of RAM, and it says it is not a Color");

    // A savestate: the same frames after it as before.
    std::vector<uint8_t> state;
    check(ws.saveState(state), "machine: a savestate saves");
    for (int i = 0; i < 5; ++i) ws.runFrame();
    const uint8_t count = ws.ram()[0x1000];
    const uint32_t crc = ws.checksum();
    check(ws.loadState(state, &error), "machine: and loads (" + error + ")");
    for (int i = 0; i < 5; ++i) ws.runFrame();
    check(ws.ram()[0x1000] == count && ws.checksum() == crc, "machine: the same frames after it");
    check(!mono.loadState(state, &error), "machine: a Color's state is refused on a WonderSwan");
}

// A vertical game: its picture turned a quarter to the left, and its keys with it.
void testVertical() {
    std::vector<uint8_t> rom = countingCartridge();
    rom[rom.size() - 4] |= 1;  // the header's vertical flag
    WonderSwan flat, turned;
    flat.loadRom(countingCartridge());
    turned.loadRom(rom);
    check(turned.info().vertical && turned.vertical() && !flat.vertical(), "vertical: the header's flag");
    // Random tiles on SCR1, the same on both.
    uint32_t seed = 12345;
    auto next = [&] { return static_cast<uint8_t>((seed = seed * 1103515245 + 12345) >> 16); };
    for (int a = 0; a < 0x800; a += 2) {
        const uint8_t lo = next(), hi = static_cast<uint8_t>(next() & 0x01);
        flat.ram()[a] = turned.ram()[a] = lo;
        flat.ram()[a + 1] = turned.ram()[a + 1] = hi;
    }
    for (int a = 0x2000; a < 0x4000; ++a) flat.ram()[a] = turned.ram()[a] = next();
    for (WonderSwan* ws : {&flat, &turned}) {
        ws->portWrite(0x00, 0x01);
        ws->portWrite(0x20, 0x40);  // palette 0: shades 0, 4, 2 and 7
        ws->portWrite(0x21, 0x72);
    }
    flat.runFrame();
    turned.runFrame();
    const plum::VideoFrame& f = flat.frame();
    const plum::VideoFrame& t = turned.frame();
    check(t.width == 144 && t.height == 224 && t.screenAspect < 1, "vertical: a picture 144 wide and 224 tall");
    bool same = true, varied = false;
    for (int y = 0; y < 144; ++y)
        for (int x = 0; x < 224; ++x) {
            same = same && f.pixel(x, y) == t.pixel(y, 223 - x) &&
                   f.planeB[y * plum::VideoFrame::kMaxWidth + x] == t.planeB[(223 - x) * plum::VideoFrame::kMaxWidth + y];
            varied = varied || f.pixel(x, y) != f.pixel(0, 0);
        }
    check(same && varied, std::string("vertical: the LCD's top right corner at the top left") + (same ? "" : " (moved)") +
                              (varied ? "" : " (a plain picture)"));

    // Up on the pad is the Y cross's right (Y2), A on the pad the X cross's right (X3).
    plum::PadState pad;
    pad.up = true;
    pad.a = true;
    turned.setPads(pad, plum::PadState{});
    turned.portWrite(0xB5, 0x10);
    check((turned.portRead(0xB5) & 0x0F) == 0x02, "vertical: up is Y2");
    turned.portWrite(0xB5, 0x20);
    check((turned.portRead(0xB5) & 0x0F) == 0x04, "vertical: A is X3");
}

}  // namespace

void testCheats() {
    plum::CheatPatch a, b;
    std::string why;
    check(decodeCheat("1E24:09", &a, &why) && decodeCheat("001E24:09", &b, &why) && a.address == 0x1E24 && b.address == 0x1E24 &&
              b.value == 9,
          "cheats: a RAM address, also as libretro's lists write it (001E24)");
    check(!decodeCheat("4147262:EB", &a, &why) && !decodeCheat("10000:01", &a, &why), "cheats: not outside the RAM");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-music-cartridge") {
        const std::vector<uint8_t> rom = musicCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") {
        const std::vector<uint8_t> rom = countingCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    testReset();
    testMoves();
    testAddressing();
    testArithmetic();
    testMultiplyDivide();
    testShifts();
    testBcd();
    testStack();
    testJumps();
    testStrings();
    testPorts();
    testInterrupts();
    testMisc();
    testSavestate();
    testMonoScreens();
    testSprites();
    testColorModes();
    testSound();
    testEeprom();
    testMachine();
    testSongs();
    testVertical();
    testCheats();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
