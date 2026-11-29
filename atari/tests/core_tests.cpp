// The Atari core's tests. No game is needed: the 6502 runs short programs written here, on
// a bus of plain memory, and the 2600 runs a cartridge made here that draws a known frame.
// (The 6502's every instruction is checked against SingleStepTests' by atari-single-step.)
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "atari2600.h"
#include "cartridge.h"
#include "core/video_frame.h"
#include "m6502.h"
#include "tia.h"

using namespace plumatari;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

struct FlatBus : M6502Bus {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x10000, 0);
    int cycles = 0;
    uint8_t read(uint16_t a) override {
        ++cycles;
        return memory[a];
    }
    void write(uint16_t a, uint8_t v) override {
        ++cycles;
        memory[a] = v;
    }
};

void testProcessor() {
    FlatBus bus;
    M6502 cpu(bus);
    bus.memory[0xFFFC] = 0x00;
    bus.memory[0xFFFD] = 0x02;
    cpu.reset();
    check(cpu.state().pc == 0x0200 && bus.cycles == 7, "6502: the reset takes 7 cycles and the vector at FFFC");
    // SED; CLC; LDA #$19; ADC #$28; STA $10; SEC; LDA #$42; SBC #$13; STA $11
    const uint8_t prog[] = {0xF8, 0x18, 0xA9, 0x19, 0x69, 0x28, 0x85, 0x10, 0x38, 0xA9, 0x42, 0xE9, 0x13, 0x85, 0x11};
    for (size_t i = 0; i < sizeof prog; ++i) bus.memory[0x200 + i] = prog[i];
    for (int i = 0; i < 9; ++i) cpu.step();
    check(bus.memory[0x10] == 0x47 && bus.memory[0x11] == 0x29, "6502: decimal ADC and SBC (19 + 28 = 47, 42 - 13 = 29)");
    // An IRQ with I clear: the vector at FFFE, the return address and P (B clear) pushed.
    bus.memory[0xFFFE] = 0x00;
    bus.memory[0xFFFF] = 0x03;
    cpu.state().p &= static_cast<uint8_t>(~M6502::I);
    const uint16_t pc = cpu.state().pc;
    cpu.setIrq(true);
    cpu.step();
    const uint8_t sp = cpu.state().sp;
    check(cpu.state().pc == 0x0300 && bus.memory[0x100 + sp + 3] == (pc >> 8) && !(bus.memory[0x100 + sp + 1] & M6502::B) &&
              (cpu.state().p & M6502::I),
          "6502: an IRQ pushes PC and P and sets I");
    cpu.setIrq(false);
    // An NMI, taken on the line's edge only.
    bus.memory[0xFFFA] = 0x00;
    bus.memory[0xFFFB] = 0x04;
    bus.memory[0x300] = 0xEA;
    cpu.setNmi(true);
    cpu.step();
    check(cpu.state().pc == 0x0400, "6502: an NMI goes to the vector at FFFA");
    bus.memory[0x400] = 0xEA;
    cpu.step();
    check(cpu.state().pc == 0x0401, "6502: a held NMI line is not taken again");
}

