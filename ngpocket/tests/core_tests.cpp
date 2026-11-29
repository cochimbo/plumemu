// The Neo Geo Pocket core's tests. No game is needed: the processor runs short programs
// written here on a bus of plain memory, the K2GE draws what the tests put in its memory,
// and the machine runs a small cartridge of the tests' own (also what the headless tests
// run: core_tests --write-cartridge).
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/video_frame.h"
#include "k2ge.h"
#include "ngpocket.h"
#include "sound.h"
#include "tlcs900h.h"

using namespace plumngp;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

struct FlatBus : Tlcs900hBus {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x10000, 0);
    uint8_t read8(uint32_t a) override { return memory[a & 0xFFFF]; }
    void write8(uint32_t a, uint8_t v) override { memory[a & 0xFFFF] = v; }
};

// A program at 0x1000, the stack at 0x8000.
struct Rig {
    FlatBus bus;
    Tlcs900h cpu{bus};
    explicit Rig(const std::vector<uint8_t>& code) {
        for (size_t i = 0; i < code.size(); ++i) bus.memory[0x1000 + i] = code[i];
        cpu.pc = 0x1000;
        cpu.xsp = 0x8000;
    }
    void steps(int n) {
        for (int i = 0; i < n; ++i) cpu.step();
    }
    uint32_t r32(uint8_t id) const { return cpu.reg32(id); }
};

constexpr uint8_t kXWA = 0xE0, kXBC = 0xE4, kXDE = 0xE8, kXHL = 0xEC, kA = 0xE0, kW = 0xE1;

void testLoads() {
    // LD XWA,#; LD BC,#; LD A,#; LD (0x2000),XWA; LD XDE,(0x2000)
    Rig r({0x40, 0x78, 0x56, 0x34, 0x12, 0x31, 0xCD, 0xAB, 0x21, 0x99, 0xF1, 0x00, 0x20, 0x60, 0xE1, 0x00, 0x20, 0x22});
    r.steps(5);
    check(r.cpu.reg8(kA) == 0x99 && (r.r32(kXWA) & 0xFFFFFF00) == 0x12345600, "loads: LD r,# for each size");
    check(r.cpu.reg16(kXBC) == 0xABCD, "loads: a word register");
    check(r.bus.memory[0x2000] == 0x99 && r.bus.memory[0x2003] == 0x12, "loads: LD (#16),XWA stores little-endian");
    check(r.r32(kXDE) == 0x12345699, "loads: LD XDE,(#16)");
}

void testArithmetic() {
    // LD A,0x7F; ADD A,1 (C9 C8 01): V set, S set; then SUB A,0x80 (C9 CA 80): Z
    Rig r({0x21, 0x7F, 0xC9, 0xC8, 0x01, 0xC9, 0xCA, 0x80});
    r.steps(2);
    check(r.cpu.reg8(kA) == 0x80 && r.cpu.vf && r.cpu.sf && !r.cpu.zf && !r.cpu.cf, "arithmetic: ADD's overflow and sign");
    r.steps(1);
    check(r.cpu.reg8(kA) == 0 && r.cpu.zf && r.cpu.nf, "arithmetic: SUB to zero");
    // LD WA,0x0303 (D8 03 03 03)... AND WA,0x0101: (D8 CC 01 01)
    Rig a({0xD8, 0x03, 0x03, 0x03, 0xD8, 0xCC, 0x01, 0x01});
    a.steps(2);
    check(a.cpu.reg16(kXWA) == 0x0101, "arithmetic: AND on a word register");
    // MUL: LD W,7; LD A,6 ... MUL WA,# (D8 08 06 00) multiplies A by 6 into WA.
    Rig m({0x21, 0x07, 0xD8, 0x08, 0x06, 0x00});
    m.steps(2);
    check(m.cpu.reg16(kXWA) == 42, "arithmetic: MUL WA,#");
    // DIV XWA,# (D8 0A 07 00): XWA = 100 -> WA quotient 14, QWA remainder 2.
    Rig d({0x40, 100, 0, 0, 0, 0xD8, 0x0A, 0x07, 0x00});
    d.steps(2);
    check(d.cpu.reg16(kXWA) == 14 && (d.r32(kXWA) >> 16) == 2, "arithmetic: DIV XWA,#");
}

