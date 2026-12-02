// The Virtual Boy core's tests. No game is needed: a few instructions of the tests' own run
// from the RAM to check the V810, and a small cartridge of the tests' own (also what the
// headless tests run: core_tests --write-cartridge) draws a block for each eye, counts the
// game frames by the VIP's interrupt and plays a tone.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/video_frame.h"
#include "virtualboy.h"

using namespace plumvb;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// A tiny V810 assembler: each call appends one instruction's halfwords.
struct Asm {
    std::vector<uint16_t> code;
    void i1(int op, int r1, int r2) { code.push_back(static_cast<uint16_t>(op << 10 | (r2 & 31) << 5 | (r1 & 31))); }
    void i5(int op, int r1, int r2, uint16_t imm) {
        i1(op, r1, r2);
        code.push_back(imm);
    }
    void mov(int r1, int r2) { i1(0x00, r1, r2); }
    void movi(int imm, int r2) { i1(0x10, imm & 31, r2); }
    void addi5(int imm, int r2) { i1(0x11, imm & 31, r2); }
    void movhi(uint16_t imm, int r1, int r2) { i5(0x2F, r1, r2, imm); }
    void movea(int imm, int r1, int r2) { i5(0x28, r1, r2, static_cast<uint16_t>(imm)); }
    void addi(int imm, int r1, int r2) { i5(0x29, r1, r2, static_cast<uint16_t>(imm)); }
    // A 32-bit number into a register.
    void li(uint32_t v, int r) {
        const uint16_t lo = static_cast<uint16_t>(v), hi = static_cast<uint16_t>((v >> 16) + ((v & 0x8000) ? 1 : 0));
        movhi(hi, 0, r);
        movea(static_cast<int16_t>(lo), r, r);
    }
    void stb(int r2, int disp, int r1) { i5(0x34, r1, r2, static_cast<uint16_t>(disp)); }
    void sth(int r2, int disp, int r1) { i5(0x35, r1, r2, static_cast<uint16_t>(disp)); }
    void stw(int r2, int disp, int r1) { i5(0x37, r1, r2, static_cast<uint16_t>(disp)); }
    void ldw(int disp, int r1, int r2) { i5(0x33, r1, r2, static_cast<uint16_t>(disp)); }
    void ldb(int disp, int r1, int r2) { i5(0x30, r1, r2, static_cast<uint16_t>(disp)); }
    void bcond(int cond, int toIndex) {  // to an instruction's place in `code`
        const int disp = (toIndex - static_cast<int>(code.size())) * 2;
        code.push_back(static_cast<uint16_t>(0x8000 | (cond & 15) << 9 | (disp & 0x1FF)));
    }
    void jr(int32_t disp) {
        code.push_back(static_cast<uint16_t>(0x2A << 10 | ((disp >> 16) & 0x3FF)));
        code.push_back(static_cast<uint16_t>(disp));
    }
    void fmt7(int sub, int r1, int r2) {
        i1(0x3E, r1, r2);
        code.push_back(static_cast<uint16_t>(sub << 10));
    }
    void cli() { i1(0x16, 0, 0); }
    void reti() { i1(0x19, 0, 0); }
    void halt() { i1(0x1A, 0, 0); }
    int here() const { return static_cast<int>(code.size()); }
};

void put(std::vector<uint8_t>& rom, size_t at, const Asm& a) {
    for (size_t i = 0; i < a.code.size(); ++i) {
        rom[at + i * 2] = static_cast<uint8_t>(a.code[i]);
        rom[at + i * 2 + 1] = static_cast<uint8_t>(a.code[i] >> 8);
    }
}

