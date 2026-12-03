// The Vectrex core's tests. No game and no BIOS are needed: a few instructions of the tests'
// own check the 6809 on a bus of plain memory, and a small cartridge of the tests' own (with
// a BIOS of a few bytes that only starts it: what the headless tests run too, core_tests
// --write-cartridge and --write-bios) draws a square, counts the frames by timer 2's interrupt,
// reads the buttons and plays a tone.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/video_frame.h"
#include "game_file.h"
#include "vectrex.h"

using namespace plumvec;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// Bytes, appended as written.
struct Code {
    std::vector<uint8_t> bytes;
    Code& operator()(std::initializer_list<int> list) {
        for (int v : list) bytes.push_back(static_cast<uint8_t>(v));
        return *this;
    }
    Code& text(const char* s) {
        while (*s) bytes.push_back(static_cast<uint8_t>(*s++));
        return *this;
    }
    uint16_t here(uint16_t base) const { return static_cast<uint16_t>(base + bytes.size()); }
    // The usual ones (extended addressing).
    Code& lda(int v) { return (*this)({0x86, v}); }
    Code& sta(int a) { return (*this)({0xB7, a >> 8, a & 0xFF}); }
    Code& clr(int a) { return (*this)({0x7F, a >> 8, a & 0xFF}); }
    Code& inc(int a) { return (*this)({0x7C, a >> 8, a & 0xFF}); }
    Code& set(int a, int v) { return lda(v).sta(a); }
};

class TestBus : public M6809Bus {
public:
    std::vector<uint8_t> mem = std::vector<uint8_t>(0x10000);
    uint8_t read(uint16_t a) override { return mem[a]; }
    void write(uint16_t a, uint8_t v) override { mem[a] = v; }
};

// Runs a snippet put at 0x1000 until it reaches its end; the cycles it took.
int runSnippet(TestBus& bus, M6809& cpu, const Code& c) {
    for (size_t i = 0; i < c.bytes.size(); ++i) bus.mem[0x1000 + i] = c.bytes[i];
    bus.mem[0xFFFE] = 0x10;
    bus.mem[0xFFFF] = 0x00;
    cpu.reset();
    const uint16_t end = static_cast<uint16_t>(0x1000 + c.bytes.size());
    int cycles = 0;
    for (int i = 0; i < 1000 && cpu.pc != end; ++i) cycles += cpu.step();
    return cycles;
}

