// plumnin's core tests: everything around the consoles, driven by the test pattern
// (TestConsole), so that they need no commercial ROM. Each console adds its own tests
// here as it is emulated.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "console.h"
#include "gb/gb.h"
#include "gba/gba.h"
#include "gba/m4a.h"
#include "nes/nes.h"
#include "snes/snes.h"
#include "snes/snes_apu.h"
#include "snes/snes_cx4.h"
#include "snes/snes_necdsp.h"
#include "miniz.h"
#include "core/netplay.h"
#include "render/planes.h"
#include "render/profile3d.h"
#include "core/rewind.h"
#include "system.h"
#include "test_console.h"
#include "core/input_lag.h"
#include "vgm.h"
#include "songs.h"
#include "song_export.h"
#include "frontend/achievements.h"
#include "frontend/game_info_data.h"
#include "frontend/library_names.h"
#include "frontend/screenscraper_data.h"
#include "frontend/texture_cache.h"

using namespace plumnin;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

uint32_t frameHash(const VideoFrame& f) {
    uint32_t h = 2166136261u;
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x) {
            h ^= f.pixel(x, y);
            h *= 16777619u;
        }
    return h;
}

uint32_t soundHash(const std::vector<int16_t>& s) {
    uint32_t h = 2166136261u;
    for (int16_t v : s) {
        h ^= static_cast<uint16_t>(v);
        h *= 16777619u;
    }
    return h;
}

// A test pattern with a "cartridge" in it (any bytes will do).
std::unique_ptr<TestConsole> testConsole(ConsoleSystem s = ConsoleSystem::Nes, uint8_t cartridge = 1) {
    auto c = std::make_unique<TestConsole>(s);
    c->loadRomData(std::vector<uint8_t>(64, cartridge));
    c->setSampleRate(44100);
    return c;
}

bool writeZip(const std::string& path, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;
    for (const auto& [name, data] : entries) {
        mz_zip_writer_add_mem(&zip, name.c_str(), data.data(), data.size(),
                              static_cast<mz_uint>(MZ_DEFAULT_COMPRESSION));
    }
    void* buf = nullptr;
    size_t size = 0;
    const bool ok = mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
    if (ok) std::ofstream(path, std::ios::binary).write(static_cast<const char*>(buf), static_cast<std::streamsize>(size));
    mz_free(buf);
    mz_zip_writer_end(&zip);
    return ok;
}

void writeFile(const std::filesystem::path& p, const std::vector<uint8_t>& d) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}

// The start of a Game Boy cartridge: its logo at 0x104, and the Color flag at 0x143.
std::vector<uint8_t> gameBoyRom(bool colorOnly) {
    static const uint8_t logo[48] = {0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83,
                                     0x00, 0x0C, 0x00, 0x0D, 0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
                                     0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99, 0xBB, 0xBB, 0x67, 0x63,
                                     0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E};
    std::vector<uint8_t> rom(0x8000, 0);
    std::copy(std::begin(logo), std::end(logo), rom.begin() + 0x104);
    rom[0x143] = colorOnly ? 0xC0 : 0x00;
    return rom;
}

// A small Game Boy program, so that the Game Boy can be tested without any game: it
// fills the background with a checkerboard of solid tiles that scrolls one pixel a
// frame, puts a sprite of a solid tile at (0x50, 0x50) that the cross moves, and beeps
// on the first square channel while A is held.
std::vector<uint8_t> gameBoyProgram(uint8_t type = 0x00, uint8_t ramSize = 0x00) {
    std::vector<uint8_t> rom = gameBoyRom(false);
    static const uint8_t code[] = {
        0xF3, 0x31, 0xFE, 0xFF, 0xF0, 0x44, 0xFE, 0x90, 0x20, 0xFA, 0xAF, 0xE0, 0x40, 0x21, 0x10, 0x80,
        0x3E, 0xFF, 0x06, 0x10, 0x22, 0x05, 0x20, 0xFC, 0x21, 0x00, 0x98, 0x06, 0x00, 0x7D, 0xE6, 0x01,
        0x22, 0x05, 0x20, 0xF9, 0x21, 0x00, 0xFE, 0x3E, 0x50, 0x22, 0x22, 0x3E, 0x01, 0x22, 0xAF, 0x77,
        0x3E, 0xE4, 0xE0, 0x47, 0xE0, 0x48, 0x3E, 0x93, 0xE0, 0x40, 0x3E, 0x80, 0xE0, 0x26, 0x3E, 0xFF,
        0xE0, 0x25, 0x3E, 0x77, 0xE0, 0x24, 0xF0, 0x44, 0xFE, 0x90, 0x20, 0xFA, 0x3E, 0x20, 0xE0, 0x00,
        0xF0, 0x00, 0xF0, 0x00, 0x2F, 0x47, 0xCB, 0x40, 0x28, 0x04, 0x21, 0x01, 0xFE, 0x34, 0xCB, 0x48,
        0x28, 0x04, 0x21, 0x01, 0xFE, 0x35, 0xCB, 0x50, 0x28, 0x04, 0x21, 0x00, 0xFE, 0x35, 0xCB, 0x58,
        0x28, 0x04, 0x21, 0x00, 0xFE, 0x34, 0x3E, 0x10, 0xE0, 0x00, 0xF0, 0x00, 0xF0, 0x00, 0x2F, 0xCB,
        0x47, 0x28, 0x08, 0x3E, 0xF0, 0xE0, 0x12, 0x3E, 0x87, 0xE0, 0x14, 0xF0, 0x43, 0x3C, 0xE0, 0x43,
        0xF0, 0x44, 0xFE, 0x90, 0x28, 0xFA, 0x18, 0xAE,
    };
    const uint8_t start[] = {0x00, 0xC3, 0x50, 0x01};  // NOP; JP 0150
    std::copy(std::begin(start), std::end(start), rom.begin() + 0x100);
    const char title[] = "PLUMNIN TEST";
    std::copy(title, title + sizeof title - 1, rom.begin() + 0x134);
    rom[0x147] = type;
    rom[0x149] = ramSize;
    std::copy(std::begin(code), std::end(code), rom.begin() + 0x150);
    return rom;
}

// A tiny 6502 assembler, enough for the NES program below: bytes, labels and the
// relative branches to them.
struct Asm6502 {
    std::vector<uint8_t> code;
    std::vector<std::pair<size_t, size_t*>> branches;  // where the offset goes, the label
    uint16_t here() const { return static_cast<uint16_t>(0x8000 + code.size()); }
    void emit(std::initializer_list<int> bytes) {
        for (int b : bytes) code.push_back(static_cast<uint8_t>(b));
    }
    void abs(int op, uint16_t a) { emit({op, a & 0xFF, a >> 8}); }
    void branch(int op, size_t* label) {
        emit({op, 0});
        branches.push_back({code.size() - 1, label});
    }
    void resolve() {
        for (auto& [at, label] : branches) code[at] = static_cast<uint8_t>(*label - (at + 1));
    }
};

// A small NES program (NROM, 16 KB of PRG and 8 KB of CHR), so that the NES can be
// tested without any game: vertical stripes of a solid tile that scroll one pixel a
// frame, a red sprite of the same tile at (0x50, 0x50) that the cross moves, and a
// beep on the first pulse channel while A is held. Its work is done in the NMI.
std::vector<uint8_t> nesProgram(bool battery = false, bool zapper = false) {
    Asm6502 a;
    size_t vb1, vb2, fill, clear, loop, nmi, noA, noL, noR, noTrigger = 0;
    a.emit({0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0xA9, 0x00});  // sei cld ldx #$FF txs lda #0
    a.abs(0x8D, 0x2000);
    a.abs(0x8D, 0x2001);
    vb1 = a.code.size();
    a.abs(0x2C, 0x2002);
    a.branch(0x10, &vb1);
    vb2 = a.code.size();
    a.abs(0x2C, 0x2002);
    a.branch(0x10, &vb2);
    // Palette: black backdrop, white background colour 1, red sprite colour 1.
    auto ppuAddr = [&](uint16_t addr) {
        a.emit({0xA9, addr >> 8});
        a.abs(0x8D, 0x2006);
        a.emit({0xA9, addr & 0xFF});
        a.abs(0x8D, 0x2006);
    };
    auto ppuData = [&](int v) {
        a.emit({0xA9, v});
        a.abs(0x8D, 0x2007);
    };
    ppuAddr(0x3F00);
    ppuData(0x0F);
    ppuData(0x30);
    ppuAddr(0x3F11);
    ppuData(0x16);
    // The nametable and its attributes: tiles 0 1 0 1...
    ppuAddr(0x2000);
    a.emit({0xA0, 0x00, 0xA2, 0x04});  // ldy #0 ldx #4
    fill = a.code.size();
    a.emit({0x98, 0x29, 0x01});  // tya and #1
    a.abs(0x8D, 0x2007);
    a.emit({0xC8});  // iny
    a.branch(0xD0, &fill);
    a.emit({0xCA});  // dex
    a.branch(0xD0, &fill);
    // Sprites at 0200: all hidden but the first.
    a.emit({0xA2, 0x00, 0xA9, 0xFF});
    clear = a.code.size();
    a.abs(0x9D, 0x0200);
    a.emit({0xE8});
    a.branch(0xD0, &clear);
    a.emit({0xA9, 0x50});
    a.abs(0x8D, 0x0200);
    a.abs(0x8D, 0x0203);
    a.emit({0xA9, 0x01});
    a.abs(0x8D, 0x0201);
    a.abs(0x8D, 0x4015);  // the first pulse on
    a.emit({0xA9, 0x00});
    a.abs(0x8D, 0x0202);
    a.abs(0x8D, 0x2005);
    a.abs(0x8D, 0x2005);
    a.emit({0xA9, 0x80});
    a.abs(0x8D, 0x2000);  // NMI on
    a.emit({0xA9, 0x1E});
    a.abs(0x8D, 0x2001);  // background and sprites, the left column too
    loop = a.code.size();
    if (zapper) {
        // The Zapper in the second port: $12 set to 1 by a read with the trigger pulled,
        // $11 by one that sees light.
        a.abs(0xAD, 0x4017);
        a.emit({0x29, 0x10});
        a.branch(0xF0, &noTrigger);
        a.emit({0xA9, 0x01, 0x85, 0x12});
        noTrigger = a.code.size();
        a.abs(0xAD, 0x4017);
        a.emit({0x29, 0x08});
        a.branch(0xD0, &loop);
        a.emit({0xA9, 0x01, 0x85, 0x11});
    }
    a.abs(0x4C, static_cast<uint16_t>(0x8000 + loop));

    nmi = a.code.size();
    if (zapper) a.emit({0x48});  // pha: the main loop's A survives the NMI
    a.emit({0xA9, 0x02});
    a.abs(0x8D, 0x4014);  // sprite DMA from 0200
    a.emit({0xA9, 0x01});
    a.abs(0x8D, 0x4016);
    a.emit({0xA9, 0x00});
    a.abs(0x8D, 0x4016);
    a.abs(0xAD, 0x4016);  // A
    a.emit({0x29, 0x01});
    a.branch(0xF0, &noA);
    a.emit({0xA9, 0xBF});
    a.abs(0x8D, 0x4000);
    a.emit({0xA9, 0xFD});
    a.abs(0x8D, 0x4002);
    a.emit({0xA9, 0x08});
    a.abs(0x8D, 0x4003);
    noA = a.code.size();
    for (int i = 0; i < 5; ++i) a.abs(0xAD, 0x4016);  // B Select Start Up Down
    a.abs(0xAD, 0x4016);  // Left
    a.emit({0x29, 0x01});
    a.branch(0xF0, &noL);
    a.abs(0xCE, 0x0203);
    noL = a.code.size();
    a.abs(0xAD, 0x4016);  // Right
    a.emit({0x29, 0x01});
    a.branch(0xF0, &noR);
    a.abs(0xEE, 0x0203);
    noR = a.code.size();
    a.emit({0xE6, 0x10, 0xA5, 0x10});  // inc $10 lda $10
    a.abs(0x8D, 0x2005);
    a.emit({0xA9, 0x00});
    a.abs(0x8D, 0x2005);
    if (zapper) a.emit({0x68});  // pla
    a.emit({0x40});  // rti
    a.resolve();

    std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 1, 1, static_cast<uint8_t>(battery ? 0x02 : 0x00), 0};
    rom.resize(16 + 0x4000 + 0x2000, 0);
    std::copy(a.code.begin(), a.code.end(), rom.begin() + 16);
    auto vector = [&](size_t at, uint16_t to) {
        rom[16 + at] = static_cast<uint8_t>(to);
        rom[16 + at + 1] = static_cast<uint8_t>(to >> 8);
    };
    vector(0x3FFA, static_cast<uint16_t>(0x8000 + nmi));
    vector(0x3FFC, 0x8000);
    vector(0x3FFE, static_cast<uint16_t>(0x8000 + loop));
    for (int i = 0; i < 8; ++i) rom[16 + 0x4000 + 16 + i] = 0xFF;  // tile 1: solid colour 1
    return rom;
}

// A small SNES program (LoROM, 32 KB), so that the SNES can be tested without any
// game: mode 0 with vertical stripes on BG1 that scroll one pixel a frame, and a red
// sprite at (0x50, 0x50) that the cross moves. Its work is done in the NMI, with the
// pads read by the automatic read.
std::vector<uint8_t> snesProgram(bool battery = false, uint8_t region = 0x01) {
    struct Asm {
        std::vector<uint8_t> code;
        void emit(std::initializer_list<int> bytes) {
            for (int b : bytes) code.push_back(static_cast<uint8_t>(b));
        }
        void abs(int op, uint16_t a) { emit({op, a & 0xFF, a >> 8}); }
        size_t here() const { return code.size(); }
        void branch(int op, size_t to) { emit({op, static_cast<int>(to) - static_cast<int>(code.size() + 2)}); }
    } a;
    a.emit({0x78, 0x18, 0xFB, 0xC2, 0x10, 0xA2, 0xFF, 0x1F, 0x9A, 0xE2, 0x30});  // sei clc xce rep #$10 ldx #$1FFF txs sep #$30
    a.emit({0xA9, 0x80});
    a.abs(0x8D, 0x2100);  // forced blank
    // Palette: black backdrop, white colour 1, red for the sprites' colour 1.
    a.abs(0x9C, 0x2121);
    a.abs(0x9C, 0x2122);
    a.abs(0x9C, 0x2122);
    a.emit({0xA9, 0xFF});
    a.abs(0x8D, 0x2122);
    a.emit({0xA9, 0x7F});
    a.abs(0x8D, 0x2122);
    a.emit({0xA9, 0x81});
    a.abs(0x8D, 0x2121);
    a.emit({0xA9, 0x1F});
    a.abs(0x8D, 0x2122);
    a.abs(0x9C, 0x2122);
    // VRAM: tile 1 solid in 2bpp (words 8-15) and in 4bpp (words 16-23), the map at 0400.
    a.emit({0xA9, 0x80});
    a.abs(0x8D, 0x2115);
    a.emit({0xA9, 0x08});
    a.abs(0x8D, 0x2116);
    a.abs(0x9C, 0x2117);
    a.emit({0xA2, 0x10});  // ldx #16: both tiles, one after the other
    size_t l = a.here();
    a.emit({0xA9, 0xFF});
    a.abs(0x8D, 0x2118);
    a.abs(0x9C, 0x2119);
    a.emit({0xCA});
    a.branch(0xD0, l);
    a.abs(0x9C, 0x2116);
    a.emit({0xA9, 0x04});
    a.abs(0x8D, 0x2117);
    a.emit({0xC2, 0x10, 0xA2, 0x00, 0x04});  // rep #$10 ldx #$0400
    l = a.here();
    a.emit({0x8A, 0x29, 0x01});  // txa and #1
    a.abs(0x8D, 0x2118);
    a.abs(0x9C, 0x2119);
    a.emit({0xCA});
    a.branch(0xD0, l);
    a.emit({0xE2, 0x30});
    a.emit({0xA9, 0x04});
    a.abs(0x8D, 0x2107);  // BG1's map at 0400
    a.abs(0x9C, 0x2105);  // mode 0
    a.abs(0x9C, 0x210B);
    a.abs(0x9C, 0x2101);
    // OAM: the sprite, and the other 127 below the picture.
    a.abs(0x9C, 0x2102);
    a.abs(0x9C, 0x2103);
    for (int v : {0x50, 0x50, 0x01, 0x30}) {
        a.emit({0xA9, v});
        a.abs(0x8D, 0x2104);
    }
    a.emit({0xA2, 0x7F});
    l = a.here();
    a.abs(0x9C, 0x2104);
    a.emit({0xA9, 0xE0});
    a.abs(0x8D, 0x2104);
    a.abs(0x9C, 0x2104);
    a.abs(0x9C, 0x2104);
    a.emit({0xCA});
    a.branch(0xD0, l);
    a.emit({0xA9, 0x50, 0x85, 0x10, 0x64, 0x11});  // x = $50, scroll = 0
    a.emit({0xA9, 0x11});
    a.abs(0x8D, 0x212C);  // BG1 and sprites on the main screen
    a.emit({0xA9, 0x81});
    a.abs(0x8D, 0x4200);  // NMI and the automatic pad read
    a.emit({0xA9, 0x0F});
    a.abs(0x8D, 0x2100);
    const size_t loop = a.here();
    a.branch(0x80, loop);

    const size_t nmi = a.here();
    l = a.here();
    a.abs(0xAD, 0x4212);
    a.emit({0x29, 0x01});
    a.branch(0xD0, l);  // until the pads are read
    a.abs(0xAD, 0x4219);
    a.emit({0x29, 0x01});
    a.emit({0xF0, 0x02, 0xE6, 0x10});  // beq +2, inc $10: right
    a.abs(0xAD, 0x4219);
    a.emit({0x29, 0x02});
    a.emit({0xF0, 0x02, 0xC6, 0x10});  // left
    a.abs(0x9C, 0x2102);
    a.abs(0x9C, 0x2103);
    a.emit({0xA5, 0x10});
    a.abs(0x8D, 0x2104);
    for (int v : {0x50, 0x01, 0x30}) {
        a.emit({0xA9, v});
        a.abs(0x8D, 0x2104);
    }
    a.emit({0xE6, 0x11, 0xA5, 0x11});  // inc $11 lda $11
    a.abs(0x8D, 0x210D);
    a.abs(0x9C, 0x210D);
    a.abs(0xAD, 0x4210);
    a.emit({0x40});

    std::vector<uint8_t> rom(0x8000, 0);
    std::copy(a.code.begin(), a.code.end(), rom.begin());
    const char* title = "PLUMNIN TEST";
    std::fill(rom.begin() + 0x7FC0, rom.begin() + 0x7FD5, ' ');
    std::copy(title, title + std::strlen(title), rom.begin() + 0x7FC0);
    rom[0x7FD5] = 0x20;
    rom[0x7FD6] = battery ? 0x02 : 0x00;
    rom[0x7FD7] = 0x05;
    rom[0x7FD8] = battery ? 0x01 : 0x00;
    rom[0x7FD9] = region;
    rom[0x7FDC] = rom[0x7FDD] = 0xFF;  // complement FFFF, checksum 0000
    auto vector = [&](size_t v, size_t to) {
        rom[v] = static_cast<uint8_t>(0x8000 + to);
        rom[v + 1] = static_cast<uint8_t>((0x8000 + to) >> 8);
    };
    vector(0x7FEA, nmi);
    vector(0x7FFC, 0);
    return rom;
}

void testSystems() {
    namespace fs = std::filesystem;
    std::vector<uint8_t> nes = {'N', 'E', 'S', 0x1A, 2, 1};
    nes.resize(16 + 0x8000 + 0x2000);
    check(detectSystemFromData(nes) == ConsoleSystem::Nes, "systems: an iNES header");
    check(detectSystemFromData(gameBoyRom(false)) == ConsoleSystem::GameBoy, "systems: the Game Boy's logo");
    check(detectSystemFromData(gameBoyRom(true)) == ConsoleSystem::GameBoyColor, "systems: a Color-only cartridge");
    check(detectSystemFromData(std::vector<uint8_t>(0x8000, 0xEA)) == ConsoleSystem::Snes, "systems: anything else is the SNES's");
    check(isGameFile("a.gb") && isGameFile("a.GBC") && isGameFile("a.nes") && isGameFile("a.sfc") && isGameFile("a.smc") && isGameFile("a.fig") && isGameFile("a.SWC") &&
              isGameFile("a.zip") && !isGameFile("notes.txt") && !isGameFile("a.md"),
          "systems: game file extensions");
    check(std::string(systemName(ConsoleSystem::Snes)) == "Super Nintendo" && std::string(systemKey(ConsoleSystem::Nes)) == "NES",
          "systems: names");

    const fs::path dir = fs::temp_directory_path() / "plumnin_systems_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    writeFile(dir / "Tetris (World).gb", gameBoyRom(false));
    writeFile(dir / "Color (USA).gb", gameBoyRom(true));
    writeFile(dir / "Zelda (USA).nes", nes);
    writeFile(dir / "Mario (USA).sfc", std::vector<uint8_t>(0x8000, 0));
    writeZip((dir / "Zipped.zip").string(), {{"README.txt", {'h', 'i'}}, {"games/Color (USA).gbc", gameBoyRom(true)}});
    writeZip((dir / "Inside.zip").string(), {{"Inner.gb", gameBoyRom(false)}});
    check(detectSystem((dir / "Tetris (World).gb").string()) == ConsoleSystem::GameBoy &&
              detectSystem((dir / "Color (USA).gb").string()) == ConsoleSystem::GameBoyColor &&
              detectSystem((dir / "Zelda (USA).nes").string()) == ConsoleSystem::Nes &&
              detectSystem((dir / "Mario (USA).sfc").string()) == ConsoleSystem::Snes &&
              detectSystem((dir / "Zipped.zip").string()) == ConsoleSystem::GameBoyColor &&
              detectSystem((dir / "Inside.zip").string()) == ConsoleSystem::GameBoy,
          "systems: detected from the files, zipped ones too");
    std::vector<uint8_t> rom;
    std::string name, error;
    check(readRomFile((dir / "Zipped.zip").string(), rom, &name, &error) && rom == gameBoyRom(true) &&
              name == "games/Color (USA).gbc",
          "systems: the cartridge inside a zip, not its other files");
    writeZip((dir / "Empty.zip").string(), {{"README.txt", {'h', 'i'}}});
    check(!readRomFile((dir / "Empty.zip").string(), rom, &name, &error) && !error.empty(), "systems: a zip without a cartridge");
    writeFile(dir / "Broken.zip", {'P', 'K', 3, 4, 0, 0});
    check(!readRomFile((dir / "Broken.zip").string(), rom, &name, &error) && error.find("dañado") != std::string::npos,
          "systems: a damaged zip");
    fs::create_directories(dir / "Folder.nes");
    check(!readRomFile((dir / "Folder.nes").string(), rom, &name, &error) && !error.empty(),
          "systems: a folder named like a game is refused");
    fs::remove_all(dir);
}

