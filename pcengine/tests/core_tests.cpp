// The PC Engine core's tests. No game is needed: the processor runs short programs
// written here, on a bus that is 2 MB of plain memory, and the video chips draw what the
// tests put in their VRAM and palette, and the PSG plays what they write to it.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "game_file.h"
#include "huc6260.h"
#include "huc6270.h"
#include "huc6280.h"
#include "pads.h"
#include "pc_engine.h"
#include "psg.h"
#include "songs.h"
#include "vgm.h"

using namespace plumpce;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// 2 MB of memory, and a log of the writes that reach the bus.
struct FlatBus : HuC6280Bus {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x200000, 0);
    std::vector<std::pair<uint32_t, uint8_t>> writes;
    uint8_t read(uint32_t address) override { return memory[address & 0x1FFFFF]; }
    void write(uint32_t address, uint8_t value) override {
        memory[address & 0x1FFFFF] = value;
        writes.emplace_back(address, value);
    }
};

// A program at 0xE000 (bank 0, through MPR7), the reset vector pointing at it, and the
// MPRs as a game sets them: the I/O page at 0x0000 and the RAM (bank 0xF8) at 0x2000.
struct Rig {
    FlatBus bus;
    HuC6280 cpu{bus};
    explicit Rig(const std::vector<uint8_t>& code, bool fast = true) {
        uint32_t at = 0;
        for (uint8_t b : code) bus.memory[at++] = b;
        bus.memory[0x1FFE] = 0x00;
        bus.memory[0x1FFF] = 0xE0;
        cpu.reset();
        cpu.state().mpr[0] = 0xFF;
        cpu.state().mpr[1] = 0xF8;
        cpu.state().s = 0xFF;
        cpu.state().fast = fast ? 1 : 0;
    }
    HuC6280::State& st() { return cpu.state(); }
    // Steps `n` instructions; the processor cycles they took.
    int steps(int n) {
        int cycles = 0;
        for (int i = 0; i < n; ++i) {
            cpu.step();
            cycles += cpu.lastCycles();
        }
        return cycles;
    }
    uint8_t ram(uint16_t offset) { return bus.memory[0x1F0000 + offset]; }
    void setRam(uint16_t offset, uint8_t v) { bus.memory[0x1F0000 + offset] = v; }
};

void testReset() {
    Rig r({0xEA});
    check(r.st().pc == 0xE000, "reset: PC from the vector at 0xFFFE (bank 0 through MPR7)");
    check(r.st().mpr[7] == 0x00, "reset: MPR7 is bank 0");
    check((r.st().p & HuC6280::I) != 0, "reset: interrupts off");
    Rig slow({0xEA}, false);
    check(slow.cpu.step() == 2 * HuC6280::kSlowClocks, "NOP at 1.79 MHz: 2 cycles of 12 master clocks");
    check(r.cpu.step() == 2 * HuC6280::kFastClocks, "NOP at 7.16 MHz: 2 cycles of 3 master clocks");
}

void testMpr() {
    // LDA #$42; TAM #$04 (MPR2 = $42); LDA #$99; STA $4000; LDA #0; TMA #$04
    Rig r({0xA9, 0x42, 0x53, 0x04, 0xA9, 0x99, 0x8D, 0x00, 0x40, 0xA9, 0x00, 0x43, 0x04});
    r.steps(6);
    check(r.st().mpr[2] == 0x42, "TAM sets the MPRs of its mask");
    check(r.bus.memory[0x42u << 13] == 0x99, "a write at 0x4000 lands in the bank MPR2 holds");
    check(r.st().a == 0x42, "TMA reads an MPR back");
    check(r.cpu.physical(0x2005) == 0x1F0005, "the zero page is at 0x2000, in MPR1's bank");
}

void testLoadsStores() {
    // LDX #$10; LDA #$AB; STA $20,X; LDY $30; STZ $31; LDA ($40); LDA ($50),Y
    Rig r({0xA2, 0x10, 0xA9, 0xAB, 0x95, 0x20, 0xA4, 0x30, 0x64, 0x31, 0xB2, 0x40, 0xB1, 0x50});
    r.setRam(0x31, 0x77);
    r.setRam(0x40, 0x00);
    r.setRam(0x41, 0x22);  // (0x40) -> 0x2200
    r.setRam(0x200, 0x5A);
    r.setRam(0x50, 0x00);
    r.setRam(0x51, 0x23);  // (0x50),Y -> 0x2300 + Y
    r.steps(3);
    check(r.ram(0x30) == 0xAB, "STA zp,X stores in the zero page at 0x2000");
    r.steps(1);
    check(r.st().y == 0xAB, "LDY zp");
    r.steps(1);
    check(r.ram(0x31) == 0, "STZ zp");
    r.steps(1);
    check(r.st().a == 0x5A, "LDA (zp): the 65C02's indirect without an index");
    r.setRam(0x300 + 0xAB, 0x80);
    r.steps(1);
    check(r.st().a == 0x80 && (r.st().p & HuC6280::N), "LDA (zp),Y with N set");
}

void testArithmetic() {
    // CLC; LDA #$7F; ADC #$01 -> $80, V N
    Rig r({0x18, 0xA9, 0x7F, 0x69, 0x01, 0x38, 0xE9, 0x81, 0xF8, 0x18, 0xA9, 0x19, 0x69, 0x28,
           0x38, 0xA9, 0x10, 0xE9, 0x01});
    r.steps(3);
    check(r.st().a == 0x80 && (r.st().p & HuC6280::V) && (r.st().p & HuC6280::N) && !(r.st().p & HuC6280::C),
          "ADC: 0x7F + 1 overflows to 0x80");
    // SEC; SBC #$81 -> 0x80 - 0x81 = 0xFF, borrow
    r.steps(2);
    check(r.st().a == 0xFF && !(r.st().p & HuC6280::C), "SBC with a borrow");
    // SED; CLC; LDA #$19; ADC #$28 -> 47 in BCD, one cycle more
    r.steps(3);
    const int adcCycles = r.steps(1);
    check(r.st().a == 0x47 && !(r.st().p & HuC6280::C), "ADC in decimal: 19 + 28 = 47");
    check(adcCycles == 3, "ADC in decimal takes a cycle more");
    // SEC; LDA #$10; SBC #$01 -> 09 in BCD
    r.steps(3);
    check(r.st().a == 0x09 && (r.st().p & HuC6280::C), "SBC in decimal: 10 - 1 = 09");

    Rig d({0xF8, 0x38, 0xA9, 0x99, 0x69, 0x00});  // 99 + 0 + 1 = 100: 00, carry
    d.steps(4);
    check(d.st().a == 0x00 && (d.st().p & HuC6280::C) && (d.st().p & HuC6280::Z), "ADC in decimal: 99 + 1 carries to 00");
}

void testTFlag() {
    // LDX #$10; LDA #$05; SET; ADC #$03 (zero page 0x10 += 3, A untouched); SET; ORA #$F0; AND #$0F
    Rig r({0xA2, 0x10, 0xA9, 0x05, 0x18, 0xF4, 0x69, 0x03, 0xF4, 0x09, 0xF0, 0x29, 0x0F});
    r.setRam(0x10, 0x20);
    r.steps(4);
    check((r.st().p & HuC6280::T) != 0, "SET sets T");
    const int cycles = r.steps(1);
    check(r.ram(0x10) == 0x23 && r.st().a == 0x05, "with T, ADC adds to the zero page byte at X and not to A");
    check(cycles == 2 + 3 + 0, "with T, ADC takes three cycles more");
    check(!(r.st().p & HuC6280::T), "T lasts one instruction");
    r.steps(2);
    check(r.ram(0x10) == 0xF3, "with T, ORA too");
    r.steps(1);
    check(r.st().a == 0x05, "without T, AND works on A again");
}

void testBits() {
    // SMB3 $10; RMB0 $10; BBS3 $10,+2; LDA #1 (skipped); BBR0 $10,+2; LDA #2 (skipped); LDA #3
    Rig r({0xB7, 0x10, 0x07, 0x10, 0xBF, 0x10, 0x02, 0xA9, 0x01, 0x0F, 0x10, 0x02, 0xA9, 0x02, 0xA9, 0x03});
    r.setRam(0x10, 0x01);
    r.steps(2);
    check(r.ram(0x10) == 0x08, "SMB3 and RMB0");
    const int taken = r.steps(1);
    check(r.st().pc == 0xE009 && taken == 8, "BBS3 taken: 6 cycles and 2 more");
    r.steps(2);
    check(r.st().a == 0x03, "BBR0 taken");

    // LDA #$0F; TSB $20; TRB $21; TST #$80,$22
    Rig b({0xA9, 0x0F, 0x04, 0x20, 0x14, 0x21, 0x83, 0x80, 0x22});
    b.setRam(0x20, 0xC0);
    b.setRam(0x21, 0xFF);
    b.setRam(0x22, 0x40);
    b.steps(2);
    check(b.ram(0x20) == 0xCF && (b.st().p & HuC6280::Z) && (b.st().p & HuC6280::N), "TSB sets A's bits; Z as A & M; N V from M");
    b.steps(1);
    check(b.ram(0x21) == 0xF0 && !(b.st().p & HuC6280::Z), "TRB clears A's bits");
    b.steps(1);
    check((b.st().p & HuC6280::Z) && (b.st().p & HuC6280::V) && !(b.st().p & HuC6280::N), "TST: Z from the mask, N V from memory");
}