void testJumpsAndStack() {
    // CALL 0x1010; ... at 0x1010: INC 1,A (C9 61); RET (0E)
    std::vector<uint8_t> code(0x20, 0x00);
    code[0] = 0x1C, code[1] = 0x10, code[2] = 0x10;  // CALL #16
    code[3] = 0x05;                                   // HALT
    code[0x10] = 0xC9, code[0x11] = 0x61, code[0x12] = 0x0E;
    Rig r(code);
    r.steps(1);
    check(r.cpu.pc == 0x1010 && r.cpu.xsp == 0x7FFC && r.bus.memory[0x7FFC] == 0x03, "stack: CALL pushes the way back");
    r.steps(2);
    check(r.cpu.pc == 0x1003 && r.cpu.xsp == 0x8000 && r.cpu.reg8(kA) == 1, "stack: RET");
    r.steps(1);
    check(r.cpu.halted, "stack: HALT waits");
    // DJNZ B,d: LD B,3; LD A,0; INC 1,A; DJNZ B,-4 -> A = 3
    Rig l({0x22, 0x03, 0x21, 0x00, 0xC9, 0x61, 0xCA, 0x1C, 0xFB});
    l.steps(2 + 3 * 2);
    check(l.cpu.reg8(kA) == 3 && l.cpu.reg8(0xE5) == 0, "jumps: DJNZ loops B times");
}

void testInterrupts() {
    FlatBus bus;
    Tlcs900h cpu(bus);
    cpu.pc = 0x1000;
    cpu.xsp = 0x8000;
    cpu.iff = 0;
    // The vector of INT4 (0x2C) at 0xFFFF2C.
    bus.memory[0xFF2C] = 0x00, bus.memory[0xFF2D] = 0x30;
    cpu.interrupt(0x2C, 2);
    check(cpu.pc == 0x3000 && cpu.iff == 3 && cpu.xsp == 0x8000 - 6, "interrupts: PC and SR pushed, the mask raised over the level");
    bus.memory[0x3000] = 0x07;  // RETI
    cpu.step();
    check(cpu.pc == 0x1000 && cpu.iff == 0 && cpu.xsp == 0x8000, "interrupts: RETI");
    // SWI 2 for an opcode the 900/H lacks.
    bus.memory[0xFF08] = 0x00, bus.memory[0xFF09] = 0x40;
    bus.memory[0x1000] = 0x1F;
    cpu.step();
    check(cpu.pc == 0x4000, "interrupts: an undefined opcode is SWI 2");
}

void testRegisterBanks() {
    // LDF 1 (17 01): the bank in use; LD A,5 writes bank 1's A, bank 0's stays.
    Rig r({0x17, 0x01, 0x21, 0x05, 0x17, 0x00});
    r.cpu.bank[0][0] = 0x11;
    r.steps(2);
    check(r.cpu.rfp == 1 && r.cpu.bank[1][0] == 5 && r.cpu.bank[0][0] == 0x11, "banks: LDF and the bank's registers");
    r.steps(1);
    check(r.cpu.reg8(kA) == 0x11 && r.cpu.reg8(0x10) == 5, "banks: back to bank 0; bank 1 by its own code");
    (void)kW;
    (void)kXHL;
}

uint32_t rgb12(int r, int g, int b) { return 0xFF000000u | (r * 17) << 16 | (g * 17) << 8 | (b * 17); }

void testK2ge() {
    K2ge k;
    k.reset();
    k.bootAs(true);
    auto frame = std::make_unique<plum::VideoFrame>();
    plum::VideoFrame& f = *frame;
    // Tile 1: row 0 all colour 1, the rest colour 2.
    k.write(0xA010, 0x55), k.write(0xA011, 0x55);
    for (int row = 1; row < 8; ++row) k.write(0xA010 + row * 2, 0xAA), k.write(0xA011 + row * 2, 0xAA);
    // Scroll 1 (the front plane) all tile 1, palette 0: colour 1 red, colour 2 blue.
    for (int i = 0; i < 32 * 32; ++i) k.write(0x9000 + i * 2, 1), k.write(0x9001 + i * 2, 0);
    k.write(0x8282, 0x0F), k.write(0x8283, 0x00);
    k.write(0x8284, 0x00), k.write(0x8285, 0x0F);
    // The background colour: green.
    k.write(0x83E0, 0xF0), k.write(0x83E1, 0x00);
    k.renderLine(0, f);
    k.renderLine(1, f);
    check(f.width == 160 && f.height == 152, "K2GE: 160 x 152");
    check(f.pixel(5, 0) == rgb12(15, 0, 0) && f.pixel(5, 1) == rgb12(0, 0, 15), "K2GE: a tile's rows in its palette's colours");
    check(f.info[5].layer == plum::Layer::Front && f.backdrop[0] == rgb12(0, 15, 0), "K2GE: the front plane, the background behind");
    // A sprite at (16, 0), tile 1, priority 3 (in front), palette 2: colour 1 white.
    k.write(0x8800, 1), k.write(0x8801, 0x18), k.write(0x8802, 16), k.write(0x8803, 0);
    k.write(0x8C00, 2);
    k.write(0x8200 + 2 * 8 + 2, 0xFF), k.write(0x8200 + 2 * 8 + 3, 0x0F);
    k.renderLine(0, f);
    check(f.pixel(16, 0) == rgb12(15, 15, 15) && f.info[16].layer == plum::Layer::Sprite && f.pixel(15, 0) == rgb12(15, 0, 0),
          "K2GE: a sprite in front of the plane");
    // A sprite chained to it, 8 to the right.
    k.write(0x8804, 1), k.write(0x8805, 0x18 | 0x04), k.write(0x8806, 8), k.write(0x8807, 0);
    k.write(0x8C01, 2);
    k.renderLine(0, f);
    check(f.pixel(24, 0) == rgb12(15, 15, 15) && f.spriteInfo[24].source == 1, "K2GE: a sprite chained to the one before");
    // The window: from x 100 on it is the outside colour (0x83F0, index 0).
    k.write(0x8002, 0), k.write(0x8004, 100);
    k.write(0x83F0, 0x00), k.write(0x83F1, 0x00);
    k.renderLine(0, f);
    check(f.pixel(120, 0) == rgb12(0, 0, 0) && f.pixel(99, 0) == rgb12(15, 0, 0), "K2GE: outside the window, its colour");
    // Black and white mode: the planes' shades, 0 white, 7 black.
    k.write(0x87E2, 0x80);
    k.write(0x8109, 7);  // plane 1, palette 0, colour 1: black
    k.renderLine(0, f);
    check(f.pixel(5, 0) == rgb12(1, 1, 1), "K2GE: the black and white mode's shades");
}