// The tests' cartridge (64 KB).
std::vector<uint8_t> testCartridge() {
    std::vector<uint8_t> rom(0x10000, 0xFF);
    Asm m;
    m.li(0x05000000, 10);    // r10: the RAM
    m.li(0x0005F800, 11);    // r11: the VIP's registers
    m.movea(32, 0, 12), m.sth(12, 0x24, 11);  // BRTA
    m.movea(64, 0, 12), m.sth(12, 0x26, 11);  // BRTB
    m.movea(32, 0, 12), m.sth(12, 0x28, 11);  // BRTC
    m.movea(0xE4, 0, 12), m.sth(12, 0x60, 11);  // GPLT0: each colour its own shade
    // Character 1: all of colour 3.
    m.li(0xFFFF, 12);
    for (int row = 0; row < 8; ++row) m.sth(12, 0x6010 + row * 2, 0);
    // The map's first cell: character 1.
    m.li(0x00020000, 13);
    m.movi(1, 12), m.sth(12, 0, 13);
    // World 31: 8 x 8 dots at x 100 (98 for the left eye, 102 for the right one); world 30 ends.
    m.li(0x0003DBE0, 13);
    m.li(0xC000, 12), m.sth(12, 0, 13);
    m.movea(100, 0, 12), m.sth(12, 2, 13);
    m.movi(2, 12), m.sth(12, 4, 13);
    m.sth(0, 6, 13);
    m.sth(0, 8, 13), m.sth(0, 10, 13), m.sth(0, 12, 13);
    m.movi(7, 12), m.sth(12, 14, 13), m.sth(12, 16, 13);
    m.movea(0x40, 0, 12), m.sth(12, -32, 13);
    m.li(0x0302, 12), m.sth(12, 0x22, 11);  // DPCTRL: display on
    m.movi(2, 12), m.sth(12, 0x42, 11);     // XPCTRL: drawing on
    m.movi(8, 12), m.sth(12, 0x02, 11);     // INTENB: GAMESTART
    // The sound: wave 0 half up, half down; channel 1 plays it.
    m.li(0x01000000, 13);
    m.movea(16, 0, 14);
    m.movea(63, 0, 15);
    const int fill = m.here();
    m.stb(15, 0, 13);
    m.addi5(4, 13);
    m.addi5(-1, 14);
    m.bcond(10, fill);  // BNZ
    m.li(0x01000400, 13);
    m.movea(0xFF, 0, 12), m.stb(12, 0x04, 13);  // both ears loud
    m.stb(0, 0x08, 13);
    m.movi(7, 12), m.stb(12, 0x0C, 13);         // frequency 0x700
    m.movea(0xF0, 0, 12), m.stb(12, 0x10, 13);  // envelope at 15
    m.stb(0, 0x14, 13), m.stb(0, 0x18, 13);
    m.movea(0x80, 0, 12), m.stb(12, 0x00, 13);  // on
    m.i1(0x1C, V810::PSW, 0);  // LDSR r0,PSW: out of the reset's NP
    const int loop = m.here();
    m.halt();
    m.bcond(5, loop);
    put(rom, 0, m);
    // The VIP's interrupt (0xFFFFFE40): the RAM's first word counts, the interrupts are taken.
    Asm irq;
    irq.ldw(0, 10, 20);
    irq.addi5(1, 20);
    irq.stw(20, 0, 10);
    irq.li(0x0005F800, 21);
    irq.i5(0x31, 21, 22, 0);  // LD.H INTPND
    irq.sth(22, 0x04, 21);    // INTCLR
    irq.reti();
    put(rom, 0xFE40, irq);
    // Reset (0xFFFFFFF0): to the start of the cartridge.
    Asm reset;
    reset.jr(-0xFFF0);
    put(rom, 0xFFF0, reset);
    // The header's title.
    const char* title = "PLUMEMU TEST";
    std::memcpy(&rom[0x10000 - 0x220], title, std::strlen(title));
    return rom;
}

// Runs a few instructions from the RAM and returns the console to look at its registers.
std::unique_ptr<VirtualBoy> runSnippet(const Asm& a, int steps) {
    auto vb = std::make_unique<VirtualBoy>();
    std::string error;
    vb->loadRom(testCartridge(), &error);
    for (size_t i = 0; i < a.code.size(); ++i) vb->busWrite16(0x05000100u + static_cast<uint32_t>(i) * 2, a.code[i]);
    vb->cpu().setPc(0x05000100);
    for (int i = 0; i < steps; ++i) vb->cpu().step();
    return vb;
}

