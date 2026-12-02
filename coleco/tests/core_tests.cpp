// The ColecoVision core's tests. No game or BIOS is needed: the TMS9918A draws what the
// tests put in its memory, and the machine runs a small cartridge of the tests' own with
// plumemu's few bytes of BIOS (also what the headless tests run: core_tests
// --write-cartridge).
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "colecovision.h"
#include "game_file.h"
#include "core/video_frame.h"
#include "sn76489.h"
#include "tms9918.h"

using namespace plumcv;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

void reg(Tms9918& v, int r, uint8_t value) {
    v.writeControl(value);
    v.writeControl(static_cast<uint8_t>(0x80 | r));
}

void address(Tms9918& v, uint16_t a, bool write) {
    v.writeControl(static_cast<uint8_t>(a));
    v.writeControl(static_cast<uint8_t>((a >> 8 & 0x3F) | (write ? 0x40 : 0)));
}

// A cartridge that counts the frames by the NMI at 0x7000, shows the count as the
// backdrop's colour, and plays a tone of period 0x100 on the first channel.
std::vector<uint8_t> countingCartridge() {
    std::vector<uint8_t> rom(0x2000, 0xFF);
    rom[0] = 0xAA;
    rom[1] = 0x55;
    rom[0x0A] = 0x00;
    rom[0x0B] = 0x81;  // start at 0x8100
    rom[0x21] = 0xC3;
    rom[0x22] = 0x00;
    rom[0x23] = 0x82;  // NMI: JP 0x8200
    const char* text = "PRESENTS PLUMEMU'S/COUNTING/2026";
    for (size_t i = 0; text[i]; ++i) rom[0x24 + i] = static_cast<uint8_t>(text[i]);
    const std::vector<uint8_t> main = {
        0x31, 0x00, 0x74,                                      // LD SP,7400h
        0x3E, 0x00, 0xD3, 0xBF, 0x3E, 0x80, 0xD3, 0xBF,        // R0 = 0
        0x3E, 0xE0, 0xD3, 0xBF, 0x3E, 0x81, 0xD3, 0xBF,        // R1 = E0 (on, interrupts)
        0x3E, 0x04, 0xD3, 0xBF, 0x3E, 0x87, 0xD3, 0xBF,        // R7 = 4
        0x3E, 0x80, 0xD3, 0xFF, 0x3E, 0x10, 0xD3, 0xFF,        // tone 0: period 0x100
        0x3E, 0x90, 0xD3, 0xFF,                                // at full loudness
        0x18, 0xFE};                                           // JR $
    for (size_t i = 0; i < main.size(); ++i) rom[0x100 + i] = main[i];
    const std::vector<uint8_t> nmi = {
        0xF5,                    // PUSH AF
        0xDB, 0xBF,              // IN A,(BF): the status, which lets the next frame's through
        0x3A, 0x00, 0x70,        // LD A,(7000h)
        0x3C,                    // INC A
        0x32, 0x00, 0x70,        // LD (7000h),A
        0xD3, 0xBF, 0x3E, 0x87, 0xD3, 0xBF,  // R7 = the count
        0xF1,                    // POP AF
        0xED, 0x45};             // RETN
    for (size_t i = 0; i < nmi.size(); ++i) rom[0x200 + i] = nmi[i];
    return rom;
}

void testVdpPorts() {
    Tms9918 v;
    v.reset();
    reg(v, 7, 0xF4);
    check(v.reg(7) == 0xF4, "vdp: a register write");
    address(v, 0x1234, true);
    v.writeData(0x11);
    v.writeData(0x22);
    check(v.vram()[0x1234] == 0x11 && v.vram()[0x1235] == 0x22, "vdp: writes go on from the address");
    address(v, 0x1234, false);
    check(v.readData() == 0x11 && v.readData() == 0x22, "vdp: reads come from the read-ahead");
    auto frame = std::make_unique<plum::VideoFrame>();
    reg(v, 1, 0x60);
    for (int line = 0; line <= Tms9918::kHeight; ++line) v.runLine(line, false, *frame);
    check(v.irq(), "vdp: the frame's interrupt at the end of the picture");
    check((v.readStatus() & 0x80) && !v.irq() && !(v.readStatus() & 0x80), "vdp: reading the status clears it");
}