// Until each console is emulated, opening its games says so (and nothing breaks).
void testConsoles() {
    for (int s = 0; s < kSystemCount; ++s) {
        const ConsoleSystem system = static_cast<ConsoleSystem>(s);
        if (emulated(system)) continue;
        check(!createConsole(system), "consoles: no console for one not emulated yet");
    }
    const std::string path = (std::filesystem::temp_directory_path() / "plumnin_consoles_test.nes").string();
    writeFile(path, {'N', 'E', 'S', 0x1A, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    std::string error;
    if (!emulated(ConsoleSystem::Nes))
        check(!openGame(path, &error) && error.find("NES") != std::string::npos, "consoles: a game of one not emulated yet");
    std::remove(path.c_str());
}

void testTestConsole() {
    auto c = testConsole();
    const int x0 = c->spriteX(), y0 = c->spriteY();
    check(x0 == 120 && y0 == 104 && c->frame().width == 256 && c->frame().height == 224,
          "test pattern: a TV's picture with the sprite in the middle");
    PadState right;
    right.right = right.down = true;
    for (int i = 0; i < 10; ++i) {
        c->setPads(right, PadState{});
        c->runFrame();
    }
    check(c->spriteX() == x0 + 10 && c->spriteY() == y0 + 10 && c->frames() == 10, "test pattern: the first pad moves the sprite");
    PadState left;
    left.left = true;
    c->setPads(PadState{}, left);
    c->runFrame();
    check(c->spriteX() == x0 + 9, "test pattern: so does the second");
    PadState a;
    a.a = true;
    c->audio().clearSamples();
    c->setPads(a, PadState{});
    c->runFrame();
    const auto& s = c->audio().samples();
    check(s.size() == 2 * 735 && std::any_of(s.begin(), s.end(), [](int16_t v) { return v != 0; }),
          "test pattern: a frame of stereo sound, a tone while A is held");
    const VideoFrame& f = c->frame();
    const size_t at = static_cast<size_t>(c->spriteY() + 5) * VideoFrame::kMaxWidth + static_cast<size_t>(c->spriteX() + 5);
    check(f.info[at].layer == Layer::Sprite && f.rgba[at] == f.sprites[at], "test pattern: the sprite on top, as the layers say");
    c->setWidescreen(43, 43);
    c->runFrame();
    check(c->frame().width == 256 + 86 && c->frame().consoleWidth() == 256, "test pattern: widescreen columns");

    auto gb = testConsole(ConsoleSystem::GameBoy);
    gb->setWidescreen(43, 43);
    gb->runFrame();
    check(gb->frame().width == 160 && gb->frame().height == 144 && gb->frame().screenAspect > 1.1f && gb->ports() == 1,
          "test pattern: the Game Boy's screen, without widescreen");
    check(wideColumnsFor(16, 9) == 43 && wideColumnsFor(16, 10) == 26 && wideColumnsFor(4, 3) == 0 &&
              wideColumnsFor(32, 9) == VideoFrame::kMaxWideSide,
          "video: widescreen columns for each shape");
}

void testStates() {
    auto c = testConsole();
    for (int i = 0; i < 30; ++i) c->runFrame();
    c->audio().clearSamples();
    std::vector<uint8_t> state;
    check(c->saveState(state) && state.size() > 100, "savestate: saved");

    auto run = [&](int frames, std::vector<uint32_t>& hashes, std::vector<int16_t>& sound) {
        PadState p;
        for (int i = 0; i < frames; ++i) {
            p.right = (i / 7) % 2 == 0;  // some input, the same both times
            p.a = (i / 5) % 3 == 0;
            c->setPads(p, PadState{});
            c->runFrame();
            hashes.push_back(frameHash(c->frame()));
            sound.insert(sound.end(), c->audio().samples().begin(), c->audio().samples().end());
            c->audio().clearSamples();
        }
    };
    std::vector<uint32_t> h1, h2;
    std::vector<int16_t> s1, s2;
    run(90, h1, s1);
    std::string error;
    check(c->loadState(state, &error), "savestate: loaded");
    run(90, h2, s2);
    check(h1 == h2 && std::set<uint32_t>(h1.begin(), h1.end()).size() > 10, "savestate: the same frames after loading");
    check(soundHash(s1) == soundHash(s2) && s1.size() == s2.size(), "savestate: the same sound after loading");

    std::vector<uint8_t> again;
    c->loadState(state, &error);
    c->saveState(again);
    check(again == state, "savestate: save, load, save gives the same bytes");

    std::vector<uint32_t> pixels;
    int tw = 0, th = 0;
    check(Console::stateThumbnail(state, pixels, &tw, &th) && tw == 128 && th == 112 && pixels.size() == 128u * 112u,
          "savestate: thumbnail at half size");

    // Damaged files are rejected and leave the console as it was.
    c->loadState(state, &error);
    std::vector<uint8_t> before;
    c->saveState(before);
    bool allRejected = true;
    std::vector<uint8_t> bad(state.begin(), state.begin() + static_cast<long>(state.size() / 2));
    allRejected &= !c->loadState(bad, &error);
    bad = {'P', 'L', 'N', 'S', 1, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0x7F};
    allRejected &= !c->loadState(bad, &error);
    std::mt19937 rng(1234);
    int loaded = 0;
    for (int i = 0; i < 200; ++i) {
        bad = state;
        for (int k = 0; k < 4; ++k) bad[12 + rng() % (bad.size() - 12)] ^= static_cast<uint8_t>(1 + rng() % 255);
        if (c->loadState(bad, &error)) {
            ++loaded;
            c->loadState(state, &error);
        }
    }
    std::vector<uint8_t> after;
    c->saveState(after);
    check(allRejected && after == before, "savestate: truncated or random files are rejected safely");
    std::printf("     (%d of 200 randomly damaged states still decompressed and loaded)\n", loaded);

    auto other = testConsole(ConsoleSystem::Nes, 2);  // another cartridge, another CRC
    check(!other->loadState(state, &error) && error.find("otra ROM") != std::string::npos,
          "savestate: a state from another ROM is rejected");
    auto snes = testConsole(ConsoleSystem::Snes);
    check(!snes->loadState(state, &error) && error.find("otra consola") != std::string::npos,
          "savestate: a state from another console is rejected");
}

void testRewindPlayback() {
    // Rewinding n frames and playing them again with the same pads gives the same
    // picture as the first time: the snapshots are full states.
    auto c = testConsole();
    RewindBuffer r;
    r.setLimits(600, size_t{64} << 20);
    std::vector<uint32_t> first;
    auto pads = [](int i) {
        PadState p;
        p.right = (i / 5) % 2 == 0;
        p.a = i % 3 == 0;
        return p;
    };
    for (int i = 0; i < 120; ++i) {
        std::vector<uint8_t> s;
        c->saveState(s, true);
        r.push(std::move(s));
        c->setPads(pads(i), PadState{});
        c->runFrame();
        c->audio().clearSamples();
        if (i >= 60) first.push_back(frameHash(c->frame()));
    }
    std::vector<uint8_t> s;
    std::string error;
    bool ok = true;
    for (int i = 0; i < 60; ++i) ok &= r.pop(s);
    ok &= c->loadState(s, &error);
    std::vector<uint32_t> again;
    for (int i = 60; i < 120; ++i) {
        c->setPads(pads(i), PadState{});
        c->runFrame();
        c->audio().clearSamples();
        again.push_back(frameHash(c->frame()));
    }
    check(ok && r.size() == 60, "rewind: went back 60 frames");
    check(again == first, "rewind: replaying from there gives the same frames");

    std::vector<uint8_t> quick;
    c->saveState(quick, true);
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    check(!Console::stateThumbnail(quick, pixels, &w, &h), "rewind: quick snapshots carry no thumbnail");
}

void testRunAhead() {
    // Run-ahead shows the next frame now and leaves no trace: the console goes on as if
    // it had never run ahead, with the same sound.
    auto pads = [](int i) {
        PadState p;
        p.right = (i / 10) % 2 == 0;
        p.a = (i / 7) % 2 == 0;
        return p;
    };
    auto plain = testConsole(), ahead = testConsole();
    std::vector<uint32_t> plainFrames, aheadFrames;
    std::vector<int16_t> plainSound, aheadSound;
    bool back = true;
    for (int i = 0; i < 120; ++i) {
        plain->setPads(pads(i), PadState{});
        plain->runFrame();
        plainFrames.push_back(frameHash(plain->frame()));
        plainSound.insert(plainSound.end(), plain->audio().samples().begin(), plain->audio().samples().end());
        plain->audio().clearSamples();

        ahead->setPads(pads(i), PadState{});
        ahead->setDrawing(false);
        ahead->runFrame();
        ahead->setDrawing(true);
        aheadSound.insert(aheadSound.end(), ahead->audio().samples().begin(), ahead->audio().samples().end());
        ahead->audio().clearSamples();
        back &= ahead->runAhead(1);
        aheadFrames.push_back(frameHash(ahead->frame()));
    }
    // Frame i shown with run-ahead is frame i + 1, wherever the pads did not change.
    bool early = true;
    int compared = 0;
    for (int i = 0; i + 1 < 120; ++i) {
        if (pads(i).right != pads(i + 1).right || pads(i).a != pads(i + 1).a) continue;
        early &= aheadFrames[static_cast<size_t>(i)] == plainFrames[static_cast<size_t>(i + 1)];
        ++compared;
    }
    std::vector<uint8_t> a, b;
    plain->saveState(a, true);
    ahead->saveState(b, true);
    check(back, "run-ahead: the console went back every frame");
    const std::set<uint32_t> pictures(plainFrames.begin(), plainFrames.end());
    check(early && compared > 90 && pictures.size() > 1, "run-ahead: the picture is the next frame's");
    check(a == b && plain->frames() == ahead->frames(), "run-ahead: the console is where it would have been");
    check(aheadSound == plainSound, "run-ahead: the sound is the same");
}

void testInputLag() {
    // The test pattern's sprite moves with the cross: measured from a frame, a press shows
    // after the same frames every time, and the console is left where it was.
    auto c = testConsole();
    for (int i = 0; i < 30; ++i) c->runFrame();
    std::vector<uint8_t> before, after;
    c->saveState(before, true);
    plum::InputLagOptions options;
    options.phases = 3;
    const plum::InputLagResult r = plum::measureInputLag(*c, options);
    c->saveState(after, true);
    check(r.ok && !r.nondeterministic, "input lag: the console runs the same twice");
    check(r.minLag >= 0 && r.minLag <= 2 && r.maxLag == r.minLag && r.lag.size() == 3, "input lag: the cross shows within two frames");
    check(r.recommendedRunAhead() == r.minLag, "input lag: run-ahead takes all of it away");
    check(before == after, "input lag: the console is back where it was");
    // Nothing reacts to a button the test pattern does not read.
    plum::InputLagOptions none;
    none.phases = 1;
    none.buttons.push_back({"l", PadState{}});
    none.buttons.back().pad.l = true;
    check(plum::measureInputLag(*c, none).minLag < 0, "input lag: a button the game ignores never shows");

    // The same a few frames at a time while the game goes on (as the window does): the same
    // answer, and the game runs as if nothing had been measured.
    auto played = testConsole(), plain = testConsole();
    for (int i = 0; i < 30; ++i) {
        played->runFrame();
        plain->runFrame();
    }
    plum::InputLagProbe probe(options);
    check(probe.start(*played), "input lag: the probe starts");
    bool same = true;
    for (int i = 0; i < 400; ++i) {
        if (!probe.done()) probe.step(*played, 2);
        PadState p;
        p.right = (i / 9) % 2 == 0;
        played->setPads(p, PadState{});
        plain->setPads(p, PadState{});
        played->runFrame();
        plain->runFrame();
        same &= frameHash(played->frame()) == frameHash(plain->frame());
        played->audio().clearSamples();
        plain->audio().clearSamples();
    }
    std::vector<uint8_t> a, b;
    played->saveState(a, true);
    plain->saveState(b, true);
    check(probe.done() && probe.result().minLag == r.minLag && probe.result().lag.size() == 3,
          "input lag: measured a little each frame, the same lag");
    check(same && a == b, "input lag: the game played on as if it had not been measured");
}

void testPlanes() {
    auto c = testConsole();
    for (int i = 0; i < 20; ++i) c->runFrame();
    const VideoFrame& f = c->frame();
    for (const bool highB : {false, true}) {
        Planes planes;
        splitPlanes(f, SplitOptions{highB, false}, planes);
        // Golden rule: looking straight at the planes, front to back, shows the 2D picture.
        bool same = planes.width == f.width && planes.height == f.height;
        bool skyFull = true;
        for (int y = 0; y < planes.height && same; ++y)
            for (int x = 0; x < planes.width; ++x) {
                const size_t o = static_cast<size_t>(y) * planes.width + x;
                uint32_t seen = 0;
                for (int p = kPlanes - 1; p >= 0 && !seen; --p)
                    if (planes[p][o] >> 24) seen = planes[p][o];
                if ((seen & 0xFFFFFF) != (f.pixel(x, y) & 0xFFFFFF)) same = false;
                skyFull = skyFull && (planes[PlaneSky][o] >> 24);
            }
        check(same, highB ? "planes: straight on = 2D (high B in front)" : "planes: straight on = 2D");
        check(skyFull, "planes: the sky has no holes");
    }
    Planes planes;
    splitPlanes(f, SplitOptions{}, planes);
    const size_t sprite = static_cast<size_t>(c->spriteY() + 4) * static_cast<size_t>(planes.width) +
                          static_cast<size_t>(c->spriteX() + 4);
    check(planes[PlaneSprites][sprite] != 0, "planes: the sprite on its own plane");
}

// A console with one background: its solid tiles go up to plane A, the ones with holes
// stay on plane B, the window keeps its pixels, and straight on it is still the 2D picture.
void testOneBackgroundPlanes() {
    auto f = std::make_unique<VideoFrame>();
    f->width = 160;
    f->height = 144;
    f->oneBackground = true;
    for (int y = 0; y < f->height; ++y) {
        f->backdrop[static_cast<size_t>(y)] = 0xFFFFFFFFu;
        for (int x = 0; x < f->width; ++x) {
            const size_t i = static_cast<size_t>(y) * VideoFrame::kMaxWidth + x;
            // Bottom half: tile 1, every pixel coloured (ground). Top half: tile 2, one
            // pixel in four coloured (a cloud's outline).
            const bool ground = y >= 72;
            const bool coloured = ground || (x % 2 == 0 && y % 2 == 0);
            const uint32_t c = ground ? 0xFF404040u : 0xFF808080u;
            const Pixel p{static_cast<uint8_t>(coloured ? 3 : 0), Layer::Back, false, Shade::Normal,
                          static_cast<uint16_t>(ground ? 1 : 2)};
            f->planeB[i] = coloured ? c : 0;
            f->planeBInfo[i] = p;
            f->info[i] = coloured ? p : Pixel{};
            f->rgba[i] = coloured ? c : 0xFFFFFFFFu;
            // The window over the bottom right corner.
            if (ground && x >= 120) {
                f->planeA[i] = f->rgba[i] = 0xFF000000u;
                f->planeAInfo[i] = f->info[i] = Pixel{1, Layer::Window, false, Shade::Normal, 3};
            }
        }
    }
    Planes planes;
    splitPlanes(*f, SplitOptions{}, planes);
    auto at = [&](int p, int x, int y) { return planes[p][static_cast<size_t>(y) * planes.width + x]; };
    check(at(PlaneA, 10, 100) == 0xFF404040u && at(PlaneB, 10, 100) == 0, "one background: solid tiles go to plane A");
    check(at(PlaneB, 10, 10) == 0xFF808080u && at(PlaneA, 10, 10) == 0, "one background: tiles with holes stay on B");
    check(at(PlaneA, 130, 100) == 0xFF000000u, "one background: the window keeps its pixels");
    bool same = true;
    for (int y = 0; y < planes.height; ++y)
        for (int x = 0; x < planes.width; ++x) {
            uint32_t seen = 0;
            for (int p = kPlanes - 1; p >= 0 && !seen; --p)
                if (at(p, x, y) >> 24) seen = at(p, x, y);
            if ((seen & 0xFFFFFF) != (f->pixel(x, y) & 0xFFFFFF)) same = false;
        }
    check(same, "one background: straight on = 2D");
    std::vector<uint32_t> solid;
    markSolidTiles(*f, planes, solid);
    auto solidAt = [&](int x, int y) { return solid[static_cast<size_t>(y) * planes.width + x] != 0; };
    check(solidAt(10, 100) && !solidAt(10, 10) && !solidAt(130, 100), "one background: the raised tiles extrude");
}

void testLiveCamera() {
    auto frame = std::make_unique<VideoFrame>();
    Planes planes;
    planes.width = 256;
    planes.height = 224;
    for (auto& p : planes.layer) p.assign(256 * 224, 0);
    // A sprite on the right of the screen, nothing scrolling.
    for (int y = 100; y < 120; ++y)
        for (int x = 220; x < 240; ++x) planes[PlaneSprites][static_cast<size_t>(y) * 256 + x] = 0xFFFFFFFFu;
    LiveCamera cam;
    for (int i = 0; i < 300; ++i) {
        frame->frameNumber = static_cast<uint64_t>(i + 1);
        cam.update(*frame, planes);
    }
    check(cam.yaw() > 1.0f && cam.yaw() <= LiveCamera::kSwayYaw && std::fabs(cam.tilt()) < 1.0f,
          "live camera: leans towards the sprites, within its limit");

    // No sprites, the level scrolling left (the player running right), wrapping round.
    for (auto& p : planes.layer) p.assign(256 * 224, 0);
    LiveCamera run;
    int scroll = 5;
    for (int i = 0; i < 300; ++i) {
        frame->frameNumber = static_cast<uint64_t>(i + 1);
        for (auto& l : frame->lines) l.hscrollA = static_cast<int16_t>(scroll);
        scroll = (scroll - 4 + 1024) % 1024;
        run.update(*frame, planes);
    }
    check(run.yaw() > 1.0f && run.yaw() <= LiveCamera::kSwayYaw, "live camera: leans with the scroll");
    const float before = run.yaw();
    for (int i = 0; i < 10; ++i) run.update(*frame, planes);  // the same frame again: only eases
    check(std::fabs(run.yaw() - before) < 0.5f, "live camera: a repeated frame does not jolt it");
}

void testCheats() {
    // A made-up code kind, "AAAA:VV": a byte written to RAM, as each console's decoder will do.
    const CheatDecoder decoder = [](const std::string& code, CheatPatch* out, std::string* error) {
        unsigned address = 0, value = 0;
        char tail = 0;
        if (std::sscanf(code.c_str(), "%4x:%2x%c", &address, &value, &tail) != 2) {
            if (error) *error = "no";
            return false;
        }
        *out = {address, static_cast<uint16_t>(value), true, -1, true};
        return true;
    };
    std::vector<CheatPatch> many;
    std::string error;
    check(decodeCheatCodes("00C0:12 + 00c1:34", decoder, &many, &error) && many.size() == 2 && many[0].address == 0xC0 &&
              many[1].value == 0x34,
          "cheats: codes joined with + give all their writes");
    check(!decodeCheatCodes("00C0:12+XX", decoder, &many, &error) && many.empty(), "cheats: one bad part refuses the whole code");
    check(!decodeCheatCodes("+", decoder, &many, &error), "cheats: nothing between the + is no code");
    check(!decodeCheatCodes("00C0:12", CheatDecoder{}, &many, &error) && !error.empty(),
          "cheats: a console without cheats yet says so");
    check(!cheatDecoderFor(ConsoleSystem::Nes) || cheatFormatsFor(ConsoleSystem::Nes)[0], "cheats: a console's codes have a name");

    std::vector<Cheat> cheats = {{"ABCD-EFGH", "Vidas infinitas", true}, {"00C0:12", "", false}};
    const std::vector<Cheat> back = parseCheats(formatCheats(cheats));
    check(back.size() == 2 && back[0].code == "ABCD-EFGH" && back[0].name == "Vidas infinitas" && back[0].enabled &&
              back[1].code == "00C0:12" && back[1].name.empty() && !back[1].enabled,
          "cheats: cheat file round trip");
    const std::string cht = "cheats = 3\n\ncheat0_desc = \"Infinite lives\"\ncheat0_code = \"SXIOPO\"\n"
                            "cheat0_enable = false\n\ncheat1_desc = \"Rumble\"\ncheat1_code = \"\"\ncheat1_handler = 1\n"
                            "cheat2_desc = \"Infinite Energy\"\r\ncheat2_code = \"aeuzz+01FF0763\"\r\ncheat2_enable = true\r\n";
    const std::vector<Cheat> fromCht = parseChtFile(cht);
    check(fromCht.size() == 2 && fromCht[0].name == "Infinite lives" && fromCht[0].code == "SXIOPO" && !fromCht[0].enabled &&
              fromCht[1].code == "AEUZZ+01FF0763" && !fromCht[1].enabled,
          "cheats: RetroArch .cht lists, without the entries that have no code");
    const std::vector<Cheat> kept = parseCheats(formatCheats(fromCht));
    check(kept.size() == 2 && kept[1].code == fromCht[1].code && kept[1].name == "Infinite Energy",
          "cheats: a joined code survives the cheat file");
}

void testProfiles() {
    RenderOptions r;
    r.pseudo3d = true;
    r.style = Style3D::Layers;
    r.depth = 0.8f;
    r.tilt = 40;
    r.yaw = -30;
    r.zoom = 1.5f;
    r.extrusion = 0.2f;
    r.thickness = 0.7f;
    r.shadows = false;
    r.highBInFront = true;
    r.flatB = true;
    r.tiltCamera = false;
    r.lighting = false;
    r.liveCamera = false;
    r.swayAmount = 0.3f;
    r.shadowStrength = 0.9f;
    r.smooth = true;  // not part of a profile
    const std::string text = formatProfile(r, "Sonic.md");
    RenderOptions back;
    check(parseProfile(text, back) && same3D(back, r), "profile: written and read back the same");
    check(!back.smooth, "profile: only carries the 3D options");

    RenderOptions partial;
    const RenderOptions defaults;
    check(parseProfile("[profile_3d]\ntilt_3d = 500\ndepth_3d = 30\n", partial) && partial.tilt == kMaxTilt &&
              std::fabs(partial.depth - 0.3f) < 1e-6f && partial.yaw == defaults.yaw,
          "profile: missing keys keep their value, out of range ones are clamped");
    RenderOptions untouched;
    check(!parseProfile("[video]\ntilt_3d = 10\n", untouched) && untouched.tilt == defaults.tilt,
          "profile: a file without [profile_3d] is not a profile");

    RenderOptions target;
    target.smooth = true;
    copy3D(r, target);
    check(same3D(target, r) && target.smooth, "profile: copy3D leaves the other options alone");
}

void testScreenScraper() {
    // A jeuInfos answer as the API gives it (trimmed), with its trailing comma.
    const std::string info =
        "{\"header\":{\"success\":\"true\"},\"response\":{\"ssuser\":{\"requeststoday\":\"12\",\"maxrequestsperday\":\"20000\"},"
        "\"jeu\":{\"id\":\"3\",\"systeme\":{\"id\":\"1\",\"text\":\"Megadrive\"},"
        "\"noms\":[{\"region\":\"wor\",\"text\":\"Sonic The Hedgehog\"},{\"region\":\"jp\",\"text\":\"\\u30bd\\u30cb\\u30c3\\u30af\"}],"
        "\"editeur\":{\"id\":\"1\",\"text\":\"SEGA\"},\"developpeur\":{\"text\":\"Sonic Team\"},\"joueurs\":{\"text\":\"1\"},"
        "\"note\":{\"text\":\"17\"},\"dates\":[{\"region\":\"us\",\"text\":\"1991-06-23\"},{\"region\":\"eu\",\"text\":\"1991-06-21\"}],"
        "\"synopsis\":[{\"langue\":\"en\",\"text\":\"Run.\"},{\"langue\":\"es\",\"text\":\"Corre.\"}],"
        "\"genres\":[{\"id\":\"7\",\"noms\":[{\"langue\":\"en\",\"text\":\"Platform\"},{\"langue\":\"es\",\"text\":\"Plataformas\"}]}],"
        "\"medias\":[{\"type\":\"box-2D\",\"region\":\"us\",\"format\":\"png\","
        "\"url\":\"https://neoclone.screenscraper.fr/api2/mediaJeu.php?devid=d&devpassword=p&softname=s&ssid=u&sspassword=x&systemeid=1&jeuid=3&media=box-2D(us)\"},"
        "{\"type\":\"box-2D\",\"region\":\"eu\",\"format\":\"png\",\"url\":\"https://a.screenscraper.fr/api2/mediaJeu.php?jeuid=3&media=box-2D(eu)\"},"
        "{\"type\":\"wheel\",\"region\":\"wor\",\"format\":\"png\",\"url\":\"https://a.screenscraper.fr/api2/mediaJeu.php?media=wheel(wor)\"},"
        "{\"type\":\"fanart\",\"format\":\"jpg\",\"url\":\"https://a.screenscraper.fr/api2/mediaJeu.php?media=fanart\"},"
        "]}}}";
    SsAnswer a = parseSsAnswer(200, info);
    check(a.result == SsAnswer::Ok && a.games.size() == 1, "screenscraper: one game");
    if (a.games.size() == 1) {
        const SsGame& g = a.games[0];
        const auto regions = ssRegions("Europe · Rev A");
        check(g.id == 3 && g.system == 1 && g.publisher == "SEGA" && g.rating == "17", "screenscraper: the game's data");
        check(g.name(regions) == "Sonic The Hedgehog" && g.date(regions) == "1991-06-21" && g.year(regions) == "1991",
              "screenscraper: names and dates in the ROM's region");
        check(g.text(ssLanguages("es")) == "Corre." && g.genre(ssLanguages("es")) == "Plataformas",
              "screenscraper: texts in the user's language");
        check(g.names.size() == 2 && g.names[1].second == "\xe3\x82\xbd\xe3\x83\x8b\xe3\x83\x83\xe3\x82\xaf", "screenscraper: escapes");
        const SsMedia* cover = ssPickMedia(g, *ssKind("portada"), regions);
        check(cover && cover->region == "eu", "screenscraper: the cover of the ROM's region");
        const SsMedia* us = ssPickMedia(g, *ssKind("portada"), ssRegions("USA"));
        check(us && us->url.find("devpassword") == std::string::npos && us->url.find("sspassword") == std::string::npos &&
                  us->url.find("jeuid=3&media=box-2D(us)") != std::string::npos,
              "screenscraper: the accounts are not kept with the media");
        check(ssPickMedia(g, *ssKind("logo"), regions) != nullptr, "screenscraper: a second type for a kind");
        check(ssPickMedia(g, *ssKind("fanart"), regions) != nullptr, "screenscraper: media without a region");
        check(ssPickMedia(g, *ssKind("etiqueta"), regions) == nullptr, "screenscraper: a kind it does not have");
        // What plumnin keeps reads back the same.
        const SsAnswer back = parseSsAnswer(200, ssGameJson(g));
        check(back.games.size() == 1 && back.games[0].id == 3 && back.games[0].names == g.names &&
                  back.games[0].medias.size() == g.medias.size() && back.games[0].genres == g.genres &&
                  back.games[0].synopsis == g.synopsis && back.games[0].players == "1",
              "screenscraper: the kept answer reads back");
    }
    check(a.requestsToday == 12 && a.maxRequests == 20000, "screenscraper: the day's requests");

    const SsAnswer search = parseSsAnswer(200, "{\"response\":{\"jeux\":[{\"id\":\"3\",\"noms\":[{\"region\":\"wor\",\"text\":\"A\"}]},"
                                               "{\"id\":\"5\",\"noms\":[{\"region\":\"wor\",\"text\":\"B\"}]}]}}");
    check(search.result == SsAnswer::Ok && search.games.size() == 2 && search.games[1].id == 5, "screenscraper: a search's games");
    check(parseSsAnswer(200, "{\"response\":{\"jeux\":[{}]}}").result == SsAnswer::NotFound, "screenscraper: an empty search");
    check(parseSsAnswer(404, "Erreur : Rom/Iso/Dossier non trouvée !  ").result == SsAnswer::NotFound, "screenscraper: not found");
    check(parseSsAnswer(403, "Erreur de login : Verifier vos identifiants developpeur !").result == SsAnswer::Login,
          "screenscraper: a wrong account");
    check(parseSsAnswer(430, "Votre quota de scrape est dépassé pour aujourd'hui !").result == SsAnswer::Quota,
          "screenscraper: the day's quota");
    check(parseSsAnswer(429, "The maximum threads allowed to leecher users is already used").result == SsAnswer::Busy,
          "screenscraper: too busy");
    check(parseSsAnswer(0, "").result == SsAnswer::Offline, "screenscraper: no connection");
    // A good answer is not taken for an error by the words in it (the servers' "threadsmin", a synopsis...).
    const SsAnswer words = parseSsAnswer(200, "{\"header\":{\"success\":\"true\",\"error\":\"\"},\"response\":{"
                                              "\"serveurs\":{\"threadsmin\":\"1\"},\"ssuser\":{\"requeststoday\":\"3\","
                                              "\"maxrequestsperday\":\"20000\"},\"jeu\":{\"id\":\"9\",\"synopsis\":[{\"langue\":"
                                              "\"fr\",\"text\":\"Un quota d'identifiants non trouvés.\"}]}}}");
    check(words.result == SsAnswer::Ok && words.games.size() == 1 && words.requestsToday == 3,
          "screenscraper: words in a good answer");
    check(parseSsAnswer(200, "{\"header\":{\"success\":\"false\",\"error\":\"Votre quota de scrape est dépassé\"}}").result ==
              SsAnswer::Quota,
          "screenscraper: a JSON answer that says it failed");

    SsCredentials c{"dev id", "p&w", "plumnin", "me", "secret"};
    const std::string url = ssUrl(c, "jeuInfos.php", ssRomParams(2, "Zelda (Europe).zip", 131088, 0xF9394E97u, false));
    check(url == "https://api.screenscraper.fr/api2/jeuInfos.php?devid=dev%20id&devpassword=p%26w&softname=plumnin&output=json"
                 "&ssid=me&sspassword=secret&systemeid=3&romtype=rom&romnom=Zelda%20%28Europe%29.zip&romtaille=131088&crc=F9394E97",
          "screenscraper: a ROM's request");
    check(ssRomParams(0, "Tetris.gb", 0, 0, false).rfind("systemeid=9&", 0) == 0 &&
              ssRomParams(1, "a.gbc", 0, 0, false).rfind("systemeid=10&", 0) == 0 &&
              ssRomParams(3, "a.sfc", 0, 0, false).rfind("systemeid=4&", 0) == 0,
          "screenscraper: each console's number");
    check(ssWithCredentials("https://a.screenscraper.fr/api2/mediaJeu.php?devid=old&jeuid=3", c) ==
              "https://a.screenscraper.fr/api2/mediaJeu.php?devid=dev%20id&devpassword=p%26w&softname=plumnin&ssid=me&sspassword=secret&jeuid=3",
          "screenscraper: a medium's accounts");
    check(ssWithCredentials("https://example.com/x.png?a=1", c) == "https://example.com/x.png?a=1",
          "screenscraper: other servers get no accounts");
    const auto regions = ssRegions("USA · Europe");
    check(regions.size() > 3 && regions[0] == "us" && regions[1] == "eu" && regions[2] == "wor", "screenscraper: regions in order");
    JsonValue j;
    check(!parseJson("Erreur", j) && parseJson("[1, \"a\", {\"b\": null},]", j) && j.items.size() == 3, "screenscraper: JSON");
}

// A network between two netplay sessions, in memory: each packet arrives `delay`
// milliseconds later (plus some jitter, so some overtake others), and some are lost
// or arrive twice.
struct SimLink {
    struct Packet {
        uint32_t at;
        std::vector<uint8_t> data;
    };
    std::vector<Packet> toA, toB;
    std::mt19937 rng{1234};
    uint32_t now = 0;
    uint32_t delay = 40;
    int lossPercent = 10;

    void post(std::vector<Packet>& q, const uint8_t* d, size_t n) {
        if (static_cast<int>(rng() % 100) < lossPercent) return;
        const int copies = rng() % 20 == 0 ? 2 : 1;
        for (int i = 0; i < copies; ++i)
            q.push_back({now + delay + static_cast<uint32_t>(rng() % 30), std::vector<uint8_t>(d, d + n)});
    }
    static bool take(std::vector<Packet>& q, uint32_t now, std::vector<uint8_t>& out) {
        for (size_t i = 0; i < q.size(); ++i)
            if (q[i].at <= now) {
                out = std::move(q[i].data);
                q.erase(q.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        return false;
    }
};

struct SimEnd : NetTransport {
    SimLink& link;
    bool isA;
    SimEnd(SimLink& l, bool a) : link(l), isA(a) {}
    void send(const uint8_t* d, size_t n) override { link.post(isA ? link.toB : link.toA, d, n); }
    bool receive(std::vector<uint8_t>& p) override { return SimLink::take(isA ? link.toA : link.toB, link.now, p); }
};

// What each player presses on their n-th frame: a new random pad every few frames.
PadState scriptedPad(int player, uint32_t n) {
    std::mt19937 rng(static_cast<uint32_t>(player * 7919 + n / 5));
    return unpackPad(static_cast<uint16_t>(rng() & 0xFFF));
}


void testNetplay() {
    check(packPad(unpackPad(0xA5C)) == 0xA5C && packPad(PadState{}) == 0, "netplay: los mandos caben en 12 bits");
    PadState gun;
    gun.aimX = 255;
    gun.aimY = 239;
    gun.mouseLeft = gun.mouseMiddle = true;
    const PadState back = unpackPad(packPad(gun));
    check(back.aimX == 255 && back.aimY == 239 && back.mouseLeft && !back.mouseRight && back.mouseMiddle &&
              unpackPad(packPad(PadState{})).aimX == -1,
          "netplay: the light gun's aim and the mouse's buttons travel with the pad");

    constexpr uint32_t kFrames = 400;
    NetplaySession::Config config;
    config.inputDelay = 2;
    config.maxRollback = 8;
    // Without the network: frame f has the pads pressed on frame f - inputDelay.
    std::vector<uint32_t> reference;
    {
        auto c = testConsole();
        for (int i = 0; i < 30; ++i) c->runFrame();  // the host played a little alone first
        for (uint32_t f = 0; f < kFrames; ++f) {
            const bool early = f < static_cast<uint32_t>(config.inputDelay);
            const uint32_t n = early ? 0 : f - static_cast<uint32_t>(config.inputDelay);
            c->setPads(early ? PadState{} : scriptedPad(0, n), early ? PadState{} : scriptedPad(1, n));
            c->runFrame();
            reference.push_back(frameHash(c->frame()));
        }
    }

    SimLink link;
    SimEnd hostEnd(link, true), guestEnd(link, false);
    NetplaySession host(hostEnd, NetplaySession::Role::Host, config);
    NetplaySession guest(guestEnd, NetplaySession::Role::Guest, config);
    auto a = testConsole(), b = testConsole();
    for (int i = 0; i < 30; ++i) a->runFrame();
    b->setPadType(1, PadType::None);  // the host's pad types win
    std::vector<uint32_t> hashA(kFrames), hashB(kFrames);
    host.onFrame = [&](uint32_t f, ConsoleBase& c) { if (f < kFrames) hashA[f] = frameHash(c.frame()); };
    guest.onFrame = [&](uint32_t f, ConsoleBase& c) { if (f < kFrames) hashB[f] = frameHash(c.frame()); };
    int rollbacks = 0, stalls = 0;
    for (int step = 0; step < 40000; ++step) {
        link.now = static_cast<uint32_t>(step);  // one millisecond per step
        // The two displays tick at slightly different rates, as two monitors do.
        const bool hostTick = step % 16 == 0, guestTick = step % 17 == 3;
        host.poll(*a, link.now);
        guest.poll(*b, link.now);
        if (hostTick && host.frame() < kFrames) {
            if (!host.advance(*a, scriptedPad(0, host.frame()))) ++stalls;
            rollbacks += host.lastRollback() > 0;
        }
        if (guestTick && guest.frame() < kFrames) {
            if (!guest.advance(*b, scriptedPad(1, guest.frame()))) ++stalls;
            rollbacks += guest.lastRollback() > 0;
        }
        if (host.frame() >= kFrames) host.catchUp(*a);
        if (guest.frame() >= kFrames) guest.catchUp(*b);
        if (host.confirmedFrames() >= kFrames && guest.confirmedFrames() >= kFrames) break;
    }
    check(host.phase() == NetplaySession::Phase::Playing && guest.phase() == NetplaySession::Phase::Playing,
          "netplay: el invitado se conecta y los dos juegan");
    check(host.confirmedFrames() >= kFrames && guest.confirmedFrames() >= kFrames,
          "netplay: los dos confirman todos los fotogramas pese a perder paquetes");
    check(rollbacks > 0, "netplay: hay vueltas atrás cuando el mando del otro llega tarde");
    check(hashA == hashB, "netplay: las dos consolas ven lo mismo en cada fotograma");
    check(hashA == reference, "netplay: igual que jugando los dos en la misma consola");
    check(host.desyncFrame() < 0 && guest.desyncFrame() < 0, "netplay: no se detecta ningún descompás");
    check(host.pingMs() > 60 && host.pingMs() < 140, "netplay: el ping se mide (unos 2 x 40 ms)");
    std::printf("     %d vueltas atrás, %d esperas, ping %d ms\n", rollbacks, stalls, host.pingMs());

    guest.end();
    for (uint32_t t = 0; t < 200; ++t) {
        link.now += 1;
        host.poll(*a, link.now);
    }
    check(host.phase() == NetplaySession::Phase::Ended && host.endReason().find("salido") != std::string::npos,
          "netplay: el anfitrión se entera de que el invitado se va");

    // A guest with another game is turned away with a reason.
    SimLink link2;
    link2.lossPercent = 0;
    SimEnd h2(link2, true), g2(link2, false);
    NetplaySession host2(h2, NetplaySession::Role::Host, config);
    NetplaySession guest2(g2, NetplaySession::Role::Guest, config);
    auto c = testConsole(), d = testConsole(ConsoleSystem::Nes, 9);
    for (int step = 0; step < 2000 && guest2.phase() != NetplaySession::Phase::Ended; ++step) {
        link2.now = static_cast<uint32_t>(step);
        host2.poll(*c, link2.now);
        guest2.poll(*d, link2.now);
    }
    check(guest2.phase() == NetplaySession::Phase::Ended && guest2.endReason().find("otro juego") != std::string::npos &&
              host2.phase() == NetplaySession::Phase::Waiting,
          "netplay: un invitado con otro juego no entra y el anfitrión sigue esperando");
}

// RetroAchievements: the game's hash, its memory as the achievements address it, and a
// whole session (login, game, an achievement earned) against a made-up server.
void testAchievements() {
    TestConsole c;
    c.loadRomData(std::vector<uint8_t>(0x200, 0));
    check(Achievements::gameHash(c) == "bf619eac0cdf3f68d496ea9344137e8b", "logros: hash = MD5 de la ROM");
    std::vector<MemoryRegion> map = c.memoryMap();
    uint8_t* ram = map.empty() ? nullptr : map[0].data;
    if (!ram) {
        check(false, "logros: la consola da su memoria");
        return;
    }
    ram[0x10] = 0x12;
    ram[0x11] = 0x34;
    ram[0xFF] = 0x56;
    uint8_t bytes[3] = {};
    check(Achievements::readMemory(c, 0x10, bytes, 2) == 2 && bytes[0] == 0x12 && bytes[1] == 0x34,
          "logros: la memoria como la da la consola");
    check(Achievements::readMemory(c, 0xFF, bytes, 2) == 1 && bytes[0] == 0x56, "logros: nada más allá de su mapa");

    std::vector<std::string> asked;
    auto server = [&](const std::string& url, const std::string& post, const std::string& agent, std::string& body) {
        asked.push_back(post);
        check(agent.rfind("plumnin/", 0) == 0 && agent.find("rcheevos/") != std::string::npos,
              "logros: el User-Agent dice plumnin y rcheevos");
        (void)url;
        if (post.rfind("r=login2", 0) == 0)
            body = "{\"Success\":true,\"User\":\"Probador\",\"Token\":\"FICHA\",\"Score\":100,\"SoftcoreScore\":0,"
                   "\"Messages\":0,\"Permissions\":1,\"AccountType\":\"Registered\"}";
        else if (post.rfind("r=achievementsets", 0) == 0)
            body = "{\"Success\":true,\"GameId\":7,\"Title\":\"Juego de prueba\",\"ConsoleId\":7,"
                   "\"ImageIconUrl\":\"http://servidor/juego.png\",\"RichPresenceGameId\":7,\"RichPresencePatch\":\"\","
                   "\"Sets\":[{\"AchievementSetId\":70,\"GameId\":7,\"Title\":null,\"Type\":\"core\","
                   "\"ImageIconUrl\":\"http://servidor/juego.png\",\"Achievements\":["
                   "{\"ID\":701,\"Title\":\"Cinco\",\"Description\":\"Llega a cinco\",\"Flags\":3,\"Points\":10,"
                   "\"MemAddr\":\"0xH0010=5\",\"Author\":\"Alguien\",\"BadgeName\":\"00001\","
                   "\"Created\":1367266583,\"Modified\":1376929305}],\"Leaderboards\":[]}]}";
        else if (post.rfind("r=startsession", 0) == 0)
            body = "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[]}";
        else if (post.rfind("r=awardachievement", 0) == 0)
            body = "{\"Success\":true,\"Score\":110,\"SoftcoreScore\":0,\"AchievementID\":701,\"AchievementsRemaining\":0}";
        else
            body = "{\"Success\":true}";
        return 200;
    };
    Achievements ra(server, false);
    ra.loadGame(c, Achievements::gameHash(c));  // before logging in: it waits for it
    ra.loginWithPassword("Probador", "secreta");
    for (int i = 0; i < 6; ++i) ra.poll();
    check(ra.loggedIn() && ra.token() == "FICHA", "logros: sesión iniciada, con la ficha para la próxima vez");
    check(ra.gameLoaded() && ra.gameTitle() == "Juego de prueba" && ra.achievementCount() == 1,
          "logros: el juego identificado por su hash, con su logro");
    bool gameNotice = false;
    for (const auto& n : ra.takeNotices()) gameNotice |= n.kind == Achievements::Notice::Kind::GameStarted;
    check(gameNotice, "logros: aviso de juego con logros");

    ram[0x10] = 0;
    ra.doFrame();
    ra.doFrame();
    check(ra.takeNotices().empty(), "logros: nada mientras no se cumple");
    ram[0x10] = 5;
    ra.doFrame();
    const auto notices = ra.takeNotices();
    check(notices.size() == 1 && notices[0].kind == Achievements::Notice::Kind::Unlocked && notices[0].title == "Cinco" &&
              notices[0].points == 10,
          "logros: logro conseguido al cumplirse");
    ra.poll();
    check(!asked.empty() && asked.back().rfind("r=awardachievement", 0) == 0 && asked.back().find("a=701") != std::string::npos,
          "logros: el logro se envía al servidor");
    check(ra.unlockedCount() == 1, "logros: cuenta como conseguido");

    // Savestates keep the progress; an empty one starts over.
    const std::vector<uint8_t> progress = ra.saveProgress();
    check(!progress.empty(), "logros: el progreso cabe en el estado");
    ra.unloadGame();
    check(!ra.gameLoaded(), "logros: juego cerrado");
}


// A cartridge with Nintendo's sound driver as far as its songs go: the driver's code that
// finds its song table (or not, with `signature` false), and in the table a song that loops
// on two tracks (a sample, the Game Boy's square and a drum kit), a sound effect, the song
// again and an empty entry. The logo's first bytes and 0x96 at 0xB2 make it an Advance one.
std::vector<uint8_t> m4aTestRom(bool signature) {
    std::vector<uint8_t> rom(0x2000, 0);
    const uint8_t logo[] = {0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21};
    std::copy(std::begin(logo), std::end(logo), rom.begin() + 4);
    rom[0xB2] = 0x96;
    auto put32 = [&rom](uint32_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) rom[at + static_cast<uint32_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
    };
    auto put = [&rom](uint32_t at, std::initializer_list<uint8_t> bytes) {
        for (uint8_t b : bytes) rom[at++] = b;
        return at;
    };
    const uint32_t base = 0x08000000;
    if (signature) {
        put(0x200, {0x00, 0xB5, 0x00, 0x04, 0x07, 0x4A, 0x08, 0x49, 0x40, 0x0B, 0x40, 0x18, 0x83, 0x88, 0x59,
                    0x00, 0xC9, 0x18, 0x89, 0x00, 0x89, 0x18, 0x0A, 0x68, 0x01, 0x68, 0x10, 0x1C, 0x00, 0xF0});
        put32(0x200 + 36, base + 0x1F00);
        put32(0x200 + 40, base + 0x400);
    }
    // The table: the song, the effect, the song again, an empty one.
    const uint32_t song = 0x1200, effect = 0x1280, empty = 0x480;
    put32(0x400, base + song);
    put32(0x408, base + effect);
    rom[0x40C] = 1;
    put32(0x410, base + song);
    put32(0x418, base + empty);
    // The voices: 0 a sample, 1 a square (50 %), 2 a drum kit whose key 36 is the sample.
    const uint32_t group = 0x500, drums = 0xB00, sample = 0x1100;
    put(group, {0x00, 60, 0, 0});
    put32(group + 4, base + sample);
    put(group + 8, {255, 0, 255, 200});
    put(group + 12, {0x02, 60, 0, 0, 2, 0, 0, 0, 0, 0, 15, 2});
    put(group + 24, {0x80, 60, 0, 0});
    put32(group + 28, base + drums);
    put(drums + 36 * 12, {0x00, 72, 0, 0});
    put32(drums + 36 * 12 + 4, base + sample);
    put(drums + 36 * 12 + 8, {255, 250, 0, 100});
    // The sample: a sine, one cycle of 64, looped, at 13379 Hz.
    put(sample, {0, 0, 0, 0x40});
    put32(sample + 4, 13379 * 1024);
    put32(sample + 12, 64);
    for (int i = 0; i < 64; ++i) rom[sample + 16 + static_cast<uint32_t>(i)] = static_cast<uint8_t>(static_cast<int8_t>(std::lround(100 * std::sin(i * 2 * M_PI / 64))));
    // The song: 120 BPM; the first track waits 12 ticks and loops 16 notes of 24 ticks,
    // the second loops 8 of 48, the square and the drum in turn; the first on the left, the
    // second on the right.
    const uint32_t t0 = 0x1300, t1 = 0x1400;
    put(song, {2, 0, 0, 0});
    put32(song + 4, base + group);
    put32(song + 8, base + t0);
    put32(song + 12, base + t1);
    uint32_t at = put(t0, {0xBC, 0, 0xBB, 60, 0xBD, 0, 0xBE, 100, 0xBF, 0, 0x8C});
    const uint32_t loop0 = at;
    for (int n = 0; n < 16; ++n) at = put(at, {0xE7, static_cast<uint8_t>(60 + n % 8), 100, 0x98});
    at = put(at, {0xB2});
    put32(at, base + loop0);
    at = put(t1, {0xBE, 90, 0xBF, 127});
    const uint32_t loop1 = at;
    for (int n = 0; n < 4; ++n) at = put(at, {0xBD, 1, 0xEF, 48, 80, 0xA0, 0xBD, 2, 0xEF, 36, 127, 0xA0});
    at = put(at, {0xB2});
    put32(at, base + loop1);
    // The effect: one note.
    put(effect, {1, 0, 0, 0});
    put32(effect + 4, base + group);
    put32(effect + 8, base + 0x1290);
    put(0x1290, {0xBD, 0, 0xE7, 60, 127, 0x98, 0xB1});
    return rom;
}

void testM4a() {
    for (bool signature : {true, false}) {
        const std::vector<uint8_t> rom = m4aTestRom(signature);
        uint32_t table = 0;
        int count = 0;
        check(m4a::findSongTable(rom, &table, &count) && table == 0x08000400 && count == 4,
              signature ? "m4a: la tabla de canciones, por el código del programa de sonido"
                        : "m4a: la tabla de canciones, sin el código, por su forma");
    }
    {
        // The header's second byte (its blocks) is not always 0: Metroid Fusion numbers its
        // songs there.
        std::vector<uint8_t> blocks = m4aTestRom(false);
        blocks[0x1201] = 9;
        uint32_t table = 0;
        int count = 0;
        check(m4a::findSongTable(blocks, &table, &count) && table == 0x08000400 && count == 4,
              "m4a: la tabla, también con canciones cuyo segundo byte no es 0");
    }
    const std::vector<uint8_t> rom = m4aTestRom(true);
    std::vector<m4a::Song> songs;
    std::string error;
    check(m4a::findSongs(rom, &songs, &error) && songs.size() == 1 && songs[0].number == 0 && songs[0].tracks == 2,
          "m4a: la canción, una vez, sin el efecto de sonido");
    if (songs.size() != 1) return;
    const m4a::Song& s = songs[0];
    // 120 BPM, 0.8 ticks a frame: 12 ticks of start and a loop of 384.
    const double frameHz = 16777216.0 / 280896.0;
    check(std::fabs(s.loopStart - 12 / 0.8 / frameHz) < 0.03 && std::fabs(s.loopSeconds - 384 / 0.8 / frameHz) < 0.03,
          "m4a: dónde empieza su bucle y lo que dura");
    const std::vector<uint8_t> mid = m4a::songMidi(rom, s, 0, "prueba");
    const std::string text(mid.begin(), mid.end());
    check(text.compare(0, 4, "MThd") == 0 && mid[10] == 0 && mid[11] == 3 && mid[13] == 24 &&
              text.find("loopStart") != std::string::npos && text.find("loopEnd") != std::string::npos,
          "m4a: el MIDI, con una pista por cada una, el tempo y el bucle marcado");
    size_t notes = 0;
    for (size_t i = 0; i + 2 < mid.size(); ++i)
        if ((mid[i] & 0xF0) == 0x90 && mid[i + 2] > 0 && mid[i + 1] < 128 && mid[i + 2] < 128) ++notes;
    check(notes >= 24, "m4a: el MIDI tiene las notas de su vuelta");
    const std::vector<uint8_t> font = m4a::soundFont(rom, songs, "prueba");
    const std::string sf(font.begin(), font.end());
    check(sf.compare(0, 4, "RIFF") == 0 && sf.compare(8, 4, "sfbk") == 0 && sf.find(std::string("0:0\0", 4)) != std::string::npos &&
              sf.find(std::string("0:1\0", 4)) != std::string::npos && sf.find(std::string("0:2\0", 4)) != std::string::npos &&
              sf.find(std::string("0:3\0", 4)) == std::string::npos,
          "m4a: el SoundFont, con los tres instrumentos que se tocan");
    std::vector<int16_t> pcm, again;
    m4a::Render how;
    const bool rendered = m4a::renderSong(rom, s, how, &pcm) && m4a::renderSong(rom, s, how, &again);
    const double seconds = static_cast<double>(pcm.size()) / 2 / how.rate;
    int peak = 0;
    for (int16_t v : pcm) peak = std::max(peak, std::abs(static_cast<int>(v)));
    check(rendered && pcm == again && std::fabs(seconds - (s.loopStart + 2 * s.loopSeconds + how.fadeSeconds)) < 0.05 &&
              peak > 28000 && peak < 30000,
          "m4a: la canción suena, su bucle dos veces y el final apagándose, al nivel justo");
    // The sine at key 60 is 13379 / 64 Hz: its first note, on the left, by its zero crossings.
    const size_t from = static_cast<size_t>(s.loopStart * how.rate) + 2000, len = 8000;
    int crossings = 0;
    for (size_t i = from + 1; i < from + len; ++i)
        if ((pcm[2 * (i - 1)] < 0) != (pcm[2 * i] < 0)) ++crossings;
    const double hz = crossings / 2.0 / (static_cast<double>(len) / how.rate);
    check(std::fabs(hz - 13379.0 / 64) < 12, "m4a: la nota suena a su altura");
    std::atomic<bool> cancel{true};
    check(!m4a::renderSong(rom, s, how, &pcm, &cancel), "m4a: se puede parar");
}

}  // namespace

void testGameBoy() {
    check(emulated(ConsoleSystem::GameBoy) && emulated(ConsoleSystem::GameBoyColor), "game boy: emulated");
    auto gb = std::make_unique<GameBoy>();
    std::string error;
    check(gb->loadRomData(gameBoyProgram(), &error) && gb->system() == ConsoleSystem::GameBoy &&
              gb->title() == "PLUMNIN TEST" && !gb->hasSaveData() && gb->ports() == 1,
          "game boy: a cartridge with only ROM");
    std::vector<uint8_t> unknown = gameBoyProgram(0xFC);
    check(!GameBoy().loadRomData(unknown, &error) && error.find("FC") != std::string::npos,
          "game boy: a cartridge chip it does not emulate is refused");
    for (int i = 0; i < 10; ++i) gb->runFrame();
    check(gb->peek(0xFE00) == 0x50 && gb->peek(0xFE01) == 0x50, "game boy: the program put its sprite in OAM");
    PadState right;
    right.right = true;
    gb->setPad(0, right);
    for (int i = 0; i < 20; ++i) gb->runFrame();
    const int x = gb->peek(0xFE01), y = gb->peek(0xFE00);
    check(x >= 0x50 + 19 && x <= 0x50 + 21 && y == 0x50, "game boy: the cross moves the sprite");
    gb->setPad(0, PadState{});
    gb->runFrame();
    const VideoFrame& f = gb->frame();
    const int sx = gb->peek(0xFE01) - 8 + 3, sy = gb->peek(0xFE00) - 16 + 3;
    check(f.width == 160 && f.height == 144 && f.pixel(sx, sy) == 0xFF081820u &&
              f.info[static_cast<size_t>(sy) * VideoFrame::kMaxWidth + sx].layer == Layer::Sprite,
          "game boy: the sprite is drawn darkest, on the sprite layer");
    int back = 0, clear = 0;
    for (int i = 0; i < 160; ++i) {
        const size_t at = static_cast<size_t>(10) * VideoFrame::kMaxWidth + i;
        if (f.planeB[at] >> 24) ++back;
        else ++clear;
    }
    check(back == 80 && clear == 80 && f.lines[10].displayEnabled, "game boy: the checkerboard is on the back plane, colour 0 clear");
    const int16_t scroll = f.lines[10].hscrollB;
    gb->runFrame();
    check(gb->frame().lines[10].hscrollB == scroll - 1, "game boy: the scroll goes into the frame");

    gb->audio().clearSamples();
    gb->setSampleRate(48000);
    PadState a;
    a.a = true;
    gb->setPad(0, a);
    for (int i = 0; i < 5; ++i) gb->runFrame();
    const std::vector<int16_t>& samples = gb->audio().samples();
    int loud = 0;
    for (int16_t v : samples) loud = std::max(loud, std::abs(static_cast<int>(v)));
    check(samples.size() > 7900 && samples.size() < 8200 && loud > 1000, "game boy: A beeps, at the asked rate");
    gb->setPad(0, PadState{});

    // A state brings back the same frames and sound.
    std::vector<uint8_t> state;
    check(gb->saveState(state), "game boy: savestate");
    auto runSome = [&](GameBoy& g) {
        uint32_t h = 2166136261u;
        PadState p;
        for (int i = 0; i < 40; ++i) {
            p.left = i < 10;
            p.down = i > 20;
            p.a = i % 7 == 0;
            g.setPad(0, p);
            g.audio().clearSamples();
            g.runFrame();
            for (int yy = 0; yy < 144; ++yy)
                for (int xx = 0; xx < 160; ++xx) h = (h ^ g.frame().pixel(xx, yy)) * 16777619u;
            for (int16_t v : g.audio().samples()) h = (h ^ static_cast<uint16_t>(v)) * 16777619u;
        }
        return h;
    };
    const uint32_t first = runSome(*gb);
    check(gb->loadState(state, &error) && runSome(*gb) == first, "game boy: a savestate replays the same frames and sound");
    GameBoy other;
    other.loadRomData(gameBoyProgram(), &error);
    other.setSampleRate(48000);
    check(other.loadState(state, &error) && runSome(other) == first, "game boy: and in another console");

    // Cheats: a Game Genie code patches what the ROM answers, a GameShark one RAM.
    CheatPatch p;
    const CheatDecoder decode = cheatDecoderFor(ConsoleSystem::GameBoy);
    check(decode && decode("00A-17B-C49", &p, &error) && p.address == 0x4A17 && p.value == 0 && p.compare == 0xC8 && !p.ram,
          "game boy: a Game Genie code");
    check(decode("01AAC0C0", &p, &error) && p.ram && p.address == 0xC0C0 && p.value == 0xAA, "game boy: a GameShark code");
    check(!decode("12345", &p, &error) && !decode("01AAC0CG", &p, &error), "game boy: wrong codes");
    std::vector<CheatPatch> patches;
    check(decodeCheatCodes("121-51F+01AAC0C0", decode, &patches, &error) && patches.size() == 2, "game boy: two codes");
    gb->setCheats(patches);
    gb->runFrame();
    check(gb->peek(0x0151) == 0x12 && gb->peek(0xC0C0) == 0xAA, "game boy: the cheats are on");
    gb->setCheats({});
    check(gb->peek(0x0151) == 0x31, "game boy: and off");

    check(gb->achievementsConsole() == 4 && !gb->memoryMap().empty() && gb->memoryMap()[0].address == 0,
          "game boy: the achievements' memory map");

    // A battery-backed MBC3 with its clock: the save is the RAM and 48 bytes of clock.
    GameBoy mbc3;
    check(mbc3.loadRomData(gameBoyProgram(0x10, 0x03), &error) && mbc3.hasSaveData(), "game boy: an MBC3 with battery");
    std::vector<uint8_t> save = mbc3.saveData();
    check(save.size() == 0x8000 + 48, "game boy: its save carries the clock");
    save[5] = 0x42;
    mbc3.loadSaveData(save);
    check(mbc3.saveData()[5] == 0x42, "game boy: the save loads back");

    auto color = createConsole(ConsoleSystem::GameBoyColor);
    std::vector<uint8_t> cgb = gameBoyProgram();
    cgb[0x143] = 0x80;
    check(color && color->loadRomData(cgb, &error) && color->system() == ConsoleSystem::GameBoyColor &&
              color->achievementsConsole() == 6,
          "game boy: a game for the Color runs on a Color");
    for (int i = 0; i < 10; ++i) color->runFrame();
    check(color->frame().pixel(0, 0) == 0xFFFFFFFFu, "game boy: the Color's palettes start white");
}


// The Super Game Boy's packets, a pulse of the joypad register for each bit, as a game sends them.
void sgbSend(gb::Sgb& sgb, const std::vector<uint8_t>& packets) {
    sgb.write(0x00);
    sgb.write(0x30);
    for (size_t i = 0; i < packets.size(); ++i) {
        for (int bit = 0; bit < 8; ++bit) {
            sgb.write((packets[i] >> bit) & 1 ? 0x10 : 0x20);
            sgb.write(0x30);
        }
        if (i % 16 == 15) {  // the stop bit; the next packet starts with a reset pulse
            sgb.write(0x20);
            sgb.write(0x30);
            if (i + 1 < packets.size()) {
                sgb.write(0x00);
                sgb.write(0x30);
            }
        }
    }
}

// What the game draws to send `data` (4096 bytes): 256 tiles of 2 bits a pixel on the 160x144 screen.
std::vector<uint8_t> sgbScreenOf(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> shades(160 * 144, 0);
    for (int t = 0; t < 256; ++t)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const uint8_t lo = data[static_cast<size_t>(t * 16 + y * 2)], hi = data[static_cast<size_t>(t * 16 + y * 2 + 1)];
                shades[static_cast<size_t>((t / 20 * 8 + y) * 160 + t % 20 * 8 + x)] =
                    static_cast<uint8_t>(((lo >> (7 - x)) & 1) | ((hi >> (7 - x)) & 1) << 1);
            }
    return shades;
}

void testGameBoyModels() {
    using gb::Model;
    std::string error;
    // Each model's boot leaves its own A, and its own screen: the original's greens, the Pocket's
    // greys, the Light's backlight, the Color's palettes for an old game.
    auto run = [&](Model model, int palette, std::vector<uint8_t> rom = gameBoyProgram()) {
        GameBoy::setNextModel(model);
        auto g = std::make_unique<GameBoy>();
        g->loadRomData(rom, &error);
        g->setPalette(palette, gb::kDefaultCustom);
        for (int i = 0; i < 12; ++i) g->runFrame();
        GameBoy::setNextModel(Model::Auto);
        return g;
    };
    auto dmg = run(Model::Dmg, gb::PaletteAuto);
    check(dmg->model() == Model::Dmg && dmg->system() == ConsoleSystem::GameBoy && dmg->frame().width == 160, "game boy models: the original");
    GameBoy::setNextModel(Model::Pocket);
    GameBoy pocketBoot;
    pocketBoot.loadRomData(gameBoyProgram(), &error);
    GameBoy::setNextModel(Model::Dmg);
    GameBoy dmgBoot;
    dmgBoot.loadRomData(gameBoyProgram(), &error);
    GameBoy::setNextModel(Model::Color);
    GameBoy colorBoot;
    colorBoot.loadRomData(gameBoyProgram(), &error);
    GameBoy::setNextModel(Model::Auto);
    check((pocketBoot.registers()[0] >> 8) == 0xFF && (dmgBoot.registers()[0] >> 8) == 0x01 &&
              (colorBoot.registers()[0] >> 8) == 0x11,
          "game boy models: A after the boot, per model (Pocket 0xFF, original 1, Color 0x11)");

    auto sprite = [](const GameBoy& g) {
        const int sx = g.peek(0xFE01) - 8 + 3, sy = g.peek(0xFE00) - 16 + 3;
        return g.frame().pixel(sx, sy);
    };
    check(sprite(*dmg) == 0xFF0F380Fu, "game boy models: the original's screen is green");
    check(sprite(*run(Model::Pocket, gb::PaletteAuto)) == 0xFF1F1F1Fu, "game boy models: the Pocket's is grey");
    check(sprite(*run(Model::Light, gb::PaletteAuto)) == 0xFF123A3Au, "game boy models: the Light's has its backlight");
    check(sprite(*run(Model::Dmg, gb::PaletteGrey)) == 0xFF000000u && sprite(*run(Model::Auto, gb::PaletteAuto)) == 0xFF081820u,
          "game boy models: a palette of its own, and Auto leaves what it was");
    const uint32_t custom = sprite(*run(Model::Dmg, gb::PaletteCustom));
    check(custom == gb::kDefaultCustom[3], "game boy models: the player's own colours");

    // The Color colours an old game by its title, as its boot ROM does.
    std::vector<uint8_t> tetris = gameBoyProgram();
    const char title[] = "TETRIS";
    std::fill(tetris.begin() + 0x134, tetris.begin() + 0x144, 0);
    std::copy(title, title + 6, tetris.begin() + 0x134);
    tetris[0x14B] = 0x01;  // Nintendo
    const gb::Look known = gb::colorBootLook(&tetris[0x100], 0);
    check(known.bg[1] == gb::rgb15(0x03FF) && known.obj0[2] == gb::rgb15(0x001F) && known.obj1[1] == gb::rgb15(0x03FF),
          "game boy models: the Color's boot ROM picks Tetris' palettes by its title");
    const std::vector<uint8_t> plain = gameBoyProgram();
    const gb::Look unknown = gb::colorBootLook(&plain[0x100], 0);
    check(unknown.bg[1] == gb::rgb15(0x1BEF) && unknown.obj0[1] == gb::rgb15(0x421F),
          "game boy models: the Color's default is green and blue with red sprites");
    check(gb::colorBootLook(&tetris[0x100], 2).bg[1] == gb::rgb15(0x7E8C), "game boy models: a pad direction held picks another palette");
    auto onColor = run(Model::Color, gb::PaletteAuto);
    check(onColor->model() == Model::Color && onColor->system() == ConsoleSystem::GameBoy, "game boy models: an old game on the Color");

    // A game only the Color can run takes the Color whatever is asked.
    GameBoy::setNextModel(Model::Dmg);
    GameBoy forced;
    std::vector<uint8_t> only = gameBoyProgram();
    only[0x143] = 0xC0;
    forced.loadRomData(only, &error);
    GameBoy::setNextModel(Model::Auto);
    check(forced.model() == Model::Color && forced.system() == ConsoleSystem::GameBoyColor && !forced.loadNotice().empty(),
          "game boy models: a Color-only game is taken to the Color, and says so");

    // The names for plumemu.ini.
    Model m = Model::Auto;
    check(gb::modelFromIni("sgb2", &m) && m == Model::Sgb2 && !gb::modelFromIni("gameboy3", &m) &&
              gb::paletteFromIni(gb::paletteIni(gb::PaletteSgb0 + 13)) == gb::PaletteSgb0 + 13 &&
              std::string(gb::paletteIni(gb::PaletteSgb0 + 13)) == "sgb-2f" && gb::paletteFromIni("custom") == gb::PaletteCustom,
          "game boy models: the models' and palettes' names");
}

void testSuperGameBoy() {
    using gb::Model;
    std::string error;
    // The packets: PAL01 gives the first two palettes their colours.
    gb::Sgb sgb;
    const std::vector<uint8_t> header = gameBoyProgram();
    sgb.reset(false, &header[0x100]);
    check(sgb.colour(0, 0, 0) == gb::rgb15(0x67BF) && sgb.colour(0, 0, 3) == gb::rgb15(0x2866),
          "super game boy: a game without palettes gets 1-A");
    std::vector<uint8_t> pal01(16, 0);
    pal01[0] = 0x01;
    const uint16_t c[7] = {0x7C00, 0x001F, 0x03E0, 0x7FFF, 0x1111, 0x2222, 0x3333};
    for (int i = 0; i < 7; ++i) {
        pal01[1 + i * 2] = static_cast<uint8_t>(c[i]);
        pal01[2 + i * 2] = static_cast<uint8_t>(c[i] >> 8);
    }
    sgbSend(sgb, pal01);
    check(sgb.colour(0, 0, 0) == 0xFF0000FFu && sgb.colour(0, 0, 1) == 0xFFFF0000u && sgb.colour(0, 0, 2) == 0xFF00FF00u &&
              sgb.colour(0, 0, 3) == 0xFFFFFFFFu,
          "super game boy: PAL01 sets the first palette (colour 0 shared)");
    // The attributes: ATTR_DIV splits the screen at column 10; the left has palette 1 (left from PAL01).
    std::vector<uint8_t> div(16, 0);
    div[0] = 0x31;
    div[1] = 0x27;  // high 3, low 1, the line itself 2, vertical
    div[2] = 10;
    sgbSend(sgb, div);
    check(sgb.colour(0, 0, 1) == gb::rgb15(0x1111) && sgb.colour(8 * 10, 0, 1) == gb::rgb15(0x265B) &&
              sgb.colour(8 * 11, 0, 0) == 0xFF0000FFu,
          "super game boy: ATTR_DIV picks the palette of each 8x8 of the screen");
    // Data drawn on the screen: PAL_TRN reads the 512 palettes three frames after the command.
    std::vector<uint8_t> data(4096, 0);
    const uint16_t mine[4] = {0x0001, 0x0002, 0x0003, 0x7FFF};
    for (int i = 0; i < 4; ++i) {
        data[8 + i * 2] = static_cast<uint8_t>(mine[i]);
        data[9 + i * 2] = static_cast<uint8_t>(mine[i] >> 8);
    }
    std::vector<uint8_t> trn(16, 0);
    trn[0] = 0x59;
    sgbSend(sgb, trn);
    const std::vector<uint8_t> screen = sgbScreenOf(data);
    for (int i = 0; i < 3; ++i) sgb.endFrame(screen.data());
    std::vector<uint8_t> set(16, 0);
    set[0] = 0x51;
    set[1] = set[3] = set[5] = set[7] = 1;  // the four from the game's palette 1
    sgbSend(sgb, set);
    check(sgb.colour(8 * 11, 0, 3) == gb::rgb15(0x7FFF) && sgb.colour(8 * 11, 0, 2) == gb::rgb15(0x0003) &&
              sgb.colour(8 * 11, 0, 0) == gb::rgb15(0x0001),
          "super game boy: PAL_TRN and PAL_SET bring the game's own palette");
    // MLT_REQ: two players; the pad's number is read with both lines high.
    std::vector<uint8_t> mlt(16, 0);
    mlt[0] = 0x89;
    mlt[1] = 1;
    sgbSend(sgb, mlt);
    check(sgb.multiplayer() && sgb.playerId() == 0xF, "super game boy: MLT_REQ asks for two players");
    // A palette chosen by hand wins over the game's.
    sgb.setForced(true, {0xFF111111, 0xFF222222, 0xFF333333, 0xFF444444});
    sgbSend(sgb, pal01);
    check(sgb.colour(0, 0, 2) == 0xFF333333u, "super game boy: a palette chosen by hand is kept");

    // On a console: the picture is 256x224 with the game in the middle and a border around it, and a
    // state keeps its colours.
    GameBoy::setNextModel(Model::Sgb);
    GameBoy g;
    check(g.loadRomData(gameBoyProgram(), &error), "super game boy: loads a game");
    GameBoy::setNextModel(Model::Auto);
    check((g.registers()[0] >> 8) == 0x01 && g.model() == Model::Sgb, "super game boy: its boot leaves A at 1");
    for (int i = 0; i < 12; ++i) g.runFrame();
    const VideoFrame& f = g.frame();
    check(f.width == 256 && f.height == 224 && f.pixel(1, 1) != 0 && f.pixel(0, 0) != f.pixel(60, 60),
          "super game boy: the picture is 256x224 with a border");
    const int sx = g.peek(0xFE01) - 8 + 3 + gb::Sgb::kGameX, sy = g.peek(0xFE00) - 16 + 3 + gb::Sgb::kGameY;
    check(f.pixel(sx, sy) == gb::rgb15(0x2866), "super game boy: the game's darkest shade is the palette's 4th colour");
    check(f.lines[gb::Sgb::kGameY + 10].displayEnabled && !f.lines[5].displayEnabled, "super game boy: the game's lines are in the game's place");
    std::vector<uint8_t> state;
    check(g.saveState(state) && g.loadState(state, &error), "super game boy: a savestate");
    g.setPalette(gb::PaletteSgb0 + 9, gb::kDefaultCustom);
    g.runFrame();
    check(g.frame().pixel(sx, sy) == gb::sgbBuiltIn(9)[3], "super game boy: a built-in palette chosen by hand");
    // The Game Boy afterwards is 160x144 again.
    GameBoy g2;
    g2.loadRomData(gameBoyProgram(), &error);
    check(g2.frame().width == 160 && g2.frame().height == 144 && !g2.onSuperGameBoy(), "super game boy: a plain Game Boy has no border");
}

void testNes() {
    check(emulated(ConsoleSystem::Nes), "nes: emulated");
    auto nes = std::make_unique<Nes>();
    std::string error;
    check(nes->loadRomData(nesProgram(), &error) && nes->system() == ConsoleSystem::Nes && !nes->hasSaveData() &&
              nes->ports() == 2 && nes->effectiveRegion() == Region::UsaNtsc,
          "nes: an NROM cartridge");
    std::vector<uint8_t> unknown = nesProgram();
    unknown[6] = 0x30;  // mapper 19, the Namco 163
    unknown[7] = 0x10;
    check(!Nes().loadRomData(unknown, &error) && error.find("19") != std::string::npos,
          "nes: a mapper it does not emulate is refused");
    {
        // A VRC7 (mapper 85) playing a note with its FM sound: instrument 1 at full
        // volume, F-number 0x1AC, block 4 (about 650 Hz).
        std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 2, 1, 0x50, 0x50, 0, 0, 0, 0, 0, 0, 0, 0};
        std::vector<uint8_t> prg(0x8000, 0xFF);
        std::vector<uint8_t> code = {0x78, 0xA2, 0xFF, 0x9A, 0xA9, 0x00, 0x8D, 0x00, 0xE0};
        for (auto [reg, value] : {std::pair<int, int>{0x30, 0x10}, {0x10, 0xAC}, {0x20, 0x19}}) {
            const std::vector<uint8_t> w = {0xA9, static_cast<uint8_t>(reg), 0x8D, 0x10, 0x90, 0xEA, 0xEA, 0xEA,
                                            0xA9, static_cast<uint8_t>(value), 0x8D, 0x30, 0x90, 0xEA, 0xEA, 0xEA};
            code.insert(code.end(), w.begin(), w.end());
        }
        const uint16_t loop = static_cast<uint16_t>(0xE000 + code.size());
        code.insert(code.end(), {0x4C, static_cast<uint8_t>(loop & 0xFF), static_cast<uint8_t>(loop >> 8)});
        std::copy(code.begin(), code.end(), prg.begin() + 0x6000);
        for (size_t i = 0x7FFA; i < 0x8000; i += 2) prg[i] = 0x00, prg[i + 1] = 0xE0;
        rom.insert(rom.end(), prg.begin(), prg.end());
        rom.resize(rom.size() + 0x2000, 0);
        Nes vrc7;
        check(vrc7.loadRomData(rom, &error), "nes: a VRC7 cartridge");
        for (int i = 0; i < 30; ++i) vrc7.runFrame();
        vrc7.audio().clearSamples();
        vrc7.runFrame();
        const auto& s = vrc7.audio().samples();
        const auto [lo, hi] = std::minmax_element(s.begin(), s.end());
        check(!s.empty() && *hi - *lo > 2000, "nes: the VRC7's FM sound plays");
    }
    check(!Nes().loadRomData({'N', 'E', 'S', 0x1A, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, &error),
          "nes: a cut ROM is refused");
    for (int i = 0; i < 10; ++i) nes->runFrame();
    check(nes->peek(0x0200) == 0x50 && nes->peek(0x0203) == 0x50, "nes: the program put its sprite in OAM");
    PadState right;
    right.right = true;
    nes->setPad(0, right);
    for (int i = 0; i < 20; ++i) nes->runFrame();
    const int x = nes->peek(0x0203);
    check(x >= 0x50 + 19 && x <= 0x50 + 21, "nes: the cross moves the sprite");
    nes->setPad(0, PadState{});
    nes->runFrame();
    nes->runFrame();
    const VideoFrame& f = nes->frame();
    // The sprite's OAM y is a line above it; the frame leaves out the first 8 lines.
    const int sx = nes->peek(0x0203) + 3, sy = 0x50 + 1 - 8 + 3;
    const size_t at = static_cast<size_t>(sy) * VideoFrame::kMaxWidth + static_cast<size_t>(sx);
    check(f.width == 256 && f.height == 224 && f.pixel(sx, sy) == 0xFFB53120u && f.info[at].layer == Layer::Sprite &&
              f.spriteInfo[at].priority,
          "nes: the sprite is drawn red, on the sprite layer");
    int back = 0, clear = 0;
    for (int i = 0; i < 256; ++i) {
        const size_t p = static_cast<size_t>(100) * VideoFrame::kMaxWidth + static_cast<size_t>(i);
        if (f.planeB[p] >> 24) ++back;
        else ++clear;
    }
    check(back == 128 && clear == 128 && f.lines[100].displayEnabled && f.backdrop[100] == 0xFF000000u,
          "nes: the stripes are on the back plane, colour 0 clear");
    const int16_t scroll = f.lines[100].hscrollB;
    nes->runFrame();
    check(nes->frame().lines[100].hscrollB == scroll - 1, "nes: the scroll goes into the frame");

    nes->audio().clearSamples();
    nes->setSampleRate(48000);
    PadState a;
    a.a = true;
    nes->setPad(0, a);
    for (int i = 0; i < 6; ++i) nes->runFrame();
    const std::vector<int16_t>& samples = nes->audio().samples();
    int loud = 0;
    for (int16_t v : samples) loud = std::max(loud, std::abs(static_cast<int>(v)));
    check(samples.size() > 9400 && samples.size() < 9800 && loud > 1000, "nes: A beeps, at the asked rate");
    nes->setPad(0, PadState{});

    // A state brings back the same frames and sound.
    std::vector<uint8_t> state;
    check(nes->saveState(state), "nes: savestate");
    auto runSome = [&](Nes& n) {
        uint32_t h = 2166136261u;
        PadState p;
        for (int i = 0; i < 40; ++i) {
            p.left = i < 10;
            p.right = i > 20;
            p.a = i % 7 == 0;
            n.setPad(0, p);
            n.audio().clearSamples();
            n.runFrame();
            for (int yy = 0; yy < 224; ++yy)
                for (int xx = 0; xx < 256; ++xx) h = (h ^ n.frame().pixel(xx, yy)) * 16777619u;
            for (int16_t v : n.audio().samples()) h = (h ^ static_cast<uint16_t>(v)) * 16777619u;
        }
        return h;
    };
    const uint32_t first = runSome(*nes);
    check(nes->loadState(state, &error) && runSome(*nes) == first, "nes: a savestate replays the same frames and sound");
    Nes other;
    other.loadRomData(nesProgram(), &error);
    other.setSampleRate(48000);
    check(other.loadState(state, &error) && runSome(other) == first, "nes: and in another console");

    // Cheats: a Game Genie code patches what the ROM answers, a Pro Action Replay one RAM.
    CheatPatch p;
    const CheatDecoder decode = cheatDecoderFor(ConsoleSystem::Nes);
    check(decode && decode("GOSSIP", &p, &error) && p.address == 0xD1DD && p.value == 0x14 && p.compare < 0 && !p.ram,
          "nes: a 6-letter Game Genie code");
    check(decode("ZEXPYGLA", &p, &error) && p.address == 0x94A7 && p.value == 0x02 && p.compare == 0x03,
          "nes: an 8-letter Game Genie code");
    check(decode("0075:09", &p, &error) && p.ram && p.address == 0x75 && p.value == 9, "nes: a Pro Action Replay code");
    check(!decode("GOSSI", &p, &error) && !decode("2002:00", &p, &error) && !decode("12345G", &p, &error),
          "nes: wrong codes");
    std::vector<CheatPatch> patches;
    check(decodeCheatCodes("AAAAAA+0300:2A", decode, &patches, &error) && patches.size() == 2, "nes: two codes");
    nes->setCheats(patches);
    nes->runFrame();
    check(nes->peek(0x0300) == 0x2A, "nes: the RAM cheat is on");
    nes->setCheats({});

    check(nes->achievementsConsole() == 7 && nes->memoryMap().size() >= 4 && nes->memoryMap()[0].address == 0 &&
              nes->memoryMap()[0].size == 0x800,
          "nes: the achievements' memory map");

    // A battery-backed cartridge: the save is its PRG RAM.
    Nes saved;
    check(saved.loadRomData(nesProgram(true), &error) && saved.hasSaveData() && saved.saveData().size() == 0x2000,
          "nes: a cartridge with battery");
    std::vector<uint8_t> save = saved.saveData();
    save[5] = 0x42;
    saved.loadSaveData(save);
    check(saved.saveData()[5] == 0x42 && saved.peek(0x6005) == 0x42, "nes: the save loads back at 6000");

    // PAL: the header's flag, or the region chosen.
    std::vector<uint8_t> palRom = nesProgram();
    palRom[9] = 1;
    Nes pal;
    check(pal.loadRomData(palRom, &error) && pal.effectiveRegion() == Region::EuropePal && pal.refreshRate() < 51,
          "nes: a PAL cartridge runs at 50 Hz");
    nes->setRegion(Region::EuropePal);
    check(nes->effectiveRegion() == Region::EuropePal && nes->refreshRate() < 51, "nes: the region can be chosen");
    for (int i = 0; i < 5; ++i) nes->runFrame();
    check(nes->peek(0x0200) == 0x50, "nes: and the game runs again on it");
}

// The Zapper sees the light of the bright pixels it points at, for some lines after the
// beam goes by; off the screen it sees none. Its trigger is D4.
void testZapper() {
    auto nes = std::make_unique<Nes>();
    std::string error;
    check(nes->loadRomData(nesProgram(false, true), &error), "zapper: the program");
    nes->setPadType(1, PadType::Zapper);
    auto lightReads = [&](int x, int y, bool trigger) {
        GunState g;
        g.x = x;
        g.y = y;
        g.trigger = trigger;
        nes->setGun(1, g);
        nes->runFrame();  // aimed from the next frame on
        nes->poke(0x11, 0);
        nes->poke(0x12, 0);
        for (int i = 0; i < 10; ++i) nes->runFrame();
        return std::make_pair(static_cast<int>(nes->peek(0x11)), static_cast<int>(nes->peek(0x12)));
    };
    for (int i = 0; i < 5; ++i) nes->runFrame();
    // Aimed at the middle of a run of white pixels (they scroll a pixel a frame).
    int whiteX = -1, run = 0;
    for (int x = 0; x < 256 && whiteX < 0; ++x) {
        run = (nes->frame().pixel(x, 100) & 0xFFFFFF) == 0xFFFEFF ? run + 1 : 0;
        if (run == 6) whiteX = x - 3;
    }
    check(whiteX >= 0, "zapper: the program draws white");
    const auto on = lightReads(whiteX, 100, false);
    const auto off = lightReads(-1, -1, true);
    check(on.first == 1 && on.second == 0, "zapper: sees the white stripes it points at");
    check(off.first == 0 && off.second == 1, "zapper: no light off the screen, and the trigger");
    nes->setPadType(1, PadType::Pad);
    const auto pad = lightReads(100, 100, true);
    check(pad.second == 0, "zapper: a pad in the port has no trigger");
}

// The Zapper in netplay: the guest holds it, aimed at the white stripes with the trigger
// pulled on a few frames; both consoles see the light and the trigger, and the same frames.
void testNetplayZapper() {
    NetplaySession::Config config;
    SimLink link;
    SimEnd hostEnd(link, true), guestEnd(link, false);
    NetplaySession host(hostEnd, NetplaySession::Role::Host, config);
    NetplaySession guest(guestEnd, NetplaySession::Role::Guest, config);
    std::string error;
    auto a = std::make_unique<Nes>(), b = std::make_unique<Nes>();
    check(a->loadRomData(nesProgram(false, true), &error) && b->loadRomData(nesProgram(false, true), &error),
          "netplay zapper: the program");
    a->setPadType(1, PadType::Zapper);  // the host's pad types win
    auto guns = [](ConsoleBase& c, const PadState&, const PadState& two) {
        GunState g;
        g.x = two.aimX;
        g.y = two.aimY;
        g.trigger = two.a;
        static_cast<Nes&>(c).setGun(1, g);
    };
    host.onPads = guns;
    guest.onPads = guns;
    constexpr uint32_t kFrames = 120;
    std::vector<uint32_t> hashA(kFrames), hashB(kFrames);
    host.onFrame = [&](uint32_t f, ConsoleBase& c) { if (f < kFrames) hashA[f] = frameHash(c.frame()); };
    guest.onFrame = [&](uint32_t f, ConsoleBase& c) { if (f < kFrames) hashB[f] = frameHash(c.frame()); };
    auto aimed = [](uint32_t f) {
        PadState p;
        // Across row 100, a pixel further each frame: some of them are white.
        p.aimX = static_cast<int16_t>((f * 7) % 256);
        p.aimY = 100;
        p.a = f >= 60 && f < 64;
        return p;
    };
    for (int step = 0; step < 20000; ++step) {
        link.now = static_cast<uint32_t>(step);
        host.poll(*a, link.now);
        guest.poll(*b, link.now);
        if (step % 16 == 0 && host.frame() < kFrames) host.advance(*a, PadState{});
        if (step % 17 == 3 && guest.frame() < kFrames) guest.advance(*b, aimed(guest.frame()));
        if (host.frame() >= kFrames) host.catchUp(*a);
        if (guest.frame() >= kFrames) guest.catchUp(*b);
        if (host.confirmedFrames() >= kFrames && guest.confirmedFrames() >= kFrames) break;
    }
    check(host.confirmedFrames() >= kFrames && guest.confirmedFrames() >= kFrames, "netplay zapper: both play to the end");
    check(hashA == hashB && host.desyncFrame() < 0, "netplay zapper: the two consoles see the same");
    check(a->peek(0x11) == 1 && b->peek(0x11) == 1, "netplay zapper: both see the light the guest aims at");
    check(a->peek(0x12) == 1 && b->peek(0x12) == 1, "netplay zapper: both see the guest's trigger");
}

// A program that reads the Super Scope in the second port: the I/O port's bit 7 high so
// that it latches the counters, and in the NMI the second pad's bits ($20-$21), 213F
// ($26), the latched H ($22-$23) and V ($24-$25), and how many reads had Fire ($27).
std::vector<uint8_t> superScopeProgram() {
    std::vector<uint8_t> rom = snesProgram();
    std::vector<uint8_t> c;
    auto emit = [&](std::initializer_list<int> bytes) {
        for (int b : bytes) c.push_back(static_cast<uint8_t>(b));
    };
    auto abs = [&](int op, uint16_t a) { emit({op, a & 0xFF, a >> 8}); };
    emit({0x78, 0x18, 0xFB, 0xE2, 0x30});  // sei clc xce sep #$30
    emit({0xA9, 0x0F});
    abs(0x8D, 0x2100);
    emit({0xA9, 0x80});
    abs(0x8D, 0x4201);
    emit({0xA9, 0x81});
    abs(0x8D, 0x4200);
    const size_t loop = c.size();
    emit({0x80, static_cast<int>(loop) - static_cast<int>(c.size() + 2)});
    const size_t nmi = c.size();
    const size_t wait = c.size();
    abs(0xAD, 0x4212);
    emit({0x29, 0x01});
    emit({0xD0, static_cast<int>(wait) - static_cast<int>(c.size() + 2)});
    abs(0xAD, 0x421A);
    emit({0x85, 0x20});
    abs(0xAD, 0x421B);
    emit({0x85, 0x21});
    emit({0x29, 0x80, 0xF0, 0x02, 0xE6, 0x27});  // and #$80 beq +2 inc $27
    abs(0xAD, 0x213F);
    emit({0x85, 0x26});
    abs(0xAD, 0x213C);
    emit({0x85, 0x22});
    abs(0xAD, 0x213C);
    emit({0x85, 0x23});
    abs(0xAD, 0x213D);
    emit({0x85, 0x24});
    abs(0xAD, 0x213D);
    emit({0x85, 0x25});
    abs(0xAD, 0x4210);
    emit({0x40});
    std::fill(rom.begin(), rom.begin() + 0x7000, uint8_t{0});
    std::copy(c.begin(), c.end(), rom.begin());
    rom[0x7FEA] = static_cast<uint8_t>(0x8000 + nmi);
    rom[0x7FEB] = static_cast<uint8_t>((0x8000 + nmi) >> 8);
    return rom;
}

// The Super Scope latches the PPU's counters where it points, and sends its buttons and
// its ID through the pad read: Fire once per press without Turbo, at each read with it.
void testSuperScope() {
    auto snes = std::make_unique<Snes>();
    std::string error;
    check(snes->loadRomData(superScopeProgram(), &error), "super scope: the program");
    snes->setPadType(1, PadType::SuperScope);
    GunState g;
    g.x = 100;
    g.y = 50;
    snes->setGun(1, g);
    for (int i = 0; i < 5; ++i) snes->runFrame();
    const int h = snes->peek(0x22) | (snes->peek(0x23) & 1) << 8, v = snes->peek(0x24) | (snes->peek(0x25) & 1) << 8;
    check(h == 100 + 22 && v == 51 && (snes->peek(0x26) & 0x40), "super scope: latches the counters where it points");
    check(snes->peek(0x20) == 0xFF && (snes->peek(0x21) & 0xF2) == 0, "super scope: its ID, no button, on the screen");
    snes->pokeWram(0x27, 0);
    g.trigger = true;
    snes->setGun(1, g);
    for (int i = 0; i < 5; ++i) snes->runFrame();
    check(snes->peek(0x27) == 1, "super scope: Fire once per press");
    g.turbo = true;
    snes->setGun(1, g);
    snes->pokeWram(0x27, 0);
    for (int i = 0; i < 5; ++i) snes->runFrame();
    check(snes->peek(0x27) == 5 && (snes->peek(0x21) & 0x20), "super scope: with Turbo, Fire at every read");
    g.x = g.y = -1;
    g.trigger = g.turbo = false;
    snes->setGun(1, g);
    snes->pokeWram(0x26, 0);
    for (int i = 0; i < 3; ++i) snes->runFrame();
    check((snes->peek(0x21) & 0x02) && !(snes->peek(0x26) & 0x40), "super scope: off the screen, no latch");
}

void testSnes() {
    check(emulated(ConsoleSystem::Snes), "snes: emulated");
    auto snes = std::make_unique<Snes>();
    std::string error;
    check(snes->loadRomData(snesProgram(), &error) && snes->system() == ConsoleSystem::Snes && !snes->hasSaveData() &&
              snes->title() == "PLUMNIN TEST" && snes->effectiveRegion() == Region::UsaNtsc && snes->loadNotice().empty(),
          "snes: a LoROM cartridge");
    check(!Snes().loadRomData(std::vector<uint8_t>(0x1000, 0), &error) && !error.empty(), "snes: a cut ROM is refused");
    std::vector<uint8_t> copier(512, 0);
    const std::vector<uint8_t> plain = snesProgram();
    copier.insert(copier.end(), plain.begin(), plain.end());
    check(Snes().loadRomData(copier, &error), "snes: a copier's header is skipped");
    for (int i = 0; i < 10; ++i) snes->runFrame();
    check(snes->peek(0x7E0010) == 0x50 && snes->cpuRegs().e == false, "snes: the program runs in native mode");
    PadState right;
    right.right = true;
    snes->setPad(0, right);
    for (int i = 0; i < 20; ++i) snes->runFrame();
    const int x = snes->peek(0x10);
    check(x >= 0x50 + 19 && x <= 0x50 + 21, "snes: the cross moves the sprite");
    snes->setPad(0, PadState{});
    snes->runFrame();
    snes->runFrame();
    const VideoFrame& f = snes->frame();
    const int sx = snes->peek(0x10) + 3, sy = 0x50 + 3;
    const size_t at = static_cast<size_t>(sy) * VideoFrame::kMaxWidth + static_cast<size_t>(sx);
    check(f.width == 256 && f.height == 224 && f.pixel(sx, sy) == 0xFFFF0000u && f.info[at].layer == Layer::Sprite,
          "snes: the sprite is drawn red, on the sprite layer");
    int front = 0, clear = 0;
    for (int i = 0; i < 256; ++i) {
        const size_t p = static_cast<size_t>(100) * VideoFrame::kMaxWidth + static_cast<size_t>(i);
        if (f.planeA[p] >> 24) ++front;
        else ++clear;
    }
    check(front == 128 && clear == 128 && f.lines[100].displayEnabled && f.backdrop[100] == 0xFF000000u,
          "snes: the stripes are on the front plane, colour 0 clear");
    const int16_t scroll = f.lines[100].hscrollA;
    snes->runFrame();
    check(snes->frame().lines[100].hscrollA == scroll - 1, "snes: the scroll goes into the frame");

    snes->audio().clearSamples();
    snes->setSampleRate(48000);
    for (int i = 0; i < 6; ++i) snes->runFrame();
    const size_t samples = snes->audio().samples().size();
    check(samples > 9300 && samples < 9900, "snes: sound at the asked rate");

    // A state brings back the same frames and sound.
    std::vector<uint8_t> state;
    check(snes->saveState(state), "snes: savestate");
    auto runSome = [&](Snes& n) {
        uint32_t h = 2166136261u;
        PadState p;
        for (int i = 0; i < 40; ++i) {
            p.left = i < 10;
            p.right = i > 20;
            n.setPad(0, p);
            n.audio().clearSamples();
            n.runFrame();
            for (int yy = 0; yy < 224; ++yy)
                for (int xx = 0; xx < 256; ++xx) h = (h ^ n.frame().pixel(xx, yy)) * 16777619u;
            for (int16_t v : n.audio().samples()) h = (h ^ static_cast<uint16_t>(v)) * 16777619u;
        }
        return h;
    };
    const uint32_t first = runSome(*snes);
    check(snes->loadState(state, &error) && runSome(*snes) == first, "snes: a savestate replays the same frames and sound");
    Snes other;
    other.loadRomData(snesProgram(), &error);
    other.setSampleRate(48000);
    check(other.loadState(state, &error) && runSome(other) == first, "snes: and in another console");

    // Cheats: a Game Genie code patches what the ROM answers, a Pro Action Replay one RAM.
    CheatPatch p;
    const CheatDecoder decode = cheatDecoderFor(ConsoleSystem::Snes);
    check(decode && decode("DDDD-DDDD", &p, &error) && p.address == 0 && p.value == 0 && !p.ram &&
              decode("FDDD-DDDD", &p, &error) && p.value == 0x10,
          "snes: a Game Genie code");
    std::set<uint32_t> bits;
    for (int digit = 2; digit < 8; ++digit)
        for (int b = 0; b < 4; ++b) {
            std::string code = "DDDD-DDDD";
            code[static_cast<size_t>(digit < 4 ? digit : digit + 1)] = "F406"[b];  // the digits worth 1, 2, 4 and 8
            if (decode(code, &p, &error)) bits.insert(p.address);
        }
    check(bits.size() == 24, "snes: each of the Game Genie's address bits lands on its own");
    check(decode("7E0020:2A", &p, &error) && p.ram && p.address == 0x7E0020 && p.value == 0x2A &&
              decode("7E00202A", &p, &error) && p.ram,
          "snes: a Pro Action Replay code");
    check(decode("009ABCEA", &p, &error) && !p.ram && p.address == 0x009ABC, "snes: a Pro Action Replay code in the ROM");
    check(!decode("DDDD-DDDG", &p, &error) && !decode("7E002", &p, &error), "snes: wrong codes");
    snes->setCheats({{0x7E0020, 0x2A, true, -1, true}});
    snes->runFrame();
    check(snes->peek(0x0020) == 0x2A, "snes: the RAM cheat is on");
    snes->setCheats({});

    check(snes->achievementsConsole() == 3 && snes->memoryMap().size() == 1 && snes->memoryMap()[0].size == 0x20000,
          "snes: the achievements' memory map");

    Snes saved;
    check(saved.loadRomData(snesProgram(true), &error) && saved.hasSaveData() && saved.saveData().size() == 0x800,
          "snes: a cartridge with battery");
    std::vector<uint8_t> save = saved.saveData();
    save[5] = 0x42;
    saved.loadSaveData(save);
    check(saved.saveData()[5] == 0x42 && saved.peek(0x700005) == 0x42, "snes: the save loads back at 700000");

    Snes pal;
    check(pal.loadRomData(snesProgram(false, 0x02), &error) && pal.effectiveRegion() == Region::EuropePal &&
              pal.refreshRate() < 51,
          "snes: a PAL cartridge runs at 50 Hz");
    snes->setPad(0, PadState{});
    snes->setRegion(Region::EuropePal);
    check(snes->effectiveRegion() == Region::EuropePal && snes->refreshRate() < 51, "snes: the region can be chosen");
    for (int i = 0; i < 5; ++i) snes->runFrame();
    check(snes->peek(0x10) == 0x50, "snes: and the game runs again on it");

    std::vector<uint8_t> chip = snesProgram();
    chip[0x7FD6] = 0xF3;  // ROM and an ST018 (its subtype at FFBF)
    chip[0x7FBF] = 0x02;
    check(Snes().loadRomData(chip, &error), "snes: a game with a chip still loads");
    Snes withChip;
    withChip.loadRomData(chip, &error);
    check(withChip.loadNotice().find("ST018") != std::string::npos, "snes: and says which chip it lacks");
}

// A small uPD7725 program, as the DSP-1's would talk: it asks for two words (K and L),
// and gives back their product's high word (Q15 times Q15), over and over.
std::vector<uint32_t> necMultiplyProgram() {
    auto opOp = [](uint32_t pselect, uint32_t alu, uint32_t asl, uint32_t src, uint32_t dst) {
        return pselect << 20 | alu << 16 | asl << 15 | src << 4 | dst;
    };
    auto jp = [](uint32_t brch, uint32_t to) { return 2u << 22 | brch << 13 | to << 2; };
    auto ld = [](uint32_t id, uint32_t dst) { return 3u << 22 | id << 6 | dst; };
    return {
        ld(0, 1),            // 0: A = 0
        opOp(0, 0, 0, 8, 0), // 1: ask for a word (RQM)
        jp(0x0BE, 2),        // 2: until the host has written it
        opOp(0, 0, 0, 8, 10),// 3: K = DR, ask for the next
        jp(0x0BE, 4),        // 4
        opOp(0, 0, 0, 9, 13),// 5: L = DR
        opOp(2, 5, 0, 0, 0), // 6: A += M
        opOp(0, 0, 0, 1, 6), // 7: DR = A, for the host
        jp(0x0BE, 8),        // 8: until read
        jp(0x100, 0),        // 9: again
    };
}

std::vector<uint8_t> necFirmware(bool msbFirst) {
    std::vector<uint8_t> f(snes::NecDsp::firmwareSize(snes::NecDsp::Model::Upd7725), 0xFF);
    const std::vector<uint32_t> program = necMultiplyProgram();
    for (size_t i = 0; i < 2048; ++i) {
        const uint32_t w = i < program.size() ? program[i] : 0x000000;  // nop
        const uint8_t b[3] = {static_cast<uint8_t>(w >> 16), static_cast<uint8_t>(w >> 8), static_cast<uint8_t>(w)};
        for (size_t k = 0; k < 3; ++k) f[i * 3 + k] = msbFirst ? b[k] : b[2 - k];
    }
    return f;
}

void testNecDsp() {
    using snes::NecDsp;
    NecDsp dsp;
    dsp.loadProgram(NecDsp::Model::Upd7725, NecDsp::Map::LoRom, necMultiplyProgram(), {}, 7600000);
    auto run = [&] {
        for (int i = 0; i < 50; ++i) dsp.step();
    };
    auto put = [&](uint16_t v) {
        dsp.writeDr(static_cast<uint8_t>(v));
        dsp.writeDr(static_cast<uint8_t>(v >> 8));
        run();
    };
    run();
    check(dsp.readSr() & 0x80, "nec dsp: asks for data (RQM)");
    put(0x4000);
    check(dsp.readSr() & 0x80, "nec dsp: takes a word and asks for the next");
    put(0x2000);
    const uint8_t lo = dsp.readDr(), hi = dsp.readDr();
    check((hi << 8 | lo) == 0x1000, "nec dsp: the multiplier (0.5 x 0.25 = 0.125)");
    run();
    put(0xC000);
    put(0x2000);
    const uint8_t lo2 = dsp.readDr(), hi2 = dsp.readDr();
    check((hi2 << 8 | lo2) == 0xF000, "nec dsp: signed (-0.5 x 0.25)");

    // The ALU's flags and saturation, one instruction at a time.
    auto opOp = [](uint32_t pselect, uint32_t alu, uint32_t asl, uint32_t src, uint32_t dst) {
        return pselect << 20 | alu << 16 | asl << 15 | src << 4 | dst;
    };
    auto ld = [](uint32_t id, uint32_t dst) { return 3u << 22 | id << 6 | dst; };
    NecDsp alu;
    alu.loadProgram(NecDsp::Model::Upd7725, NecDsp::Map::LoRom,
                    {ld(0x7FFF, 1), ld(0x0001, 3), opOp(1, 5, 0, 3, 0),  // A = 7FFF + TR(1): overflows
                     opOp(0, 0, 0, 7, 2),                                 // B = SGN: 7FFF, the saturated value
                     opOp(0, 0, 0, 2, 15),                                // RAM[0] = B
                     ld(0x0012, 4), ld(0xABCD, 15),                       // DP = 12, RAM[12] = ABCD
                     opOp(0, 15, 1, 15, 0)},                              // B = swap(B)
                    {}, 7600000);
    for (int i = 0; i < 8; ++i) alu.step();
    check(alu.dataRam(0) == 0x7FFF && alu.dataRam(0x12) == 0xABCD, "nec dsp: overflow gives the saturated sign, DP and RAM");

    // On the console: the firmware file next to the game, the registers at 30:8000/30:C000.
    namespace fs = std::filesystem;
    struct Asm {
        std::vector<uint8_t> code;
        void emit(std::initializer_list<int> bytes) {
            for (int b : bytes) code.push_back(static_cast<uint8_t>(b));
        }
    } a;
    a.emit({0x78, 0x18, 0xFB, 0xE2, 0x30});  // sei clc xce sep #$30
    auto waitRqm = [&] { a.emit({0xAF, 0x00, 0xC0, 0x30, 0x10, 0xFA}); };  // lda $30C000, bpl -6
    auto send = [&](uint16_t v) {
        waitRqm();
        a.emit({0xA9, v & 0xFF, 0x8F, 0x00, 0x80, 0x30, 0xA9, v >> 8, 0x8F, 0x00, 0x80, 0x30});
    };
    send(0x4000);
    send(0x2000);
    waitRqm();
    a.emit({0xAF, 0x00, 0x80, 0x30, 0x85, 0x10, 0xAF, 0x00, 0x80, 0x30, 0x85, 0x11});  // lda, sta $10, $11
    a.emit({0x80, 0xFE});
    std::vector<uint8_t> rom(0x8000, 0);
    std::copy(a.code.begin(), a.code.end(), rom.begin());
    std::fill(rom.begin() + 0x7FC0, rom.begin() + 0x7FD5, ' ');
    const char* title = "PLUMNIN DSP TEST";
    std::copy(title, title + std::strlen(title), rom.begin() + 0x7FC0);
    rom[0x7FD5] = 0x20;
    rom[0x7FD6] = 0x03;  // ROM and a DSP
    rom[0x7FD7] = 0x05;
    rom[0x7FD9] = 0x01;
    rom[0x7FDC] = rom[0x7FDD] = 0xFF;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;

    std::string error;
    Snes without;
    check(without.loadRomData(rom, &error) && without.loadNotice().find("dsp1b.rom") != std::string::npos &&
              !without.coprocessor(),
          "snes: a DSP-1 game without the firmware says which file it needs");
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path() / "plumnin_dsp_test";
    fs::create_directories(dir, ec);
    const std::string game = (dir / "game.sfc").string();
    std::ofstream(game, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    for (bool msbFirst : {true, false}) {
        const std::vector<uint8_t> fw = necFirmware(msbFirst);
        std::ofstream(dir / "dsp1b.rom", std::ios::binary)
            .write(reinterpret_cast<const char*>(fw.data()), static_cast<std::streamsize>(fw.size()));
        Snes snes;
        check(snes.loadRom(game, &error) && snes.loadNotice().empty() && snes.coprocessor() &&
                  snes.cartInfo().chip == snes::Chip::Dsp1,
              "snes: the DSP-1's firmware is found next to the game");
        snes.runFrame();
        snes.runFrame();
        check(snes.peek(0x10) == 0x00 && snes.peek(0x11) == 0x10,
              msbFirst ? "snes: the game talks to the DSP-1" : "snes: firmware with the bytes the other way round");
        // The chip's state goes in the savestate.
        std::vector<uint8_t> state;
        check(snes.saveState(state, true) && snes.loadState(state, &error), "snes: a savestate with the DSP-1");
    }
    fs::remove_all(dir, ec);
}

// The Super FX: a game starts its program, which stops with an interrupt.
void testSuperFx() {
    std::vector<uint8_t> rom(0x8000, 0);
    // The GSU's program goes in its RAM (70:0000), so the processor keeps the ROM it
    // runs from: while the GSU has the ROM, the processor reads only vectors there.
    const std::vector<int> gsu = {0xF0, 0x34, 0x12, 0x00, 0x01};  // iwt r0, #$1234; stop; nop
    std::vector<int> cpu = {0x78, 0x18, 0xFB, 0xE2, 0x20, 0xC2, 0x10};  // sei clc xce sep #$20 rep #$10
    for (size_t i = 0; i < gsu.size(); ++i) {
        cpu.insert(cpu.end(), {0xA9, gsu[i], 0x8F, static_cast<int>(i), 0x00, 0x70});  // lda #b sta $7000ii
    }
    const std::vector<int> rest = {
        0xA9, 0x08, 0x8D, 0x3A, 0x30,        // lda #$08 sta $303A: the RAM to the GSU
        0xA9, 0x70, 0x8D, 0x34, 0x30,        // lda #$70 sta $3034: its program's bank
        0x9C, 0x37, 0x30,                    // stz $3037: its interrupt on
        0xA2, 0x00, 0x00, 0x8E, 0x1E, 0x30,  // ldx #$0000 stx $301E: go
        0x58,                                // cli
        0xA5, 0x10, 0xF0, 0xFC,              // wait: lda $10 beq wait
        0xAD, 0x00, 0x30, 0x85, 0x11,        // lda $3000 sta $11: R0
        0xAD, 0x01, 0x30, 0x85, 0x12,        // lda $3001 sta $12
        0x80, 0xFE,                          // bra *
    };
    cpu.insert(cpu.end(), rest.begin(), rest.end());
    const std::vector<int> irq = {0xAD, 0x31, 0x30, 0x85, 0x13, 0xA9, 0x01, 0x85, 0x10, 0x40};  // ack, flag, rti
    std::copy(cpu.begin(), cpu.end(), rom.begin());
    std::copy(irq.begin(), irq.end(), rom.begin() + 0x0800);
    std::fill(rom.begin() + 0x7FC0, rom.begin() + 0x7FD5, ' ');
    const char* title = "PLUMNIN GSU TEST";
    std::copy(title, title + std::strlen(title), rom.begin() + 0x7FC0);
    rom[0x7FD5] = 0x20;
    rom[0x7FD6] = 0x15;  // ROM, Super FX, RAM and battery
    rom[0x7FD7] = 0x05;
    rom[0x7FD9] = 0x01;
    rom[0x7FDA] = 0x33;
    rom[0x7FBD] = 0x05;  // 32 KB of RAM
    rom[0x7FDC] = rom[0x7FDD] = 0xFF;
    rom[0x7FEE] = 0x00;  // native IRQ: 8800
    rom[0x7FEF] = 0x88;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    Snes snes;
    std::string error;
    check(snes.loadRomData(rom, &error) && snes.loadNotice().empty() && snes.coprocessor() &&
              snes.cartInfo().chip == snes::Chip::SuperFx && snes.saveData().size() == 0x8000,
          "super fx: a game with it loads, with its RAM kept by the battery");
    snes.runFrame();
    check(snes.peek(0x10) == 1 && snes.peek(0x11) == 0x34 && snes.peek(0x12) == 0x12,
          "super fx: runs its program, and the processor reads its registers");
    check(snes.peek(0x13) & 0x80, "super fx: STOP interrupts the processor");
    // Savestates carry it.
    std::vector<uint8_t> state;
    check(snes.saveState(state, true) && snes.loadState(state, &error), "super fx: savestate");
}

// The SA-1: the game starts it, it computes and writes into I-RAM, and interrupts the
// console's processor through the vector it gives.
void testSa1() {
    std::vector<uint8_t> rom(0x8000, 0);
    const std::vector<int> cpu = {
        0x78, 0x18, 0xFB, 0xE2, 0x30,  // sei clc xce sep #$30
        0xA9, 0x00, 0x8D, 0x03, 0x22,  // CRV = 9000
        0xA9, 0x90, 0x8D, 0x04, 0x22,  //
        0xA9, 0x80, 0x8D, 0x01, 0x22,  // SIE: its interrupt on
        0x9C, 0x00, 0x22,              // CCNT = 0: out of reset
        0x58,                          // cli
        0xA5, 0x10, 0xF0, 0xFC,        // wait: lda $10 beq wait
        0x80, 0xFE,                    // bra *
    };
    const std::vector<int> irq = {
        0xAD, 0x00, 0x23, 0x85, 0x11,  // lda $2300 sta $11: SFR
        0xA9, 0x80, 0x8D, 0x02, 0x22,  // SIC: clear it
        0xAD, 0x00, 0x30, 0x85, 0x12,  // I-RAM, as the console sees it
        0xAD, 0x01, 0x30, 0x85, 0x13,  //
        0xA9, 0x01, 0x85, 0x10, 0x40,  // done, rti
    };
    const std::vector<int> sa1 = {
        0xA9, 0xFF, 0x8D, 0x2A, 0x22,  // CIWP: I-RAM writable
        0xA9, 0x12, 0x8D, 0x00, 0x30,  // I-RAM[0] = 12
        0x9C, 0x50, 0x22,              // MCNT: multiply
        0xA9, 0xFD, 0x8D, 0x51, 0x22,  // MA = -3
        0xA9, 0xFF, 0x8D, 0x52, 0x22,  //
        0xA9, 0x07, 0x8D, 0x53, 0x22,  // MB = 7
        0x9C, 0x54, 0x22,              //
        0xAD, 0x06, 0x23, 0x8D, 0x01, 0x30,  // I-RAM[1] = low byte of -21
        0xA9, 0x00, 0x8D, 0x0E, 0x22,  // SIV = 8800
        0xA9, 0x88, 0x8D, 0x0F, 0x22,  //
        0xA9, 0xC0, 0x8D, 0x09, 0x22,  // SCNT: interrupt the console, through SIV
        0x80, 0xFE,                    // bra *
    };
    std::copy(cpu.begin(), cpu.end(), rom.begin());
    std::copy(irq.begin(), irq.end(), rom.begin() + 0x0800);
    std::copy(sa1.begin(), sa1.end(), rom.begin() + 0x1000);
    std::fill(rom.begin() + 0x7FC0, rom.begin() + 0x7FD5, ' ');
    const char* title = "PLUMNIN SA1 TEST";
    std::copy(title, title + std::strlen(title), rom.begin() + 0x7FC0);
    rom[0x7FD5] = 0x23;
    rom[0x7FD6] = 0x35;  // ROM, SA-1, RAM and battery
    rom[0x7FD7] = 0x05;
    rom[0x7FD8] = 0x03;  // 8 KB of BW-RAM
    rom[0x7FD9] = 0x01;
    rom[0x7FDC] = rom[0x7FDD] = 0xFF;
    rom[0x7FEE] = 0x00;  // the IRQ vector in ROM points to the reset code: SIV must win
    rom[0x7FEF] = 0x80;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    Snes snes;
    std::string error;
    check(snes.loadRomData(rom, &error) && snes.loadNotice().empty() && snes.coprocessor() &&
              snes.cartInfo().chip == snes::Chip::Sa1 && snes.saveData().size() == 0x2000,
          "sa-1: a game with it loads, with its BW-RAM");
    snes.runFrame();
    check(snes.peek(0x10) == 1, "sa-1: it runs and interrupts the console through SIV");
    check(snes.peek(0x11) & 0x80, "sa-1: SFR says it asked");
    check(snes.peek(0x12) == 0x12 && snes.peek(0x13) == 0xEB, "sa-1: I-RAM and the multiplier (-3 x 7)");
    std::vector<uint8_t> state;
    check(snes.saveState(state, true) && snes.loadState(state, &error), "sa-1: savestate");
}

// A LoROM cartridge for the chip tests: the code at 8000, the header, the reset vector.
std::vector<uint8_t> chipCart(size_t size, const std::vector<int>& code, const char* title, uint8_t chipset,
                              uint8_t ramSize) {
    std::vector<uint8_t> rom(size, 0);
    std::copy(code.begin(), code.end(), rom.begin());
    std::fill(rom.begin() + 0x7FC0, rom.begin() + 0x7FD5, ' ');
    std::copy(title, title + std::strlen(title), rom.begin() + 0x7FC0);
    rom[0x7FD5] = 0x20;
    rom[0x7FD6] = chipset;
    rom[0x7FD7] = static_cast<uint8_t>(size >= 0x200000 ? 0x0B : 0x08);
    rom[0x7FD8] = ramSize;
    rom[0x7FD9] = 0x01;
    rom[0x7FDC] = rom[0x7FDD] = 0xFF;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    return rom;
}

void testObc1() {
    const std::vector<int> code = {
        0x78, 0x18, 0xFB, 0xE2, 0x30,  // sei clc xce sep #$30
        0x9C, 0xF5, 0x7F,              // the table at 1C00
        0xA9, 0x05, 0x8D, 0xF6, 0x7F,  // entry 5
        0xA9, 0x11, 0x8D, 0xF0, 0x7F,  // its four bytes
        0xA9, 0x22, 0x8D, 0xF1, 0x7F,  //
        0xA9, 0x33, 0x8D, 0xF2, 0x7F,  //
        0xA9, 0x44, 0x8D, 0xF3, 0x7F,  //
        0xA9, 0xFD, 0x8D, 0xF4, 0x7F,  // its two bits: only those change (the RAM starts at FF)
        0xAD, 0xF2, 0x7F, 0x85, 0x10,  // read one back
        0xAD, 0xF4, 0x7F, 0x85, 0x11,  //
        0x80, 0xFE,                    // bra *
    };
    Snes snes;
    std::string error;
    check(snes.loadRomData(chipCart(0x8000, code, "METAL COMBAT TEST", 0x25, 0x03), &error) &&
              snes.loadNotice().empty() && snes.cartInfo().chip == snes::Chip::Obc1,
          "obc1: a game with it loads");
    snes.runFrame();
    check(snes.peek(0x10) == 0x33 && snes.peek(0x11) == 0xF7, "obc1: an entry's bytes and bits read back");
    const std::vector<uint8_t> ram = snes.saveData();
    check(ram.size() == 0x2000 && ram[0x1C14] == 0x11 && ram[0x1C17] == 0x44 && ram[0x1E01] == 0xF7 &&
              ram[0x1FF6] == 0x05,
          "obc1: the table is in the cartridge's RAM");
}

void testSdd1() {
    // Two DMAs from C0:0000 (bank register 4804 = 1: the ROM's second megabyte), with
    // the S-DD1 decompressing, into WRAM at 0100 and 0200: 16 bytes of 2 bpp tiles,
    // then 16 of mode 7 pixels from C0:0100.
    std::vector<int> code = {0x78, 0x18, 0xFB, 0xE2, 0x30, 0xA9, 0x01, 0x8D, 0x04, 0x48};
    auto dma = [&](int source, int to) {
        const std::vector<int> part = {
            0xA9, 0x08, 0x8D, 0x00, 0x43,  // fixed A address, A to B
            0xA9, 0x80, 0x8D, 0x01, 0x43,  // WMDATA
            0xA9, source & 0xFF, 0x8D, 0x02, 0x43, 0xA9, source >> 8, 0x8D, 0x03, 0x43,
            0xA9, 0xC0, 0x8D, 0x04, 0x43,  // C0:source
            0xA9, 0x10, 0x8D, 0x05, 0x43, 0x9C, 0x06, 0x43,  // 16 bytes
            0x9C, 0x81, 0x21, 0xA9, to >> 8, 0x8D, 0x82, 0x21, 0x9C, 0x83, 0x21,  // WMADD = to
            0xA9, 0x01, 0x8D, 0x00, 0x48, 0x8D, 0x01, 0x48,  // channel 0 decompresses
            0x8D, 0x0B, 0x42,  // MDMAEN
        };
        code.insert(code.end(), part.begin(), part.end());
    };
    dma(0x0000, 0x0100);
    const std::vector<int> mid = {0xAD, 0x01, 0x48, 0x85, 0x10};  // 4801 after it: the channel is off
    code.insert(code.end(), mid.begin(), mid.end());
    dma(0x0100, 0x0200);
    const std::vector<int> end = {
        0xAF, 0x01, 0x00, 0xC0, 0x85, 0x11,  // and C0:0001 is the ROM again
        0x80, 0xFE,
    };
    code.insert(code.end(), end.begin(), end.end());
    std::vector<uint8_t> rom = chipCart(0x200000, code, "STAR OCEAN TEST", 0x43, 0);
    for (int i = 0; i < 64; ++i) {
        rom[0x100001 + static_cast<size_t>(i)] = static_cast<uint8_t>(i * 37 + 11);
        rom[0x100101 + static_cast<size_t>(i)] = static_cast<uint8_t>(i * 37 + 11);
    }
    rom[0x100000] = 0x00;  // 2 bpp, context 0
    rom[0x100100] = 0xC0;  // 8 bits a pixel
    rom[0x100040] = rom[0x100140] = 0;  // the reference read zeros past 64 bytes
    Snes snes;
    std::string error;
    check(snes.loadRomData(rom, &error) && snes.loadNotice().empty() && snes.cartInfo().chip == snes::Chip::Sdd1,
          "s-dd1: a game with it loads");
    snes.runFrame();
    // Worked out by a separate transcription of the decompressor (ares'), from the same input.
    const uint8_t tiles[16] = {0x00, 0x01, 0x00, 0x00, 0x81, 0xF1, 0x81, 0xCA,
                               0x80, 0xAC, 0x00, 0xD5, 0x00, 0xDC, 0x03, 0x7B};
    const uint8_t mode7[16] = {0x00, 0x80, 0x00, 0x08, 0x00, 0x40, 0x88, 0x70,
                               0xC4, 0x24, 0xC0, 0x60, 0x5A, 0x62, 0x32, 0xC4};
    bool same = true;
    for (int i = 0; i < 16; ++i)
        same = same && snes.peek(0x7E0100 + static_cast<uint32_t>(i)) == tiles[i] &&
               snes.peek(0x7E0200 + static_cast<uint32_t>(i)) == mode7[i];
    check(same, "s-dd1: the DMA decompresses (2 bpp and mode 7)");
    check(snes.peek(0x10) == 0x00, "s-dd1: the channel turns off after its bytes");
    check(snes.peek(0x11) == 11, "s-dd1: and C0-CF show the second megabyte");
    std::vector<uint8_t> state;
    check(snes.saveState(state, true) && snes.loadState(state, &error), "s-dd1: savestate");
}

// The Cx4: a game starts a small HG51B program from its ROM, then reads the registers.
void testCx4() {
    namespace fs = std::filesystem;
    const std::vector<int> cpu = {
        0x78, 0x18, 0xFB, 0xE2, 0x30,  // sei clc xce sep #$30
        0x9C, 0x49, 0x7F, 0xA9, 0x80, 0x8D, 0x4A, 0x7F, 0xA9, 0x01, 0x8D, 0x4B, 0x7F,  // its program at 01:8000
        0x9C, 0x4D, 0x7F, 0x9C, 0x4E, 0x7F,  // page 0
        0x9C, 0x4F, 0x7F,                    // from instruction 0: go
        0xAD, 0x5E, 0x7F, 0x29, 0x40, 0xD0, 0xF9,  // until it stops: lda $7F5E and #$40 bne
        0xAD, 0x80, 0x7F, 0x85, 0x10, 0xAD, 0x81, 0x7F, 0x85, 0x11,  // R0
        0xAD, 0x83, 0x7F, 0x85, 0x12, 0xAD, 0x84, 0x7F, 0x85, 0x13,  // R1
        0xAD, 0x86, 0x7F, 0x85, 0x14, 0xAD, 0x88, 0x7F, 0x85, 0x15,  // R2's bytes 0 and 2
        0xAD, 0x89, 0x7F, 0x85, 0x16,                                // R3
        0xAD, 0x20, 0x60, 0x85, 0x17,                                // its data RAM
        0x80, 0xFE,
    };
    const std::vector<uint16_t> program = {
        0x6412,  // ld a, #$12
        0xDC08,  // shl a, 8
        0xBC34,  // or a, #$34
        0xE060,  // st r0, a: 1234
        0x9C03,  // mul a, #3
        0x6002,  // ld a, mul (low)
        0xE061,  // st r1, a: 369C
        0x7405,  // rdrom 5: from the table of constants
        0x6008,  // ld a, rom
        0xE062,  // st r2, a
        0x6455,  // ld a, #$55
        0xE00C,  // st ram, a
        0x6420,  // ld a, #$20
        0xE800,  // wrram 0, a: data RAM 020 = 55
        0x9421,  // sub a, #$21: negative
        0x1412,  // jmp mi, 18
        0x6402,  // ld a, #2 (not taken)
        0xFC00,  // halt
        0x6401,  // 18: ld a, #1
        0xE063,  // st r3, a
        0xFC00,  // halt
    };
    std::vector<uint8_t> rom = chipCart(0x10000, cpu, "MEGAMAN X CX4 TEST", 0xF3, 0);
    rom[0x7FBF] = 0x10;  // the Cx4
    for (size_t i = 0; i < program.size(); ++i) {
        rom[0x8000 + i * 2] = static_cast<uint8_t>(program[i]);
        rom[0x8001 + i * 2] = static_cast<uint8_t>(program[i] >> 8);
    }
    std::string error;
    // Its table of constants is built in: the same 3 KB as the chip's (cx4.rom's CRC32,
    // B6E76A6A), so a game runs without the file.
    {
        uint32_t crc = 0xFFFFFFFFu;
        for (uint32_t word : snes::Cx4::builtinDataRom())
            for (int b = 0; b < 3; ++b) {
                crc ^= (word >> (b * 8)) & 0xFF;
                for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1)));
            }
        check(~crc == 0xB6E76A6Au, "cx4: the built-in table of constants is the chip's");
        Snes without;
        check(without.loadRomData(rom, &error) && without.loadNotice().empty() && without.coprocessor(),
              "cx4: it loads without cx4.rom");
        without.runFrame();
        check(without.peek(0x10) == 0x34 && without.peek(0x11) == 0x12, "cx4: without cx4.rom it runs its program");
        check(without.peek(0x14) == 0x99 && without.peek(0x15) == 0x19,
              "cx4: without cx4.rom, the built-in table (1/5 = 199999)");
    }
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path() / "plumnin_cx4_test";
    fs::create_directories(dir, ec);
    const std::string game = (dir / "game.sfc").string();
    std::ofstream(game, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    std::vector<uint8_t> table(3072, 0);
    table[15] = 0xEF;  // word 5 = ABCDEF
    table[16] = 0xCD;
    table[17] = 0xAB;
    std::ofstream(dir / "cx4.rom", std::ios::binary)
        .write(reinterpret_cast<const char*>(table.data()), static_cast<std::streamsize>(table.size()));
    Snes snes;
    check(snes.loadRom(game, &error) && snes.loadNotice().empty() && snes.coprocessor() &&
              snes.cartInfo().chip == snes::Chip::Cx4,
          "cx4: a game with it loads");  // and a cx4.rom given replaces the built-in table
    snes.runFrame();
    check(snes.peek(0x10) == 0x34 && snes.peek(0x11) == 0x12, "cx4: it runs its program from the ROM");
    check(snes.peek(0x12) == 0x9C && snes.peek(0x13) == 0x36, "cx4: the multiplier");
    check(snes.peek(0x14) == 0xEF && snes.peek(0x15) == 0xAB, "cx4: the table of constants");
    check(snes.peek(0x16) == 0x01, "cx4: a jump on the sign");
    check(snes.peek(0x17) == 0x55, "cx4: its data RAM, seen by the console");
    check(snes.coprocessor()->irq(), "cx4: and it interrupts when it stops");
    std::vector<uint8_t> state;
    check(snes.saveState(state, true) && snes.loadState(state, &error), "cx4: savestate");
    fs::remove_all(dir, ec);
}

// The SPC7110: its arithmetic, the data port, the banks, the RAM's gate, and the
// decompressor (1 and 4 bpp) handing out tiles at 4800.
void testSpc7110() {
    std::vector<int> code = {
        0x78, 0x18, 0xFB, 0xE2, 0x30,                                // sei clc xce sep #$30
        0xA9, 0x34, 0x8D, 0x20, 0x48, 0xA9, 0x12, 0x8D, 0x21, 0x48,  // 1234
        0xA9, 0x10, 0x8D, 0x24, 0x48, 0x9C, 0x25, 0x48,              // x 0010
        0xAD, 0x28, 0x48, 0x85, 0x10, 0xAD, 0x29, 0x48, 0x85, 0x11, 0xAD, 0x2A, 0x48, 0x85, 0x12,
        0xA9, 0x01, 0x8D, 0x2E, 0x48,                                // signed
        0xA9, 0x9C, 0x8D, 0x20, 0x48, 0xA9, 0xFF, 0x8D, 0x21, 0x48, 0x8D, 0x22, 0x48, 0x8D, 0x23, 0x48,  // -100
        0xA9, 0x07, 0x8D, 0x26, 0x48, 0x9C, 0x27, 0x48,              // / 7
        0xAD, 0x28, 0x48, 0x85, 0x13, 0xAD, 0x2C, 0x48, 0x85, 0x14, 0xAD, 0x2D, 0x48, 0x85, 0x15,
        0x9C, 0x18, 0x48, 0xA9, 0x10, 0x8D, 0x11, 0x48, 0x9C, 0x12, 0x48, 0x9C, 0x13, 0x48,  // data port at 000010
        0xAD, 0x10, 0x48, 0x85, 0x16, 0xAD, 0x10, 0x48, 0x85, 0x17,
        0xAF, 0x10, 0x00, 0xD0, 0x85, 0x18,                          // lda $D00010
        0xA9, 0x5A, 0x8D, 0x00, 0x60, 0xAD, 0x00, 0x60, 0x85, 0x19,  // the RAM, closed
        0xA9, 0x80, 0x8D, 0x30, 0x48,                                // open
        0xA9, 0x5A, 0x8D, 0x00, 0x60, 0xAD, 0x00, 0x60, 0x85, 0x1A,
        0x9C, 0x01, 0x48, 0xA9, 0x01, 0x8D, 0x02, 0x48, 0x9C, 0x03, 0x48,  // the table at 000100
        0x9C, 0x0B, 0x48, 0x9C, 0x05, 0x48,
        0x9C, 0x04, 0x48, 0x9C, 0x06, 0x48,                          // entry 0, go
        0xAD, 0x0C, 0x48, 0x85, 0x1B,
        0xA2, 0x00, 0xAD, 0x00, 0x48, 0x9D, 0x00, 0x01, 0xE8, 0xE0, 0x10, 0xD0, 0xF5,  // 16 bytes to 0100
        0xA9, 0x01, 0x8D, 0x04, 0x48, 0x9C, 0x06, 0x48,              // entry 1, go
        0xA2, 0x00, 0xAD, 0x00, 0x48, 0x9D, 0x00, 0x02, 0xE8, 0xE0, 0x20, 0xD0, 0xF5,  // 32 bytes to 0200
        0x80, 0xFE,
    };
    // A 1 MB program (HiROM: the code at 8000, the header at FFC0) and a 1 MB data ROM.
    std::vector<uint8_t> rom(0x200000, 0);
    std::copy(code.begin(), code.end(), rom.begin() + 0x8000);
    std::fill(rom.begin() + 0xFFC0, rom.begin() + 0xFFD5, ' ');
    const char* title = "SPC7110 TEST";
    std::copy(title, title + std::strlen(title), rom.begin() + 0xFFC0);
    rom[0xFFD5] = 0x3A;
    rom[0xFFD6] = 0xF5;  // ROM, RAM, battery and the SPC7110
    rom[0xFFD7] = 0x0B;
    rom[0xFFD8] = 0x03;
    rom[0xFFD9] = 0x00;
    rom[0xFFDC] = rom[0xFFDD] = 0xFF;
    rom[0xFFFC] = 0x00;
    rom[0xFFFD] = 0x80;
    uint8_t* data = rom.data() + 0x100000;
    data[0x10] = 0xA1;
    data[0x11] = 0xB2;
    const uint8_t table[8] = {0x00, 0x00, 0x04, 0x00, 0x02, 0x00, 0x04, 0x00};  // mode, address (big-endian)
    std::copy(table, table + 8, data + 0x100);
    for (int i = 0; i < 0x200; ++i) data[0x400 + i] = static_cast<uint8_t>(i * 73 + 29);
    Snes snes;
    std::string error;
    check(snes.loadRomData(rom, &error) && snes.loadNotice().empty() && snes.cartInfo().chip == snes::Chip::Spc7110,
          "spc7110: a game with it loads");
    snes.runFrame();
    check(snes.peek(0x10) == 0x40 && snes.peek(0x11) == 0x23 && snes.peek(0x12) == 0x01, "spc7110: the multiplier");
    check(snes.peek(0x13) == 0xF2 && snes.peek(0x14) == 0xFE && snes.peek(0x15) == 0xFF, "spc7110: signed division");
    check(snes.peek(0x16) == 0xA1 && snes.peek(0x17) == 0xB2, "spc7110: the data port");
    check(snes.peek(0x18) == 0xA1, "spc7110: the data ROM's bank at D0");
    check(snes.peek(0x19) == 0x00 && snes.peek(0x1A) == 0x5A, "spc7110: the save RAM only when 4830 opens it");
    check(snes.peek(0x1B) & 0x80, "spc7110: the decompressor says it is ready");
    // Worked out by a separate transcription of the decompressor (ares'), from the same data.
    const uint8_t mode0[16] = {0x1D, 0xB8, 0x85, 0x55, 0x91, 0x49, 0x79, 0x65,
                               0xDD, 0xCA, 0x40, 0xD2, 0xFF, 0xCA, 0x7B, 0x31};
    const uint8_t mode2[32] = {0x7E, 0x57, 0x96, 0x14, 0x35, 0xCD, 0x70, 0x08, 0x5A, 0x5A, 0x5A,
                               0x00, 0xB3, 0x6F, 0xB6, 0x4F, 0x03, 0xFF, 0xF0, 0x8A, 0xF3, 0x02,
                               0x90, 0x73, 0x00, 0xE0, 0xCA, 0xAA, 0xAD, 0xA2, 0x8B, 0xFA};
    bool same0 = true, same2 = true;
    for (uint32_t i = 0; i < 16; ++i) same0 = same0 && snes.peek(0x7E0100 + i) == mode0[i];
    for (uint32_t i = 0; i < 32; ++i) same2 = same2 && snes.peek(0x7E0200 + i) == mode2[i];
    check(same0, "spc7110: 1 bpp tiles");
    check(same2, "spc7110: 4 bpp tiles");
    std::vector<uint8_t> state;
    check(snes.saveState(state, true) && snes.loadState(state, &error), "spc7110: savestate");
}

// Interlace: a background of stripes (the even rows of each tile lit), in mode 1 (the
// same picture in both fields) and in mode 5 (448 lines of background, a field each).
void testSnesInterlace() {
    for (int mode : {1, 5}) {
        std::vector<int> code = {0x78, 0x18, 0xFB, 0xE2, 0x30, 0xA9, 0x80, 0x8D, 0x00, 0x21};  // forced blank
        auto add = [&](std::initializer_list<int> bytes) { code.insert(code.end(), bytes); };
        add({0x9C, 0x21, 0x21, 0x9C, 0x22, 0x21, 0x9C, 0x22, 0x21});              // colour 0 black
        add({0xA9, 0xFF, 0x8D, 0x22, 0x21, 0xA9, 0x7F, 0x8D, 0x22, 0x21});        // colour 1 white
        add({0xA9, 0x80, 0x8D, 0x15, 0x21, 0x9C, 0x16, 0x21, 0x9C, 0x17, 0x21});  // VRAM from 0000
        for (int word = 0; word < 32; ++word) {  // tiles 0 and 1 (4 bpp): plane 0 on even rows
            if ((word & 15) < 8 && !(word & 1)) add({0xA9, 0xFF, 0x8D, 0x18, 0x21, 0x9C, 0x19, 0x21});
            else add({0x9C, 0x18, 0x21, 0x9C, 0x19, 0x21});
        }
        add({0xA9, 0x04, 0x8D, 0x07, 0x21, 0x9C, 0x0B, 0x21});  // the map at 0400 (all tile 0), the tiles at 0
        add({0xA9, mode, 0x8D, 0x05, 0x21});
        add({0xA9, 0x01, 0x8D, 0x2C, 0x21, 0x8D, 0x2D, 0x21});  // BG1 on both screens
        add({0xA9, 0x01, 0x8D, 0x33, 0x21});                    // SETINI: interlace
        add({0xA9, 0x0F, 0x8D, 0x00, 0x21, 0x80, 0xFE});
        Snes snes;
        std::string error;
        check(snes.loadRomData(chipCart(0x8000, code, "INTERLACE TEST", 0x00, 0), &error), "snes: interlace program loads");
        for (int i = 0; i < 4; ++i) snes.runFrame();
        const VideoFrame& f = snes.frame();
        if (mode == 1) {
            check(f.interlaced && f.height == 448 && f.width == 256 && f.aspectLines == 224,
                  "snes: an interlaced frame has 448 rows");
            check(f.pixel(1, 0) == f.pixel(1, 1) && f.pixel(1, 2) == f.pixel(1, 3) && f.pixel(1, 0) != f.pixel(1, 2),
                  "snes: in mode 1 each line fills both of its rows");
        } else {
            check(f.interlaced && f.height == 448 && f.width == 512, "snes: mode 5 interlaced: 512 x 448");
            check(f.pixel(1, 0) != f.pixel(1, 1) && f.pixel(1, 0) == f.pixel(1, 2) && f.pixel(1, 1) == f.pixel(1, 3),
                  "snes: in mode 5 the two fields weave the background's lines");
        }
    }
}

// The synthesizer. Two small programs play a C major scale from C5, a quarter of a
// second a note: the Game Boy's on its first square with a noise hit on each, the NES's
// on its first pulse with the triangle two octaves down and a noise hit. Without a
// SoundFont the synthesizer still sends its events, which the log shows.
std::vector<uint8_t> gameBoyScale() {
    std::vector<uint8_t> rom = gameBoyRom(false);
    static const uint8_t code[] = {
        0x3E, 0x80, 0xE0, 0x26, 0x3E, 0x77, 0xE0, 0x24, 0x3E, 0xFF, 0xE0, 0x25, 0x21, 0x96, 0x01, 0x2A, 0x5F, 0x2A,
        0x57, 0xFE, 0xFF, 0x28, 0xF5, 0x3E, 0x80, 0xE0, 0x11, 0x3E, 0xF3, 0xE0, 0x12, 0x7B, 0xE0, 0x13, 0x7A, 0xF6,
        0x80, 0xE0, 0x14, 0x3E, 0xF1, 0xE0, 0x21, 0x3E, 0x45, 0xE0, 0x22, 0x3E, 0x80, 0xE0, 0x23, 0x06, 0x0F, 0xF0,
        0x44, 0xFE, 0x90, 0x20, 0xFA, 0xF0, 0x44, 0xFE, 0x90, 0x28, 0xFA, 0x05, 0x20, 0xF1, 0x18, 0xC9, 0x06, 0x07,
        0x21, 0x07, 0x39, 0x07, 0x44, 0x07, 0x59, 0x07, 0x6B, 0x07, 0x7B, 0x07, 0x83, 0x07, 0xFF, 0xFF};
    const uint8_t start[] = {0x00, 0xC3, 0x50, 0x01};  // NOP; JP 0150
    std::copy(std::begin(start), std::end(start), rom.begin() + 0x100);
    std::copy(std::begin(code), std::end(code), rom.begin() + 0x150);
    uint8_t sum = 0;
    for (int i = 0x134; i < 0x14D; ++i) sum = static_cast<uint8_t>(sum - rom[static_cast<size_t>(i)] - 1);
    rom[0x14D] = sum;
    return rom;
}

std::vector<uint8_t> nesScale() {
    static const uint8_t code[] = {
        0x78, 0xD8, 0xA2, 0x40, 0x8E, 0x17, 0x40, 0xA2, 0xFF, 0x9A, 0xA9, 0x0F, 0x8D, 0x15, 0x40, 0xA0, 0x00, 0xA9,
        0x84, 0x8D, 0x00, 0x40, 0xA9, 0x00, 0x8D, 0x01, 0x40, 0xB9, 0x5D, 0xC0, 0x8D, 0x02, 0x40, 0xB9, 0x65, 0xC0,
        0x09, 0x08, 0x8D, 0x03, 0x40, 0xA9, 0xA0, 0x8D, 0x08, 0x40, 0xB9, 0x6D, 0xC0, 0x8D, 0x0A, 0x40, 0xB9, 0x75,
        0xC0, 0x09, 0x08, 0x8D, 0x0B, 0x40, 0xA9, 0x02, 0x8D, 0x0C, 0x40, 0xA9, 0x03, 0x8D, 0x0E, 0x40, 0xA9, 0x08,
        0x8D, 0x0F, 0x40, 0xA2, 0x0F, 0x2C, 0x02, 0x20, 0x10, 0xFB, 0xCA, 0xD0, 0xF8, 0xC8, 0xC0, 0x08, 0xD0, 0xB7,
        0x4C, 0x0F, 0xC0, 0xD5, 0xBD, 0xA9, 0x9F, 0x8E, 0x7E, 0x70, 0x6A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xAB, 0x7C, 0x52, 0x3F, 0x1C, 0xFD, 0xE1, 0xD5, 0x01, 0x01, 0x01, 0x01, 0x01};
    std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<uint8_t> prg(0x4000, 0);
    std::copy(std::begin(code), std::end(code), prg.begin());
    for (size_t v = 0x3FFA; v < 0x4000; v += 2) prg[v] = 0x00, prg[v + 1] = 0xC0;
    rom.insert(rom.end(), prg.begin(), prg.end());
    rom.resize(rom.size() + 0x2000, 0);
    return rom;
}

bool logHas(const std::vector<std::string>& log, const std::string& line) {
    return std::find(log.begin(), log.end(), line) != log.end();
}

double soundLevel(const std::vector<int16_t>& s) {
    double sum = 0;
    for (size_t i = 0; i + 1 < s.size(); i += 2) sum += std::fabs(static_cast<double>(s[i]) - s[i > 2 ? i - 2 : 0]);
    return s.empty() ? 0 : sum / static_cast<double>(s.size() / 2);
}

// A Game Boy program with a sound driver of its own, as games have: called on every
// vertical blank, it plays the song whose number is written to C000 (1-3, each a
// little loop of notes on the two squares), and clears it.
std::vector<uint8_t> gameBoySongs() {
    std::vector<uint8_t> rom = gameBoyRom(false);
    auto put = [&](size_t at, std::initializer_list<uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), rom.begin() + static_cast<long>(at)); };
    put(0x40, {0xF5, 0xC5, 0xD5, 0xE5, 0xCD, 0x00, 0x02, 0xE1, 0xD1, 0xC1, 0xF1, 0xD9});  // the vertical blank calls it
    put(0x100, {0x00, 0xC3, 0x50, 0x01});
    put(0x150, {0xF3, 0x31, 0xFE, 0xFF,                    // DI, LD SP,FFFE
                0x3E, 0x80, 0xE0, 0x26, 0x3E, 0x77, 0xE0, 0x24, 0x3E, 0xFF, 0xE0, 0x25,
                0x3E, 0x80, 0xE0, 0x11, 0x3E, 0xF0, 0xE0, 0x12, 0x3E, 0x80, 0xE0, 0x16, 0x3E, 0xF0, 0xE0, 0x17,
                0x3E, 0x01, 0xEA, 0x00, 0xC0,              // the game asks for song 1
                0x3E, 0x01, 0xEA, 0x04, 0xC0,
                0x3E, 0x01, 0xE0, 0xFF, 0xFB,              // vertical blank on, EI
                0x76, 0x00, 0x18, 0xFC});                  // HALT, NOP, JR back
    put(0x200, {0xFA, 0x00, 0xC0, 0xA7, 0x28, 0x19,      // a request?
                0x6F, 0x26, 0x00, 0x29, 0x11, 0xFE, 0x02, 0x19, 0x2A, 0xEA, 0x01, 0xC0, 0x7E, 0xEA, 0x02, 0xC0,
                0xAF, 0xEA, 0x00, 0xC0, 0x3E, 0x01, 0xEA, 0x04, 0xC0,
                0xFA, 0x04, 0xC0, 0x3D, 0xEA, 0x04, 0xC0, 0xC0,  // wait for the next step
                0xFA, 0x01, 0xC0, 0x6F, 0xFA, 0x02, 0xC0, 0x67, 0x2A, 0xFE, 0xFF, 0x20, 0x04, 0x2A, 0x66, 0x6F, 0x2A,
                0xE0, 0x13, 0x2A, 0xF6, 0x80, 0xE0, 0x14, 0x2A, 0xE0, 0x18, 0x2A, 0xF6, 0x80, 0xE0, 0x19,
                0x2A, 0xEA, 0x04, 0xC0, 0x7D, 0xEA, 0x01, 0xC0, 0x7C, 0xEA, 0x02, 0xC0, 0xC9});
    put(0x300, {0x20, 0x03, 0x40, 0x03, 0x60, 0x03});  // the songs
    put(0x320, {0x0A, 6, 0x83, 5, 32, 0x42, 6, 0xC1, 5, 32, 0x72, 6, 0x0A, 6, 32, 0x89, 6, 0x42, 6, 32, 0xFF, 0x20, 0x03});
    put(0x340, {0x83, 5, 0x16, 4, 36, 0x0A, 6, 0x83, 5, 36, 0x16, 4, 0x0A, 6, 36, 0x42, 6, 0x16, 4, 36, 0xFF, 0x40, 0x03});
    put(0x360, {0xC1, 5, 0x0A, 6, 30, 0x9D, 6, 0x72, 6, 30, 0x0A, 6, 0xC1, 5, 30, 0x72, 6, 0x89, 6, 30, 0xB2, 6, 0x9D,
                6, 30, 0xFF, 0x60, 0x03});
    uint8_t sum = 0;
    for (int i = 0x134; i < 0x14D; ++i) sum = static_cast<uint8_t>(sum - rom[static_cast<size_t>(i)] - 1);
    rom[0x14D] = sum;
    return rom;
}