void testSwaps() {
    // LDA #1; LDX #2; LDY #3; SAX; SAY; SXY; CLA; CLX; CLY
    Rig r({0xA9, 0x01, 0xA2, 0x02, 0xA0, 0x03, 0x22, 0x42, 0x02, 0x62, 0x82, 0xC2});
    r.steps(4);
    check(r.st().a == 2 && r.st().x == 1, "SAX");
    r.steps(1);
    check(r.st().a == 3 && r.st().y == 2, "SAY");
    r.steps(1);
    check(r.st().x == 2 && r.st().y == 1, "SXY");
    const uint8_t p = r.st().p;
    r.steps(3);
    check(r.st().a == 0 && r.st().x == 0 && r.st().y == 0 && r.st().p == p, "CLA CLX CLY clear and leave the flags");
}

void testCalls() {
    // E000: BSR +3 -> E005; E002: LDA #$11; E004: NOP... E005: LDX #$22; RTS
    Rig r({0x44, 0x03, 0xA9, 0x11, 0xEA, 0xA2, 0x22, 0x60});
    const int bsr = r.steps(1);
    check(r.st().pc == 0xE005 && bsr == 8, "BSR: 8 cycles to its target");
    check(r.ram(0x1FF) == 0xE0 && r.ram(0x1FE) == 0x01, "BSR pushes its last byte's address on the stack at 0x2100");
    r.steps(2);
    check(r.st().pc == 0xE002, "RTS returns after the BSR");
    r.steps(1);
    check(r.st().a == 0x11 && r.st().x == 0x22, "the call ran");

    // JMP ($E0FF) reads its two bytes across the page; JMP ($E010,X)
    Rig j({0x6C, 0xFF, 0xE0});
    j.bus.memory[0xFF] = 0x34;
    j.bus.memory[0x100] = 0xE1;
    j.steps(1);
    check(j.st().pc == 0xE134, "JMP (abs) without the 6502's page bug");
    Rig k({0xA2, 0x04, 0x7C, 0x10, 0xE0});
    k.bus.memory[0x14] = 0x78;
    k.bus.memory[0x15] = 0xE5;
    k.steps(2);
    check(k.st().pc == 0xE578, "JMP (abs,X)");

    // PHX; PHY; PLA; PLA
    Rig s({0xA2, 0x0A, 0xA0, 0x0B, 0xDA, 0x5A, 0x68, 0xFA});
    s.steps(5);
    check(s.st().a == 0x0B, "PHY then PLA");
    s.steps(1);
    check(s.st().x == 0x0A && s.st().s == 0xFF, "PHX then PLX");
}

void testBlockTransfers() {
    // op $20ss,$2040,#4 over the bytes A0..A7 at 0x2010..0x2017.
    auto run = [](uint8_t op, uint8_t source, int* cycles = nullptr) {
        auto r = std::make_unique<Rig>(std::vector<uint8_t>{op, source, 0x20, 0x40, 0x20, 0x04, 0x00});
        for (int i = 0; i < 8; ++i) r->setRam(static_cast<uint16_t>(0x10 + i), static_cast<uint8_t>(0xA0 + i));
        const int c = r->steps(1);
        if (cycles) *cycles = c;
        return r;
    };
    int cycles = 0;
    auto r = run(0x73, 0x10, &cycles);
    check(r->ram(0x40) == 0xA0 && r->ram(0x43) == 0xA3 && r->ram(0x44) == 0, "TII copies upwards");
    check(cycles == 17 + 6 * 4, "TII: 17 cycles and 6 a byte");
    r = run(0xC3, 0x17);
    check(r->ram(0x40) == 0xA7 && r->ram(0x3D) == 0xA4 && r->ram(0x41) == 0, "TDD copies downwards");
    r = run(0xD3, 0x10);
    check(r->ram(0x40) == 0xA3 && r->ram(0x41) == 0x00, "TIN: every byte to the same address (a port)");
    r = run(0xE3, 0x10);
    check(r->ram(0x40) == 0xA2 && r->ram(0x41) == 0xA3 && r->ram(0x42) == 0x00, "TIA: to two addresses in turn (the VDC's data)");
    r = run(0xF3, 0x10);
    check(r->ram(0x40) == 0xA0 && r->ram(0x41) == 0xA1 && r->ram(0x42) == 0xA0 && r->ram(0x43) == 0xA1, "TAI: from two addresses in turn");
}

void testVideoWrites() {
    // ST0 #$05; ST1 #$34; ST2 #$12; LDA $0000 (the VDC, through MPR0)
    Rig r({0x03, 0x05, 0x13, 0x34, 0x23, 0x12, 0xAD, 0x00, 0x00});
    const int st0 = r.steps(1);
    r.steps(2);
    check(r.bus.writes.size() == 3 && r.bus.writes[0] == std::make_pair(0x1FE000u, uint8_t{0x05}) &&
              r.bus.writes[1] == std::make_pair(0x1FE002u, uint8_t{0x34}) && r.bus.writes[2] == std::make_pair(0x1FE003u, uint8_t{0x12}),
          "ST0 ST1 ST2 write to the VDC");
    check(st0 == 5, "ST0: 4 cycles and the video chip's wait state");
    const int lda = r.steps(1);
    check(lda == 6, "LDA from the VDC: 5 cycles and the wait state");
}

void testTimer() {
    // LDA #2; STA $0C00 (reload); LDA #1; STA $0C01 (on); CLI; loop: BRA loop
    Rig r({0xA9, 0x02, 0x8D, 0x00, 0x0C, 0xA9, 0x01, 0x8D, 0x01, 0x0C, 0x58, 0x80, 0xFE});
    r.bus.memory[0x1FFA] = 0x00;
    r.bus.memory[0x1FFB] = 0xF0;  // the timer's vector: 0xF000
    r.bus.memory[0x1000] = 0x40;  // RTI
    r.steps(5);
    check(r.st().timerOn && r.st().timerCounter == 2, "the timer starts from its reload value");
    check(r.bus.writes.empty(), "the timer's registers do not reach the bus");
    uint64_t start = r.st().clock;
    while (r.st().pc != 0xF000 && r.st().clock - start < 100000) r.cpu.step();
    const uint64_t took = r.st().clock - start;
    check(r.st().pc == 0xF000, "the timer interrupts through 0xFFFA");
    check(took >= 3u * HuC6280::kTimerClocks - 40 && took <= 3u * HuC6280::kTimerClocks + 40,
          "it fires after (reload + 1) ticks of 1024 cycles at 7.16 MHz (" + std::to_string(took) + " clocks)");
    check((r.cpu.read(0x1403) & HuC6280::TimerIrq) != 0, "0x1403 shows the timer's request");
    r.cpu.write(0x1403, 0);
    check((r.cpu.read(0x1403) & HuC6280::TimerIrq) == 0, "a write to 0x1403 acknowledges it");
    r.cpu.write(0x1402, HuC6280::TimerIrq);
    check((r.cpu.read(0x1402) & 7) == HuC6280::TimerIrq, "0x1402 reads back its mask");
}

void testInterrupts() {
    // CLI; NOP; NOP...
    Rig r({0x58, 0xEA, 0xEA, 0xEA, 0x00, 0xEA});
    r.bus.memory[0x1FF8] = 0x00;
    r.bus.memory[0x1FF9] = 0xF1;  // IRQ1 (the VDC): 0xF100
    r.bus.memory[0x1FF6] = 0x00;
    r.bus.memory[0x1FF7] = 0xF2;  // IRQ2 and BRK: 0xF200
    r.bus.memory[0x1100] = 0x40;  // RTI
    r.steps(1);
    r.cpu.setIrq(HuC6280::Irq1, true);
    r.cpu.write(0x1402, HuC6280::Irq1);  // masked
    r.steps(1);
    check(r.st().pc == 0xE002, "a masked line does not interrupt");
    r.cpu.write(0x1402, 0);
    const int cycles = r.steps(1);
    check(r.st().pc == 0xF100 && cycles == 8, "IRQ1 through 0xFFF8, in 8 cycles");
    check((r.st().p & HuC6280::I) && !(r.ram(0x1FD) & HuC6280::B), "the interrupt sets I and pushes P without B");
    r.cpu.setIrq(HuC6280::Irq1, false);
    r.steps(1);
    check(r.st().pc == 0xE002 && !(r.st().p & HuC6280::I), "RTI returns with I as it was");
    r.steps(2);
    r.steps(1);  // BRK
    check(r.st().pc == 0xF200 && (r.ram(0x1FD) & HuC6280::B), "BRK through 0xFFF6 with B pushed");
    check(r.ram(0x1FE) == 0x06 && r.ram(0x1FF) == 0xE0, "BRK returns past its signature byte");

    // The timer before IRQ1 before IRQ2.
    Rig p({0x58, 0xEA});
    p.bus.memory[0x1FFA] = 0x00;
    p.bus.memory[0x1FFB] = 0xF3;
    p.bus.memory[0x1FF8] = 0x00;
    p.bus.memory[0x1FF9] = 0xF1;
    p.steps(1);
    p.cpu.setIrq(HuC6280::Irq2, true);
    p.cpu.setIrq(HuC6280::Irq1, true);
    p.st().timerPending = HuC6280::TimerIrq;
    p.steps(1);
    check(p.st().pc == 0xF300, "the timer first");
}

