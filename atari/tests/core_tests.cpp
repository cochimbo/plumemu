// The Atari core's tests. No game is needed: the 6502 runs short programs written here, on
// a bus of plain memory, and the 2600, the 7800 and the 5200 run cartridges made here that
// draw known frames.
// (The 6502's every instruction is checked against SingleStepTests' by atari-single-step.)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "atari2600.h"
#include "atari7800.h"
#include "atari5200.h"
#include "cart7800.h"
#include "lynx.h"
#include "lynx_songs.h"
#include "lynx_vgm.h"
#include "palette.h"
#include "pokey.h"
#include "cartridge.h"
#include "game_file.h"
#include "miniz.h"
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


// ---- The 7800.

// A 7800 cartridge (16K at C000, with its .a78 header) that counts the frames by MSTAT's
// vertical blank in 1801, shows the count as the background, counts its display list
// interrupts (one a frame, the fifth zone's) in 1802, plays a TIA tone and draws an object
// of four 160A bytes in its fourth zone, at 40. Its display list list has 16 zones of 16
// lines.
std::vector<uint8_t> test7800Cartridge(bool pokey = false) {
    std::vector<uint8_t> rom(0x4000, 0);
    auto at = [&](int address) -> uint8_t& { return rom[static_cast<size_t>(address - 0xC000)]; };
    const std::vector<uint8_t> code = {
        0x78, 0xD8, 0xA2, 0xFF, 0x9A,  // SEI CLD LDX #FF TXS
        0xA9, 0x1F, 0x85, 0x21, 0xA9, 0x46, 0x85, 0x22, 0xA9, 0x84, 0x85, 0x23,  // P0C1-3
        0xA9, 0x04, 0x85, 0x15, 0xA9, 0x10, 0x85, 0x17, 0xA9, 0x08, 0x85, 0x19,  // AUDC0 AUDF0 AUDV0
        0xA9, 0xE0, 0x85, 0x2C, 0xA9, 0x00, 0x85, 0x30,  // DPPH DPPL: E000
        0xA9, 0x40, 0x85, 0x3C,                          // CTRL: DMA on, 160A
        // C029: wait for the blank, count, wait for its end
        0x24, 0x28, 0x10, 0xFC,        // BIT MSTAT; BPL
        0xEE, 0x01, 0x18,              // INC 1801
        0xAD, 0x01, 0x18, 0x85, 0x20,  // LDA 1801; STA BACKGRND
        0x24, 0x28, 0x30, 0xFC,        // BIT MSTAT; BMI
        0x4C, 0x29, 0xC0,              // JMP C029
    };
    std::copy(code.begin(), code.end(), rom.begin());
    // The interrupt: C100: INC 1802; RTI.
    const uint8_t nmi[] = {0xEE, 0x02, 0x18, 0x40};
    std::copy(std::begin(nmi), std::end(nmi), rom.begin() + 0x100);
    // The display list list at E000: 16 zones of 16 lines, the fourth with the object's
    // list (E100), the fifth with an interrupt, the rest an empty list (E1F0).
    for (int z = 0; z < 16; ++z) {
        const int dl = z == 3 ? 0xE100 : 0xE1F0;
        at(0xE000 + 3 * z) = static_cast<uint8_t>(0x0F | (z == 4 ? 0x80 : 0));
        at(0xE000 + 3 * z + 1) = static_cast<uint8_t>(dl >> 8);
        at(0xE000 + 3 * z + 2) = static_cast<uint8_t>(dl);
    }
    // The object: its graphics at D000 + the line's offset, four bytes wide, palette 0, at 40.
    const uint8_t header[] = {0x00, 0x1C, 0xD0, 40, 0x00, 0x00};
    std::copy(std::begin(header), std::end(header), rom.begin() + 0x2100);
    for (int page = 0; page < 16; ++page) {
        const uint8_t bytes[] = {0x1B, 0xFF, 0xAA, 0x55};
        std::copy(std::begin(bytes), std::end(bytes), rom.begin() + 0x1000 + page * 0x100);
    }
    at(0xFFFA) = 0x00, at(0xFFFB) = 0xC1;  // NMI
    at(0xFFFC) = 0x00, at(0xFFFD) = 0xC0;  // reset
    at(0xFFFE) = 0x00, at(0xFFFF) = 0xC1;
    std::vector<uint8_t> file(128, 0);
    const char sig[] = "ATARI7800";
    std::copy(sig, sig + 9, file.begin() + 1);
    const char title[] = "plumemu test";
    std::copy(title, title + 12, file.begin() + 17);
    file[49 + 2] = 0x40;  // 16K
    if (pokey) file[54] = 0x40;  // a POKEY at 450
    file.insert(file.end(), rom.begin(), rom.end());
    return file;
}