void testSongRipper() {
    SongRipper::Options options;
    options.traceSeconds = 6;
    SongRipper::Progress progress;
    std::vector<SongRipper::Song> songs;
    std::string error, report;
    const bool ok = SongRipper::run(gameBoySongs(), options, &progress, &songs, &error, &report);
    check(ok && songs.size() == 3, "songs: the three songs of the driver, from the ROM alone");
    if (!ok) std::printf("     %s\n%s", error.c_str(), report.c_str());
    check(report.find("byte C000") != std::string::npos, "songs: asked for with the byte the game writes");
    const double loops[3] = {128 / 59.73, 144 / 59.73, 150 / 59.73};
    for (size_t i = 0; i < songs.size() && i < 3; ++i) {
        check(songs[i].number == static_cast<int>(i + 1) && std::fabs(songs[i].loopSeconds - loops[i]) < 0.05,
              "songs: each with its loop");
        VgmFile f;
        check(f.parse(songs[i].vgz, &error) && f.loop > 0, "songs: as a VGM that loops");
    }
    // Played back, the first is its notes, over and over.
    if (!songs.empty()) {
        VgmFile f;
        f.parse(songs[0].vgz, &error);
        VgmPlayer player;
        player.load(f);
        SynthMusic synth;
        std::vector<std::string> log;
        synth.setLog(&log);
        player.setSynth(&synth, 0);
        std::vector<int16_t> out;
        for (int i = 0; i < 400; ++i) player.play(1.0 / 60.0, 44100, out);
        check(!player.finished() && std::count(log.begin(), log.end(), "0 on 60") >= 2,
              "songs: played back, the first song's notes come round again");
    }
    // How the game asks for each, kept with it: as it is played, the synthesizer knows by
    // that which song is playing, even when another has the same instruments.
    check(songs.size() == 3 && songs[0].request == "byte 0" && songs[2].request == "byte 0",
          "songs: each knows how the game asks for it");
    if (songs.size() == 3) {
        VgmFile f;
        f.parse(songs[0].vgz, &error);
        std::set<uint32_t> in;
        for (const auto& [fp, seen] : VgmPlayer::instruments(f)) in.insert(fp);
        std::vector<SynthMusic::Song> list(2);
        list[0].instruments = list[1].instruments = in;  // told apart by the number alone
        list[0].request = list[1].request = songs[0].request;
        list[0].number = 3;
        list[1].number = songs[0].number;  // the one the game asks for as it starts
        for (uint32_t fp : in) {
            list[0].assigned[fp].program = 20;
            list[1].assigned[fp].program = 10;
        }
        GameBoy gb;
        check(gb.loadRomData(gameBoySongs(), &error), "songs: the game loads, to be played");
        gb.setSampleRate(44100);
        SynthMusic synth;
        std::vector<std::string> log;
        synth.setLog(&log);
        synth.setSongs(list);
        SongWatcher watcher;
        check(watcher.attach(&gb, &synth, {{list[0].request, 3}, {list[1].request, list[1].number}}),
              "songs: the watcher takes the game");
        gb.setSynth(&synth, 0);
        for (int i = 0; i < 120; ++i) gb.runFrame();
        check(synth.currentSong() == 1 && logHas(log, "0 program 10") && !logHas(log, "0 program 20"),
              "songs: the song the game asks for is the one heard, by its number");
        watcher.detach();
        gb.setSynth(nullptr, 0);
    }
    SongRipper::Progress none;
    songs.clear();
    check(!SongRipper::run(gameBoyScale(), options, &none, &songs, &error) && !error.empty(),
          "songs: a program without a driver has none");
}