void testSpeed() {
    // CSH; NOP; CSL; NOP
    Rig r({0xD4, 0xEA, 0x54, 0xEA}, false);
    check(r.cpu.step() == 3 * HuC6280::kSlowClocks, "CSH is itself at the old speed");
    check(r.cpu.step() == 2 * HuC6280::kFastClocks, "after CSH, 7.16 MHz");
    r.cpu.step();
    check(r.cpu.step() == 2 * HuC6280::kSlowClocks, "after CSL, 1.79 MHz");
}

void testProgram() {
    // The sum of 1..100 in 16 bits, a loop of ADC with carry into the high byte:
    //   STZ $00; STZ $01 (the sum, low and high); LDY #100
    //   loop: TYA; CLC; ADC $00; STA $00; BCC +2; INC $01; DEY; BNE loop; then BRA .
    Rig r({0x64, 0x00, 0x64, 0x01, 0xA0, 0x64,
           0x98, 0x18, 0x65, 0x00, 0x85, 0x00, 0x90, 0x02, 0xE6, 0x01, 0x88, 0xD0, 0xF3, 0x80, 0xFE});
    for (int i = 0; i < 2000 && r.st().pc != 0xE013; ++i) r.cpu.step();
    check(r.ram(0) + 256 * r.ram(1) == 5050, "a loop: 1 + 2 + ... + 100 = 5050");
}

void testCycleTable() {
    struct Case { std::vector<uint8_t> code; int cycles; const char* what; };
    const Case cases[] = {
        {{0xA5, 0x00}, 4, "LDA zp: 4 cycles (one more than the 6502)"},
        {{0xAD, 0x00, 0x30}, 5, "LDA abs: 5"},
        {{0xB1, 0x00}, 7, "LDA (zp),Y: 7"},
        {{0xE6, 0x00}, 6, "INC zp: 6"},
        {{0x20, 0x00, 0xE1}, 7, "JSR: 7"},
        {{0x48}, 3, "PHA: 3"},
        {{0x68}, 4, "PLA: 4"},
        {{0x80, 0x00}, 4, "BRA: 4"},
        {{0xD0, 0x00}, 2, "BNE not taken: 2"},
        {{0xF0, 0x00}, 4, "BEQ taken: 4"},  // Z set below, for both
        {{0x53, 0x01}, 5, "TAM: 5"},
        {{0x43, 0x01}, 4, "TMA: 4"},
        {{0xFB}, 2, "an opcode the chip does not have: a 2-cycle NOP"},
    };
    for (const Case& c : cases) {
        Rig r(c.code);
        if (c.code[0] == 0xF0 || c.code[0] == 0xD0) r.st().p |= HuC6280::Z;
        r.setRam(1, 0x30);  // the zero page pointer at 0x00 to RAM-like 0x3000, not the I/O page
        check(r.steps(1) == c.cycles, c.what);
    }
}


// The video chips, written to as the processor would (through their ports).
struct Video {
    HuC6260 vce;
    HuC6270 vdc{vce};
    std::unique_ptr<plum::VideoFrame> frame = std::make_unique<plum::VideoFrame>();
    Video() {
        vce.reset();
        vdc.reset();
    }
    void reg(uint8_t r, uint16_t v) {
        vdc.write(0, r);
        vdc.write(2, static_cast<uint8_t>(v));
        vdc.write(3, static_cast<uint8_t>(v >> 8));
    }
    void vram(uint16_t at, const std::vector<uint16_t>& words) {
        reg(0x00, at);
        vdc.write(0, 0x02);
        for (uint16_t w : words) {
            vdc.write(2, static_cast<uint8_t>(w));
            vdc.write(3, static_cast<uint8_t>(w >> 8));
        }
    }
    void color(uint16_t index, uint16_t grb) {
        vce.write(2, static_cast<uint8_t>(index));
        vce.write(3, static_cast<uint8_t>(index >> 8));
        vce.write(4, static_cast<uint8_t>(grb));
        vce.write(5, static_cast<uint8_t>(grb >> 8));
    }
    // A whole frame, as the machine will run it (without a processor).
    void runFrame() {
        vdc.startFrame();
        for (int line = 0; line < vce.linesPerFrame(); ++line) {
            vdc.startLine();
            vdc.renderLine(line, frame.get());
        }
    }
    uint32_t pixel(int x, int y) const { return frame->pixel(x, y); }
};

constexpr uint16_t kRed = 0x038, kGreen = 0x1C0, kBlue = 0x007, kWhite = 0x1FF;
constexpr uint32_t kRgbRed = 0xFFFF0000, kRgbGreen = 0xFF00FF00, kRgbBlue = 0xFF0000FF, kRgbWhite = 0xFFFFFFFF;

void testVce() {
    HuC6260 vce;
    vce.reset();
    vce.write(0x402, 0x10);
    vce.write(0x403, 0x01);  // colour 0x110
    vce.write(0x404, 0xFF);
    vce.write(0x405, 0x01);
    vce.write(0x404, 0x38);
    vce.write(0x405, 0x00);
    check(vce.state().colors[0x110] == 0x1FF && vce.state().colors[0x111] == 0x038, "VCE: the colour table address moves on with each high byte");
    check(vce.rgb(0x110) == kRgbWhite && vce.rgb(0x111) == kRgbRed, "VCE: 9-bit colours, GGGRRRBBB");
    vce.write(0x402, 0x10);
    vce.write(0x403, 0x01);
    check(vce.read(0x404) == 0xFF && vce.read(0x405) == 0xFF && vce.read(0x404) == 0x38, "VCE: colours read back");
    vce.write(0x400, 0x01);
    check(vce.clocksPerDot() == 3, "VCE: the 7.16 MHz dot clock");
    vce.write(0x400, 0x04);
    check(vce.linesPerFrame() == 263, "VCE: 263 lines with control bit 2");
}

void testVram() {
    Video v;
    v.vram(0x1000, {0x1234, 0x5678});
    check(v.vdc.state().vram[0x1000] == 0x1234 && v.vdc.state().vram[0x1001] == 0x5678, "VDC: VRAM written through VWR, MAWR moving on by 1");
    v.reg(0x05, 0x0800);  // increment 32
    v.vram(0x2000, {0xAAAA, 0xBBBB});
    check(v.vdc.state().vram[0x2020] == 0xBBBB, "VDC: CR's increment of 32");
    v.reg(0x05, 0);
    v.reg(0x01, 0x1000);  // MARR
    v.vdc.write(0, 0x02);
    const uint8_t lo = v.vdc.read(2), hi = v.vdc.read(3);
    const uint8_t lo2 = v.vdc.read(2), hi2 = v.vdc.read(3);
    check(lo == 0x34 && hi == 0x12 && lo2 == 0x78 && hi2 == 0x56, "VDC: VRAM read through VRR, fetched ahead");

    // VRAM to VRAM DMA: 3 words from 0x1000 to 0x3000, its interrupt on.
    v.vram(0x1002, {0x9ABC});
    v.reg(0x0F, 0x0002);
    v.reg(0x10, 0x1000);
    v.reg(0x11, 0x3000);
    v.reg(0x12, 2);
    check(v.vdc.state().vram[0x3000] == 0x1234 && v.vdc.state().vram[0x3002] == 0x9ABC, "VDC: the VRAM DMA copies LENR + 1 words");
    check(v.vdc.irq(), "VDC: and interrupts when it is done");
    check((v.vdc.read(0) & HuC6270::DmaDone) && !v.vdc.irq(), "VDC: reading the status clears it");
}

// A background of tiles 0x100 (palette 1) whose left four columns are colour 1.
void setUpBackground(Video& v) {
    v.color(0, kBlue);         // the background's colour 0: the backdrop
    v.color(0x11, kRed);       // palette 1, colour 1
    v.color(0x100, kWhite);    // the overscan
    v.color(0x101, kGreen);    // sprite palette 0, colour 1
    v.vram(0, std::vector<uint16_t>(32 * 32, 0x1100));
    v.vram(0x1000, {0x00F0, 0x00F0, 0x00F0, 0x00F0, 0x00F0, 0x00F0, 0x00F0, 0x00F0, 0, 0, 0, 0, 0, 0, 0, 0});
    v.reg(0x05, 0x0080);  // the background on
}

