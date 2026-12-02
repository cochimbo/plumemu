// The MSX core's tests. No game is needed: the V9938 draws what the tests put in its memory,
// and the machine runs C-BIOS with a small cartridge of the tests' own (also what the
// headless tests run: core_tests --write-cartridge).
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "ay8910.h"
#include "core/video_frame.h"
#include "msx.h"
#include "scc.h"
#include "v9938.h"

using namespace plummsx;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

void reg(V9938& v, int r, uint8_t value) {
    v.writeControl(value);
    v.writeControl(static_cast<uint8_t>(0x80 | r));
}

// A 16 KB cartridge at 0x4000 that hooks the BIOS's frame interrupt (H.TIMI) to count the
// frames at 0xE000, shows the count as the backdrop's colour and plays a tone of period
// 0x100 on the AY's first channel.
std::vector<uint8_t> countingCartridge() {
    std::vector<uint8_t> rom(0x4000, 0xFF);
    rom[0] = 'A';
    rom[1] = 'B';
    rom[2] = 0x10;
    rom[3] = 0x40;  // INIT at 0x4010
    for (int i = 4; i < 16; ++i) rom[static_cast<size_t>(i)] = 0;
    const std::vector<uint8_t> init = {
        0xF3,                    // DI
        0x21, 0x00, 0x00,        // LD HL,0
        0x22, 0x00, 0xE0,        // LD (E000h),HL
        0x21, 0xF7, 0x01,        // LD HL,01F7h: RST 30h, slot 1 (the BIOS's call to another slot)
        0x22, 0x9F, 0xFD,        // LD (FD9Fh),HL
        0x21, 0x40, 0x40,        // LD HL,4040h: to 0x4040
        0x22, 0xA1, 0xFD,        // LD (FDA1h),HL
        0x3E, 0xC9,              // LD A,C9h (RET)
        0x32, 0xA3, 0xFD,        // LD (FDA3h),A
        0x3E, 0x00, 0xD3, 0xA0, 0x3E, 0x00, 0xD3, 0xA1,  // R0 = 0
        0x3E, 0x01, 0xD3, 0xA0, 0x3E, 0x01, 0xD3, 0xA1,  // R1 = 1: period 0x100
        0x3E, 0x08, 0xD3, 0xA0, 0x3E, 0x0F, 0xD3, 0xA1,  // R8 = 15
        0x3E, 0x07, 0xD3, 0xA0, 0x3E, 0xBE, 0xD3, 0xA1,  // R7: tone A on
        0xFB,                    // EI
        0x18, 0xFE};             // JR $
    for (size_t i = 0; i < init.size(); ++i) rom[0x10 + i] = init[i];
    const std::vector<uint8_t> hook = {
        0x2A, 0x00, 0xE0,        // LD HL,(E000h)
        0x23,                    // INC HL
        0x22, 0x00, 0xE0,        // LD (E000h),HL
        0x7D,                    // LD A,L
        0xE6, 0x0F,              // AND 15
        0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99,  // R7 = the count
        0xC9};                   // RET
    for (size_t i = 0; i < hook.size(); ++i) rom[0x40 + i] = hook[i];
    return rom;
}