// Exportar a MP3: a song played through, round its loop and faded out, as an MP3.
void testSongExport() {
    SongRipper::Options options;
    options.traceSeconds = 6;
    SongRipper::Progress progress;
    std::vector<SongRipper::Song> songs;
    std::string error;
    VgmFile f;
    if (!SongRipper::run(gameBoySongs(), options, &progress, &songs, &error) || songs.empty() || !f.parse(songs[0].vgz, nullptr)) {
        check(false, "export: a song to export");
        return;
    }
    SongRender how;
    how.loops = 3;
    how.fadeSeconds = 2;
    const double loop = f.loopSamples / 44100.0, intro = f.seconds() - loop;
    check(std::fabs(renderedSeconds(f, how) - (intro + 3 * loop + 2)) < 0.01, "export: its start, three loops and the fade");
    std::vector<int16_t> pcm;
    std::atomic<float> done{0};
    SynthMusic synth;  // no SoundFont: the chip's sound alone, as it would be without one
    check(renderSong(f, nullptr, 100, how, &pcm, &done) && pcm.size() == static_cast<size_t>(std::llround(renderedSeconds(f, how) * 44100)) * 2 &&
              done == 1.0f,
          "export: played to its end");
    int loud = 0;
    for (size_t i = 0; i < pcm.size() / 2; ++i) loud = std::max(loud, std::abs(static_cast<int>(pcm[i])));
    check(loud > 1000 && pcm.back() == 0 && std::abs(pcm[pcm.size() - 2]) < 50, "export: it sounds, and fades out");
    std::atomic<bool> stop{true};
    check(!renderSong(f, &synth, 0, how, &pcm, nullptr, &stop), "export: it can be stopped");

    const std::vector<uint8_t> mp3 = encodeMp3(std::vector<int16_t>(pcm.begin(), pcm.begin() + 44100 * 2 * 2), 44100, 192,
                                               {"Canción 01", "Juego", "", 1});
    const size_t id3 = mp3.size() > 10 ? 10 + (mp3[6] << 21 | mp3[7] << 14 | mp3[8] << 7 | mp3[9]) : 0;
    check(mp3.size() > id3 + 4 && std::memcmp(mp3.data(), "ID3", 3) == 0 && mp3[id3] == 0xFF && (mp3[id3 + 1] & 0xE0) == 0xE0,
          "export: an MP3, with its tag");
    // Two seconds at 192 kbit/s.
    check(mp3.size() > id3 + 44000 && mp3.size() < id3 + 52000, "export: of the size of its bit rate");
    check(encodeMp3(pcm, 44100, 191, {}).empty(), "export: not at a bit rate MP3 has not");
}