void testBackground() {
    Video v;
    setUpBackground(v);
    v.runFrame();
    check(v.frame->width == 256 && v.frame->height == 240, "VDC: a 256 by 240 frame with the usual registers");
    check(v.pixel(0, 0) == kRgbRed && v.pixel(3, 0) == kRgbRed, "background: a tile's colour 1 through its palette");
    check(v.pixel(4, 0) == kRgbBlue && v.pixel(7, 239) == kRgbBlue, "background: colour 0 shows the backdrop");
    check(v.pixel(8, 100) == kRgbRed && v.pixel(255, 239) == kRgbBlue, "background: the map's tiles across the screen");
    check(v.frame->info[0].layer == plum::Layer::Back && v.frame->info[0].source == 0x100, "background: each pixel says its layer and tile");

    v.reg(0x07, 4);  // BXR
    v.runFrame();
    check(v.pixel(0, 0) == kRgbBlue && v.pixel(4, 0) == kRgbRed, "background: BXR scrolls it");

    // A shorter display: 224 lines from 8 lines further down, the rest the overscan.
    v.reg(0x0C, 0x1702);
    v.reg(0x0D, 223);
    v.runFrame();
    check(v.pixel(4, 7) == kRgbWhite && v.pixel(4, 8) == kRgbRed && v.pixel(4, 231) == kRgbRed && v.pixel(4, 232) == kRgbWhite,
          "VDC: lines outside the display show the overscan colour");
}

void testRasterInterrupts() {
    Video v;
    setUpBackground(v);
    v.reg(0x05, 0x0080 | 0x04 | 0x08);  // raster and vertical blank interrupts
    v.reg(0x06, 64 + 10);
    v.vdc.startFrame();
    int rasterLine = -1, vblankLine = -1;
    for (int line = 0; line < 262; ++line) {
        v.vdc.startLine();
        if (v.vdc.irq()) {
            const uint8_t status = v.vdc.read(0);
            if (status & HuC6270::Raster) rasterLine = line;
            if (status & HuC6270::VBlank) vblankLine = line;
            // A split: the lines from the interrupt on scrolled by 4.
            if (status & HuC6270::Raster) v.reg(0x07, 4);
        }
        v.vdc.renderLine(line, v.frame.get());
    }
    check(rasterLine == HuC6270::kFirstLine + 10, "RCR 74: the interrupt on the display's 11th line (" + std::to_string(rasterLine) + ")");
    check(vblankLine == HuC6270::kFirstLine + 240, "the vertical blank interrupt after the display's last line (" + std::to_string(vblankLine) + ")");
    check(v.pixel(4, 9) == kRgbBlue && v.pixel(4, 10) == kRgbRed, "a raster split changes the scroll from its line");

    // BYR written mid-frame: the next line shows the map's line BYR + 1.
    Video y;
    setUpBackground(y);
    y.vram(0x40, std::vector<uint16_t>(32, 0x1000 | 0x101));  // map row 2: tile 0x101, palette 1
    y.vram(0x1010, {0, 0, 0, 0, 0, 0, 0, 0x00FF, 0, 0, 0, 0, 0, 0, 0, 0});  // its last line solid
    y.vdc.startFrame();
    for (int line = 0; line < 262; ++line) {
        y.vdc.startLine();
        if (line == HuC6270::kFirstLine + 50) y.reg(0x08, 22);
        y.vdc.renderLine(line, y.frame.get());
    }
    check(y.pixel(4, 49) == kRgbBlue && y.pixel(4, 50) == kRgbRed && y.pixel(4, 51) == kRgbBlue,
          "BYR 22 written mid-frame: the next line shows the map's line 23, its only solid one");
}

void testSprites() {
    Video v;
    setUpBackground(v);
    v.reg(0x05, 0x00C0 | 0x01 | 0x02);  // background, sprites, collision and overflow interrupts
    std::vector<uint16_t> pattern(64, 0);
    for (int i = 0; i < 16; ++i) pattern[static_cast<size_t>(i)] = 0xFFFF;  // plane 0: colour 1
    v.vram(0x4000, pattern);
    // Sprite 0 at the display's top left corner, 16 by 16, in front.
    v.vram(0x7F00, {64, 32, 0x4000 >> 5, 0x0080});
    v.reg(0x13, 0x7F00);  // SATB: copied at the next vertical blank
    v.runFrame();
    check(v.vdc.state().sat[1] == 32, "the SATB DMA copies the table at the vertical blank");
    v.runFrame();
    check(v.pixel(0, 0) == kRgbGreen && v.pixel(15, 15) == kRgbGreen, "a 16 by 16 sprite in front of the background");
    check(v.pixel(16, 0) == kRgbRed && v.pixel(0, 16) == kRgbRed, "and only there");
    check(v.frame->info[0].layer == plum::Layer::Sprite && v.frame->sprites[0] == kRgbGreen, "its pixels say they are a sprite's");

    // Behind the background: only through its colour 0.
    v.vram(0x7F03, {0x0000});
    v.reg(0x13, 0x7F00);
    v.runFrame();
    v.runFrame();
    check(v.pixel(0, 0) == kRgbRed && v.pixel(4, 0) == kRgbGreen, "a sprite behind the background shows through colour 0");

    // Sprite 1 over sprite 0: a collision; sprite 0 in front.
    v.vram(0x7F00, {64, 32, 0x4000 >> 5, 0x0080, 64 + 8, 32 + 8, 0x4000 >> 5, 0x0081});
    v.color(0x111, kRed);
    v.reg(0x13, 0x7F00);
    v.runFrame();
    v.vdc.read(0);
    v.runFrame();
    check((v.vdc.state().status & HuC6270::Collision) != 0, "sprite 0 touching another sets the collision flag");
    check(v.pixel(10, 10) == kRgbGreen && v.pixel(20, 20) == kRgbRed, "a lower numbered sprite is in front");

    // 17 sprites on one line: the overflow flag, and the 17th not drawn.
    std::vector<uint16_t> sat;
    for (int n = 0; n < 17; ++n) {
        const uint16_t x = static_cast<uint16_t>(32 + n * 15);
        sat.insert(sat.end(), {static_cast<uint16_t>(64 + 100), x, 0x4000 >> 5, 0x0080});
    }
    v.vram(0x7F00, sat);
    v.reg(0x13, 0x7F00);
    v.runFrame();
    v.vdc.read(0);
    v.runFrame();
    check((v.vdc.state().status & HuC6270::Overflow) != 0, "more than 16 sprites on a line: overflow");
    check(v.pixel(15 * 15 + 2, 100) == kRgbGreen && v.pixel(16 * 15 + 15, 100) != kRgbGreen, "the first 16 are drawn, the 17th not");

    // A 32 by 32 sprite, flipped: its cells swap.
    Video w;
    setUpBackground(w);
    w.reg(0x05, 0x00C0);
    std::vector<uint16_t> cells(64 * 4, 0);
    for (int i = 0; i < 16; ++i) cells[static_cast<size_t>(64 + i)] = 0xFFFF;  // only the top right cell: colour 1
    w.vram(0x4000, cells);
    w.vram(0x7F00, {64, 32, 0x4000 >> 5, 0x0080 | 0x0100 | 0x1000});
    w.reg(0x13, 0x7F00);
    w.runFrame();
    w.runFrame();
    check(w.pixel(16, 0) == kRgbGreen && w.pixel(0, 0) == kRgbRed && w.pixel(16, 16) != kRgbGreen, "a 32 by 32 sprite's cells");
    w.vram(0x7F03, {0x0080 | 0x0100 | 0x1000 | 0x0800});
    w.reg(0x13, 0x7F00);
    w.runFrame();
    w.runFrame();
    check(w.pixel(0, 0) == kRgbGreen && w.pixel(16, 0) == kRgbRed, "flipped across, its cells swap sides");
}

// Channel `ch` on, with a waveform of 16 high samples and 16 low ones.
void squareWave(Psg& psg, int ch, uint16_t frequency, uint8_t volume = 31) {
    psg.write(0, static_cast<uint8_t>(ch));
    psg.write(1, 0xFF);
    psg.write(4, 0x40);  // DDA with the channel off: rewind the waveform's position
    psg.write(4, 0x00);
    for (int i = 0; i < 32; ++i) psg.write(6, i < 16 ? 31 : 0);
    psg.write(2, static_cast<uint8_t>(frequency));
    psg.write(3, static_cast<uint8_t>(frequency >> 8));
    psg.write(5, 0xFF);
    psg.write(4, static_cast<uint8_t>(0x80 | volume));
}

// Times a channel's left samples go from below zero to zero or above.
int risingEdges(const std::vector<int16_t>& samples, int side = 0) {
    int edges = 0;
    for (size_t i = static_cast<size_t>(side) + 2; i < samples.size(); i += 2)
        if (samples[i - 2] < 0 && samples[i] >= 0) ++edges;
    return edges;
}