void testCpu() {
    TestBus bus;
    M6809 cpu(bus);
    {
        Code c;
        c.lda(0x7F)({0x8B, 0x01});  // ADDA #1
        runSnippet(bus, cpu, c);
        check(cpu.a == 0x80 && (cpu.cc & M6809::kV) && (cpu.cc & M6809::kN) && (cpu.cc & M6809::kH) && !(cpu.cc & M6809::kC),
              "6809: ADDA overflows into N, V and H");
    }
    {
        Code c;
        c({0xCC, 0x12, 0x34, 0xC3, 0xED, 0xCC});  // LDD #$1234, ADDD #$EDCC
        runSnippet(bus, cpu, c);
        check(cpu.d() == 0 && (cpu.cc & M6809::kZ) && (cpu.cc & M6809::kC), "6809: ADDD carries to zero");
    }
    {
        Code c;
        c.lda(0x15)({0x8B, 0x27, 0x19});  // ADDA #$27, DAA
        runSnippet(bus, cpu, c);
        check(cpu.a == 0x42, "6809: DAA makes 15 + 27 = 42");
    }
    {
        Code c;
        c.lda(12)({0xC6, 13, 0x3D});  // LDB #13, MUL
        const int cycles = runSnippet(bus, cpu, c);
        check(cpu.d() == 156 && cycles == 2 + 2 + 11, "6809: MUL, in its 11 cycles");
    }
    {
        Code c;
        c({0x8E, 0x20, 0x00});        // LDX #$2000
        c.lda(0xAB)({0xA7, 0x05});    // STA 5,X
        c({0xE6, 0x80});              // LDB ,X+
        c({0x10, 0x8E, 0x30, 0x00});  // LDY #$3000
        c({0xAF, 0xA4});              // STX ,Y
        c({0xA6, 0xB4});              // LDA [,Y]
        bus.mem[0x2000] = 0x5A;
        bus.mem[0x2001] = 0x77;
        runSnippet(bus, cpu, c);
        check(bus.mem[0x2005] == 0xAB && cpu.b == 0x5A && cpu.x == 0x2001 && cpu.a == 0x77,
              "6809: indexed (offset, post-increment, indirect)");
    }
    {
        Code c;
        c({0x10, 0xCE, 0x30, 0x00});  // LDS #$3000
        c({0x8E, 0x11, 0x11, 0x10, 0x8E, 0x22, 0x22});  // LDX #$1111, LDY #$2222
        c({0x34, 0x30});              // PSHS X,Y
        c({0x8E, 0, 0, 0x10, 0x8E, 0, 0});
        c({0x35, 0x30});              // PULS X,Y
        runSnippet(bus, cpu, c);
        check(cpu.x == 0x1111 && cpu.y == 0x2222 && cpu.s == 0x3000 && bus.mem[0x2FFC] == 0x11, "6809: PSHS and PULS");
    }
    {
        Code c;
        c({0x10, 0xCE, 0x30, 0x00});        // LDS #$3000
        c({0x8D, 0x05});                    // BSR +5
        c({0x17, 0x00, 0x06});              // LBSR +6
        c({0x20, 0x08});                    // BRA to the end
        c.inc(0x2100)({0x39});              // INC $2100, RTS
        c.inc(0x2101)({0x39});              // INC $2101, RTS
        bus.mem[0x2100] = bus.mem[0x2101] = 0;
        runSnippet(bus, cpu, c);
        check(bus.mem[0x2100] == 1 && bus.mem[0x2101] == 1 && cpu.s == 0x3000, "6809: BSR, LBSR and RTS");
    }
    {
        Code c;
        c.lda(0x05)({0x81, 0x09});    // CMPA #9
        c({0x2D, 0x02});              // BLT +2
        c({0x86, 0x00});              // (skipped) LDA #0
        c({0x1E, 0x89});              // EXG A,B
        c({0xC6, 0x90, 0x1D});        // LDB #$90, SEX
        c({0x1F, 0x01});              // TFR D,X
        runSnippet(bus, cpu, c);
        check(cpu.x == 0xFF90, "6809: CMPA and BLT, EXG, SEX and TFR");
    }
    {
        // An interrupt: everything pushed, I set, the handler's RTI back.
        Code c;
        c({0x10, 0xCE, 0x30, 0x00});  // LDS #$3000
        c({0x1C, 0xEF});              // ANDCC #$EF
        c({0x12, 0x12});              // NOP NOP
        for (size_t i = 0; i < c.bytes.size(); ++i) bus.mem[0x1000 + i] = c.bytes[i];
        bus.mem[0x1800] = 0x3B;  // RTI
        bus.mem[0xFFF8] = 0x18;
        bus.mem[0xFFF9] = 0x00;
        bus.mem[0xFFFE] = 0x10;
        bus.mem[0xFFFF] = 0x00;
        cpu.reset();
        cpu.step();
        cpu.step();
        cpu.setIrq(true);
        const int cycles = cpu.step();
        const bool taken = cpu.pc == 0x1800 && (cpu.cc & M6809::kI) && cpu.s == 0x3000 - 12 && cycles == 19;
        cpu.setIrq(false);
        cpu.step();
        check(taken && cpu.pc == 0x1006 && !(cpu.cc & M6809::kI), "6809: IRQ in 19 cycles, and RTI");
    }
}

constexpr int VIA = 0xD000;

// A BIOS of a few bytes: it jumps to the cartridge's code, and the IRQ goes to the RAM (as
// the real one sends it).
std::vector<uint8_t> testBios() {
    std::vector<uint8_t> bios(Vectrex::kBiosSize, 0x12);  // NOP
    bios[0] = 0x7E;  // JMP $0030
    bios[1] = 0x00;
    bios[2] = 0x30;
    for (int v = 0; v < 8; ++v) {
        bios[0x1FF0u + v * 2u] = 0xE0;
        bios[0x1FF1u + v * 2u] = 0x00;
    }
    bios[0x1FF8] = 0xCB;
    bios[0x1FF9] = 0xF8;
    return bios;
}