// The Game Boy's music recorded to a VGM and played back without the game.
void testVgm() {
    GameBoy gb;
    std::string error;
    check(gb.loadRomData(gameBoyScale(), &error), "vgm: the scale loads");
    gb.setSampleRate(44100);
    for (int i = 0; i < 10; ++i) gb.runFrame();
    VgmWriter writer;
    check(gb.recordMusic(&writer) && writer.recording(), "vgm: the Game Boy's music can be recorded");
    VgmWriter::Mark loop;
    for (int i = 0; i < 200; ++i) {
        if (i == 100) loop = writer.mark(0);
        gb.runFrame();
    }
    gb.recordMusic(nullptr);
    const double seconds = writer.seconds();
    check(seconds > 3.2 && seconds < 3.5, "vgm: as long as the frames recorded");
    const std::vector<uint8_t> bytes = writer.finish({"Escala", "Prueba", ""}, nullptr, &loop);
    check(bytes.size() > 18 && bytes[0] == 0x1F && bytes[1] == 0x8B, "vgm: written gzip-compressed");
    VgmFile file;
    check(file.parse(bytes, &error) && file.gbClock == 4194304 && file.title == "Escala" && file.game == "Prueba",
          "vgm: it reads back, with its tag");
    check(file.loop > 0 && file.loopSamples > 0 && file.loopSamples < file.samples, "vgm: with its loop");

    VgmPlayer player;
    player.load(file);
    SynthMusic synth;
    std::vector<std::string> log;
    synth.setLog(&log);
    player.setSynth(&synth, 0);
    std::vector<int16_t> out;
    for (int i = 0; i < 200; ++i) player.play(1.0 / 60.0, 44100, out);
    check(out.size() > 2 * 44100 * 3, "vgm: it plays");
    bool scale = true;
    for (int n : {72, 74, 76, 77, 79, 81, 83, 84}) scale = scale && logHas(log, "0 on " + std::to_string(n));
    check(scale, "vgm: the scale, through the synthesizer as from the game");
    for (int i = 0; i < 200; ++i) player.play(1.0 / 60.0, 44100, out);
    check(!player.finished() && player.position() > seconds, "vgm: it loops past its end");

    VgmFile bad;
    check(!bad.parse({1, 2, 3}, &error) && !error.empty(), "vgm: anything else is not one");

    // The NES's, the same.
    Nes nes;
    check(nes.loadRomData(nesScale(), &error), "vgm: the NES's scale loads");
    nes.setSampleRate(44100);
    VgmWriter nesWriter;
    check(nes.recordMusic(&nesWriter) && nesWriter.recording(), "vgm: the NES's music can be recorded");
    for (int i = 0; i < 160; ++i) nes.runFrame();
    nes.recordMusic(nullptr);
    VgmFile nesFile;
    check(nesFile.parse(nesWriter.finish({"Escala", "Prueba", ""}), &error) && nesFile.nesClock == 1789773 && !nesFile.gbClock,
          "vgm: the NES's reads back, for its chip");
    VgmPlayer nesPlayer;
    nesPlayer.load(nesFile);
    SynthMusic nesSynth;
    std::vector<std::string> nesLog;
    nesSynth.setLog(&nesLog);
    nesPlayer.setSynth(&nesSynth, 0);
    std::vector<int16_t> nesOut;
    for (int i = 0; i < 160; ++i) nesPlayer.play(1.0 / 60.0, 44100, nesOut);
    bool nesScaleHeard = true;
    for (int n : {72, 74, 76, 77, 79, 81, 83, 84}) nesScaleHeard = nesScaleHeard && logHas(nesLog, "0 on " + std::to_string(n));
    check(nesScaleHeard && logHas(nesLog, "2 on 48"), "vgm: the NES's scale played back, pulse and triangle");
}