void testVdp() {
    V9938 v;
    v.reset();
    auto f = std::make_unique<plum::VideoFrame>();
    // Graphic 4: 256 x 212 at 4 bits, the names (the picture) at 0.
    reg(v, 0, 0x06);
    reg(v, 1, 0x40);
    reg(v, 2, 0x1F);
    reg(v, 8, 0x02);  // no sprites
    reg(v, 9, 0x80);  // 212 lines
    v.vram()[10 * 128 + 5] = 0x4A;  // dots 10 and 11 of line 10
    for (int line = 0; line < 212; ++line) v.runLine(line, true, *f);
    check(f->height == 212 && f->width == 256, "vdp: graphic 4 is 256 x 212");
    check(f->pixel(10, 10) == v.color(4) && f->pixel(11, 10) == v.color(10), "vdp: graphic 4's two dots of a byte");
    // The palette port: colour 4 to pure red.
    reg(v, 16, 4);
    v.writePalette(0x70);
    v.writePalette(0x00);
    check(v.color(4) == 0xFFFF0000, "vdp: a palette entry");
    // A command: HMMV fills a box with a byte, LMMV a dot of a colour.
    reg(v, 36, 0);  reg(v, 37, 0);  // DX
    reg(v, 38, 100); reg(v, 39, 0); // DY
    reg(v, 40, 16); reg(v, 41, 0);  // NX
    reg(v, 42, 4);  reg(v, 43, 0);  // NY
    reg(v, 44, 0x77);
    reg(v, 45, 0);
    reg(v, 46, 0xC0);
    check(v.vram()[100 * 128] == 0x77 && v.vram()[103 * 128 + 7] == 0x77 && v.vram()[103 * 128 + 8] != 0x77 &&
              v.vram()[104 * 128] != 0x77, "vdp: HMMV fills its box");
    // HMMV has no source: a full line is filled whatever SX was left at (Vampire Killer's title).
    reg(v, 32, 128); reg(v, 33, 0);  // SX
    reg(v, 38, 120);
    reg(v, 40, 0); reg(v, 41, 1);    // NX 256
    reg(v, 42, 1);
    reg(v, 44, 0x99);
    reg(v, 46, 0xC0);
    check(v.vram()[120 * 128] == 0x99 && v.vram()[120 * 128 + 127] == 0x99, "vdp: HMMV fills the whole width whatever SX");
    reg(v, 36, 3);
    reg(v, 38, 50);
    reg(v, 40, 1);
    reg(v, 42, 1);
    reg(v, 44, 0x05);
    reg(v, 46, 0x80);
    check(v.vram()[50 * 128 + 1] == 0x05, "vdp: LMMV sets a dot");
    // The status: S2's command bit; the line interrupt at line R19.
    reg(v, 15, 2);
    check((v.readStatus() & 0x01) == 0, "vdp: no command running after it is done");
    reg(v, 15, 1);
    reg(v, 19, 30);
    reg(v, 0, 0x16);  // the line interrupt on
    for (int line = 0; line <= 30; ++line) v.runLine(line, false, *f);
    check(v.irq() && (v.readStatus() & 1) && !v.irq(), "vdp: the line interrupt, cleared by S1");
    // Sprite mode 2's CC: a sprite with it ORs its colour into the one before it where both
    // have a dot, and shows its own where only it has one (Vampire Killer's Simon).
    reg(v, 8, 0x00);   // sprites on
    reg(v, 1, 0x40);   // 8 x 8 sprites
    reg(v, 5, 0xEF);   // the attributes at 7600h, the colours at 7400h
    reg(v, 11, 0);
    reg(v, 6, 0x0F);   // the patterns at 7800h
    for (int i = 0; i < 0x800; ++i) v.vram()[0x7400 + i] = 0;
    const uint8_t sprites[] = {29, 20, 0, 0, 29, 22, 1, 0, 216};
    for (size_t i = 0; i < sizeof sprites; ++i) v.vram()[0x7600 + i] = sprites[i];
    v.vram()[0x7800] = 0xF0;       // sprite 0: dots 20-23
    v.vram()[0x7808] = 0xF0;       // sprite 1: dots 22-25
    v.vram()[0x7400] = 0x02;       // sprite 0's first line: colour 2
    v.vram()[0x7410] = 0x40 | 4;   // sprite 1's: colour 4, CC
    for (int line = 0; line < 212; ++line) v.runLine(line, true, *f);
    check(f->pixel(21, 30) == v.color(2) && f->pixel(23, 30) == v.color(6) && f->pixel(25, 30) == v.color(4),
          "vdp: sprite mode 2's CC ORs the colours and shows its own dots");
    // As a TMS9918A: 16 KB and its fixed colours.
    V9938 t;
    t.reset();
    t.setTms(true);
    reg(t, 1, 0x40);
    reg(t, 7, 0x04);
    for (int line = 0; line < 192; ++line) t.runLine(line, true, *f);
    check(f->height == 192 && f->pixel(0, 0) == 0xFF5455ED, "vdp: as the MSX's TMS9918A");
}

void testSound() {
    Ay8910 ay;
    ay.reset();
    ay.select(0);
    ay.write(0x40);  // period 0x40
    ay.select(8);
    ay.write(15);
    ay.select(7);
    ay.write(0xBE);
    int changes = 0, last = -1;
    for (int i = 0; i < 3579545 / 10; i += 16) {
        ay.run(16);
        if (last >= 0 && ay.output() != last) ++changes;
        last = ay.output();
    }
    // 1789772 / 16 / 64 = about 1748 Hz: about 350 changes in a tenth of a second.
    check(changes > 320 && changes < 380, "sound: an AY tone at its pitch");
    Scc scc;
    scc.reset();
    for (int i = 0; i < 32; ++i) scc.write(i, static_cast<uint8_t>(i < 16 ? 100 : -100));
    scc.write(0x80, 0x00);
    scc.write(0x81, 0x01);  // channel 1 at 0x100
    scc.write(0x8A, 15);
    scc.write(0x8F, 0x01);
    scc.run(1);
    check(scc.read(3) == 100 && scc.output() == 100 * 15 * 4, "sound: the SCC plays its waveform");
}