// A sound register of the AY, through the VIA as the BIOS writes it.
void psgWrite(Code& c, int reg, int value) {
    c.set(VIA + 1, reg).set(VIA, 0x19).set(VIA, 0x01);
    c.set(VIA + 1, value).set(VIA, 0x11).set(VIA, 0x01);
}

std::vector<uint8_t> testCartridge() {
    Code c;
    c.text("g GCE 2026")({0x80, 0xFD, 0x0D});
    c({0xF8, 0x50, 0x20, 0xD0}).text("PLUMEMU TEST")({0x80, 0x00});
    while (c.bytes.size() < 0x30) c({0});
    c({0x10, 0xCE, 0xCB, 0xEA});            // LDS #$CBEA
    c.set(VIA + 3, 0xFF).set(VIA + 2, 0x9F);  // DDRA, DDRB
    c.set(VIA + 11, 0x98);                  // ACR: timer 1 on PB7, shift out at the clock's rate
    c.set(VIA, 0x01);
    psgWrite(c, 0, 0x80);
    psgWrite(c, 1, 0x00);
    psgWrite(c, 7, 0x3E);
    psgWrite(c, 8, 0x0F);
    const size_t jmpAt = c.bytes.size();
    c.set(0xCBF8, 0x7E)({0xCC, 0, 0, 0xFD, 0xCB, 0xF9});  // JMP handler into the RAM
    c.set(VIA + 14, 0xA0)({0x1C, 0xEF});    // timer 2's interrupt; ANDCC #$EF
    const uint16_t loop = c.here(0);
    c.set(VIA + 8, 0x30).set(VIA + 9, 0x75);  // timer 2: 30000 cycles
    c.set(VIA + 12, 0xCC);                  // zero, blank
    c.set(VIA + 1, 0x7F).set(VIA, 0x04).set(VIA, 0x01);  // brightness 127
    c.clr(VIA + 1).set(VIA, 0x02).set(VIA, 0x01);        // the reference at 0
    c.set(VIA + 12, 0xCE);                  // the beam may move
    const int square[4][2] = {{0, 64}, {64, 0}, {0, -64}, {-64, 0}};
    for (const auto& s : square) {
        c.set(VIA + 1, s[0] & 0xFF).clr(VIA).set(VIA, 0x01);  // Y
        c.set(VIA + 1, s[1] & 0xFF);                          // X
        c.set(VIA + 4, 0x40).clr(VIA + 5);                    // timer 1: the ramp, 64 cycles
        c.set(VIA + 10, 0xFF);                                // the beam on
        const uint16_t wait = c.here(0);
        c({0xB6, (VIA + 13) >> 8, (VIA + 13) & 0xFF, 0x85, 0x40, 0x27});  // LDA IFR, BITA #$40, BEQ wait
        c({static_cast<int>(static_cast<uint8_t>(wait - (c.here(0) + 1)))});
        c.clr(VIA + 10);                                      // and off
    }
    // The buttons: the AY's register 14 read through port A.
    c.set(VIA + 1, 14).set(VIA, 0x19).set(VIA, 0x01).clr(VIA + 3).set(VIA, 0x09);
    c({0xB6, (VIA + 1) >> 8, (VIA + 1) & 0xFF}).sta(0xC883);
    c.set(VIA, 0x01).set(VIA + 3, 0xFF);
    const uint16_t wait = c.here(0);
    c({0xB6, 0xC8, 0x81, 0xB1, 0xC8, 0x82, 0x27});  // LDA $C881, CMPA $C882, BEQ wait
    c({static_cast<int>(static_cast<uint8_t>(wait - (c.here(0) + 1)))});
    c.sta(0xC882).inc(0xC880);
    c({0x7E, loop >> 8, loop & 0xFF});  // JMP loop
    const uint16_t handler = c.here(0);
    c.inc(0xC881)({0xB6, (VIA + 8) >> 8, (VIA + 8) & 0xFF, 0x3B});  // INC $C881, LDA T2 low, RTI
    c.bytes[jmpAt + 6] = static_cast<uint8_t>(handler >> 8);
    c.bytes[jmpAt + 7] = static_cast<uint8_t>(handler);
    c.bytes.resize(0x2000, 0xFF);
    return c.bytes;
}