void test7800Frame() {
    Atari7800 a;
    std::string error;
    check(a.loadRom(test7800Cartridge(), &error), "7800: the test cartridge loads (" + error + ")");
    check(a.cartridge().title() == "plumemu test" && !a.pal() && a.cartridge().scheme() == Cart7800::Scheme::Flat,
          "7800: its header read");
    for (int i = 0; i < 10; ++i) a.runFrame();
    check(a.ram()[1] >= 9 && a.ram()[1] <= 10, "7800: the frames counted by MSTAT (" + std::to_string(a.ram()[1]) + ")");
    check(a.ram()[2] >= 9 && a.ram()[2] <= 10, "7800: a display list interrupt a frame (" + std::to_string(a.ram()[2]) + ")");
    const plum::VideoFrame& f = a.frame();
    check(f.width == 320 && f.height == Atari7800::kNtscHeight, "7800: the frame's size");
    const uint32_t back = 0xFF000000u | mariaColor(a.mariaRegister(0), false);
    // The fourth zone (rows 48-63): 0x1B at x 40: background, then colours 1, 2 and 3.
    const int y = 50;
    check(f.pixel(80, y) == back && f.pixel(81, y) == back, "7800: 160A's colour 0 shows the background");
    check(f.pixel(82, y) == (0xFF000000u | mariaColor(0x1F, false)) && f.pixel(84, y) == (0xFF000000u | mariaColor(0x46, false)) &&
              f.pixel(86, y) == (0xFF000000u | mariaColor(0x84, false)),
          "7800: 160A's colours 1, 2 and 3, each two pixels wide");
    check(f.pixel(88, y) == (0xFF000000u | mariaColor(0x84, false)) && f.pixel(103, y) == (0xFF000000u | mariaColor(0x46, false)),
          "7800: the object's other bytes");
    check(f.pixel(82, 47) == back && f.pixel(82, 64) == back, "7800: the object only in its zone");
    check(!a.audioSamples().empty(), "7800: the TIA's sound");
}

void test7800Cartridges() {
    Cart7800 c;
    std::string error;
    std::vector<uint8_t> rom(0x20000);
    for (size_t i = 0; i < rom.size(); ++i) rom[i] = static_cast<uint8_t>(i / 0x4000);
    check(c.load(rom, &error) && c.scheme() == Cart7800::Scheme::SuperGame, "7800 SuperGame: 128K without a header");
    check(c.read(0xC000) == 7 && c.read(0x8000) == 0, "7800 SuperGame: the last bank fixed, the first switched in");
    c.write(0x8000, 5);
    check(c.read(0x8000) == 5 && c.read(0xBFFF) == 5, "7800 SuperGame: a bank switched");
    std::vector<uint8_t> big(0x24000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i / 0x4000);
    c.load(big, &error);
    c.write(0x8000, 2);
    check(c.read(0x4000) == 0 && c.read(0x8000) == 3 && c.read(0xC000) == 8, "7800 SuperGame 144K: the first bank at 4000");
    std::vector<uint8_t> flat(0x8000, 0x42);
    check(c.load(flat, &error) && c.scheme() == Cart7800::Scheme::Flat && c.read(0x8000) == 0x42 && c.read(0x7FFF) == 0,
          "7800: 32K at 8000");
}

void testPokey() {
    Pokey p;
    p.write(0x08, 0x00);  // AUDCTL: 64 kHz
    p.write(0x00, 0x00);  // AUDF1: the fastest
    p.write(0x01, 0xA8);  // AUDC1: pure tone, volume 8
    int changes = 0, last = p.output();
    for (int i = 0; i < 28 * 20; ++i) {
        p.tick();
        if (p.output() != last) ++changes, last = p.output();
    }
    check(changes >= 15 && changes <= 25, "POKEY: a pure tone toggles at its divider (" + std::to_string(changes) + ")");
    p.write(0x01, 0x18);  // volume only
    p.tick();
    check(p.output() == 8, "POKEY: volume only");
    Atari7800 a;
    std::string error;
    a.loadRom(test7800Cartridge(true), &error);
    check(a.cartridge().pokeyAt450(), "7800: a POKEY at 450 from the header");
}

void test7800Savestate() {
    Atari7800 a;
    std::string error;
    a.loadRom(test7800Cartridge(), &error);
    for (int i = 0; i < 5; ++i) a.runFrame();
    std::vector<uint8_t> state;
    check(a.saveState(state), "7800 savestate: saved");
    for (int i = 0; i < 3; ++i) a.runFrame();
    const uint8_t frames = a.ram()[1];
    const uint32_t pixel = a.frame().pixel(0, 100);
    check(a.loadState(state, &error), "7800 savestate: loaded");
    for (int i = 0; i < 3; ++i) a.runFrame();
    check(a.ram()[1] == frames && a.frame().pixel(0, 100) == pixel, "7800 savestate: the same frames after it");
    Atari2600 vcs;
    vcs.loadRom(testCartridge(), &error);
    check(!vcs.loadState(state, &error), "7800 savestate: not a 2600's");
}

void test7800Cheats() {
    plum::CheatPatch p;
    std::string error;
    check(decodeCheat7800("1805:09", &p, &error) && p.address == 5 && p.value == 9, "7800 cheats: 1800-27FF");
    check(decodeCheat7800("0045:01", &p, &error) && p.address == 0x845, "7800 cheats: the zero page's RAM is 2040's");
    check(!decodeCheat7800("4000:01", &p, &error), "7800 cheats: only RAM");
}

}  // namespace

// ---- The Lynx.