void testPsg() {
    Psg psg;
    psg.reset();
    psg.setSampleRate(48000);
    squareWave(psg, 0, 0x100);
    psg.run(21477272);  // a second
    const size_t count = psg.samples().size();
    check(count >= 2 * 47990 && count <= 2 * 48010, "PSG: a second of stereo samples at 48 kHz (" + std::to_string(count / 2) + ")");
    const int edges = risingEdges(psg.samples());
    // 3.58 MHz / (32 steps * 256) = 437 Hz.
    check(edges >= 435 && edges <= 439, "PSG: a waveform at period 0x100 plays at 437 Hz (" + std::to_string(edges) + ")");
    int16_t peak = 0;
    for (int16_t v : psg.samples()) peak = std::max<int16_t>(peak, v);
    check(peak > 4000, "PSG: full volume is loud (" + std::to_string(peak) + ")");

    psg.clearSamples();
    psg.write(5, 0xF0);  // the right side off
    psg.run(21477272 / 60);
    int16_t right = 0, left = 0;
    for (size_t i = 0; i < psg.samples().size(); i += 2) {
        left = std::max<int16_t>(left, psg.samples()[i]);
        right = std::max<int16_t>(right, psg.samples()[i + 1]);
    }
    check(left > 4000 && right == 0, "PSG: a channel's balance per side");

    psg.clearSamples();
    psg.write(5, 0xFF);
    psg.write(4, 0x80 | 16);
    psg.run(21477272 / 60);
    // The first sample still holds the end of the last run.
    int16_t half = 0;
    for (size_t i = 2; i < psg.samples().size(); ++i) half = std::max<int16_t>(half, psg.samples()[i]);
    check(half < peak / 8 && half > 0, "PSG: volume 16 of 31 is 22.5 dB down (" + std::to_string(half) + ")");

    // DDA: the channel plays the sample written last.
    psg.clearSamples();
    psg.write(4, 0x80 | 0x40 | 31);
    psg.write(6, 31);
    psg.run(21477272 / 60);
    bool steady = true;
    for (size_t i = 2; i < psg.samples().size(); ++i) steady = steady && psg.samples()[i] > 1000;
    check(steady, "PSG: DDA holds its sample");
    check(psg.channelSample(0) == 15, "PSG: DDA sample 31 is the top of the range");

    // Noise on channel 5.
    Psg noise;
    noise.reset();
    noise.write(0, 4);
    noise.write(1, 0xFF);
    noise.write(5, 0xFF);
    noise.write(7, 0x80 | 0x1C);
    noise.write(4, 0x80 | 31);
    noise.run(21477272 / 30);
    int ups = risingEdges(noise.samples());
    check(ups > 50, "PSG: channel 5's noise (" + std::to_string(ups) + " rises)");

    // Off: silence.
    Psg off;
    off.reset();
    squareWave(off, 2, 0x80, 31);
    off.write(4, 0x1F);
    off.run(21477272 / 60);
    bool silent = true;
    for (int16_t v : off.samples()) silent = silent && v == 0;
    check(silent, "PSG: a channel off is silent");
}

void testPads() {
    Pads pads;
    pads.reset();
    plum::PadState p;
    p.up = true;
    p.start = true;
    pads.setPad(0, p);
    pads.write(1);  // SEL: the cross
    check((pads.read() & 0x0F) == 0x0E, "pad: Up held reads bit 0 low");
    pads.write(0);  // the buttons
    check((pads.read() & 0x0F) == 0x07, "pad: Run held reads bit 3 low");
    check((pads.read() & 0xF0) == 0xB0, "pad: a Japanese PC Engine without a CD (bit 6 low)");
    pads.setJapanese(false);
    check((pads.read() & 0x40) == 0x40, "pad: a TurboGrafx-16 reads bit 6 high");
    pads.write(2);
    check((pads.read() & 0x0F) == 0, "pad: with CLR held its four lines read low");

    // The multitap: CLR back to pad 1, then each rise of SEL to the next.
    pads.setMultitap(true);
    plum::PadState second;
    second.left = true;
    pads.setPad(1, second);
    pads.write(3);
    pads.write(1);
    check((pads.read() & 0x0F) == 0x0E, "multitap: pad 1 first");
    pads.write(0);
    pads.write(1);
    check((pads.read() & 0x0F) == 0x07, "multitap: then pad 2 (Left held)");
    for (int i = 0; i < 4; ++i) {
        pads.write(0);
        pads.write(1);
    }
    check((pads.read() & 0x0F) == 0x0F, "multitap: past pad 5, nothing");
}

// A HuCard of 8 KB that sets the pages, plays a square wave on the PSG's first channel,
// sets a red backdrop and the VDC's vertical blank interrupt, whose handler counts frames
// at 0x2000 and makes the count the backdrop's colour. (plumemu-headless's tests run it too: core_tests --write-card.)
std::vector<uint8_t> countingCard() {
    std::vector<uint8_t> rom(0x2000, 0xEA);
    const std::vector<uint8_t> code = {
        0x78, 0xD4, 0xA9, 0xFF, 0x53, 0x01, 0xA9, 0xF8, 0x53, 0x02, 0xA2, 0xFF, 0x9A, 0x64, 0x00,
        // The PSG: channel 0, both balances full, period 0x80, its waveform 16 high and 16 low.
        0x9C, 0x00, 0x08, 0xA9, 0xFF, 0x8D, 0x01, 0x08, 0x8D, 0x05, 0x08, 0xA9, 0x80, 0x8D, 0x02, 0x08,
        0x9C, 0x03, 0x08, 0x9C, 0x04, 0x08, 0xA2, 0x20,
        0xA9, 0x1F, 0xE0, 0x11, 0xB0, 0x02, 0xA9, 0x00, 0x8D, 0x06, 0x08, 0xCA, 0xD0, 0xF2,
        0xA9, 0x9F, 0x8D, 0x04, 0x08,
        // The backdrop red, the background and the vertical blank interrupt on.
        0x9C, 0x02, 0x04, 0x9C, 0x03, 0x04, 0xA9, 0x38, 0x8D, 0x04, 0x04, 0x9C, 0x05, 0x04,
        0x03, 0x05, 0x13, 0x88, 0x23, 0x00,
        0xA9, 0x05, 0x8D, 0x02, 0x14, 0x58, 0x80, 0xFE};
    std::copy(code.begin(), code.end(), rom.begin());
    // The handler: the VDC's status read (which lets go of the interrupt), the count one
    // more, and the count as the backdrop's colour.
    const std::vector<uint8_t> handler = {0xAD, 0x00, 0x00, 0xE6, 0x00, 0x9C, 0x02, 0x04, 0x9C, 0x03, 0x04,
                                          0xA5, 0x00, 0x8D, 0x04, 0x04, 0x9C, 0x05, 0x04, 0x40};
    std::copy(handler.begin(), handler.end(), rom.begin() + 0x100);
    rom[0x1FF8] = 0x00;
    rom[0x1FF9] = 0xE1;
    rom[0x1FFE] = 0x00;
    rom[0x1FFF] = 0xE0;
    return rom;
}

uint32_t frameHash(const plum::VideoFrame& f) {
    uint32_t h = 2166136261u;
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x) {
            h ^= f.pixel(x, y);
            h *= 16777619u;
        }
    return h;
}