void testMachine() {
    Vectrex v;
    std::string error;
    check(!v.setBios(std::vector<uint8_t>(100), &error), "machine: a BIOS of 8 KB (or 4 KB) only");
    {
        Vectrex half;
        const std::vector<uint8_t> whole = testBios();
        std::vector<uint8_t> top(whole.begin() + 0x1000, whole.end());
        check(half.setBios(top, &error), "machine: the executive alone (4 KB)");
    }
    check(v.setBios(testBios(), &error), "machine: the BIOS");
    check(v.loadRom(testCartridge(), &error), "machine: the cartridge loads");
    check(v.title() == "PLUMEMU TEST", "machine: the title from the header (" + v.title() + ")");
    v.setSampleRate(44100);
    for (int i = 0; i < 10; ++i) v.runFrame();
    const int frames = v.ram()[0x80];
    check(frames >= 8 && frames <= 10, "machine: a frame each timer 2 (" + std::to_string(frames) + ")");
    int longLines = 0;
    for (const Vectrex::Line& l : v.lines())
        if (std::abs(l.x1 - l.x0) + std::abs(l.y1 - l.y0) > 2000) ++longLines;
    check(longLines == 4, "beam: the square's four lines (" + std::to_string(longLines) + ")");
    bool closes = false, right = false, up = false;
    for (const Vectrex::Line& l : v.lines()) {
        if (l.x1 - l.x0 > 2000 && std::abs(l.y1 - l.y0) < 50) right = true;
        if (l.y0 - l.y1 > 2000 && std::abs(l.x1 - l.x0) < 50) up = true;
        if (std::abs(l.x0 - Vectrex::kBeamWidth / 2) < 300 && std::abs(l.y0 - Vectrex::kBeamHeight / 2) < 300) closes = true;
    }
    check(right && up && closes, "beam: right, then up, from the middle");
    check(v.lines().empty() || v.lines()[0].z == 127, "beam: at the brightness set");
    const plum::VideoFrame& f = v.frame();
    int lit = 0;
    for (int y = 0; y < Vectrex::kHeight; ++y)
        for (int x = 0; x < Vectrex::kWidth; ++x)
            if (f.pixel(x, y) & 0x00FF0000) ++lit;
    const uint32_t middle = f.pixel(Vectrex::kWidth / 2, Vectrex::kHeight / 2);
    check(f.width == Vectrex::kWidth && lit > 200 && lit < 20000 && (middle & 0xFF) > 100, "picture: the square, lit (" + std::to_string(lit) + ")");
    check((f.pixel(5, 5) & 0xFFFFFF) == 0, "picture: dark away from it");
    bool sound = false;
    for (int16_t s : v.audioSamples()) sound |= s != 0;
    check(sound && v.audioSamples().size() > 2 * 44100 / 50 * 9, "sound: the AY's tone");
    // An overlay: green over the whole screen leaves the lines green.
    v.setOverlay(std::vector<uint32_t>(4, 0xFF00FF00u), 2, 2);
    v.runFrame();
    const uint32_t green = v.frame().pixel(Vectrex::kWidth / 2, Vectrex::kHeight / 2);
    check(((green >> 8) & 0xFF) > 100 && ((green >> 16) & 0xFF) == 0, "overlay: its colour over the lines");
}

void testStates() {
    Vectrex a, b;
    std::string error;
    a.setBios(testBios());
    b.setBios(testBios());
    a.loadRom(testCartridge(), &error);
    b.loadRom(testCartridge(), &error);
    for (int i = 0; i < 7; ++i) a.runFrame();
    std::vector<uint8_t> state;
    check(a.saveState(state), "state: saved");
    check(b.loadState(state, &error), "state: loaded");
    for (int i = 0; i < 7; ++i) {
        a.runFrame();
        b.runFrame();
    }
    check(a.checksum() == b.checksum() && a.cpu().pc == b.cpu().pc && a.lines().size() == b.lines().size(),
          "state: both run the same");
    Vectrex other;
    other.setBios(testBios());
    std::vector<uint8_t> rom = testCartridge();
    rom[0x1000] ^= 1;
    other.loadRom(rom, &error);
    check(!other.loadState(state, &error), "state: not for another cartridge");
}