// The Partitura's notes, with only the chip heard: the synthesizer follows the music and
// writes each pitched note down, sends nothing, and leaves the noise out.
void testSynthScore() {
    SynthMusic synth;
    std::vector<std::string> log;
    synth.setLog(&log);
    synth.setClock(1000);
    synth.setFollowOnly(true);
    const uint32_t lead = SynthMusic::fingerprint(SynthMusic::Kind::Pulse, 1);
    const uint32_t noise = SynthMusic::fingerprint(SynthMusic::Kind::Noise, 2);
    uint32_t triggers = 0;
    auto frame = [&](uint64_t clock, double note, bool keyed, bool sounding = true) {
        synth.beginFrame(clock);
        SynthMusic::VoiceState s;
        s.sounding = sounding;
        s.amplitude = 0.8;
        s.note = note;
        s.fingerprint = lead;
        if (keyed) s.triggers = ++triggers, s.keyed = true;
        else s.triggers = triggers;
        synth.update(0, s, clock);
        SynthMusic::VoiceState n;
        n.sounding = true;
        n.amplitude = 0.5;
        n.fingerprint = noise;
        n.triggers = triggers;
        synth.update(3, n, clock);
        std::vector<int16_t> out;
        synth.endFrame(clock + 10, out, 0, 8000);
    };
    frame(0, 60, true);
    frame(100, 60.3, false);  // a vibrato: the same note
    frame(200, 64, true);
    frame(300, 64, false, false);
    const plum::Score& score = synth.score();
    check(score.size() == 2 && score[0].note == 60 && score[1].note == 64 && score[0].voice == 0,
          "synth score: the pulse's two notes, and nothing for the noise");
    check(score[0].start == 0 && score[0].end == 200 && score[1].start == 200 && score[1].end == 300,
          "synth score: each note from its start to the next or to its end");
    check(log.empty(), "synth score: following only, nothing goes to the synthesizer");
    check(synth.chipVoices() == SynthMusic::kAllVoices, "synth score: following only, the chip plays every voice");
    frame(50, 62, true);  // back in time (a savestate)
    check(synth.score().size() == 1 && synth.score()[0].note == 62, "synth score: going back starts it again");
}