void testArithmetic() {
    Asm a;
    a.li(0x7FFFFFFF, 1);
    a.movi(1, 2);
    a.i1(0x01, 2, 1);  // ADD r2,r1: overflows
    auto vb = runSnippet(a, 5);
    check(vb->cpu().reg(1) == 0x80000000u, "v810: ADD");
    check((vb->cpu().psw() & V810::kOV) && (vb->cpu().psw() & V810::kS) && !(vb->cpu().psw() & V810::kCY), "v810: ADD's flags");

    Asm m;
    m.li(100000, 1);
    m.li(300000, 2);
    m.i1(0x08, 1, 2);  // MUL r1,r2
    m.li(1000, 3);
    m.li(7, 4);
    m.i1(0x09, 4, 3);  // DIV r4,r3
    vb = runSnippet(m, 10);
    const uint64_t p = 100000ull * 300000ull;
    check(vb->cpu().reg(2) == static_cast<uint32_t>(p), "v810: MUL's low word");
    check(vb->cpu().reg(3) == 142 && vb->cpu().reg(30) == 6, "v810: DIV and its remainder in r30");

    Asm s;
    s.li(0xF0000001, 1);
    s.i1(0x17, 4, 1);  // SAR 4,r1
    s.li(0x80000000, 2);
    s.i1(0x15, 31, 2);  // SHR 31,r2
    vb = runSnippet(s, 6);
    check(vb->cpu().reg(1) == 0xFF000000u && (vb->cpu().psw() & V810::kZ) == 0, "v810: SAR");
    check(vb->cpu().reg(2) == 1, "v810: SHR");

    Asm b;  // a loop that counts r1 down from 5, r2 counting how many times
    b.movi(5, 1);
    b.movi(0, 2);
    const int top = b.here();
    b.addi5(1, 2);
    b.addi5(-1, 1);
    b.bcond(10, top);
    vb = runSnippet(b, 2 + 5 * 3);
    check(vb->cpu().reg(2) == 5 && vb->cpu().reg(1) == 0, "v810: a loop with BNZ");

    Asm f;  // 3.0 * 2.5 = 7.5, then to an integer (rounded: 8)
    f.movi(3, 1);
    f.fmt7(0x02, 1, 1);  // CVT.WS
    f.li(0x40200000, 2);  // 2.5
    f.fmt7(0x06, 2, 1);  // MULF.S r2,r1
    f.fmt7(0x03, 1, 3);  // CVT.SW r1,r3
    f.fmt7(0x0B, 1, 4);  // TRNC.SW r1,r4
    vb = runSnippet(f, 7);
    float got;
    const uint32_t bits = vb->cpu().reg(1);
    std::memcpy(&got, &bits, sizeof got);
    check(got == 7.5f, "v810: CVT.WS and MULF.S");
    check(vb->cpu().reg(3) == 8 && vb->cpu().reg(4) == 7, "v810: CVT.SW rounds, TRNC.SW cuts");

    Asm x;
    x.li(0x12345678, 1);
    x.fmt7(0x08, 0, 1);  // XB
    x.li(0x12345678, 2);
    x.fmt7(0x09, 0, 2);  // XH
    x.li(1, 3);
    x.fmt7(0x0A, 3, 4);  // REV r3,r4
    vb = runSnippet(x, 9);
    check(vb->cpu().reg(1) == 0x12347856u && vb->cpu().reg(2) == 0x56781234u && vb->cpu().reg(4) == 0x80000000u,
          "v810: XB, XH and REV");

    Asm st;  // a word stored and read back, and a byte read signed
    st.li(0x05000200, 1);
    st.li(0xCAFE80F0, 2);
    st.stw(2, 4, 1);
    st.ldw(4, 1, 3);
    st.ldb(4, 1, 4);
    vb = runSnippet(st, 7);
    check(vb->cpu().reg(3) == 0xCAFE80F0u && vb->cpu().reg(4) == 0xFFFFFFF0u, "v810: ST.W, LD.W and LD.B");
}

void testMachine() {
    VirtualBoy vb;
    std::string error;
    check(vb.loadRom(testCartridge(), &error), "machine: the cartridge loads");
    check(vb.title() == "PLUMEMU TEST", "machine: the header's title");
    vb.setSampleRate(44100);
    for (int i = 0; i < 10; ++i) vb.runFrame();
    const uint32_t count = vb.busRead32(0x05000000);
    check(count >= 8 && count <= 10, "machine: a game frame each frame, by the VIP's interrupt (" + std::to_string(count) + ")");
    const Vip& vip = vb.vip();
    check(vip.shownDot(0, 98, 3) == 3 && vip.shownDot(0, 105, 3) == 3 && vip.shownDot(0, 106, 3) == 0,
          "vip: the block, for the left eye at 98");
    check(vip.shownDot(1, 102, 3) == 3 && vip.shownDot(1, 101, 3) == 0 && vip.shownDot(1, 109, 7) == 3,
          "vip: and for the right eye at 102");
    check(vip.shownDot(0, 98, 8) == 0, "vip: 8 lines high");
    const plum::VideoFrame& f = vb.frame();
    check(f.width == 384 && f.height == 224, "frame: 384 x 224");
    // Anaglyph: the left eye red, the right one cyan; where both are, white.
    const uint32_t only = f.pixel(99, 3), both = f.pixel(103, 3), right = f.pixel(108, 3);
    check(only == 0xFFFF0000u && both == 0xFFFFFFFFu && right == 0xFF00FFFFu, "frame: the anaglyph's colours");
    vb.setStereo(Stereo::RightEye);
    vb.runFrame();
    check(vb.frame().pixel(99, 3) == 0xFF000000u && vb.frame().pixel(108, 3) == 0xFFFF0000u, "frame: the right eye alone, red");
    bool sound = false;
    for (int16_t s : vb.audioSamples()) sound |= s != 0;
    check(sound && vb.vsu().playing(0), "vsu: the tone sounds");
    check(vb.audioSamples().size() > 2 * 44100 / 50 * 10, "vsu: stereo samples at the rate asked");
}