void testMappers() {
    // Each mapper as its games write it.
    std::vector<uint8_t> konami;
    for (int i = 0; i < 30; ++i) konami.insert(konami.end(), {0x32, 0x00, 0x80});
    check(guessMapper(konami) == Mapper::Konami, "mappers: Konami guessed from its writes");
    std::vector<uint8_t> scc;
    for (int i = 0; i < 30; ++i) scc.insert(scc.end(), {0x32, 0x00, 0x90});
    check(guessMapper(scc) == Mapper::KonamiScc, "mappers: Konami SCC");
    std::vector<uint8_t> a8;
    for (int i = 0; i < 30; ++i) a8.insert(a8.end(), {0x32, 0x00, 0x68});
    check(guessMapper(a8) == Mapper::Ascii8, "mappers: ASCII 8 KB");

    std::vector<uint8_t> rom(0x20000, 0);
    for (int b = 0; b < 16; ++b) rom[static_cast<size_t>(b) * 0x2000] = static_cast<uint8_t>(b);
    rom[0] = 'A';
    rom[1] = 'B';
    Msx m;
    m.loadRom(rom);
    m.setMapper(Mapper::KonamiScc);
    m.reset();
    m.portOut(0xA8, 0x54);  // pages 1 and 2 to slot 1
    check(m.busRead(0x6000) == 1 && m.busRead(0x8000) == 2, "mappers: banks 1 and 2 at first");
    m.busWrite(0x9000, 7);
    check(m.busRead(0x8000) == 7, "mappers: a Konami SCC bank switch");
    m.busWrite(0x9000, 0x3F);
    m.busWrite(0x9800, 0x55);
    check(m.busRead(0x9800) == 0x55, "mappers: the SCC behind bank 0x3F");
    m.setMapper(Mapper::Ascii16);
    m.reset();
    m.portOut(0xA8, 0x54);
    m.busWrite(0x7000, 3);
    check(m.busRead(0x8000) == 6, "mappers: an ASCII 16 KB bank switch");
}

void runMachine(bool msx2) {
    const std::string name = msx2 ? "msx2: " : "msx: ";
    Msx m;
    m.setMsx2(msx2);
    m.setSampleRate(44100);
    std::string why;
    check(m.loadRom(countingCartridge(), &why), name + "the cartridge loads");
    // The RAM starts with whatever is in it: wait until the counter has gone up by one a
    // frame for a few frames running.
    auto counter = [&] { return m.ramByte(0xE000) | m.ramByte(0xE001) << 8; };
    int frames = 0, steady = 0, last = counter();
    while (frames < 1200 && steady < 5) {
        m.runFrame();
        ++frames;
        const int now = counter();
        steady = now == ((last + 1) & 0xFFFF) ? steady + 1 : 0;
        last = now;
    }
    const int count = counter();
    check(steady >= 5, name + "C-BIOS starts the cartridge, which counts the frames (after " + std::to_string(frames) + ")");
    m.runFrame();
    check((m.ramByte(0xE000) | m.ramByte(0xE001) << 8) == count + 1, name + "one interrupt a frame");
    check(!m.audioSamples().empty() && m.psg().reg(1) == 1, name + "the tone is set");
    std::vector<uint8_t> state;
    check(m.saveState(state), name + "a savestate");
    for (int i = 0; i < 5; ++i) m.runFrame();
    check(m.loadState(state, &why) && (m.ramByte(0xE000) | m.ramByte(0xE001) << 8) == count + 1, name + "the savestate loads back");
}

void testCheats() {
    plum::CheatPatch a;
    std::string why;
    check(decodeCheat("E010:09", &a, &why) && a.address == 0xE010 && a.value == 9, "cheats: a RAM address and its byte");
    check(!decodeCheat("8000:01", &a, &why), "cheats: not outside the RAM");
    Msx m;
    m.loadRom(countingCartridge());
    decodeCheat("E010:77", &a, &why);
    m.setCheats({a});
    m.runFrame();
    check(m.ramByte(0xE010) == 0x77, "cheats: applied every frame");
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
    testVdp();
    testSound();
    testMappers();
    runMachine(false);
    runMachine(true);
    testCheats();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