void testVdpPicture() {
    Tms9918 v;
    v.reset();
    auto f = std::make_unique<plum::VideoFrame>();
    // Graphics I: names at 0x1800, colours at 0x2000, patterns at 0x0000, sprites at 0x1B00 / 0x3800.
    reg(v, 0, 0x00);
    reg(v, 1, 0xC0);
    reg(v, 2, 0x06);
    reg(v, 3, 0x80);
    reg(v, 4, 0x00);
    reg(v, 5, 0x36);
    reg(v, 6, 0x07);
    reg(v, 7, 0x01);
    uint8_t* m = v.vram();
    for (int i = 0; i < 8; ++i) m[8 + i] = 0xF0;  // pattern 1: the left half set
    m[0x1800] = 1;                                 // the first character
    m[0x2000] = 0x6A;                              // characters 0-7: dark red on light yellow
    m[0x1B00] = 208;                               // no sprites
    for (int line = 0; line < Tms9918::kHeight; ++line) v.runLine(line, true, *f);
    check(f->pixel(0, 0) == Tms9918::palette(6) && f->pixel(4, 0) == Tms9918::palette(10), "vdp: a character's two colours");
    check(f->pixel(100, 100) == Tms9918::palette(10), "vdp: character 0's background");
    // Five sprites on one line: the fifth is not drawn, and is the one the status names.
    for (int i = 0; i < 8; ++i) m[0x3800 + i] = 0xFF;
    for (int s = 0; s < 5; ++s) {
        uint8_t* a = &m[0x1B00 + s * 4];
        a[0] = 49;  // from line 50
        a[1] = static_cast<uint8_t>(s * 20);
        a[2] = 0;
        a[3] = 0x0F;
    }
    m[0x1B00 + 20] = 208;
    v.readStatus();
    for (int line = 0; line < Tms9918::kHeight; ++line) v.runLine(line, true, *f);
    const uint8_t status = v.readStatus();
    check(f->pixel(60, 50) == Tms9918::palette(15) && f->pixel(84, 50) != Tms9918::palette(15), "vdp: four sprites on a line");
    check((status & 0x40) && (status & 0x1F) == 4, "vdp: the fifth sprite's flag and number");
    // Two that overlap: the collision flag; the first in front.
    m[0x1B00 + 4 * 1 + 1] = 4;
    m[0x1B00 + 4 * 1 + 3] = 0x08;
    for (int line = 0; line < Tms9918::kHeight; ++line) v.runLine(line, true, *f);
    check((v.readStatus() & 0x20) && f->pixel(5, 50) == Tms9918::palette(15), "vdp: a collision, the first sprite in front");
}

void testSound() {
    Sn76489 p;
    p.setSampleRate(44100);
    p.write(0x80 | 0x0E);  // tone 0, period 0x3E
    p.write(0x03);
    p.write(0x90);         // loudest
    p.run(3579545 / 10);
    const std::vector<int16_t>& s = p.samples();
    int crossings = 0;
    for (size_t i = 2; i < s.size(); i += 2)
        if ((s[i] > 0) != (s[i - 2] > 0)) ++crossings;
    // 3579545 / 32 / 0x3E = about 1804 Hz: 360 crossings in a tenth of a second.
    check(s.size() >= 8800 && crossings > 330 && crossings < 390, "sound: a tone at its pitch");
    p.write(0xE4);  // white noise
    p.write(0xF0);
    check(p.period(3) == 4 && p.attenuation(3) == 0, "sound: the noise's control");
}

void testMachine() {
    ColecoVision m;
    m.setSampleRate(44100);
    std::string why;
    check(m.loadRom(countingCartridge(), &why), "machine: the cartridge loads");
    check(m.title() == "COUNTING", "machine: the title from its header");
    for (int i = 0; i < 10; ++i) m.runFrame();
    check(m.ram()[0] == 10, "machine: an NMI each frame");
    check(m.frame().backdrop[10] == Tms9918::palette(9), "machine: the picture shows the count");
    check(!m.audioSamples().empty() && m.psg().period(0) == 0x100, "machine: the tone plays");
    std::vector<uint8_t> state;
    check(m.saveState(state), "machine: a savestate");
    for (int i = 0; i < 5; ++i) m.runFrame();
    check(m.loadState(state, &why) && m.ram()[0] == 10, "machine: the savestate loads back");
    m.runFrame();
    check(m.ram()[0] == 11, "machine: and runs on from there");
    std::vector<uint8_t> bad(100, 0);
    check(!m.setBios(bad, &why) && !why.empty(), "machine: a BIOS must be 8 KB");
}