void testSynth() {
    using Kind = SynthMusic::Kind;
    {
        SynthMusic::Traits t;
        SynthMusic::Heard heard;
        t.kind = Kind::Noise;
        t.noise = 14;
        check(SynthMusic::suggest(t, heard).drum == 42, "synth: a high, short noise is a closed hi-hat");
        t.noise = 2;
        check(SynthMusic::suggest(t, heard).drum == 36, "synth: a low noise, a bass drum");
        t.noise = 14;
        SynthMusic::Heard rung;  // a sound effect held on the hat's noise, three times: still a hat
        rung.notes = rung.held = 3;
        rung.heldSeconds = 1.2;
        check(SynthMusic::suggest(t, rung).drum == 42, "synth: a few long notes on a high noise are not yet a cymbal");
        rung.notes = rung.held = 6;
        rung.heldSeconds = 2.4;
        check(SynthMusic::suggest(t, rung).drum == 46, "synth: many long ones are an open hat");
        t.noise = 2;
        t.kind = Kind::Pulse;
        for (int i = 0; i < 10; ++i) heard.add(40);
        check(SynthMusic::suggest(t, heard).program == 33, "synth: a pulse in the bass register is a (finger) bass");
        t.kind = Kind::Triangle;
        check(SynthMusic::suggest(t, heard).program == 33, "synth: the triangle down there, a bass");
        SynthMusic::Heard high;
        for (int i = 0; i < 10; ++i) high.add(76);
        t.kind = Kind::Pulse;
        t.duty = 0;
        check(SynthMusic::suggest(t, high).program == 68, "synth: a 12.5% pulse is an oboe");
        t.duty = 2;
        check(SynthMusic::suggest(t, high).program == 71, "synth: a square, a clarinet");
        t.kind = Kind::Wave;
        for (int i = 0; i < 32; ++i)
            t.wave[static_cast<size_t>(i)] = static_cast<uint8_t>(std::lround(7.5 + 7.5 * std::sin(i * 3.14159265 / 16)));
        check(SynthMusic::suggest(t, high).program == 73, "synth: a sine wave is a flute");
        for (int i = 0; i < 32; ++i) t.wave[static_cast<size_t>(i)] = static_cast<uint8_t>(i / 2);
        check(SynthMusic::suggest(t, high).program == 48, "synth: a saw wave, strings");
        // A voice with the bass and the tune both (Kirby's Dream Land's wave channel): not a
        // synth bass, which dies away by itself and cuts the tune's held notes short.
        SynthMusic::Heard both;
        for (int i = 0; i < 12; ++i) both.add(36);
        for (int i = 0; i < 8; ++i) both.add(76);
        check(SynthMusic::suggest(t, both).program == 70, "synth: a wave playing bass and tune holds its notes");
        SynthMusic::Heard bass;
        for (int i = 0; i < 19; ++i) bass.add(36);
        bass.add(76);
        check(SynthMusic::suggest(t, bass).program == 33,
              "synth: a wave that is nearly all bass stays a bass");
    }
    {
        SynthMusic::Assignments a;
        a[0x12345678].program = 40;
        a[0x12345678].octave = -1;
        a[0x12345678].volume = 80;
        a[0x2ABCDEF0].drum = 38;
        a[0x30000001].original = true;
        check(SynthMusic::parseAssignments(SynthMusic::formatAssignments(a)) == a,
              "synth: the assignments read back as they were written");
    }

    // The Game Boy.
    {
        GameBoy gb;
        std::string error;
        check(gb.loadRomData(gameBoyScale(), &error), "synth: the Game Boy's scale loads");
        gb.setSampleRate(44100);
        for (int i = 0; i < 40; ++i) gb.runFrame();
        const double chip = soundLevel(gb.audio().samples());
        gb.audio().clearSamples();
        SynthMusic synth;
        std::vector<std::string> log;
        synth.setLog(&log);
        gb.setSynth(&synth, 0);
        for (int i = 0; i < 160; ++i) gb.runFrame();
        bool scale = true;
        for (int n : {72, 74, 76, 77, 79, 81, 83, 84}) scale = scale && logHas(log, "0 on " + std::to_string(n));
        check(scale, "synth: the Game Boy's square plays the scale, note by note");
        check(logHas(log, "0 program 71"), "synth: on a clarinet, as a square");
        check(logHas(log, "9 on 36"), "synth: and its noise on the drum channel");
        check(!logHas(log, "0 on 73") && !logHas(log, "0 on 75"), "synth: without notes in between");
        check(soundLevel(gb.audio().samples()) < chip / 20, "synth: the chip's own sound of it is silenced");
        SynthMusic::Assignments original;
        for (const auto& [fp, seen] : synth.seen())
            if (seen.kind == Kind::Pulse) original[fp].original = true;
        synth.setAssignments(original);
        gb.audio().clearSamples();
        for (int i = 0; i < 40; ++i) gb.runFrame();
        check((synth.chipVoices() & 1) && soundLevel(gb.audio().samples()) > chip / 3,
              "synth: an instrument left original is heard from the chip");
        // Listening to one instrument: the rest stay silent, on the chip too.
        synth.setAssignments({});
        uint32_t pulse = 0;
        std::set<uint32_t> others;
        for (const auto& [fp, seen] : synth.seen()) {
            if (seen.kind == Kind::Pulse) pulse = fp;
            else others.insert(fp);
        }
        synth.setListening(0, others);
        log.clear();
        for (int i = 0; i < 40; ++i) gb.runFrame();
        bool drums = false;
        for (const std::string& l : log) drums = drums || l.rfind("9 on", 0) == 0;
        check(pulse && !drums && (synth.silentVoices() & 8),
              "synth: hearing only one instrument silences the others, on the chip too");
        synth.setListening(0, {});
        check(!synth.silentVoices(), "synth: and everything is heard again after");
        gb.setSynth(nullptr, 0);
        log.clear();
        for (int i = 0; i < 30; ++i) gb.runFrame();
        check(log.empty(), "synth: taken off, it hears nothing more");
    }

    // The NES.
    {
        Nes nes;
        std::string error;
        check(nes.loadRomData(nesScale(), &error), "synth: the NES's scale loads");
        nes.setSampleRate(44100);
        SynthMusic synth;
        std::vector<std::string> log;
        synth.setLog(&log);
        nes.setSynth(&synth, 0);
        for (int i = 0; i < 160; ++i) nes.runFrame();
        bool scale = true, bass = true;
        for (int n : {72, 74, 76, 77, 79, 81, 83, 84}) {
            scale = scale && logHas(log, "0 on " + std::to_string(n));
            bass = bass && logHas(log, "2 on " + std::to_string(n - 24));
        }
        check(scale, "synth: the NES's pulse plays the scale");
        check(bass, "synth: and the triangle its bass line, two octaves down");
        check(logHas(log, "2 program 33"), "synth: on a bass guitar");
        check(logHas(log, "9 on 38") || logHas(log, "9 on 42") || logHas(log, "9 on 36"), "synth: the noise on the drums");
    }

    // What is chosen for a song alone sounds when the game plays that song, told by its
    // instruments; the game's choices in the rest.
    {
        SynthMusic synth;
        std::vector<std::string> log;
        synth.setLog(&log);
        synth.setClock(1000);
        const uint32_t leadA = SynthMusic::fingerprint(Kind::Pulse, 1), leadB = SynthMusic::fingerprint(Kind::Pulse, 2);
        const uint32_t leadC = SynthMusic::fingerprint(Kind::Pulse, 4);
        const uint32_t bass = SynthMusic::fingerprint(Kind::Triangle, 3);  // in every song
        SynthMusic::Assignments game;
        game[bass].program = 30;
        synth.setAssignments(game);
        std::vector<SynthMusic::Song> songs(3);
        songs[0].instruments = {leadA, bass};
        songs[0].assigned[bass].program = 10;
        songs[1].instruments = {leadB, bass};
        songs[1].assigned[bass].program = 20;
        songs[2].instruments = {leadC, bass};  // nothing chosen for it alone
        synth.setSongs(songs);
        uint32_t triggers = 0;
        uint64_t clock = 0;
        auto play = [&](uint32_t lead) {
            for (int n = 0; n < 4; ++n, clock += 250) {
                synth.beginFrame(clock);
                SynthMusic::VoiceState s;
                s.sounding = true;
                s.amplitude = 0.8;
                s.note = 60 + n;
                s.triggers = ++triggers;
                s.keyed = true;
                s.fingerprint = lead;
                synth.update(0, s, clock);
                s.note = 36 + n;
                s.fingerprint = bass;
                synth.update(2, s, clock);
                std::vector<int16_t> out;
                synth.endFrame(clock + 250, out, 0, 8000);
            }
        };
        play(leadA);
        check(synth.currentSong() == 0 && logHas(log, "2 program 10"), "synth: the first song's bass, chosen for it alone");
        log.clear();
        clock += 10000;  // the next song, a while later
        play(leadB);
        check(synth.currentSong() == 1 && logHas(log, "2 program 20"), "synth: the second song's, chosen for it");
        log.clear();
        clock += 10000;
        play(leadC);
        check(synth.currentSong() == 2 && logHas(log, "2 program 30"), "synth: a song with nothing of its own, the game's");
    }
}