// A 4 KB cartridge that draws a known frame: 3 lines of VSYNC, 37 of VBLANK, 192 shown
// (the playfield's PF0 yellow on blue, a red player 8 pixels wide), 30 of overscan.
std::vector<uint8_t> testCartridge() {
    std::vector<uint8_t> rom(4096, 0xEA);
    const std::vector<uint8_t> code = {
        0x78, 0xD8, 0xA2, 0xFF, 0x9A,                                // F000: SEI CLD LDX #$FF TXS
        0xA9, 0x02, 0x85, 0x00, 0x85, 0x02, 0x85, 0x02, 0x85, 0x02,  // F005: VSYNC on, 3 lines
        0xA9, 0x00, 0x85, 0x00,                                      //       VSYNC off
        0xA2, 0x25, 0x85, 0x02, 0xCA, 0xD0, 0xFB,                    // F013: 37 lines
        0xA9, 0x00, 0x85, 0x01,                                      // F01A: VBLANK off
        0xA9, 0x1E, 0x85, 0x08, 0xA9, 0xF0, 0x85, 0x0D,              //       COLUPF, PF0
        0xA9, 0x84, 0x85, 0x09, 0xA9, 0x44, 0x85, 0x06,              //       COLUBK, COLUP0
        0xA9, 0xFF, 0x85, 0x1B,                                      //       GRP0
        0x85, 0x02, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA,  // F032: WSYNC, 20 cycles
        0xEA, 0xEA, 0x85, 0x10,                                      //       RESP0
        0xA2, 0xBF, 0x85, 0x02, 0xCA, 0xD0, 0xFB,                    // F040: 191 lines
        0xA9, 0x02, 0x85, 0x01, 0xA2, 0x1E, 0x85, 0x02, 0xCA, 0xD0, 0xFB,  // F047: VBLANK, 30 lines
        0xA9, 0x30, 0x85, 0x15, 0xA9, 0x08, 0x85, 0x17, 0xA9, 0x0F, 0x85, 0x19,  // F052: a tone on channel 0
        0xE6, 0x80,                                                  //       INC $80 (a frame counter)
        0x4C, 0x05, 0xF0};                                           //       JMP $F005
    for (size_t i = 0; i < code.size(); ++i) rom[i] = code[i];
    rom[0xFFC] = 0x00;
    rom[0xFFD] = 0xF0;
    return rom;
}

void testFrame() {
    Atari2600 vcs;
    std::string error;
    check(vcs.loadRom(testCartridge(), &error) && vcs.cartridge().schemeName() == "4K", "2600: a 4 KB cartridge");
    vcs.setSampleRate(48000);
    for (int i = 0; i < 10; ++i) vcs.runFrame();
    check(vcs.tia().lastFrameLines() == 262 && !vcs.pal(), "2600: an NTSC frame of 262 lines");
    check(vcs.refreshRate() > 59.8 && vcs.refreshRate() < 60.0, "2600: 59.9 frames a second");
    check(vcs.ram()[0] == 9, "2600: the RAM at 0x80 (the program counts its frames: " + std::to_string(vcs.ram()[0]) + ")");
    const plum::VideoFrame& f = vcs.frame();
    const int y = 100;
    const uint32_t yellow = f.pixel(0, y), blue = f.pixel(40, y);
    check(f.width == 160 && f.height == Atari2600::kNtscHeight, "2600: the picture is 160 wide");
    check(yellow == 0xFFFCFC54u && f.pixel(15, y) == yellow && f.pixel(16, y) != yellow && f.pixel(80, y) == yellow,
          "2600: PF0 on both halves, 16 pixels each");
    check(blue == 0xFF2D32B8u, "2600: the background's colour");
    int red = 0, first = -1;
    for (int x = 0; x < 160; ++x)
        if (f.pixel(x, y) == 0xFFB83232u) {
            if (first < 0) first = x;
            ++red;
        }
    check(red == 8, "2600: the player, 8 pixels wide (at " + std::to_string(first) + ")");
    check(f.info[static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(first)].layer == plum::Layer::Sprite &&
              f.info[static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth].layer == plum::Layer::Back,
          "2600: the player is a sprite, the playfield the back plane");
    // The picture's top: 9 lines above the first one shown.
    int shown = -1;
    for (int r = 0; r < f.height && shown < 0; ++r)
        if (f.pixel(40, r) == blue) shown = r;
    check(shown == 9, "2600: the 192 lines in the middle of the picture (first at " + std::to_string(shown) + ")");
    const std::vector<int16_t>& s = vcs.audioSamples();
    bool moves = false;
    for (size_t i = 2; i < s.size(); i += 2) moves |= s[i] != s[0];
    check(s.size() > 7000 && moves, "2600: the tone is heard (" + std::to_string(s.size() / 2) + " samples)");
}

// The TIA alone: registers written at a line's start, the line run, its pixels looked at.
void runLine(Tia& t) {
    for (int i = 0; i < Tia::kLineClocks; ++i) t.tick();
}
std::string objects(const Tia& t, int y, Tia::Object o) {
    std::string s;
    for (int x = 0; x < Tia::kWidth; ++x) s += t.line(y)[x].object == o ? '#' : '.';
    return s;
}