void testControllers() {
    ColecoVision m;
    m.loadRom(countingCartridge());
    plum::PadState one, two;
    one.up = one.a = true;
    one.start = one.b = true;
    two.l = true;
    m.setPads(one, two);
    m.portOut(0xC0, 0);
    check(m.portIn(0xFC) == (0x7F & ~0x01 & ~0x40), "controllers: the stick and the left button, low");
    m.portOut(0x80, 0);
    check(m.portIn(0xFC) == 0x3D, "controllers: key 1 and the right button on the keypad");
    check((m.portIn(0xFF) & 0x0F) == 0x09, "controllers: the second one's *");
}

void testMegaCart() {
    std::vector<uint8_t> rom(0x10000, 0);
    for (int b = 0; b < 4; ++b) rom[static_cast<size_t>(b) * 0x4000] = static_cast<uint8_t>(0x10 + b);
    rom[0xC000] = 0xAA;  // the header, in the last bank
    rom[0xC001] = 0x55;
    ColecoVision m;
    m.loadRom(rom);
    check(m.busRead(0x8000) == 0xAA && m.busRead(0xC000) == 0x10, "megacart: the last bank fixed, the first switched in");
    m.busRead(0xFFC2);
    check(m.busRead(0xC000) == 0x12, "megacart: reading 0xFFC2 switches in bank 2");
}

void testCheats() {
    plum::CheatPatch a;
    std::string why;
    check(decodeCheat("7000:09", &a, &why) && a.address == 0x7000 && a.value == 9, "cheats: a RAM address and its byte");
    check(!decodeCheat("8000:01", &a, &why) && !decodeCheat("5FFF:01", &a, &why), "cheats: not outside the RAM");
    ColecoVision m;
    m.loadRom(countingCartridge());
    decodeCheat("7010:77", &a, &why);
    m.setCheats({a});
    m.runFrame();
    check(m.ram()[0x10] == 0x77, "cheats: applied every frame");
}

}  // namespace

// Coleco's BIOS near a game: coleco.rom, or an 8 KB file named for it in a bios folder, as a
// romset keeps it ("ColecoVision BIOS (1982).col" in roms/bios beside roms/colecovision).
void testFindBios() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "plumcv_find_bios";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "colecovision");
    fs::create_directories(root / "bios");
    const auto write = [](const fs::path& p, size_t size) { std::ofstream(p, std::ios::binary) << std::string(size, '\xFF'); };
    const std::string game = (root / "colecovision" / "Zaxxon (1982) (Sega).col").u8string();
    write(game, 0x6000);
    write(root / "colecovision" / "ColecoVision Demo (1982).col", 0x2000);  // a game, not the BIOS
    check(plumcv::findBiosBeside(game).empty(), "bios: none near the game");
    write(root / "bios" / "Coleco Bios (bad).col", 0x1000);
    check(plumcv::findBiosBeside(game).empty(), "bios: not one that is not 8 KB");
    write(root / "bios" / "ColecoVision BIOS (1982).col", 0x2000);
    check(fs::u8path(plumcv::findBiosBeside(game)).filename() == "ColecoVision BIOS (1982).col", "bios: in the bios folder up");
    write(root / "colecovision" / "coleco.rom", 0x2000);
    check(fs::u8path(plumcv::findBiosBeside(game)).filename() == "coleco.rom", "bios: coleco.rom beside the game first");
    fs::remove_all(root, ec);
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-cartridge") {
        const std::vector<uint8_t> rom = countingCartridge();
        FILE* f = std::fopen(argv[2], "wb");
        const bool ok = f && std::fwrite(rom.data(), 1, rom.size(), f) == rom.size();
        if (f) std::fclose(f);
        return ok ? 0 : 1;
    }
    testVdpPorts();
    testVdpPicture();
    testSound();
    testMachine();
    testControllers();
    testFindBios();
    testMegaCart();
    testCheats();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