// A Lynx program for 0200-05FF: the timers set for 105 lines of 159 µs (about 60 frames a
// second) with timer 2's interrupt counting the frames in 0310, the display at C000 with
// pen 1 red and pen 2 green, one literal sprite drawn by Suzy (4 by 4 at 10,20: two red
// columns, two green), Suzy's maths (3 x 7 into 0300, 100 / 7 into 0301 and its remainder
// into 0302) and a sound channel's tone.
std::vector<uint8_t> lynxProgram() {
    std::vector<uint8_t> b;
    auto st = [&](int address, int value) {
        b.insert(b.end(), {0xA9, static_cast<uint8_t>(value), 0x8D, static_cast<uint8_t>(address), static_cast<uint8_t>(address >> 8)});
    };
    auto lda = [&](int address) { b.insert(b.end(), {0xAD, static_cast<uint8_t>(address), static_cast<uint8_t>(address >> 8)}); };
    auto sta = [&](int address) { b.insert(b.end(), {0x8D, static_cast<uint8_t>(address), static_cast<uint8_t>(address >> 8)}); };
    constexpr int kIrq = 0x0380;
    b.insert(b.end(), {0x78, 0xD8, 0xA2, 0xFF, 0x9A});  // SEI CLD LDX #FF TXS
    st(0xFFFE, kIrq & 0xFF), st(0xFFFF, kIrq >> 8);
    st(0xFD00, 158), st(0xFD01, 0x18);  // timer 0: 159 µs, reloading
    st(0xFD08, 104), st(0xFD09, 0x9F);  // timer 2: 105 of its lines, its interrupt on
    st(0xFD92, 0x0D), st(0xFD94, 0x00), st(0xFD95, 0xC0);  // the display at C000
    st(0xFDA0, 0), st(0xFDB0, 0), st(0xFDB1, 0x0F), st(0xFDA2, 0x0F);
    st(0xFC08, 0x00), st(0xFC09, 0xC0);  // VIDBAS
    st(0xFC04, 0), st(0xFC05, 0), st(0xFC06, 0), st(0xFC07, 0);
    st(0xFC10, 0x00), st(0xFC11, 0x04);  // SCBNEXT: 0400
    st(0xFC92, 0x20), st(0xFC90, 1), st(0xFC91, 1);  // no collisions; Suzy on, go
    b.insert(b.end(), {0x9C, 0x91, 0xFD});           // STZ CPUSLEEP
    st(0xFC52, 7), st(0xFC53, 0), st(0xFC54, 3), st(0xFC55, 0);  // CD = 7, AB = 3: multiply
    lda(0xFC60), sta(0x0300);
    st(0xFC56, 7), st(0xFC57, 0), st(0xFC60, 100), st(0xFC61, 0), st(0xFC62, 0), st(0xFC63, 0);  // NP = 7, EFGH = 100: divide
    lda(0xFC52), sta(0x0301), lda(0xFC6C), sta(0x0302);
    st(0xFD20, 0x40), st(0xFD21, 0x01), st(0xFD23, 0x01), st(0xFD27, 0x00), st(0xFD24, 50), st(0xFD25, 0x18);  // channel 0
    const int loop = 0x0200 + static_cast<int>(b.size()) + 1;
    b.insert(b.end(), {0x58, 0x4C, static_cast<uint8_t>(loop), static_cast<uint8_t>(loop >> 8)});  // CLI; JMP *
    std::vector<uint8_t> image(0x400, 0);
    std::copy(b.begin(), b.end(), image.begin());
    // The interrupt: PHA; LDA INTSET; STA INTRST; INC 0310; PLA; RTI.
    const uint8_t irq[] = {0x48, 0xAD, 0x81, 0xFD, 0x8D, 0x80, 0xFD, 0xEE, 0x10, 0x03, 0x68, 0x40};
    std::copy(std::begin(irq), std::end(irq), image.begin() + (kIrq - 0x200));
    // The sprite's block at 0400: 4 bits a pixel, normal, literal, its size loaded, its pens
    // loaded (each pen itself), data at 0500, at 10,20, size 1:1.
    const uint8_t scb[] = {0xC4, 0x90, 0x00, 0x00, 0x00, 0x00, 0x05, 10, 0, 20, 0, 0x00, 0x01, 0x00, 0x01,
                           0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    std::copy(std::begin(scb), std::end(scb), image.begin() + 0x200);
    // Its lines: four of two bytes (pixels 1 1 2 2), then the end.
    for (int i = 0; i < 4; ++i) {
        const uint8_t line[] = {0x03, 0x11, 0x22};
        std::copy(std::begin(line), std::end(line), image.begin() + 0x300 + 3 * i);
    }
    return image;
}

// The program as a BLL file (at 0200), or as a .lnx cartridge of 1K pages that the test's
// own boot ROM copies into RAM.
std::vector<uint8_t> lynxBll() {
    const std::vector<uint8_t> image = lynxProgram();
    std::vector<uint8_t> file = {0x80, 0x08, 0x02, 0x00, static_cast<uint8_t>((image.size() + 10) >> 8),
                                 static_cast<uint8_t>(image.size() + 10), 'B', 'S', '9', '3'};
    file.insert(file.end(), image.begin(), image.end());
    return file;
}

std::vector<uint8_t> lynxCartridge() {
    std::vector<uint8_t> file(64, 0);
    const char sig[] = "LYNX";
    std::copy(sig, sig + 4, file.begin());
    file[4] = 0x00, file[5] = 0x04;  // bank 0: pages of 1024 bytes
    file[8] = 1;
    const char title[] = "plumemu test";
    std::copy(title, title + 12, file.begin() + 10);
    std::vector<uint8_t> rom(256 * 1024, 0xFF);
    const std::vector<uint8_t> image = lynxProgram();
    std::copy(image.begin(), image.end(), rom.begin());
    file.insert(file.end(), rom.begin(), rom.end());
    return file;
}

// Not Atari's: a boot ROM that selects the cartridge's page 0, copies its 1K to 0200, maps
// the vectors to RAM and runs it.
std::vector<uint8_t> lynxTestBios() {
    std::vector<uint8_t> rom(Lynx::kBiosSize, 0);
    const uint8_t code[] = {
        0xA9, 0x00, 0x8D, 0x8B, 0xFD,  // IODAT: the address bit 0
        0xA9, 0x01, 0x8D, 0x87, 0xFD, 0xA9, 0x00, 0x8D, 0x87, 0xFD,  // the strobe up and down
        0xA9, 0x00, 0x85, 0x00, 0xA9, 0x02, 0x85, 0x01,  // (00) = 0200
        0xA2, 0x04, 0xA0, 0x00,                          // LDX #4 LDY #0
        0xAD, 0xB2, 0xFC, 0x91, 0x00, 0xC8, 0xD0, 0xF8,  // LDA RCART0; STA (00),Y; INY; BNE
        0xE6, 0x01, 0xCA, 0xD0, 0xF3,                    // INC 01; DEX; BNE
        0xA9, 0x08, 0x8D, 0xF9, 0xFF,                    // MAPCTL: the vectors RAM's
        0x4C, 0x00, 0x02,                                // JMP 0200
    };
    std::copy(std::begin(code), std::end(code), rom.begin());
    rom[0x1FC] = 0x00, rom[0x1FD] = 0xFE;
    return rom;
}

// A 5200 cartridge (8K, A000-BFFF): it sets its own interrupts (a vertical blank one that
// counts in 80, a display list one that counts in 81 and turns the background red, the
// keypad's continuation that keeps the key in 82, through plumemu's BIOS), a display list in
// the ROM (three blank lines of 8, a mode 6 line of A's with an interrupt, eight mode F
// lines) and a tone. With `title`, its end says it wants the BIOS's title screen.
std::vector<uint8_t> test5200Cartridge(bool title = false) {
    std::vector<uint8_t> rom(0x2000, 0);
    size_t pc = 0;
    auto emit = [&](std::initializer_list<int> bytes) {
        for (int v : bytes) rom[pc++] = static_cast<uint8_t>(v);
    };
    auto lda = [&](int v) { emit({0xA9, v & 0xFF}); };
    auto sta = [&](int a) { emit({0x8D, a & 0xFF, a >> 8}); };
    const int vbi = 0xA100, dli = 0xA120, kbd = 0xA140;
    emit({0x78, 0xD8, 0xA2, 0xFF, 0x9A});  // SEI CLD LDX #FF TXS
    lda(vbi), sta(0x202), lda(vbi >> 8), sta(0x203);
    lda(dli), sta(0x206), lda(dli >> 8), sta(0x207);
    lda(0x03), sta(0x200), lda(0xFC), sta(0x201);  // the BIOS's IRQ dispatcher
    lda(0x02), sta(0x208), lda(0xFD), sta(0x209);  // and its keypad routine
    lda(kbd), sta(0x20A), lda(kbd >> 8), sta(0x20B);
    lda(0x00), sta(0xD402), lda(0xB0), sta(0xD403);  // DLIST B000
    lda(0x22), sta(0xD400), lda(0xF8), sta(0xD409);  // DMACTL, CHBASE: the BIOS's characters
    lda(0x28), sta(0xC016), lda(0x0E), sta(0xC017), lda(0x94), sta(0xC018), lda(0x00), sta(0xC01A);
    lda(0x02), sta(0xE80F), lda(0x40), emit({0x85, 0x00}), sta(0xE80E);  // the keypad and its interrupt
    lda(0x04), sta(0xC01F);
    lda(0x40), sta(0xE800), lda(0xA8), sta(0xE801);  // AUDF1, AUDC1: a tone
    lda(0xC0), sta(0xD40E);                          // NMIEN
    emit({0x58});                                    // CLI
    const int loop = 0xA000 + static_cast<int>(pc);
    emit({0x4C, loop & 0xFF, loop >> 8});
    pc = vbi - 0xA000;
    emit({0x48, 0xE6, 0x80}), lda(0x00), sta(0xC01A), emit({0x68, 0x40});
    pc = dli - 0xA000;
    emit({0x48, 0xE6, 0x81}), lda(0x36), sta(0xD40A), sta(0xC01A), emit({0x68, 0x40});
    pc = kbd - 0xA000;
    emit({0x85, 0x82, 0x4C, 0xB2, 0xFC});  // STA 82; JMP XITVBL
    pc = 0x1000;
    emit({0x70, 0x70, 0x70, 0xC6, 0x00, 0xB1});
    for (int i = 0; i < 8; ++i) emit({0x0F});
    emit({0x41, 0x00, 0xB0});
    for (int i = 0; i < 20; ++i) rom[0x1100 + i] = static_cast<uint8_t>(i % 2 ? 0x00 : 0x21);
    for (int i = 0; i < 320; ++i) rom[0x1114 + i] = 0xF0;
    const char name[] = "PLUMEMU TEST";
    for (int i = 0; i < 12; ++i) rom[0x1FE8 + i] = static_cast<uint8_t>(name[i] == ' ' ? 0 : (name[i] - 0x20) | 0x40);
    rom[0x1FFC] = 0x58;
    rom[0x1FFD] = title ? 0x56 : 0xFF;
    rom[0x1FFE] = 0x00, rom[0x1FFF] = 0xA0;
    return rom;
}

void test5200() {
    Atari5200 a;
    std::string error;
    check(a.loadRom(test5200Cartridge(), &error), "5200: the test cartridge loads (" + error + ")");
    check(a.title() == "PLUMEMU TEST" && a.ownBios() && !a.twoChips(), "5200: its title, from BFE8");
    for (int i = 0; i < 10; ++i) a.runFrame();
    check(a.ram()[0x80] >= 9 && a.ram()[0x80] <= 10, "5200: a vertical blank interrupt a frame (" + std::to_string(a.ram()[0x80]) + ")");
    check(a.ram()[0x81] >= 9 && a.ram()[0x81] <= 10, "5200: a display list interrupt a frame (" + std::to_string(a.ram()[0x81]) + ")");
    const plum::VideoFrame& f = a.frame();
    check(f.width == Atari5200::kWidth && f.height == Atari5200::kHeight, "5200: the frame's size");
    auto colour = [](uint8_t c) { return 0xFF000000u | mariaColor(c, false); };
    // The mode 6 line (lines 32-39, rows 24-31): an A from colour clock 48, PF0 where its
    // second row is set (clocks 50-53), the background beside it.
    const int x48 = (48 - Atari5200::kFirstClock) * 2;
    check(f.pixel(x48 + 4, 25) == colour(0x28) && f.pixel(x48 + 10, 25) == colour(0x28) && f.pixel(x48, 25) == colour(0x00),
          "5200: a mode 6 character in PF0");
    // Under it, the mode F lines: four pixels of PF1's brightness on PF2, four of PF2.
    check(f.pixel(x48, 33) == colour(0x9E) && f.pixel(x48 + 4, 33) == colour(0x94), "5200: mode F's hi-res pixels");
    // The display list interrupt on the mode 6 line's last row turned the border red under it.
    check(f.pixel(2, 30) == colour(0x00) && f.pixel(2, 33) == colour(0x36), "5200: the background changed by the DLI after WSYNC");
    check(!a.audioSamples().empty(), "5200: the POKEY's sound");
    // The keypad: Start, through the BIOS's IRQ, its table and the continuation vector.
    plum::PadState start;
    start.start = true;
    a.setPads(start, {});
    a.runFrame();
    a.setPads({}, {});
    a.runFrame();
    check(a.ram()[0x82] == 0x0C, "5200: Start on the keypad reaches the game as 0C (" + std::to_string(a.ram()[0x82]) + ")");
    plum::PadState stick;
    stick.left = stick.down = stick.a = true;
    a.setPads(stick, {});
    check(a.busRead(0xE800) < 30 && a.busRead(0xE801) > 200 && a.busRead(0xE802) > 100 && a.busRead(0xE802) < 130,
          "5200: the stick's pots (left, down, the second one centred)");
    check(a.busRead(0xC010) == 0 && a.busRead(0xC011) == 1, "5200: the top button on TRIG0");

    // The BIOS's own start: the title screen for two seconds, then the cartridge.
    Atari5200 t;
    t.loadRom(test5200Cartridge(true), &error);
    for (int i = 0; i < 30; ++i) t.runFrame();
    check(t.ram()[0x80] == 0 && t.peek(0x2000) == 0x70 && t.ram()[0x06] == 0x20 && t.ram()[0x0202] == 0xB8,
          "5200 BIOS: the title's display list at 2000 and the vectors set");
    for (int i = 0; i < 120; ++i) t.runFrame();
    check(t.ram()[0x80] > 0, "5200 BIOS: and then the cartridge");

    // A 16K cartridge with two chips (its start in the first), one with one.
    std::vector<uint8_t> two(0x4000, 0xEA);
    two[0x3FFE] = 0x00, two[0x3FFF] = 0x50, two[0x3FFD] = 0xFF;
    Atari5200 c;
    check(c.loadRom(two, &error) && c.twoChips(), "5200: a two-chip 16K cartridge");
    std::vector<uint8_t> one = two;
    one[0x3FFF] = 0x80;
    check(c.loadRom(one, &error) && !c.twoChips(), "5200: a one-chip one");
    check(!c.loadRom(std::vector<uint8_t>(0x3000), &error), "5200: 12K is no cartridge");
    check(looks5200(test5200Cartridge()) && looks5200(test5200Cartridge(true)) && !looks5200(testCartridge()),
          "5200: game files tell its cartridges from a 2600's");

    // Savestates and cheats.
    std::vector<uint8_t> state;
    check(a.saveState(state), "5200 savestate: saved");
    for (int i = 0; i < 3; ++i) a.runFrame();
    const uint8_t frames = a.ram()[0x80];
    const uint32_t pixel = a.frame().pixel(100, 30);
    check(a.loadState(state, &error), "5200 savestate: loaded");
    for (int i = 0; i < 3; ++i) a.runFrame();
    check(a.ram()[0x80] == frames && a.frame().pixel(100, 30) == pixel, "5200 savestate: the same frames after it");
    Atari7800 other;
    other.loadRom(test7800Cartridge(), &error);
    check(!other.loadState(state, &error), "5200 savestate: not a 7800's");
    plum::CheatPatch p;
    check(decodeCheat5200("0310:09", &p, &error) && p.address == 0x310 && p.value == 9, "5200 cheats: a RAM address");
    check(!decodeCheat5200("4000:09", &p, &error), "5200 cheats: not the cartridge");
    a.setCheats({p});
    a.runFrame();
    check(a.ram()[0x310] == 9, "5200 cheats: written after the frame");
}

void checkLynxRun(Lynx& l, const std::string& what) {
    for (int i = 0; i < 10; ++i) l.runFrame();
    const uint8_t* ram = l.ram();
    check(ram[0x310] >= 8 && ram[0x310] <= 10, what + ": timer 2's interrupt a frame (" + std::to_string(ram[0x310]) + ")");
    check(l.linesThisFrame() == 105, what + ": 105 lines a frame (" + std::to_string(l.linesThisFrame()) + ")");
    check(l.refreshRate() > 59.8 && l.refreshRate() < 60.0, what + ": 59.9 frames a second");
    check(ram[0x300] == 21, what + ": Suzy multiplies (3 x 7 = " + std::to_string(ram[0x300]) + ")");
    check(ram[0x301] == 14 && ram[0x302] == 2, what + ": Suzy divides (100 / 7 = 14, 2 left)");
    const plum::VideoFrame& f = l.frame();
    check(f.width == 160 && f.height == 102, what + ": a 160 x 102 picture");
    check(f.pixel(10, 20) == 0xFFFF0000u && f.pixel(11, 23) == 0xFFFF0000u, what + ": the sprite's red pixels");
    check(f.pixel(12, 20) == 0xFF00FF00u && f.pixel(13, 23) == 0xFF00FF00u, what + ": the sprite's green pixels");
    check(f.pixel(9, 20) == 0xFF000000u && f.pixel(14, 20) == 0xFF000000u && f.pixel(10, 24) == 0xFF000000u &&
              f.pixel(10, 19) == 0xFF000000u,
          what + ": nothing around it");
    bool moves = false;
    const std::vector<int16_t>& s = l.audioSamples();
    for (size_t i = 2; i < s.size(); i += 2) moves |= s[i] != s[0];
    check(moves, what + ": the channel's tone is heard");
}

void testLynx() {
    Lynx l;
    std::string error;
    check(l.loadRom(lynxBll(), &error), "Lynx: a BLL program loads without the boot ROM (" + error + ")");
    checkLynxRun(l, "Lynx BLL");

    Lynx c;
    check(!c.loadRom(lynxCartridge(), &error) && error.find("BIOS") != std::string::npos, "Lynx: a cartridge asks for the boot ROM");
    check(!c.setBios(std::vector<uint8_t>(100)) && c.setBios(lynxTestBios()), "Lynx: a boot ROM is 512 bytes");
    check(c.loadRom(lynxCartridge(), &error) && c.title() == "plumemu test", "Lynx: the .lnx loads, its header read (" + error + ")");
    checkLynxRun(c, "Lynx cartridge");

    // Turned: the picture a quarter left, 102 wide; the red pixel at 10,20 goes to 20,149.
    c.setRotation(1);
    c.runFrame();
    check(c.frame().width == 102 && c.frame().height == 160 && c.frame().pixel(20, 149) == 0xFFFF0000u, "Lynx: turned left");
    c.setRotation(0);

    // Savestates.
    std::vector<uint8_t> state;
    check(l.saveState(state), "Lynx savestate: saved");
    for (int i = 0; i < 3; ++i) l.runFrame();
    const uint8_t frames = l.ram()[0x310];
    const uint32_t sum = l.checksum();
    check(l.loadState(state, &error), "Lynx savestate: loaded (" + error + ")");
    for (int i = 0; i < 3; ++i) l.runFrame();
    check(l.ram()[0x310] == frames && l.checksum() == sum, "Lynx savestate: the same frames after it");
    check(!c.loadState(state, &error), "Lynx savestate: not another game's");

    // Cheats.
    plum::CheatPatch p;
    check(decodeCheatLynx("0310:05", &p, &error) && p.address == 0x310 && p.value == 5, "Lynx cheats: XXXX:YY");
    check(!decodeCheatLynx("10000:05", &p, &error) && !decodeCheatLynx("0310", &p, &error), "Lynx cheats: bad ones refused");
    l.setCheats({p});
    l.runFrame();
    check(l.ram()[0x310] == 5, "Lynx cheats: written after the frame");
}

// The 2600's .bin files (the name of many collections' cartridges), alone and in a .zip,
// told from the Mega Drive's and the Master System's.
void testGameFiles() {
    const std::vector<uint8_t> card = testCartridge();
    check(looks2600(card), "game files: a 4 KB cartridge is a 2600's");
    std::vector<uint8_t> big(0x8000, 0);
    for (size_t end = 0x1000; end <= big.size(); end += 0x1000) big[end - 3] = 0xF0;
    check(looks2600(big), "game files: and a 32 KB one with a reset vector in each bank");
    big[0x3FFD] = 0x00;
    check(!looks2600(big), "game files: not if a bank's vector is outside the cartridge");
    std::vector<uint8_t> sms(0x8000, 0xF0);
    std::copy_n("TMR SEGA", 8, sms.begin() + 0x7FF0);
    check(!looks2600(sms), "game files: a Master System game is not one");
    std::vector<uint8_t> md(0x10000, 0xF0);
    std::copy_n("SEGA", 4, md.begin() + 0x100);
    check(!looks2600(md) && !looks2600(std::vector<uint8_t>(0x20000, 0xF0)), "game files: nor a Mega Drive one");

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "plumatari_game_files";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string bin = (dir / "Combat (USA).bin").u8string(), zip = (dir / "Combat (USA).zip").u8string(),
                      mdBin = (dir / "Sonic.bin").u8string();
    for (const auto& [path, data] : {std::pair{bin, card}, std::pair{mdBin, md}}) {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (f) std::fwrite(data.data(), 1, data.size(), f), std::fclose(f);
    }
    {  // A zip with the file stored (miniz here only reads them).
        const std::string name = "Combat (USA).bin";
        const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, card.data(), card.size()));
        const uint32_t size = static_cast<uint32_t>(card.size()), nameSize = static_cast<uint32_t>(name.size());
        std::vector<uint8_t> z;
        auto put = [&](uint32_t v, int bytes) {
            for (int i = 0; i < bytes; ++i) z.push_back(static_cast<uint8_t>(v >> (8 * i)));
        };
        put(0x04034B50, 4), put(10, 2), put(0, 2), put(0, 2), put(0, 2), put(0x21, 2), put(crc, 4), put(size, 4), put(size, 4),
            put(nameSize, 2), put(0, 2);
        z.insert(z.end(), name.begin(), name.end());
        z.insert(z.end(), card.begin(), card.end());
        const uint32_t central = static_cast<uint32_t>(z.size());
        put(0x02014B50, 4), put(20, 2), put(10, 2), put(0, 2), put(0, 2), put(0, 2), put(0x21, 2), put(crc, 4), put(size, 4),
            put(size, 4), put(nameSize, 2), put(0, 2), put(0, 2), put(0, 2), put(0, 2), put(0, 4), put(0, 4);
        z.insert(z.end(), name.begin(), name.end());
        const uint32_t centralSize = static_cast<uint32_t>(z.size()) - central;
        put(0x06054B50, 4), put(0, 2), put(0, 2), put(1, 2), put(1, 2), put(centralSize, 4), put(central, 4), put(0, 2);
        FILE* f = std::fopen(zip.c_str(), "wb");
        if (f) std::fwrite(z.data(), 1, z.size(), f), std::fclose(f);
    }
    std::vector<uint8_t> rom;
    std::string error;
    check(is2600Bin(bin) && isGameFile(bin) && readGameFile(bin, rom, &error) && rom == card, "game files: a 2600 .bin");
    rom.clear();
    check(is2600Bin(zip) && isGameFile(zip) && readGameFile(zip, rom, &error) && rom == card, "game files: and in a .zip");
    check(!is2600Bin(mdBin) && !isGameFile(mdBin), "game files: a Mega Drive .bin stays the Mega Drive's");
    fs::remove_all(dir, ec);
}