void testSound() {
    Sound s;
    s.setSampleRate(48000);
    s.setEnabled(true);
    s.writeLeft(0x80), s.writeLeft(0x10);  // tone 0: pitch 0x100
    s.writeLeft(0x90), s.writeRight(0x90);  // loudest on both sides
    s.run(6144000 / 10);
    int rises = 0;
    const std::vector<int16_t>& v = s.samples();
    for (size_t i = 2; i < v.size(); i += 2)
        if (v[i - 2] <= 0 && v[i] > 0) ++rises;
    // 192 kHz / (2 x 257): 374 Hz, 37 in a tenth of a second.
    check(rises >= 34 && rises <= 40, "sound: a square wave at the pitch (" + std::to_string(rises) + " rises)");
    check(v.size() > 9500 && v.size() < 9700, "sound: 48 kHz stereo (" + std::to_string(v.size()) + " samples)");
}

// A cartridge whose VBlank handler counts frames at 0x5000 and makes the count the
// background's colour, and that plays a square wave.
std::vector<uint8_t> countingCartridge() {
    std::vector<uint8_t> rom(0x80000, 0xFF);
    const std::string id = "COPYRIGHT BY SNK CORPORATION";
    std::copy(id.begin(), id.end(), rom.begin());
    rom[0x1C] = 0x40, rom[0x1D] = 0x00, rom[0x1E] = 0x20, rom[0x1F] = 0x00;  // starts at 0x200040
    rom[0x20] = 0x01, rom[0x21] = 0x00, rom[0x22] = 0x00, rom[0x23] = 0x10;  // a colour game
    const std::string name = "PLUMTEST    ";
    std::copy(name.begin(), name.end(), rom.begin() + 0x24);
    const std::vector<uint8_t> code = {
        0x40, 0x00, 0x01, 0x20, 0x00,  // LD XWA,0x200100
        0xF1, 0xCC, 0x6F, 0x60,        // LD (0x6FCC),XWA: the BIOS table's VBlank entry
        0xF0, 0xB8, 0x00, 0x55,        // LD (0xB8),0x55: sound on
        0xF0, 0xA1, 0x00, 0x80,        // tone 0's pitch: 0x100
        0xF0, 0xA1, 0x00, 0x10,
        0xF0, 0xA1, 0x00, 0x90,        // its volume, left and right
        0xF0, 0xA0, 0x00, 0x90,
        0x06, 0x00,                    // EI 0
        0x05,                          // HALT
        0x68, 0xFD};                   // JR -3
    std::copy(code.begin(), code.end(), rom.begin() + 0x40);
    const std::vector<uint8_t> handler = {
        0xC1, 0x00, 0x50, 0x61,        // INC 1,(0x5000)
        0xC1, 0x00, 0x50, 0x21,        // LD A,(0x5000)
        0xF1, 0xE0, 0x83, 0x41,        // LD (0x83E0),A: the background's red and green
        0xF1, 0xE1, 0x83, 0x00, 0x00,  // LD (0x83E1),0
        0x07};                         // RETI
    std::copy(handler.begin(), handler.end(), rom.begin() + 0x100);
    return rom;
}