void testTia() {
    Tia t;
    t.reset();
    // Three close copies of a player (NUSIZ 3), its graphics 10000001.
    t.write(0x10, 0);  // RESP0 in the blank: at pixel 3
    t.write(0x04, 3);
    t.write(0x1B, 0x81);
    runLine(t);
    const std::string p = objects(t, 0, Tia::Player0);
    std::string want(Tia::kWidth, '.');
    for (int at : {3, 10, 19, 26, 35, 42}) want[static_cast<size_t>(at)] = '#';
    check(p == want, "TIA: three close copies of a player, 16 pixels apart");
    // A player twice as wide starts a pixel later; reflected, its graphics read backwards.
    t.write(0x04, 5);
    t.write(0x1B, 0xF0);
    t.write(0x0B, 0x08);
    runLine(t);
    check(objects(t, 1, Tia::Player0).substr(0, 24) == "............########....", "TIA: a double-width player, reflected");
    // HMOVE: +7 moves it 7 pixels left (from 3 to 156, round the edge); its first 8 pixels blanked.
    t.write(0x04, 0);
    t.write(0x0B, 0);
    t.write(0x1B, 0x80);
    t.write(0x20, 0x70);
    t.write(0x2A, 0);
    runLine(t);
    check(t.line(2)[156].object == Tia::Player0 && t.line(2)[3].object != Tia::Player0, "TIA: HMOVE moves it");
    check(t.line(2)[0].object == Tia::Blank && t.line(2)[7].object == Tia::Blank && t.line(2)[8].object != Tia::Blank,
          "TIA: HMOVE in the blank blanks the first 8 pixels");
    // The playfield reflected: PF2 bit 7 at both sides of the middle.
    t.write(0x2B, 0);
    t.write(0x1B, 0);
    t.write(0x0F, 0x80);
    t.write(0x0A, 0x01);
    runLine(t);
    const std::string pf = objects(t, 3, Tia::Playfield);
    check(pf.substr(76, 8) == "########" && pf.find('#') == 76, "TIA: the playfield reflected");
    // A collision: the player over the playfield, latched until CXCLR.
    t.write(0x2C, 0);
    t.write(0x1B, 0xFF);
    t.write(0x20, 0);
    t.write(0x2A, 0);
    t.write(0x0D, 0xF0);
    runLine(t);
    check((t.read(0x02, 0) & 0x80) && !(t.read(0x03, 0) & 0x80), "TIA: P0 and the playfield collide (CXP0FB)");
    t.write(0x2C, 0);
    check(!(t.read(0x02, 0) & 0x80), "TIA: CXCLR clears them");
    // The bits a read leaves undriven keep the data bus's.
    check((t.read(0x0C, 0x3F) & 0x3F) == 0x3F, "TIA: a read's low bits are the bus's");
}

void testRiot() {
    Atari2600 vcs;
    std::string error;
    vcs.loadRom(testCartridge(), &error);
    vcs.busWrite(0x294, 5);  // TIM1T
    const uint8_t a = vcs.busRead(0x284), b = vcs.busRead(0x284);
    check(a == 4 && b == 3, "RIOT: TIM1T counts each cycle (" + std::to_string(a) + ", " + std::to_string(b) + ")");
    for (int i = 0; i < 6; ++i) vcs.busRead(0x80);
    check((vcs.busRead(0x285) & 0x80) && vcs.busRead(0x284) > 0xF0, "RIOT: it runs out, sets TIMINT and goes on from FF");
    vcs.busWrite(0x296, 2);  // TIM64T
    for (int i = 0; i < 70; ++i) vcs.busRead(0x80);
    check(vcs.busRead(0x284) == 0, "RIOT: TIM64T counts every 64 cycles");
    plum::PadState one, two;
    one.left = true;
    two.up = true;
    one.select = true;
    vcs.setPads(one, two);
    check(vcs.busRead(0x280) == 0xBE && (vcs.busRead(0x282) & 0x0B) == 0x09, "RIOT: the joysticks and the switches");
    one.a = true;
    vcs.setPads(one, two);
    check(!(vcs.busRead(0x0C) & 0x80) && (vcs.busRead(0x0D) & 0x80), "TIA: the first fire button pressed");
}