// Sacar canciones' test program (BLL, at 0200): a sound program in timer 2's interrupt (the
// frame's) that plays the song asked for in 01 (1-3) on channel 0 over a drone on channel
// 1 (both set again with each song), a note a second; the main program asks for song 1 after 2 s and for song 2 when its
// frame counter wraps. Song 1 loops after 8 notes, song 2 after 6, song 3 ends after 10.
std::vector<uint8_t> lynxMusicProgram() {
    const std::vector<uint8_t> image = {
        0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0x64, 0x00, 0x64, 0x01, 0x64, 0x02, 0x64, 0x05, 0xA9, 0x5C, 0x8D,
        0xFE, 0xFF, 0xA9, 0x02, 0x8D, 0xFF, 0xFF, 0xA9, 0x9E, 0x8D, 0x00, 0xFD, 0xA9, 0x18, 0x8D, 0x01,
        0xFD, 0xA9, 0x68, 0x8D, 0x08, 0xFD, 0xA9, 0x9F, 0x8D, 0x09, 0xFD, 0xA9, 0x10, 0x8D, 0x28, 0xFD,
        0xA9, 0x01, 0x8D, 0x29, 0xFD, 0x8D, 0x2B, 0xFD, 0xA9, 0xC8, 0x8D, 0x2C, 0xFD, 0xA9, 0x1A, 0x8D,
        0x2D, 0xFD, 0x58, 0xA5, 0x00, 0xC9, 0x78, 0x90, 0xFA, 0xA9, 0x01, 0x20, 0x59, 0x02, 0xA5, 0x00,
        0xD0, 0xFC, 0xA9, 0x02, 0x20, 0x59, 0x02, 0x80, 0xFE, 0x85, 0x01, 0x60, 0x48, 0xDA, 0x5A, 0xA9,
        0x04, 0x8D, 0x80, 0xFD, 0xE6, 0x00, 0xA5, 0x01, 0xC5, 0x02, 0xF0, 0x05, 0x85, 0x02, 0x20, 0x80,
        0x02, 0xA5, 0x02, 0xF0, 0x07, 0xC6, 0x05, 0xD0, 0x03, 0x20, 0xC4, 0x02, 0x7A, 0xFA, 0x68, 0x40,
        0xC9, 0x04, 0xB0, 0x2B, 0xC9, 0x00, 0xF0, 0x27, 0xAA, 0xBD, 0xFD, 0x02, 0x85, 0x03, 0xBD, 0x01,
        0x03, 0x85, 0x04, 0xA9, 0x01, 0x85, 0x05, 0xA9, 0x20, 0x8D, 0x20, 0xFD, 0xA9, 0x01, 0x8D, 0x21,
        0xFD, 0x8D, 0x23, 0xFD, 0xA9, 0x10, 0x8D, 0x28, 0xFD, 0xA9, 0x1A, 0x8D, 0x2D, 0xFD, 0x60, 0x64,
        0x02, 0x9C, 0x20, 0xFD, 0x9C, 0x25, 0xFD, 0x9C, 0x28, 0xFD, 0x9C, 0x2D, 0xFD, 0x9C, 0x22, 0xFD,
        0x9C, 0x2A, 0xFD, 0x60, 0xA0, 0x00, 0xB1, 0x03, 0xC9, 0xFF, 0xD0, 0x0E, 0xA6, 0x02, 0xBD, 0xFD,
        0x02, 0x85, 0x03, 0xBD, 0x01, 0x03, 0x85, 0x04, 0xB1, 0x03, 0xC9, 0xFE, 0xD0, 0x06, 0x64, 0x02,
        0x64, 0x01, 0x80, 0xCB, 0x8D, 0x24, 0xFD, 0xC8, 0xB1, 0x03, 0x85, 0x05, 0xA9, 0x19, 0x8D, 0x25,
        0xFD, 0x18, 0xA5, 0x03, 0x69, 0x02, 0x85, 0x03, 0x90, 0x02, 0xE6, 0x04, 0x60, 0x00, 0x05, 0x16,
        0x23, 0x00, 0x03, 0x03, 0x03, 0x64, 0x3C, 0x59, 0x3C, 0x4F, 0x3C, 0x4B, 0x3C, 0x42, 0x3C, 0x3B,
        0x3C, 0x34, 0x3C, 0x31, 0x3C, 0xFF, 0x96, 0x3C, 0x78, 0x3C, 0x64, 0x3C, 0x78, 0x3C, 0x96, 0x3C,
        0xB4, 0x3C, 0xFF, 0x28, 0x3C, 0x2D, 0x3C, 0x32, 0x3C, 0x38, 0x3C, 0x3F, 0x3C, 0x47, 0x3C, 0x50,
        0x3C, 0x5A, 0x3C, 0x65, 0x3C, 0x71, 0x3C, 0xFE};
    std::vector<uint8_t> file = {0x80, 0x08, 0x02, 0x00, static_cast<uint8_t>((image.size() + 10) >> 8),
                                 static_cast<uint8_t>(image.size() + 10), 'B', 'S', '9', '3'};
    file.insert(file.end(), image.begin(), image.end());
    return file;
}