void testMachine() {
    static NeoGeoPocket m;
    std::string error;
    check(!m.loadRom(std::vector<uint8_t>(16, 0), &error) && !error.empty(), "machine: too small to be a cartridge");
    check(m.loadRom(countingCartridge(), &error), "machine: a cartridge loads");
    check(m.info().color && m.info().licensed && m.info().name == "PLUMTEST" && m.info().startPc == 0x200040,
          "machine: its header");
    m.setSampleRate(48000);
    for (int i = 0; i < 10; ++i) m.runFrame();
    const int count = m.ram()[0x1000];
    check(count >= 9 && count <= 10, "machine: VBlank through the BIOS's table once a frame (" + std::to_string(count) + ")");
    // Each frame drawn after the count of the VBlank before it.
    const int shown = count & 0xFF;
    check(m.frame().pixel(80, 70) == rgb12(shown & 15, shown >> 4, 0), "machine: the count as the background's colour");
    const double rate = m.refreshRate();
    check(rate > 59.9 && rate < 60.0, "machine: 59.95 frames a second (" + std::to_string(rate) + ")");
    int rises = 0;
    const std::vector<int16_t>& v = m.audioSamples();
    for (size_t i = 2; i < v.size(); i += 2)
        if (v[i - 2] <= 0 && v[i] > 0) ++rises;
    check(rises > 40, "machine: and its square wave (" + std::to_string(rises) + " rises)");

    // The keys, at 0xB0 and in the BIOS's copy at 0x6F82.
    plum::PadState pad;
    pad.a = true;
    pad.left = true;
    pad.start = true;
    m.setPads(pad, plum::PadState{});
    m.runFrame();
    check(m.busRead(0xB0) == 0x54 && m.busRead(0x6F82) == 0x54, "machine: A, left and Option");

    // A savestate: the same frames after it as before.
    std::vector<uint8_t> state;
    check(m.saveState(state), "machine: a savestate saves");
    error.clear();
    for (int i = 0; i < 5; ++i) m.runFrame();
    const uint32_t crc = m.checksum();
    check(m.loadState(state, &error), "machine: and loads (" + error + ")");
    for (int i = 0; i < 5; ++i) m.runFrame();
    check(m.checksum() == crc, "machine: the same frames after it");
}

void testFlash() {
    NeoGeoPocket m;
    m.loadRom(countingCartridge());
    auto command = [&](uint8_t c) {
        m.busWrite(0x205555, 0xAA);
        m.busWrite(0x202AAA, 0x55);
        m.busWrite(0x205555, c);
    };
    // The ID: Toshiba's, a 4-megabit chip.
    command(0x90);
    check(m.busRead(0x200000) == 0x98 && m.busRead(0x200001) == 0xAB, "flash: the chip's ID");
    m.busWrite(0x200000, 0xF0);
    check(m.busRead(0x200000) == 'C', "flash: back to reading");
    // Programming a byte of a blank block, then erasing it.
    command(0xA0);
    m.busWrite(0x270010, 0x5A);
    check(m.busRead(0x270010) == 0x5A && m.saveChanged(), "flash: a byte programmed");
    const std::vector<uint8_t> save = m.saveData();
    check(save.size() == 8 + 4 + 256, "flash: the save holds the 256 bytes changed");
    command(0x80);
    m.busWrite(0x205555, 0xAA);
    m.busWrite(0x202AAA, 0x55);
    m.busWrite(0x270000, 0x30);
    check(m.busRead(0x270010) == 0xFF, "flash: the block erased");
    // The game's own blocks are protected.
    command(0x80);
    m.busWrite(0x205555, 0xAA);
    m.busWrite(0x202AAA, 0x55);
    m.busWrite(0x200000, 0x30);
    check(m.busRead(0x200000) == 'C', "flash: the game's blocks cannot be erased");
    // The save back on a fresh start.
    NeoGeoPocket again;
    again.loadRom(countingCartridge());
    again.setSaveData(save);
    check(again.busRead(0x270010) == 0x5A && !again.saveChanged(), "flash: the save loads back");
}

void testCheats() {
    plum::CheatPatch a;
    std::string why;
    check(decodeCheat("5000:09", &a, &why) && a.address == 0x5000 && a.value == 9, "cheats: a RAM address and its byte");
    check(!decodeCheat("1000:01", &a, &why) && !decodeCheat("8000:01", &a, &why), "cheats: not outside the RAM");
    NeoGeoPocket m;
    m.loadRom(countingCartridge());
    decodeCheat("5800:77", &a, &why);
    m.setCheats({a});
    m.runFrame();
    check(m.busRead(0x5800) == 0x77, "cheats: applied every frame");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") {
        const std::vector<uint8_t> rom = countingCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    testLoads();
    testArithmetic();
    testJumpsAndStack();
    testInterrupts();
    testRegisterBanks();
    testK2ge();
    testSound();
    testMachine();
    testFlash();
    testCheats();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