void testPadAndCheats() {
    Vectrex v;
    std::string error;
    v.setBios(testBios());
    v.loadRom(testCartridge(), &error);
    plum::PadState one, two;
    one.a = true;   // button 4
    two.y = true;   // 2's button 1
    v.setPads(one, two);
    for (int i = 0; i < 3; ++i) v.runFrame();
    check(v.ram()[0x83] == static_cast<uint8_t>(~0x18), "pad: buttons read through the AY");
    plum::CheatPatch p;
    check(decodeCheat("C8F0:40", &p, &error) && p.address == 0xC8F0 && p.value == 0x40, "cheat: a RAM address");
    check(!decodeCheat("0100:01", &p, &error), "cheat: not the cartridge");
    decodeCheat("C8F0:40", &p, &error);
    v.setCheats({p});
    v.runFrame();
    check(v.ram()[0xF0] == 0x40, "cheat: held every frame");
}

bool writeTo(const char* path, const std::vector<uint8_t>& data) {
    FILE* f = std::fopen(path, "wb");
    const bool ok = f && std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (f) std::fclose(f);
    return ok;
}

}  // namespace

void testStick() {
    // The comparator (PB5): high when the stick selected stands above the DAC.
    plumvec::Vectrex v;
    std::string error;
    v.setBios(testBios(), &error);
    v.loadRom(testCartridge(), &error);
    plum::PadState up, none;
    up.up = true;
    auto pb5 = [&](uint8_t dac) {
        v.busWrite(0xD003, 0xFF);  // port A out
        v.busWrite(0xD002, 0xDF);  // port B out, PB5 in
        v.busWrite(0xD000, 0x03);  // the multiplexer off, stick 1's Y chosen
        v.busWrite(0xD001, dac);
        return (v.busRead(0xD000) & 0x20) != 0;
    };
    v.setPads(none, none);
    check(pb5(0xC0) && !pb5(0x40), "stick: centred, above a low DAC and below a high one");
    v.setPads(up, none);
    check(pb5(0x40) && pb5(0x7E), "stick: pushed up, above the DAC");
}

void testMineStorm() {
    plumvec::Vectrex v;
    std::string error;
    const std::vector<uint8_t> whole = testBios();
    std::vector<uint8_t> half(whole.begin(), whole.begin() + 0x1000);
    v.setBios(half, &error);
    std::vector<uint8_t> rom = testCartridge();
    v.loadRom(rom, &error);
    check(v.halfBios() && !v.callsMineStorm(), "bios: the test cartridge does not need Mine Storm's half");
    rom.insert(rom.end(), {0xBD, 0xEA, 0xF0});  // JSR $EAF0, as Fortress of Narzod does
    v.loadRom(rom, &error);
    check(v.callsMineStorm(), "bios: a JSR into Mine Storm's half is seen");
}

void testDumpNames() {
    using plumvec::dumpRank;
    check(dumpRank("Scramble (1982).vec") == 0, "files: the good dump first");
    check(dumpRank("Scramble (1982).vec") < dumpRank("Star Trek (1982) [a1].vec") &&
              dumpRank("Star Trek (1982) [a1].vec") < dumpRank("Star Trek (1982) [o1].vec") &&
              dumpRank("Star Trek (1982) [o1].vec") < dumpRank("Armor Attack (1982) (Spinner Hack).vec") &&
              dumpRank("Armor Attack (1982) (Spinner Hack).vec") < dumpRank("Scramble (1982) [b1].vec"),
          "files: then variants, overdumps, hacks and bad dumps");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") return writeTo(argv[2], testCartridge()) ? 0 : 1;
    if (argc == 3 && std::string(argv[1]) == "--write-bios") return writeTo(argv[2], testBios()) ? 0 : 1;
    testCpu();
    testMachine();
    testStates();
    testPadAndCheats();
    testDumpNames();
    testMineStorm();
    testStick();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