int risingEdges(const std::vector<int16_t>& pcm) {
    int n = 0;
    for (size_t i = 2; i < pcm.size(); i += 2)
        if (pcm[i - 2] <= 0 && pcm[i] > 0) ++n;
    return n;
}

void testLynxSongs() {
    LynxSongRipper::Options options;
    options.watchSeconds = 12;
    options.game = "prueba";
    LynxSongRipper::Progress progress;
    std::vector<LynxSongRipper::Song> songs;
    std::string error, report;
    const bool ok = LynxSongRipper::run(lynxMusicProgram(), {}, options, &progress, &songs, &error, &report);
    check(ok && songs.size() == 3, "Lynx songs: the three songs of the program (" + std::to_string(songs.size()) + "; " + error + ")\n" + report);
    if (songs.size() != 3) return;
    check(songs[0].number == 1 && songs[1].number == 2 && songs[2].number == 3, "Lynx songs: by the numbers that ask for them");
    check(std::abs(songs[0].loopSeconds - 8) < 0.15 && std::abs(songs[1].loopSeconds - 6) < 0.15 && songs[2].loopSeconds == 0,
          "Lynx songs: the first two loop (8 and 6 notes), the third ends (" + std::to_string(songs[0].loopSeconds) + ", " +
              std::to_string(songs[1].loopSeconds) + ")");
    check(songs[2].seconds > 9.5 && songs[2].seconds < 11.5, "Lynx songs: the third lasts its 10 notes (" + std::to_string(songs[2].seconds) + ")");
    check(isLynxVgm(songs[0].vgz), "Lynx songs: each a Lynx VGM");
    std::vector<int16_t> pcm;
    const bool played = renderLynxVgm(songs[0].vgz, 20, 44100, &pcm, &error);
    check(played && pcm.size() / 2 > 19 * 44100 && pcm.size() / 2 < 21 * 44100 && risingEdges(pcm) > 1000,
          "Lynx songs: which plays, round its loop (" + std::to_string(pcm.size() / 2) + " samples, " +
              std::to_string(risingEdges(pcm)) + " rises " + error + ")");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") {
        const std::vector<uint8_t> rom = testCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-lynx") {
        // The BLL program (program.lnx), the cartridge (cart.lnx) and its boot ROM (boot.img).
        const std::string dir = argv[2];
        bool ok = true;
        for (const auto& [name, data] : {std::pair{"/program.lnx", lynxBll()}, std::pair{"/cart.lnx", lynxCartridge()},
                                         std::pair{"/boot.img", lynxTestBios()}}) {
            FILE* f = std::fopen((dir + name).c_str(), "wb");
            ok = ok && f && std::fwrite(data.data(), 1, data.size(), f) == data.size();
            if (f) std::fclose(f);
        }
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-lynx-music") {
        const std::vector<uint8_t> program = lynxMusicProgram();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(program.data(), 1, program.size(), f) == program.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-5200-cartridge") {
        const std::vector<uint8_t> rom = test5200Cartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--write-7800-cartridge") {
        const std::vector<uint8_t> rom = test7800Cartridge();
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
    test7800Frame();
    test7800Cartridges();
    testPokey();
    test7800Savestate();
    test7800Cheats();
    testLynx();
    testLynxSongs();
    test5200();
    testGameFiles();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