// The SNES's synthesizer: a looped sine of 32 samples a cycle (1000 Hz at 32 kHz) in BRR,
// and a burst of noise that does not loop, played on the DSP itself.
std::vector<uint8_t> brrBlocks(const std::vector<int>& pcm, bool loop) {
    std::vector<uint8_t> out;
    for (size_t b = 0; b < pcm.size() / 16; ++b) {
        const bool last = b + 1 == pcm.size() / 16;
        out.push_back(static_cast<uint8_t>(10 << 4 | (last ? (loop ? 3 : 1) : 0)));  // shift 10, filter 0
        for (int i = 0; i < 16; i += 2) {
            auto nibble = [&](int v) { return std::clamp(static_cast<int>(std::lround(v / 1024.0)), -8, 7) & 15; };
            out.push_back(static_cast<uint8_t>(nibble(pcm[b * 16 + static_cast<size_t>(i)]) << 4 |
                                               nibble(pcm[b * 16 + static_cast<size_t>(i) + 1])));
        }
    }
    return out;
}

void testSnesSynth() {
    using Kind = SynthMusic::Kind;
    auto ram = std::make_unique<std::array<uint8_t, 0x10000>>();
    std::vector<int> sine, noise;
    for (int i = 0; i < 64; ++i) sine.push_back(static_cast<int>(6000 * std::sin(i * 2 * 3.14159265358979 / 32)));
    std::mt19937 rng(7);
    for (int i = 0; i < 1600; ++i) noise.push_back(static_cast<int>(rng() % 12000) - 6000);
    const std::vector<uint8_t> a = brrBlocks(sine, true), b = brrBlocks(noise, false);
    std::copy(a.begin(), a.end(), ram->begin() + 0x1000);
    std::copy(b.begin(), b.end(), ram->begin() + 0x2000);
    // The directory at 0x0300: sample 0 the sine (looping to its start), 1 the noise.
    const uint8_t dir[8] = {0x00, 0x10, 0x00, 0x10, 0x00, 0x20, 0x00, 0x20};
    std::copy(std::begin(dir), std::end(dir), ram->begin() + 0x300);

    size_t loopIndex = 9;
    bool looped = false;
    std::vector<int16_t> pcm = snes::Dsp::decodeSample(*ram, 0x1000, 0x1000, &loopIndex, &looped);
    check(pcm.size() == 64 && looped && loopIndex == 0, "snes synth: a looped BRR sample decodes whole");
    SynthMusic::Traits traits;
    const double hz = SynthMusic::analyzeSample(pcm.data(), pcm.size(), loopIndex, looped, 32000.0, &traits);
    check(std::fabs(hz - 1000) < 5 && traits.pitched && traits.fundamental > 0.8,
          "snes synth: its note is found, 1000 Hz, nearly all fundamental");
    pcm = snes::Dsp::decodeSample(*ram, 0x2000, 0x2000, &loopIndex, &looped);
    SynthMusic::analyzeSample(pcm.data(), pcm.size(), loopIndex, looped, 32000.0, &traits);
    check(!looped && !traits.pitched, "snes synth: a burst of noise has no pitch");
    check(SynthMusic::suggest(traits, SynthMusic::Heard{}).drum >= 35, "snes synth: and is a drum");

    snes::Dsp dsp(*ram);
    dsp.power();
    std::vector<int16_t> out;
    auto w = [&](int r, int v) { dsp.write(static_cast<uint8_t>(r), static_cast<uint8_t>(v)); };
    w(0x6C, 0x20);  // FLG: out of reset and mute, echo writes off
    w(0x0C, 127), w(0x1C, 127), w(0x5D, 0x03);
    // Voice 0: the sine at 440 Hz (pitch 0x0709), voice 1 the noise sample, louder on the right.
    w(0x00, 100), w(0x01, 100), w(0x02, 0x09), w(0x03, 0x07), w(0x04, 0), w(0x05, 0x8F), w(0x06, 0xE0);
    w(0x10, 30), w(0x11, 120), w(0x12, 0x00), w(0x13, 0x10), w(0x14, 1), w(0x15, 0x8F), w(0x16, 0xE0);
    SynthMusic synth;
    std::vector<std::string> log;
    synth.setLog(&log);
    synth.setClock(32000);
    uint64_t clock = 0;
    auto run = [&](int samples) {
        for (int i = 0; i < samples; ++i) {
            dsp.sample(out);
            if (++clock % 64) continue;
            for (int v = 0; v < 2; ++v) {
                SynthMusic::VoiceState s;
                dsp.musicVoice(v, s);
                synth.update(v, s, clock);
            }
        }
    };
    w(0x4C, 0x03);  // KON both
    run(3200);
    check(logHas(log, "0 on 69"), "snes synth: the sine plays A 440 on its own MIDI channel");
    bool drum = false;
    for (const std::string& l : log) drum = drum || l.rfind("9 on ", 0) == 0;
    check(drum, "snes synth: the noise sample on the drums");
    check(logHas(log, "0 program 73"), "snes synth: a looped sine is a flute");
    w(0x4C, 0x00);
    w(0x5C, 0x01);  // KOFF voice 0
    run(320);
    check(logHas(log, "0 off 69"), "snes synth: a key off ends the note");
    w(0x5C, 0x00);
    // The same note again: a key on is a new note even at the same pitch.
    const size_t ons = static_cast<size_t>(std::count(log.begin(), log.end(), std::string("0 on 69")));
    w(0x4C, 0x01);
    run(640);
    check(static_cast<size_t>(std::count(log.begin(), log.end(), std::string("0 on 69"))) == ons + 1,
          "snes synth: a key on plays it again");
    // A slide without a key on bends the note.
    log.clear();
    w(0x4C, 0x00);
    w(0x03, 0x07), w(0x02, 0x80);  // a little higher
    run(320);
    bool bent = false;
    for (const std::string& l : log) bent = bent || l.rfind("0 bend ", 0) == 0;
    check(bent && !logHas(log, "0 on 69") && !logHas(log, "0 on 70"), "snes synth: a slide bends the note");
    (void)Kind::Sample;

    // The rules for a sample, by how the chip's envelope plays it.
    SynthMusic::Traits t;
    t.kind = Kind::Sample;
    t.looped = true;
    t.fundamental = 0.95;
    t.brightness = 0.1;
    SynthMusic::Heard heard;
    for (int i = 0; i < 10; ++i) heard.add(i % 2 ? 67 : 72);
    heard.held = 10;
    heard.heldSeconds = 5;
    check(SynthMusic::suggest(t, heard).program == 73, "snes rules: a held sine is a flute");
    heard.decayed = 10;
    check(SynthMusic::suggest(t, heard).program == 46, "snes rules: a sine that dies away is a harp");
    heard.decayed = 0, heard.swelled = 10;
    check(SynthMusic::suggest(t, heard).program == 52, "snes rules: a sine that swells is a choir");
    heard.swelled = 0, heard.decayed = 10;
    t.fundamental = 0.4;
    check(SynthMusic::suggest(t, heard).program == 0, "snes rules: a rich sound that dies away is a piano");
    SynthMusic::Traits hiss = t;
    hiss.pitched = false;
    hiss.brightness = 0.4;
    SynthMusic::Heard hats;
    hats.notes = 20, hats.held = 20, hats.heldSeconds = 2;
    check(SynthMusic::suggest(hiss, hats).drum == 42, "snes rules: a short looped noise is a hi-hat");
    hats.heldSeconds = 20;
    check(SynthMusic::suggest(hiss, hats).drum == 49, "snes rules: a long one a crash");
    SynthMusic::Traits rough = hiss;
    rough.looped = false, rough.seconds = 0.08, rough.roughHz = 1000;
    SynthMusic::Heard tune;
    for (int n = 0; n < 40; ++n) tune.add(60 + n % 15);
    check(SynthMusic::suggest(rough, tune).drum < 0 && SynthMusic::suggest(rough, tune).program == 62,
          "snes rules: a rough sound the game plays on many notes is a tune (Star Fox's brass)");
    SynthMusic::Traits conga = t;
    conga.looped = false, conga.seconds = 0.067, conga.brightness = 0.063;
    SynthMusic::Heard congas;
    for (int n = 0; n < 40; ++n) congas.add(44 + n % 4);
    check(SynthMusic::suggest(conga, congas).drum >= 35,
          "snes rules: a short dark knock on four notes is a drum, not a bass (Donkey Kong Country's)");
    SynthMusic::Traits chh = hiss;
    chh.looped = false, chh.seconds = 0.15, chh.brightness = 0.74, chh.roughHz = 310.7;  // note 63
    SynthMusic::Heard low, high;
    for (int n = 0; n < 40; ++n) low.add(54 + n % 5), high.add(84 + n % 3);
    check(SynthMusic::suggest(chh, low).drum == 44,
          "snes rules: a hiss played a fifth down is a pedal hi-hat (Donkey Kong Country's first level)");
    check(SynthMusic::suggest(chh, high).drum == 42, "snes rules: the same hiss played up is a closed hi-hat");
    {
        // A click of a hundredth of a second struck as a whole hi-hat: far softer.
        std::vector<int16_t> click(320), hat(4800);
        for (size_t i = 0; i < click.size(); ++i) click[i] = static_cast<int16_t>((i * 7919 % 2000) - 1000);
        for (size_t i = 0; i < hat.size(); ++i) hat[i] = static_cast<int16_t>((i * 7919 % 16000) - 8000);
        SynthMusic::Traits a, b;
        SynthMusic::analyzeSample(click.data(), click.size(), 0, false, 32000, &a);
        SynthMusic::analyzeSample(hat.data(), hat.size(), 0, false, 32000, &b);
        check(a.strike > 0 && a.strike * 100 < b.strike, "snes rules: a click holds far less sound than a drum");
    }
    {
        // A single cycle of 48 samples, looped: Jungle Hijinxs' whistle, at 666 Hz.
        std::vector<int16_t> cycle(48);
        for (size_t i = 0; i < cycle.size(); ++i)
            cycle[i] = static_cast<int16_t>(8000 * std::sin(2 * 3.14159265358979 * i / 48.0) + 3000 * std::sin(6 * 3.14159265358979 * i / 48.0));
        SynthMusic::Traits w;
        const double hz = SynthMusic::analyzeSample(cycle.data(), cycle.size(), 0, true, 32000, &w);
        check(w.pitched && std::abs(hz - 32000.0 / 48) < 5, "snes rules: a looped single cycle has its note (Jungle Hijinxs' whistle)");
    }
    SynthMusic::Heard hit;
    for (int n = 0; n < 40; ++n) hit.add(60 + n % 3);
    check(SynthMusic::suggest(rough, hit).drum >= 35, "snes rules: on two or three notes, a drum");
}

// A Game Boy Advance cartridge of our own (assembled with arm-none-eabi-as): it turns on
// mode 3, puts a red pixel at (10, 20), counts vblank interrupts at 0x03000004, writes 0x5A
// to SRAM byte 0x10, then in Thumb copies KEYINPUT to 0x03000000 and waits for vblank
// (swi 5), over and over.
//
//     main:  mov r0, #0x04000000 ; ldr r1, =0x0403 ; strh r1, [r0]        @ mode 3, BG2
//            ldr r2, =0x06000000+(20*240+10)*2 ; mov r1, #0x1F ; strh r1, [r2]
//            ldr r1, =irq ; ldr r2, =0x03007FFC ; str r1, [r2]           @ IRQ vector
//            mov r1, #8 ; strh r1, [r0, #4]                                @ DISPSTAT vblank IRQ
//            mov r1, #1 ; add r2, r0, #0x200 ; strh r1, [r2] ; strh r1, [r2, #8]  @ IE, IME
//            mov r2, #0x0E000000 ; mov r1, #0x5A ; strb r1, [r2, #0x10]
//            adr r1, loop + 1 ; bx r1
//     loop:  (thumb) ldr r0, =0x04000130 ; ldrh r1, [r0] ; ldr r2, =0x03000000 ; strh r1, [r2]
//            swi 5 ; b loop
//     irq:   acknowledge IF and the BIOS flags at 0x03007FF8, add 1 to 0x03000004, bx lr
//     then the "SRAM_V113" string that tells the save type.
std::vector<uint8_t> gbaProgram() {
    std::vector<uint8_t> rom(0xC0, 0);
    const uint8_t head[] = {0x2E, 0x00, 0x00, 0xEA, 0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21};
    std::memcpy(rom.data(), head, sizeof head);
    std::memcpy(rom.data() + 0xA0, "PLUMEMU TESTPLMT01", 18);
    rom[0xB2] = 0x96;
    const uint8_t code[] = {
        0x01, 0x03, 0xA0, 0xE3, 0x50, 0x10, 0x9F, 0xE5, 0xB0, 0x10, 0xC0, 0xE1, 0x4C, 0x20, 0x9F, 0xE5,
        0x1F, 0x10, 0xA0, 0xE3, 0xB0, 0x10, 0xC2, 0xE1, 0x44, 0x10, 0x9F, 0xE5, 0x44, 0x20, 0x9F, 0xE5,
        0x00, 0x10, 0x82, 0xE5, 0x08, 0x10, 0xA0, 0xE3, 0xB4, 0x10, 0xC0, 0xE1, 0x01, 0x10, 0xA0, 0xE3,
        0x02, 0x2C, 0x80, 0xE2, 0xB0, 0x10, 0xC2, 0xE1, 0xB8, 0x10, 0xC2, 0xE1, 0x0E, 0x24, 0xA0, 0xE3,
        0x5A, 0x10, 0xA0, 0xE3, 0x10, 0x10, 0xC2, 0xE5, 0x01, 0x10, 0x8F, 0xE2, 0x11, 0xFF, 0x2F, 0xE1,
        0x06, 0x48, 0x01, 0x88, 0x06, 0x4A, 0x11, 0x80, 0x05, 0xDF, 0xF9, 0xE7, 0x03, 0x04, 0x00, 0x00,
        0x94, 0x25, 0x00, 0x06, 0x34, 0x01, 0x00, 0x08, 0xFC, 0x7F, 0x00, 0x03, 0x30, 0x01, 0x00, 0x04,
        0x00, 0x00, 0x00, 0x03, 0x01, 0x03, 0xA0, 0xE3, 0x02, 0x0C, 0x80, 0xE2, 0x01, 0x10, 0xA0, 0xE3,
        0xB2, 0x10, 0xC0, 0xE1, 0x1C, 0x20, 0x9F, 0xE5, 0xB0, 0x30, 0xD2, 0xE1, 0x01, 0x30, 0x83, 0xE3,
        0xB0, 0x30, 0xC2, 0xE1, 0x10, 0x20, 0x9F, 0xE5, 0x00, 0x30, 0x92, 0xE5, 0x01, 0x30, 0x83, 0xE2,
        0x00, 0x30, 0x82, 0xE5, 0x1E, 0xFF, 0x2F, 0xE1, 0xF8, 0x7F, 0x00, 0x03, 0x04, 0x00, 0x00, 0x03,
        0x53, 0x52, 0x41, 0x4D, 0x5F, 0x56, 0x31, 0x31, 0x33, 0x00, 0x00, 0x00,
    };
    rom.insert(rom.end(), code, code + sizeof code);
    return rom;
}

void testGameBoyAdvance() {
    check(emulated(ConsoleSystem::GameBoyAdvance) && isGameFile("x.gba") && !isGameFile("missing.7z") &&
              detectSystem("game.gba") == ConsoleSystem::GameBoyAdvance,
          "gba: emulated, .gba is a game (a .7z only when it holds one)");
    const std::vector<uint8_t> rom = gbaProgram();
    check(detectSystemFromData(rom) == ConsoleSystem::GameBoyAdvance, "gba: told from its header");
    auto gba = std::make_unique<GameBoyAdvance>();
    gba->setForceHle(true);
    std::string error;
    check(gba->loadRomData(rom, &error) && gba->system() == ConsoleSystem::GameBoyAdvance &&
              gba->title() == "PLUMEMU TEST" && gba->hasSaveData() && !gba->realBios(),
          "gba: the cartridge loads, with SRAM, on the built-in BIOS");
    for (int i = 0; i < 30; ++i) gba->runFrame();
    const uint32_t vblanks = gba->peek32(0x03000004);
    check(vblanks >= 28 && vblanks <= 31, "gba: one vblank interrupt a frame");
    const VideoFrame& f = gba->frame();
    check(f.width == 240 && f.height == 160 && (f.pixel(10, 20) & 0xFFFFFF) == 0xFF0000u &&
              (f.pixel(11, 20) & 0xFFFFFF) == 0,
          "gba: the red pixel of mode 3");
    check((gba->peek32(0x03000000) & 1) == 1, "gba: A up reads 1");
    PadState a;
    a.a = true;
    gba->setPad(0, a);
    gba->runFrame();
    gba->runFrame();
    check((gba->peek32(0x03000000) & 1) == 0, "gba: A down reads 0");
    gba->setPad(0, PadState{});
    const std::vector<uint8_t> save = gba->saveData();
    check(save.size() == 0x8000 && save[0x10] == 0x5A && gba->saveDataChanged(), "gba: the SRAM byte is saved");

    std::vector<uint8_t> state;
    check(gba->saveState(state), "gba: savestate");
    auto runSome = [](GameBoyAdvance& g) {
        uint32_t h = 2166136261u;
        PadState p;
        for (int i = 0; i < 20; ++i) {
            p.a = i % 3 == 0;
            g.setPad(0, p);
            g.runFrame();
            for (int y = 0; y < 160; y += 7)
                for (int x = 0; x < 240; x += 5) h = (h ^ g.frame().pixel(x, y)) * 16777619u;
            h = (h ^ g.peek32(0x03000004) ^ g.peek32(0x03000000)) * 16777619u;
        }
        return h;
    };
    const uint32_t first = runSome(*gba);
    check(gba->loadState(state, &error) && runSome(*gba) == first, "gba: a state replays the same frames");

    const CheatDecoder decode = cheatDecoderFor(ConsoleSystem::GameBoyAdvance);
    CheatPatch patch;
    check(decode && decode("03000010:2A", &patch, &error) && patch.address == 0x03000010 && patch.value == 0x2A,
          "gba: a raw cheat code");
    check(!decode("08000000:12", &patch, &error), "gba: no cheats on ROM");
}

int main(int argc, char** argv) {
    // The headless test's cartridge with Nintendo's sound driver.
    if (argc == 3 && std::string(argv[1]) == "--write-m4a-rom") {
        const std::vector<uint8_t> rom = m4aTestRom(true);
        std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
        return 0;
    }
    testSystems();
    testConsoles();
    testTestConsole();
    testStates();
    testRewindPlayback();
    testRunAhead();
    testInputLag();
    testPlanes();
    testOneBackgroundPlanes();
    testProfiles();
    testLiveCamera();
    testCheats();
    testScreenScraper();
    testNetplay();
    testAchievements();
    testGameBoy();
    testGameBoyModels();
    testSuperGameBoy();
    testGameBoyAdvance();
    testNes();
    testSnes();
    testZapper();
    testSynthScore();
    testNetplayZapper();
    testSuperScope();
    testNecDsp();
    testSuperFx();
    testSa1();
    testObc1();
    testSdd1();
    testCx4();
    testSpc7110();
    testSnesInterlace();
    testSynth();
    testSnesSynth();
    testVgm();
    testSongRipper();
    testSongExport();
    testM4a();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