void testMachine() {
    {  // Cheats: the RAM's address as bank and offset, as libretro's lists write it, or logical.
        plum::CheatPatch a, b, c;
        std::string why;
        check(decodeCheat("F80DB4:0F", &a, &why) && decodeCheat("1f0db4:0f", &b, &why) && decodeCheat("2DB4:0F", &c, &why) &&
                  a.address == 0xDB4 && b.address == 0xDB4 && c.address == 0xDB4 && b.value == 0x0F,
              "machine: cheats, in all three ways of writing the address");
        check(!decodeCheat("1E0DB4:0F", &a, &why) && !decodeCheat("F80DB4", &a, &why), "machine: and a bad one refused");
    }
    {  // A System Card is the CD's BIOS, not a game: the mark it looks for on discs is in it.
        std::vector<uint8_t> card(0x40000, 0xFF);
        const char mark[] = "PC Engine CD-ROM SYSTEM";
        std::copy(mark, mark + sizeof mark - 1, card.begin() + 0x3000);
        check(isSystemCard(card) && !isSystemCard(countingCard()), "machine: a System Card is told from a game");
    }
    PcEngine pce;
    std::string error;
    check(!pce.loadRom(std::vector<uint8_t>(100, 0), &error) && !error.empty(), "machine: too small to be a HuCard");
    check(pce.loadRom(countingCard(), &error), "machine: a HuCard loads");
    pce.setSampleRate(48000);
    for (int i = 0; i < 10; ++i) pce.runFrame();
    check(pce.ram()[0] >= 9 && pce.ram()[0] <= 10, "machine: the vertical blank interrupt once a frame (" + std::to_string(pce.ram()[0]) + ")");
    {
        PcEngine first;
        first.loadRom(countingCard());
        first.runFrame();
        check(first.frame().pixel(100, 100) == kRgbRed && first.frame().width == 256, "machine: the card's red backdrop on screen");
        first.runFrame();
        check(first.frame().pixel(100, 100) == 0xFF000024, "machine: then the colour its interrupt sets (count 1: blue 1 of 7)");
    }
    check(risingEdges(pce.audioSamples()) > 100, "machine: and its square wave (" + std::to_string(risingEdges(pce.audioSamples())) + " rises)");
    const double rate = pce.refreshRate();
    check(rate > 59.9 && rate < 60.2, "machine: 60 frames a second (" + std::to_string(rate) + ")");
    const size_t samples = pce.audioSamples().size() / 2;
    check(samples >= 7900 && samples <= 8100, "machine: 48000 samples a second of sound (" + std::to_string(samples) + " in 10 frames)");

    // With its 512-byte header and with its lines reversed (a TurboGrafx-16 card).
    std::vector<uint8_t> headed(512, 0);
    const std::vector<uint8_t> card = countingCard();
    headed.insert(headed.end(), card.begin(), card.end());
    PcEngine other;
    check(other.loadRom(headed) && other.rom() == card, "machine: a copier's 512-byte header goes");
    std::vector<uint8_t> reversed = card;
    for (uint8_t& b : reversed) {
        uint8_t r = 0;
        for (int i = 0; i < 8; ++i) r = static_cast<uint8_t>(r | (((b >> i) & 1) << (7 - i)));
        b = r;
    }
    check(other.loadRom(reversed) && other.rom() == card, "machine: a TurboGrafx-16 card's reversed lines put right");

    // A savestate: the same frames after it as before.
    std::vector<uint8_t> state;
    check(pce.saveState(state), "machine: a savestate saves");
    for (int i = 0; i < 5; ++i) pce.runFrame();
    const uint8_t count = pce.ram()[0];
    const uint32_t hash = frameHash(pce.frame());
    const uint32_t crc = pce.checksum();
    check(pce.loadState(state, &error), "machine: and loads (" + error + ")");
    for (int i = 0; i < 5; ++i) pce.runFrame();
    check(pce.ram()[0] == count && frameHash(pce.frame()) == hash && pce.checksum() == crc, "machine: the same frames after it");
    std::vector<uint8_t> otherGame = card;
    otherGame[0x100] = 1;
    PcEngine wrong;
    wrong.loadRom(otherGame);
    check(!wrong.loadState(state, &error) && error.find("otra HuCard") != std::string::npos, "machine: a state of another card is refused");

    // The 384 KB layout and the bank mirrors.
    std::vector<uint8_t> big(0x60000, 0);
    for (size_t b = 0; b < big.size() / 0x2000; ++b) big[b * 0x2000] = static_cast<uint8_t>(b);
    big[0x1FFF] = 0xE0;
    PcEngine three;
    three.loadRom(big);
    check(three.busRead(0x20u << 13) == 0x00 && three.busRead(0x1Fu << 13) == 0x1F && three.busRead(0x40u << 13) == 0x20 &&
              three.busRead(0x50u << 13) == 0x20,
          "machine: a 384 KB card's banks as the console maps them");
}

// --- The CD ---

// A disc made in memory: track 1 data (LBA 0-39, its sectors' bytes counting from the
// sector's number), track 2 CD audio (LBA 190-389, a square wave).
std::unique_ptr<plum::CdImage> testDisc() {
    std::vector<plum::CdImage::Track> tracks(2);
    tracks[0].number = 1;
    tracks[0].begin = -150;
    tracks[0].start = tracks[0].dataBegin = 0;
    tracks[0].end = tracks[0].dataEnd = 39;
    tracks[0].sectorBytes = 2048;
    tracks[1].number = 2;
    tracks[1].audio = true;
    tracks[1].begin = 40;
    tracks[1].start = tracks[1].dataBegin = 190;
    tracks[1].end = tracks[1].dataEnd = 389;
    tracks[1].offset = 40 * 2048;
    std::vector<uint8_t> data(40 * 2048 + 200 * 2352);
    for (size_t s = 0; s < 40; ++s)
        for (size_t i = 0; i < 2048; ++i) data[s * 2048 + i] = static_cast<uint8_t>(s * 7 + i);
    for (size_t i = 40 * 2048; i < data.size(); i += 4) {
        const int16_t v = ((i / 400) & 1) ? 12000 : -12000;
        for (int ch = 0; ch < 2; ++ch) {
            data[i + ch * 2] = static_cast<uint8_t>(v);
            data[i + ch * 2 + 1] = static_cast<uint8_t>(v >> 8);
        }
    }
    auto disc = std::make_unique<plum::CdImage>();
    disc->openTracks(tracks, data);
    return disc;
}

// A System Card that only waits: its reset vector points at a BRA to itself.
std::vector<uint8_t> waitingCard() {
    std::vector<uint8_t> card(0x2000, 0xFF);
    card[0] = 0x80;  // BRA -2
    card[1] = 0xFE;
    card[0x1FFE] = 0x00;
    card[0x1FFF] = 0xE0;
    return card;
}

constexpr uint32_t kCd = 0x1FF800;

// Sends a command the way the System Card does: select, then each byte with an ACK.
void sendCommand(PcEngine& pce, std::initializer_list<uint8_t> bytes) {
    pce.busWrite(kCd + 0, 0x81);
    for (uint8_t b : bytes) {
        pce.busWrite(kCd + 1, b);
        pce.busWrite(kCd + 2, pce.busRead(kCd + 2) | 0x80);
        pce.busWrite(kCd + 2, pce.busRead(kCd + 2) & 0x7F);
    }
}

// Takes the status and message bytes; the status.
int finishCommand(PcEngine& pce) {
    if (pce.cd().phase() != CdUnit::Phase::Status) return -1;
    const int status = pce.busRead(kCd + 1);
    for (int i = 0; i < 2; ++i) {
        pce.busWrite(kCd + 2, pce.busRead(kCd + 2) | 0x80);
        pce.busWrite(kCd + 2, pce.busRead(kCd + 2) & 0x7F);
    }
    return pce.cd().phase() == CdUnit::Phase::BusFree ? status : -2;
}

std::vector<uint8_t> readAnswer(PcEngine& pce) {
    std::vector<uint8_t> out;
    while (pce.cd().phase() == CdUnit::Phase::DataIn && (pce.busRead(kCd) & 0x40)) out.push_back(pce.busRead(kCd + 8));
    return out;
}