void testCartridges() {
    // F8: two 4 KB banks, picked by touching 1FF8 and 1FF9.
    std::vector<uint8_t> rom(8192, 0);
    for (size_t i = 0; i < rom.size(); ++i) rom[i] = static_cast<uint8_t>(i * 7 + i / 4096);
    rom[0] = 0xAA;
    rom[4096] = 0xBB;
    Cartridge c;
    std::string error;
    check(c.load(rom, &error) && c.schemeName() == "F8", "F8: an 8 KB image");
    check(c.read(0x1000) == 0xBB, "F8: it starts in its last bank");
    c.read(0x1FF8);
    check(c.read(0x1000) == 0xAA, "F8: 1FF8 picks the first bank");
    c.write(0x1FF9, 0);
    check(c.read(0x1000) == 0xBB, "F8: so does a write to 1FF9 the second");
    // A Super Chip: the first 256 bytes of every bank the same.
    std::vector<uint8_t> sc(16384, 0x11);
    for (size_t b = 0; b < sc.size(); b += 4096)
        for (size_t i = 256; i < 4096; ++i) sc[b + i] = static_cast<uint8_t>(i);
    check(c.load(sc, &error) && c.schemeName() == "F6SC", "F6SC: a Super Chip told from its empty first bytes");
    c.write(0x1005, 0x5A);
    check(c.read(0x1085) == 0x5A, "F6SC: its RAM, written at 1000 and read at 1080");
    // 3F: STA $3F picks the lower 2 KB bank, the upper is the last.
    std::vector<uint8_t> f3(8192, 0);
    for (size_t b = 0; b < 4; ++b) f3[b * 2048 + 1] = static_cast<uint8_t>(0xC0 + b);
    f3[100] = 0x85, f3[101] = 0x3F, f3[200] = 0x85, f3[201] = 0x3F;
    check(c.load(f3, &error) && c.schemeName() == "3F", "3F: told from its STA $3F");
    c.snoop(0x003F, 2, true);
    check(c.read(0x1001) == 0xC2 && c.read(0x1801) == 0xC3, "3F: a write to 3F picks the bank");
    // E0: 1 KB slices.
    std::vector<uint8_t> e0(8192, 0);
    for (size_t b = 0; b < 8; ++b) e0[b * 1024] = static_cast<uint8_t>(0xE0 + b);
    e0[50] = 0x8D, e0[51] = 0xE0, e0[52] = 0x1F;
    check(c.load(e0, &error) && c.schemeName() == "E0", "E0: told from its STA $1FE0");
    c.read(0x1FE2);
    c.read(0x1FF1);
    check(c.read(0x1000) == 0xE2 && c.read(0x1800) == 0xE1 && c.read(0x1C00) == 0xE7, "E0: its slices");
    check(!c.load(std::vector<uint8_t>(5000, 0), &error), "an image of no scheme's size is not a cartridge");
}

void testSavestate() {
    Atari2600 vcs;
    std::string error;
    vcs.loadRom(testCartridge(), &error);
    for (int i = 0; i < 5; ++i) vcs.runFrame();
    std::vector<uint8_t> state;
    check(vcs.saveState(state), "savestate: saved");
    for (int i = 0; i < 3; ++i) vcs.runFrame();
    const uint8_t frames = vcs.ram()[0];
    const uint32_t pixel = vcs.frame().pixel(0, 100);
    check(vcs.loadState(state, &error) && vcs.ram()[0] == 4, "savestate: loaded");
    for (int i = 0; i < 3; ++i) vcs.runFrame();
    check(vcs.ram()[0] == frames && vcs.frame().pixel(0, 100) == pixel, "savestate: the same frames after it");
}

void testCheats() {
    plum::CheatPatch p;
    std::string error;
    check(decodeCheat("85:09", &p, &error) && p.address == 5 && p.value == 9, "cheats: XX:YY, a RAM byte");
    check(!decodeCheat("185:09", &p, &error), "cheats: only the RAM's addresses");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") {
        const std::vector<uint8_t> rom = testCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    testProcessor();
    testFrame();
    testTia();
    testRiot();
    testCartridges();
    testSavestate();
    testCheats();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