void testStates() {
    VirtualBoy a, b;
    std::string error;
    a.loadRom(testCartridge(), &error);
    b.loadRom(testCartridge(), &error);
    for (int i = 0; i < 20; ++i) a.runFrame();
    std::vector<uint8_t> state;
    check(a.saveState(state), "state: saved");
    check(b.loadState(state, &error), "state: loaded");
    for (int i = 0; i < 20; ++i) {
        a.runFrame();
        b.runFrame();
    }
    check(a.checksum() == b.checksum() && a.busRead32(0x05000000) == b.busRead32(0x05000000), "state: both run the same");
    VirtualBoy other;
    std::vector<uint8_t> rom = testCartridge();
    rom[0x100] ^= 1;
    other.loadRom(rom, &error);
    check(!other.loadState(state, &error), "state: not for another cartridge");
}

void testPadAndCheats() {
    VirtualBoy vb;
    std::string error;
    vb.loadRom(testCartridge(), &error);
    plum::PadState one, two;
    one.a = one.start = one.up = true;
    two.down = true;
    vb.setPads(one, two);
    check(vb.padBits() == (0x0002 | 0x0004 | 0x1000 | 0x0800 | 0x8000), "pad: the bits of A, Start, left up and right down");
    plum::CheatPatch p;
    check(decodeCheat("0000:40", &p, &error) && p.address == 0 && p.value == 0x40, "cheat: a RAM address");
    check(decodeCheat("05000010:01", &p, &error) && p.address == 0x10, "cheat: as the processor sees it");
    check(!decodeCheat("07000000:01", &p, &error), "cheat: not the ROM");
    decodeCheat("0000:40", &p, &error);
    vb.setCheats({p});
    for (int i = 0; i < 5; ++i) vb.runFrame();
    check(vb.ram()[0] == 0x40, "cheat: held every frame");
}

void testShiftJis() {
    // Wario Land's title (half-width katakana) and a wide one with a kanji.
    const uint8_t wario[] = {'V', 'B', ' ', 0xDC, 0xD8, 0xB5, 0xD7, 0xDD, 0xC4, 0xDE, ' ', ' '};
    check(shiftJisToUtf8(wario, sizeof wario) == u8"VB \uFF9C\uFF98\uFF75\uFF97\uFF9D\uFF84\uFF9E  ", "title: half-width katakana");
    const uint8_t wide[] = {0x83, 0x43, 0x83, 0x93, 0x82, 0xCC, 0x8A, 0xD9, 0x81, 0x40, 'X', 0};
    check(shiftJisToUtf8(wide, sizeof wide) == u8"\u30A4\u30F3\u306E\u9928 X", "title: katakana, hiragana, a kanji and the wide space");
}

void testTimer() {
    VirtualBoy vb;
    std::string error;
    vb.loadRom(testCartridge(), &error);
    auto tcr = [&] { return vb.busRead32(0x02000020) & 0xFF; };
    vb.busWrite16(0x0200001C, 0);
    vb.busWrite16(0x02000018, 1);
    vb.busWrite16(0x02000020, 0x01);  // on, every 100 microseconds, no interrupt
    vb.runFrame();
    check(tcr() & 2, "timer: it reaches 0 (Z-Stat)");
    vb.busWrite16(0x02000020, 0x00);
    check(!(tcr() & 2), "timer: switched off with its interrupt off, Z-Stat goes (what Mario Clash's answer is)");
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
    testArithmetic();
    testMachine();
    testStates();
    testPadAndCheats();
    testTimer();
    testShiftJis();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