void testCd() {
    PcEngine pce;
    std::string error;
    check(!pce.loadCd(waitingCard(), nullptr, &error) && !error.empty(), "CD: no disc, no game");
    check(pce.loadCd(waitingCard(), testDisc(), &error) && pce.cdMode() && pce.hasSave(), "CD: a System Card and a disc");
    pce.setSampleRate(48000);
    check(pce.busRead(kCd + 0xC1) == 0xAA && pce.busRead(kCd + 0xC2) == 0x55, "CD: the Super System Card's signature");

    // READ (6): two sectors from LBA 3, after the seek; the data-ready interrupt, then done.
    pce.busWrite(kCd + 2, CdUnit::TransferReady | CdUnit::TransferDone);
    sendCommand(pce, {0x08, 0x00, 0x00, 0x03, 0x02, 0x00});
    check(pce.cd().phase() == CdUnit::Phase::DataIn && !(pce.busRead(kCd) & 0x40), "CD: READ seeks first (busy, no data yet)");
    for (int i = 0; i < 3; ++i) pce.runFrame();
    check((pce.busRead(kCd) & 0xF8) == 0xC8 && (pce.busRead(kCd + 3) & 0x40) && pce.cd().irq(),
          "CD: a sector is ready: BSY, REQ and I/O, and its interrupt");
    std::vector<uint8_t> got;
    for (int s = 0; s < 2; ++s) {
        for (int i = 0; i < 50 && !(pce.busRead(kCd) & 0x40); ++i) pce.runFrame();
        std::vector<uint8_t> part = readAnswer(pce);
        got.insert(got.end(), part.begin(), part.end());
    }
    bool same = got.size() == 4096;
    for (size_t i = 0; same && i < got.size(); ++i) same = got[i] == static_cast<uint8_t>((3 + i / 2048) * 7 + i % 2048);
    check(same, "CD: the two sectors' bytes (" + std::to_string(got.size()) + ")");
    check((pce.busRead(kCd + 3) & 0x60) == 0x20, "CD: then the transfer-done interrupt");
    check(finishCommand(pce) == 0, "CD: status good, message, and the bus is free");

    // The table of contents.
    sendCommand(pce, {0xDE, 0x00, 0, 0, 0, 0, 0, 0, 0, 0});
    std::vector<uint8_t> toc = readAnswer(pce);
    check(toc.size() == 2 && toc[0] == 0x01 && toc[1] == 0x02 && finishCommand(pce) == 0, "CD: the first and last tracks");
    sendCommand(pce, {0xDE, 0x02, 0x02, 0, 0, 0, 0, 0, 0, 0});
    toc = readAnswer(pce);
    check(toc.size() == 4 && toc[0] == 0x00 && toc[1] == 0x04 && toc[2] == 0x40 && toc[3] == 0x00 && finishCommand(pce) == 0,
          "CD: track 2 starts at 00:04:40, audio");
    sendCommand(pce, {0xDE, 0x02, 0x01, 0, 0, 0, 0, 0, 0, 0});
    toc = readAnswer(pce);
    check(toc.size() == 4 && toc[3] == 0x04 && finishCommand(pce) == 0, "CD: track 1 is data");

    // CD audio: track 2 from its start, by track number; it plays after the seek.
    sendCommand(pce, {0xD8, 0x01, 0x02, 0, 0, 0, 0, 0, 0, 0x80});
    for (int i = 0; i < 3; ++i) pce.runFrame();
    check(finishCommand(pce) == 0 && pce.cd().audio() == CdUnit::Audio::Playing, "CD audio: plays from track 2");
    pce.clearAudio();
    for (int i = 0; i < 3; ++i) pce.runFrame();
    int loudest = 0;
    for (int16_t s : pce.audioSamples()) loudest = std::max(loudest, std::abs(static_cast<int>(s)));
    check(loudest > 4000, "CD audio: mixed with the PSG (" + std::to_string(loudest) + ")");
    sendCommand(pce, {0xDD, 0x0A, 0, 0, 0, 0, 0, 0, 0, 0});
    std::vector<uint8_t> q = readAnswer(pce);
    check(q.size() == 10 && q[0] == 0x00 && q[2] == 0x02 && finishCommand(pce) == 0, "CD audio: the subchannel says track 2, playing");
    sendCommand(pce, {0xDA, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    check(finishCommand(pce) == 0 && pce.cd().audio() == CdUnit::Audio::Paused, "CD audio: paused");
    // To the end of a short stretch, with an interrupt.
    sendCommand(pce, {0xD8, 0x01, 0x00, 0x00, 0x00, 0xC8, 0, 0, 0, 0x00});
    for (int i = 0; i < 3; ++i) pce.runFrame();
    finishCommand(pce);
    sendCommand(pce, {0xD9, 0x02, 0x00, 0x00, 0x00, 0xCC, 0, 0, 0, 0x00});
    check(finishCommand(pce) == 0, "CD audio: an end with an interrupt");
    for (int i = 0; i < 10; ++i) pce.runFrame();
    check(pce.cd().audio() == CdUnit::Audio::Stopped && (pce.busRead(kCd + 3) & 0x20), "CD audio: stops there, and interrupts");

    // ADPCM: 256 bytes written through the port, played at 16 kHz, with the end interrupt.
    pce.busWrite(kCd + 0xD, 0x80);  // reset
    pce.busWrite(kCd + 0xD, 0x00);
    pce.busWrite(kCd + 8, 0x00);
    pce.busWrite(kCd + 9, 0x00);
    pce.busWrite(kCd + 0xD, 0x03);  // the write address
    pce.busWrite(kCd + 0xD, 0x00);
    for (int i = 0; i < 256; ++i) pce.busWrite(kCd + 0xA, i < 128 ? 0x77 : 0x99);
    check(pce.cd().adpcmRam()[0] == 0x77 && pce.cd().adpcmRam()[255] == 0x99, "ADPCM: written into its RAM");
    pce.busWrite(kCd + 9, 0x01);    // 0x0100: the length
    pce.busWrite(kCd + 8, 0x00);
    pce.busWrite(kCd + 0xD, 0x10);
    pce.busWrite(kCd + 9, 0x00);
    pce.busWrite(kCd + 0xD, 0x0C);  // the read address: 0
    check(pce.busRead(kCd + 0xA) == 0x77, "ADPCM: read back through the port");
    pce.busWrite(kCd + 0xD, 0x0C);
    pce.busWrite(kCd + 0xE, 0x0E);  // 32 kHz / 2
    pce.busWrite(kCd + 2, CdUnit::AdpcmEnd);
    pce.busWrite(kCd + 0xD, 0x60);  // play, and stop at the end
    check(pce.cd().adpcmPlaying() && (pce.busRead(kCd + 0xC) & 0x08), "ADPCM: playing");
    pce.clearAudio();
    for (int i = 0; i < 4; ++i) pce.runFrame();
    loudest = 0;
    for (int16_t s : pce.audioSamples()) loudest = std::max(loudest, std::abs(static_cast<int>(s)));
    check(!pce.cd().adpcmPlaying() && (pce.busRead(kCd + 0xC) & 0x01) && pce.cd().irq(),
          "ADPCM: 512 samples later it stopped, with the end interrupt");
    check(loudest > 1000, "ADPCM: and it was heard (" + std::to_string(loudest) + ")");

    // ADPCM DMA: a sector straight from the drive into its RAM.
    pce.busWrite(kCd + 0xD, 0x80);
    pce.busWrite(kCd + 0xD, 0x00);
    pce.busWrite(kCd + 0xD, 0x03);
    pce.busWrite(kCd + 0xD, 0x00);
    sendCommand(pce, {0x08, 0x00, 0x00, 0x05, 0x01, 0x00});
    pce.busWrite(kCd + 0xB, 0x03);
    for (int i = 0; i < 4; ++i) pce.runFrame();
    check(pce.cd().adpcmRam()[0] == static_cast<uint8_t>(5 * 7) && pce.cd().adpcmRam()[2047] == static_cast<uint8_t>(5 * 7 + 2047) &&
              finishCommand(pce) == 0,
          "ADPCM: DMA from the drive");

    // The BRAM: locked until 0x1807 opens it, locked again by reading 0x1803.
    check(pce.busRead(0xF7 * 0x2000) == 0xFF, "BRAM: locked");
    pce.busWrite(kCd + 7, 0x80);
    check(pce.busRead(0xF7 * 0x2000) == 'H' && pce.busRead(0xF7 * 0x2000 + 3) == 'M', "BRAM: open, formatted (HUBM)");
    pce.clearSaveChanged();
    pce.busWrite(0xF7 * 0x2000 + 0x10, 0x42);
    check(pce.saveChanged() && pce.saveData()[0x10] == 0x42, "BRAM: written, the battery save is due");
    pce.busRead(kCd + 3);
    pce.busWrite(0xF7 * 0x2000 + 0x11, 0x43);
    check(pce.busRead(0xF7 * 0x2000 + 0x10) == 0xFF && pce.saveData()[0x11] == 0, "BRAM: locked again by reading 0x1803");

    // The CD's RAM and the Super CD-ROM²'s.
    pce.busWrite(0x80 * 0x2000 + 5, 0x12);
    pce.busWrite(0x7F * 0x2000 + 0x1FFF, 0x34);
    check(pce.busRead(0x80 * 0x2000 + 5) == 0x12 && pce.busRead(0x7F * 0x2000 + 0x1FFF) == 0x34, "CD: its RAM and the Super CD-ROM²'s");

    // The Arcade Card: its port 0 at 0x1000, moving on by one after each byte.
    constexpr uint32_t kAc = 0x1FFA00;
    check(pce.busRead(kAc + 0xFF) == 0x51 && pce.busRead(kAc + 0xFE) == 0x10, "Arcade Card: it is there");
    pce.busWrite(kAc + 2, 0x00);
    pce.busWrite(kAc + 3, 0x10);
    pce.busWrite(kAc + 4, 0x00);
    pce.busWrite(kAc + 7, 0x01);
    pce.busWrite(kAc + 9, 0x11);  // add to the base after each byte
    for (uint8_t v : {0xA1, 0xA2, 0xA3}) pce.busWrite(0x40 * 0x2000 + 0x123, v);
    pce.busWrite(kAc + 3, 0x10);
    pce.busWrite(kAc + 2, 0x01);
    check(pce.busRead(0x40 * 0x2000) == 0xA2 && pce.busRead(0x40 * 0x2000 + 0x1FFF) == 0xA3, "Arcade Card: a port that moves on");
    // Port 1: base 0x1000 plus an offset of 2.
    pce.busWrite(kAc + 0x12, 0x00);
    pce.busWrite(kAc + 0x13, 0x10);
    pce.busWrite(kAc + 0x15, 0x02);
    pce.busWrite(kAc + 0x19, 0x02);
    check(pce.busRead(0x41 * 0x2000) == 0xA3, "Arcade Card: base plus offset");
    pce.busWrite(kAc + 0xE0, 0x01);
    pce.busWrite(kAc + 0xE4, 0x04);
    check(pce.busRead(kAc + 0xE0) == 0x10, "Arcade Card: the shifter");

    // A savestate: the same frames after it, CD audio playing.
    sendCommand(pce, {0xD8, 0x01, 0x02, 0, 0, 0, 0, 0, 0, 0x80});
    for (int i = 0; i < 3; ++i) pce.runFrame();
    finishCommand(pce);
    std::vector<uint8_t> state;
    check(pce.saveState(state), "CD: a savestate saves");
    pce.clearAudio();
    for (int i = 0; i < 5; ++i) pce.runFrame();
    const std::vector<int16_t> before = pce.audioSamples();
    const int32_t lba = pce.cd().audioLba();
    check(pce.loadState(state, &error), "CD: and loads (" + error + ")");
    pce.clearAudio();
    for (int i = 0; i < 5; ++i) pce.runFrame();
    // (The PSG's place within an output sample is not in the state: a sample more or less.)
    const size_t n = pce.audioSamples().size();
    check(pce.cd().audioLba() == lba && n + 4 >= before.size() && n <= before.size() + 4,
          "CD: the same frames after it (LBA " + std::to_string(pce.cd().audioLba()) + " / " + std::to_string(lba) + ", " +
              std::to_string(pce.audioSamples().size()) + " / " + std::to_string(before.size()) + " samples)");
    PcEngine card;
    card.loadRom(waitingCard());
    check(!card.loadState(state, &error), "CD: a disc's state is refused with no disc");
}

}  // namespace

// A HuCard with a sound program as games have: its vertical blank interrupt plays the
// song the main program asked for (a routine that writes the number to 0x2001): songs 1
// and 2 loop (8 and 6 s, a tune on the first channel over a drone on the second), 3 ends
// after 10 s, 4 is a short sound, 5 is song 1 again and the rest silence. The main program
// asks for song 1 after two seconds and for song 2 after four. (core_tests --write-music-card.)
std::vector<uint8_t> musicCard() {
    std::vector<uint8_t> rom(0x2000, 0xEA);
    const std::vector<uint8_t> code = {
        0x78, 0xD4, 0xA9, 0xFF, 0x53, 0x01, 0xA9, 0xF8, 0x53, 0x02, 0xA2, 0xFF, 0x9A, 0x64, 0x00, 0x64,
        0x01, 0x64, 0x02, 0x64, 0x03, 0x64, 0x04, 0x64, 0x05, 0x9C, 0x00, 0x08, 0xA9, 0xFF, 0x8D, 0x01,
        0x08, 0x8D, 0x05, 0x08, 0xA2, 0x20, 0xA9, 0x1F, 0xE0, 0x11, 0xB0, 0x02, 0xA9, 0x00, 0x8D, 0x06,
        0x08, 0xCA, 0xD0, 0xF2, 0xA9, 0x01, 0x8D, 0x00, 0x08, 0xA9, 0xFF, 0x8D, 0x05, 0x08, 0xA2, 0x20,
        0x8A, 0x4A, 0x8D, 0x06, 0x08, 0xCA, 0xD0, 0xF8, 0x03, 0x05, 0x13, 0x88, 0x23, 0x00, 0xA9, 0x05,
        0x8D, 0x02, 0x14, 0x58, 0xA5, 0x00, 0xC9, 0x78, 0x90, 0xFA, 0xA9, 0x01, 0x20, 0x6A, 0xE0, 0xA5,
        0x00, 0xD0, 0xFC, 0xA9, 0x02, 0x20, 0x6A, 0xE0, 0x80, 0xFE, 0x85, 0x01, 0x60, 0x48, 0xDA, 0x5A,
        0xAD, 0x00, 0x00, 0xE6, 0x00, 0xA5, 0x01, 0xC5, 0x02, 0xF0, 0x05, 0x85, 0x02, 0x20, 0x8F, 0xE0,
        0xA5, 0x02, 0xF0, 0x07, 0xC6, 0x05, 0xD0, 0x03, 0x20, 0xCB, 0xE0, 0x7A, 0xFA, 0x68, 0x40, 0xC9,
        0x06, 0xB0, 0x27, 0xC9, 0x00, 0xF0, 0x23, 0xAA, 0xBD, 0x5C, 0xE1, 0x85, 0x03, 0xBD, 0x62, 0xE1,
        0x85, 0x04, 0xA9, 0x01, 0x85, 0x05, 0xA9, 0x01, 0x8D, 0x00, 0x08, 0xBD, 0x68, 0xE1, 0x8D, 0x02,
        0x08, 0x9C, 0x03, 0x08, 0xA9, 0x8C, 0x8D, 0x04, 0x08, 0x60, 0x64, 0x02, 0x9C, 0x00, 0x08, 0x9C,
        0x04, 0x08, 0xA9, 0x01, 0x8D, 0x00, 0x08, 0x9C, 0x04, 0x08, 0x60, 0xA0, 0x00, 0xB1, 0x03, 0xC9,
        0xFF, 0xD0, 0x0E, 0xA6, 0x02, 0xBD, 0x5C, 0xE1, 0x85, 0x03, 0xBD, 0x62, 0xE1, 0x85, 0x04, 0xB1,
        0x03, 0xC9, 0xFE, 0xD0, 0x06, 0x64, 0x02, 0x64, 0x01, 0x80, 0xD1, 0x9C, 0x00, 0x08, 0x8D, 0x02,
        0x08, 0xC8, 0xB1, 0x03, 0x8D, 0x03, 0x08, 0xC8, 0xB1, 0x03, 0x85, 0x05, 0xA9, 0x9F, 0x8D, 0x04,
        0x08, 0x18, 0xA5, 0x03, 0x69, 0x03, 0x85, 0x03, 0x90, 0x02, 0xE6, 0x04, 0x60, 0xAC, 0x01, 0x3C,
        0x53, 0x01, 0x3C, 0x1D, 0x01, 0x3C, 0xD6, 0x00, 0x3C, 0x1D, 0x01, 0x3C, 0x53, 0x01, 0x3C, 0xAC,
        0x01, 0x3C, 0x3A, 0x02, 0x3C, 0xFF, 0xA0, 0x02, 0x3C, 0x3A, 0x02, 0x3C, 0xFC, 0x01, 0x3C, 0xAC,
        0x01, 0x3C, 0x7D, 0x01, 0x3C, 0x53, 0x01, 0x3C, 0xFF, 0xAC, 0x01, 0x3C, 0x7D, 0x01, 0x3C, 0x53,
        0x01, 0x3C, 0x40, 0x01, 0x3C, 0x1D, 0x01, 0x3C, 0xFD, 0x00, 0x3C, 0xE2, 0x00, 0x3C, 0xD6, 0x00,
        0x3C, 0xBE, 0x00, 0x3C, 0xA9, 0x00, 0x3C, 0xFE, 0x00, 0x01, 0x1E, 0xFE, 0x00, 0x0D, 0x26, 0x39,
        0x58, 0x0D, 0x00, 0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0x00, 0x80, 0x90, 0xA0, 0xB0, 0x80};
    std::copy(code.begin(), code.end(), rom.begin());
    rom[0x1FF8] = 0x6D;  // the VDC's interrupt
    rom[0x1FF9] = 0xE0;
    rom[0x1FFE] = 0x00;  // reset
    rom[0x1FFF] = 0xE0;
    return rom;
}

void testSongs() {
    SongRipper::Options options;
    options.watchSeconds = 12;
    options.game = "prueba";
    SongRipper::Progress progress;
    std::vector<SongRipper::Song> songs;
    std::string error, report;
    const bool ok = SongRipper::run(musicCard(), options, &progress, &songs, &error, &report);
    check(ok && songs.size() == 3, "songs: the three songs of the card (" + std::to_string(songs.size()) + "; " + error + ")\n" + report);
    if (songs.size() != 3) return;
    check(songs[0].number == 1 && songs[1].number == 2 && songs[2].number == 3, "songs: by the numbers that ask for them");
    check(std::abs(songs[0].loopSeconds - 8) < 0.1 && std::abs(songs[1].loopSeconds - 6) < 0.1 && songs[2].loopSeconds == 0,
          "songs: the first two loop (8 and 6 s), the third ends (" + std::to_string(songs[0].loopSeconds) + ", " +
              std::to_string(songs[1].loopSeconds) + ")");
    check(songs[2].seconds > 9.5 && songs[2].seconds < 11.5, "songs: the third lasts its 10 s (" + std::to_string(songs[2].seconds) + ")");
    check(isPcEngineVgm(songs[0].vgz), "songs: each a PC Engine VGM");
    std::vector<int16_t> pcm;
    const bool played = renderVgm(songs[0].vgz, 20, 44100, &pcm, &error);
    check(played && pcm.size() / 2 > 19 * 44100 && pcm.size() / 2 < 21 * 44100 && risingEdges(pcm) > 1000,
          "songs: which plays, round its loop (" + std::to_string(pcm.size() / 2) + " samples " + error + ")");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-music-card") {
        const std::vector<uint8_t> card = musicCard();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(card.data(), 1, card.size(), f) == card.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-card") {
        const std::vector<uint8_t> card = countingCard();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(card.data(), 1, card.size(), f) == card.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    testReset();
    testMpr();
    testLoadsStores();
    testArithmetic();
    testTFlag();
    testBits();
    testSwaps();
    testCalls();
    testBlockTransfers();
    testVideoWrites();
    testTimer();
    testInterrupts();
    testSpeed();
    testProgram();
    testCycleTable();
    testVce();
    testVram();
    testBackground();
    testRasterInterrupts();
    testSprites();
    testPsg();
    testPads();
    testMachine();
    testSongs();
    testCd();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "passed", failures);
    return failures ? 1 : 0;
}
