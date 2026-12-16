// The Neo Geo core's tests. No game or BIOS of SNK's is needed: a BIOS and a cartridge of
// the tests' own (programs/, assembled into programs/programs.h) run on the machine, and
// their sets are written as zips the way MAME keeps them.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "cmc.h"
#include "game_file.h"
#include "miniz.h"
#include "neogeo.h"
#include "programs/programs.h"
#include "protection.h"
#include "score.h"
#include "songs.h"
#include "vgm.h"
#include "ym2610.h"

using namespace plumneo;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// The tests' BIOS set: their BIOS (as an AES's, neo-epo.bin), an empty SFIX and an L0 ROM
// whose full-size row is the sprite's own lines.
Bios testBios() {
    Bios b;
    b.rom.assign(0x20000, 0xFF);
    std::copy(std::begin(kBiosProgram), std::end(kBiosProgram), b.rom.begin());
    b.sfix.assign(0x20000, 0);
    b.lo.assign(0x10000, 0);
    for (int z = 0; z < 256; ++z)
        for (int l = 0; l < 256; ++l) b.lo[static_cast<size_t>(z << 8 | l)] = static_cast<uint8_t>(l * (z + 1) / 256 * 256 / (z + 1));
    for (int l = 0; l < 256; ++l) b.lo[static_cast<size_t>(0xFF00 | l)] = static_cast<uint8_t>(l);
    b.romName = "neo-epo.bin";
    return b;
}

// The chips of the tests' cartridge, as MAME's files: P1 (64 KB), S1 (tile 1 solid in
// colour 1), M1, V1 and C1/C2 (tile 2 solid in colour 1: bitplane 0, which is C1's).
struct TestChips {
    std::vector<uint8_t> p1, s1, m1, v1, c1, c2;
};

TestChips testChips() {
    TestChips t;
    t.p1.assign(0x10000, 0xFF);
    std::copy(std::begin(kGameProgram), std::end(kGameProgram), t.p1.begin());
    t.s1.assign(0x20000, 0);
    std::fill(t.s1.begin() + 32, t.s1.begin() + 64, 0x11);
    t.m1.assign(0x10000, 0);
    std::copy(std::begin(kSoundProgram), std::end(kSoundProgram), t.m1.begin());
    t.v1.assign(0x10000, 0x08);
    t.c1.assign(0x10000, 0);
    t.c2.assign(0x10000, 0);
    // In C1, a tile's rows are two bytes (bitplanes 0 and 1): tile 2 is bytes 128-191.
    for (int i = 0; i < 64; i += 2) t.c1[static_cast<size_t>(128 + i)] = 0xFF;
    return t;
}

RomSet testSet() {
    const TestChips t = testChips();
    RomSet s;
    s.name = "test";
    s.p = t.p1;
    s.s = t.s1;
    s.m = t.m1;
    s.vA = t.v1;
    s.c.assign(t.c1.size() * 2, 0);
    for (size_t i = 0; i < t.c1.size(); ++i) {
        s.c[i * 2] = t.c1[i];
        s.c[i * 2 + 1] = t.c2[i];
    }
    s.crc = 0x12345678;
    return s;
}

bool writeZip(const fs::path& path, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;
    for (const auto& [name, data] : files)
        if (!mz_zip_writer_add_mem(&zip, name.c_str(), data.data(), data.size(), MZ_DEFAULT_COMPRESSION)) return false;
    void* buf = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&zip, &buf, &size)) return false;
    std::ofstream out(path, std::ios::binary);
    out.write(static_cast<const char*>(buf), static_cast<std::streamsize>(size));
    mz_free(buf);
    mz_zip_writer_end(&zip);
    return static_cast<bool>(out);
}

// The tests' sets in `dir`: test.zip (the game), testa.zip (a clone with only its P1) and
// neogeo.zip (the BIOS's).
bool writeSets(const fs::path& dir) {
    const TestChips t = testChips();
    const Bios b = testBios();
    std::vector<uint8_t> clone = t.p1;
    clone[0x109] = 0x98;  // another NGH
    return writeZip(dir / "test.zip", {{"999-p1.p1", t.p1}, {"999-s1.s1", t.s1}, {"999-m1.m1", t.m1}, {"999-v1.v1", t.v1},
                                       {"999-c1.c1", t.c1}, {"999-c2.c2", t.c2}}) &&
           writeZip(dir / "testa.zip", {{"999-p1a.p1", clone}}) &&
           writeZip(dir / "neogeo.zip", {{"neo-epo.bin", b.rom}, {"sfix.sfix", b.sfix}, {"000-lo.lo", b.lo}, {"sm1.sm1", t.m1}});
}

uint32_t frameHash(const plum::VideoFrame& f) {
    uint32_t crc = MZ_CRC32_INIT;
    for (int y = 0; y < f.height; ++y)
        crc = static_cast<uint32_t>(mz_crc32(crc, reinterpret_cast<const uint8_t*>(&f.rgba[static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth]),
                                             static_cast<size_t>(f.width) * 4));
    return crc;
}

uint32_t ramLong(NeoGeo& ng, uint32_t at) {
    const uint8_t* r = ng.ram() + at;
    return static_cast<uint32_t>(r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3]);
}

void testMachine() {
    NeoGeo ng;
    std::string error;
    check(!ng.loadGame(testSet(), &error) && !error.empty(), "a game without a BIOS does not start: " + error);
    ng.setBios(testBios());
    check(ng.loadGame(testSet(), &error), "the tests' game loads");
    check(ng.ngh() == 0x0999, "its NGH, from its header");

    // Metal Slug 3's .sav from before the watchdog: its 1 at 0xD00100 (which kept its
    // screen black) is put back to 0; another game's backup RAM is kept as it is.
    std::vector<uint8_t> sav(0x10000, 0);
    sav[0x101] = 1;
    for (const uint16_t ngh : {0x0256, 0x0999}) {
        NeoGeo mvs;
        Bios bios = testBios();
        bios.mvs = true;
        mvs.setBios(std::move(bios));
        RomSet set = testSet();
        set.p[0x108] = static_cast<uint8_t>(ngh >> 8);
        set.p[0x109] = static_cast<uint8_t>(ngh);
        check(mvs.loadGame(std::move(set), &error), "an MVS game loads");
        check(mvs.video().fixBankType() == (ngh == 0x0256 ? 1 : 0),
              ngh == 0x0256 ? "Metal Slug 3 banks its fix tiles by rows" : "the tests' game does not bank them");
        mvs.setSaveData(sav);
        check(mvs.saveData()[0x101] == (ngh == 0x0256 ? 0 : 1),
              ngh == 0x0256 ? "Metal Slug 3's stuck flag is cleared" : "another game's backup RAM is kept");
    }
    ng.setSampleRate(44100);
    std::vector<uint8_t> commands;
    ng.onSoundCommand = [&](uint8_t c) { commands.push_back(c); };
    for (int i = 0; i < 10; ++i) ng.runFrame();
    ng.onSoundCommand = nullptr;
    check(ng.ram()[0] == 0x43, "the Z80 answers the 68000's command (0x42 + 1)");
    check(std::find(commands.begin(), commands.end(), 0x42) != commands.end(),
          "the 68000's commands to the Z80 are seen as it sends them (the ripper replays its setup ones)");
    const uint32_t vblanks = ramLong(ng, 0x10);
    check(vblanks >= 9 && vblanks <= 10, "one vertical blank interrupt a frame (" + std::to_string(vblanks) + ")");
    const uint32_t timers = ramLong(ng, 0x14);
    check(timers >= 50 && timers <= 54, "the timer every 50 lines: 264 * 10 / 50 (" + std::to_string(timers) + ")");
    const plum::VideoFrame& f = ng.frame();
    check(f.width == 320 && f.height == 224, "the picture is 320 x 224");
    check(f.pixel(0, 0) == 0xFF0000FFu, "the backdrop is palette 4095's colour (blue)");
    check(f.pixel(100, 64) == 0xFFFF0000u && f.pixel(115, 79) == 0xFFFF0000u, "the sprite at x 100, line 80, 16 x 16 in red");
    check(f.pixel(116, 64) == 0xFF0000FFu && f.pixel(100, 80) == 0xFF0000FFu, "and nothing past it");
    check(f.pixel(40, 16) == 0xFF00FF00u && f.pixel(47, 23) == 0xFF00FF00u, "the fix tile at column 5, row 4, in green");
    check(f.info[64 * plum::VideoFrame::kMaxWidth + 100].layer == plum::Layer::Sprite, "the sprite's pixels say they are a sprite's");
    check(f.info[16 * plum::VideoFrame::kMaxWidth + 40].layer == plum::Layer::Window, "the fix layer's, the window's");
    const std::vector<int16_t>& s = ng.audioSamples();
    const size_t expected = static_cast<size_t>(44100.0 * 10 / ng.refreshRate()) * 2;
    check(s.size() + 8 >= expected && s.size() <= expected + 8, "the sound of 10 frames at 44.1 kHz (" + std::to_string(s.size()) + ")");
    int16_t lo = 0, hi = 0;
    for (int16_t v : s) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    check(hi - lo > 1000, "the SSG's square wave is heard (" + std::to_string(hi - lo) + ")");
    check(std::abs(ng.refreshRate() - 59.1856) < 0.001, "59.19 frames a second");

    // Savestates: back to where it was, and on from there the same.
    std::vector<uint8_t> state;
    check(ng.saveState(state), "a savestate is made");
    for (int i = 0; i < 30; ++i) ng.runFrame();
    const uint32_t after = frameHash(ng.frame()), ramAfter = ng.checksum();
    check(ng.loadState(state, &error), "and loaded");
    for (int i = 0; i < 30; ++i) ng.runFrame();
    check(frameHash(ng.frame()) == after && ng.checksum() == ramAfter, "running on from it does the same again");

    // A reset starts the program again; the RAM stays.
    ng.ram()[0x20] = 0x5A;
    ng.reset();
    for (int i = 0; i < 2; ++i) ng.runFrame();
    check(ng.ram()[0x20] == 0x5A && ng.ram()[0] == 0x43, "a reset keeps the RAM and runs the game again");

    // Cheats write the RAM every frame.
    plum::CheatPatch p;
    check(decodeCheat("100030:7F", &p, &error) && p.address == 0x30 && p.value == 0x7F, "a cheat: 100030:7F");
    check(decodeCheat("0030:7F", &p, &error) && p.address == 0x30, "also as the RAM's offset");
    check(!decodeCheat("200000:01", &p, &error), "not outside the RAM");
    check(!decodeCheat("100030:100", &p, &error), "nor more than a byte");
    ng.setCheats({p});
    ng.runFrame();
    check(ng.ram()[0x30] == 0x7F, "a cheat's byte is in the RAM after a frame");
}

void testVideo() {
    // A sprite shrunk: SCB2's horizontal 7 shows 8 of its 16 columns, every other one.
    NeoGeo ng;
    ng.setBios(testBios());
    std::string error;
    ng.loadGame(testSet(), &error);
    for (int i = 0; i < 2; ++i) ng.runFrame();
    Video& v = ng.video();
    v.setModulo(1);
    v.setAddress(0x8001);
    v.writeData(0x07FF);
    // And a second sprite chained to it (the sticky bit), which follows at its right.
    v.setAddress(0x0080);
    v.writeData(0x0002);
    v.writeData(0x0100);
    v.setAddress(0x8002);
    v.writeData(0x0FFF);
    v.setAddress(0x8202);
    v.writeData(0x0040);
    ng.runFrame();
    const plum::VideoFrame& f = ng.frame();
    int red = 0;
    for (int x = 90; x < 140; ++x)
        if (f.pixel(x, 64) == 0xFFFF0000u) ++red;
    check(red == 8 + 16, "a sprite shrunk to 8 columns and the one chained to it at full size (" + std::to_string(red) + ")");
    check(f.pixel(108, 64) == 0xFFFF0000u && f.pixel(123, 64) == 0xFFFF0000u && f.pixel(124, 64) == 0xFF0000FFu,
          "the chained one right after the shrunk one");

    // A sprite of 33 rows (more than 32) is on every line, wherever its Y puts it, as World
    // Heroes Perfect's stages are (issue #172): here at Y 256, the line counter's other half.
    v.setModulo(1);
    v.setAddress(300 * 64);
    for (int tile = 0; tile < 32; ++tile) {
        v.writeData(0x0002);
        v.writeData(0x0100);  // palette 1, red
    }
    v.setAddress(0x8000 + 300);
    v.writeData(0x0FFF);
    v.setAddress(0x8200 + 300);
    v.writeData(static_cast<uint16_t>((0x200 - 256) << 7 | 0x21));
    v.setAddress(0x8400 + 300);
    v.writeData(static_cast<uint16_t>(240 << 7));
    ng.runFrame();
    bool tall = true;
    for (int row : {0, 64, 150, 223})
        if (ng.frame().pixel(240, row) != 0xFFFF0000u || ng.frame().pixel(255, row) != 0xFFFF0000u) tall = false;
    check(tall, "a sprite of more than 32 rows on every line");
}

uint32_t fnv(const std::vector<uint8_t>& v) {
    uint32_t h = 2166136261u;
    for (uint8_t b : v) h = (h ^ b) * 16777619u;
    return h;
}
std::vector<uint8_t> pattern(size_t n) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = static_cast<uint8_t>((i * 31 + 7) ^ (i >> 8) ^ (i >> 16));
    return v;
}
void testFiles(const fs::path& dir) {
    check(writeSets(dir), "the tests' sets are written as zips");
    check(isGameFile((dir / "test.zip").u8string()), "a set is a Neo Geo game");
    check(!isGameFile((dir / "neogeo.zip").u8string()), "the BIOS's set is not");
    check(isGameFile((dir / "testa.zip").u8string()), "a clone with only its P ROM is one, by its parent");
    check(isBiosFile((dir / "neogeo.zip").u8string()) && !isBiosFile((dir / "test.zip").u8string()), "the BIOS's set is the BIOS");
    RomSet set;
    std::string error;
    check(readRomSet((dir / "test.zip").u8string(), set, &error), "the set is read: " + error);
    const RomSet expected = testSet();
    check(set.p == expected.p && set.s == expected.s && set.m == expected.m && set.vA == expected.vA && set.vB.empty() &&
              set.c == expected.c,
          "its chips, C1 and C2 interleaved");
    check(set.name == "test" && set.crc != 0, "with its name and a CRC");
    RomSet clone;
    check(readRomSet((dir / "testa.zip").u8string(), clone, &error), "a clone is read with its parent's chips: " + error);
    check(clone.p[0x109] == 0x98 && clone.c == expected.c && clone.crc != set.crc, "its own P1, the parent's C ROMs");

    // The names other dumps give their chips, and the clones MAME names apart from their
    // parents: Neo Geo games, never another console's (they once went to the Mega Drive's).
    {
        const fs::path more = dir / "more";
        fs::create_directories(more);
        const TestChips t = testChips();
        std::vector<uint8_t> half(t.p1.begin(), t.p1.begin() + 0x8000), rest(t.p1.begin() + 0x8000, t.p1.end());
        check(writeZip(more / "sengoku.zip", {{"017-p1.bin", half}, {"017-p2.bin", rest}, {"017-s1.bin", t.s1},
                                              {"017-m1.bin", t.m1}, {"017-v1.bin", t.v1}, {"kf2k1_c1.rom", t.c1},
                                              {"262-c2-08-e0.bin", t.c2}}) &&
                  writeZip(more / "sengokh.zip", {{"017-hp1.bin", half}}) &&
                  writeZip(more / "garoun.zip", {{"motwn_c1.rom", t.c1}}) && writeZip(more / "other.zip", {{"sonic-1.bin", t.p1}}),
              "sets with other names are written");
        check(isGameFile((more / "sengoku.zip").u8string()), "201-p1.bin, kf2k1_c1.rom, 262-c2-08-e0.bin: a game's chips");
        check(isGameFile((more / "sengokh.zip").u8string()), "sengokh (017-hp1.bin), by its parent sengoku");
        RomSet h;
        check(readRomSet((more / "sengokh.zip").u8string(), h, &error) && h.p == t.p1 && h.c == expected.c,
              "with its own P1 and its parent's P2: " + error);
        check(isSetFile((more / "garoun.zip").u8string()) && !isGameFile((more / "garoun.zip").u8string()),
              "a clone without its parent is a Neo Geo set, though not one to play");
        check(!isSetFile((more / "other.zip").u8string()) && !isSetFile((dir / "neogeo.zip").u8string()),
              "another console's zip, and the BIOS's, are no set");

        // The same game as a NeoSD .neo: its header, then P, S, M, V1, V2 and C (C1 and C2
        // interleaved).
        std::vector<uint8_t> neo(4096, 0), c;
        for (size_t i = 0; i < t.c1.size(); ++i) {
            c.push_back(t.c1[i]);
            c.push_back(t.c2[i]);
        }
        std::copy_n("NEO\x01", 4, neo.begin());
        const size_t sizes[6] = {t.p1.size(), t.s1.size(), t.m1.size(), t.v1.size(), 0, c.size()};
        for (int i = 0; i < 6; ++i)
            for (int b = 0; b < 4; ++b) neo[static_cast<size_t>(4 + i * 4 + b)] = static_cast<uint8_t>(sizes[i] >> (b * 8));
        for (const std::vector<uint8_t>* r : std::initializer_list<const std::vector<uint8_t>*>{&t.p1, &t.s1, &t.m1, &t.v1, &c}) neo.insert(neo.end(), r->begin(), r->end());
        std::ofstream(more / "game.neo", std::ios::binary).write(reinterpret_cast<const char*>(neo.data()), static_cast<std::streamsize>(neo.size()));
        std::ofstream(more / "short.neo", std::ios::binary).write(reinterpret_cast<const char*>(neo.data()), 4200);
        RomSet n;
        check(isGameFile((more / "game.neo").u8string()) && readRomSet((more / "game.neo").u8string(), n, &error) &&
                  n.p == expected.p && n.s == expected.s && n.m == expected.m && n.vA == expected.vA && n.vB.empty() &&
                  n.c == expected.c,
              "a .neo is read as the same set: " + error);
        check(!isGameFile((more / "short.neo").u8string()), "not one cut short");

        // MAME's King of Fighters '99: its program encrypted by the NEO-SMA, whose own ROM
        // ("ka.neo-sma") comes beside it, and its sprites by the CMC42.
        const std::vector<uint8_t> p4 = pattern(0x400000), c12 = pattern(0x20000);
        check(writeZip(more / "kof99.zip", {{"ka.neo-sma", pattern(0x40000)}, {"251-p1.p1", p4}, {"251-p2.p2", p4},
                                            {"251-m1.m1", t.m1}, {"251-v1.v1", t.v1}, {"251-c1.c1", c12}, {"251-c2.c2", c12}}),
              "an encrypted set is written");
        RomSet k;
        check(isGameFile((more / "kof99.zip").u8string()) && readRomSet((more / "kof99.zip").u8string(), k, &error) &&
                  k.p.size() == 0x900000 && fnv(k.p) == 0x43EEBDC5 && k.s.size() == 0x20000,
              "and read with its program decrypted: " + error);
    }
    Bios bios;
    check(readBios((dir / "neogeo.zip").u8string(), BiosKind::Mvs, bios, &error) && bios.romName == "neo-epo.bin" && !bios.mvs,
          "an AES BIOS when it has no MVS one");
    check(bios.lo.size() == 0x10000 && bios.sm1.size() == 0x10000, "with the L0 ROM and the SM1");
    check(findBiosBeside((dir / "test.zip").u8string()) == (dir / "neogeo.zip").u8string(), "neogeo.zip found beside the game");
    {
        // A game given by its bare name, in the current folder (plumemu-headless mslug.zip).
        std::error_code ec;
        const fs::path was = fs::current_path(ec);
        fs::current_path(dir, ec);
        check(!findBiosBeside("test.zip").empty() && isGameFile("testa.zip"), "a bare name is in the current folder");
        fs::current_path(was, ec);
    }

    // A 2 MB P1 with its halves swapped, as MAME keeps them, and the V ROMs of two kinds.
    TestChips t = testChips();
    std::vector<uint8_t> big(0x200000, 0);
    std::copy(t.p1.begin(), t.p1.end(), big.begin() + 0x100000);
    big[0x5] = 0x77;
    std::vector<uint8_t> va(0x100, 1), vb(0x100, 2);
    writeZip(dir / "big.zip", {{"001-p1.p1", big}, {"001-s1.s1", t.s1}, {"001-m1.m1", t.m1}, {"001-v11.v11", va},
                               {"001-v21.v21", vb}, {"001-c1.c1", t.c1}, {"001-c2.c2", t.c2}});
    check(readRomSet((dir / "big.zip").u8string(), set, &error) && set.p.size() == 0x200000 && set.p[0x100] == 'N' &&
              set.p[0x100005] == 0x77,
          "a 2 MB P1's halves put back in order");
    check(set.vA == va && set.vB == vb, "v11 for ADPCM-A, v21 for ADPCM-B");
    // The same, its words little-endian as MAME's dumps are (Metal Slug's 201-p1.bin), with a P2.
    std::vector<uint8_t> wordSwapped = big, p2(0x100, 0);
    p2[0] = 0x12, p2[1] = 0x34;
    for (size_t i = 0; i + 1 < wordSwapped.size(); i += 2) std::swap(wordSwapped[i], wordSwapped[i + 1]);
    writeZip(dir / "mame.zip", {{"001-p1.bin", wordSwapped}, {"001-p2.bin", p2}, {"001-s1.bin", t.s1}, {"001-m1.bin", t.m1},
                                {"001-v1.bin", va}, {"001-c1.bin", t.c1}, {"001-c2.bin", t.c2}});
    check(readRomSet((dir / "mame.zip").u8string(), set, &error) && set.p.size() == 0x200100 && set.p[0x100] == 'N' &&
              set.p[0x100005] == 0x77 && set.p[0x200000] == 0x34 && set.p[0x200001] == 0x12,
          "a word-swapped 2 MB P1 and its P2 put in the 68000's order: " + error);
    writeZip(dir / "nop.zip", {{"001-s1.s1", t.s1}, {"001-c1.c1", t.c1}});
    check(!readRomSet((dir / "nop.zip").u8string(), set, &error) && !error.empty(), "no P ROM, no game: " + error);
    std::vector<uint8_t> garbled = t.p1;
    garbled[0x100] = 'X';
    writeZip(dir / "enc.zip", {{"002-p1.p1", garbled}, {"002-m1.m1", t.m1}, {"002-c1.c1", t.c1}});
    check(!readRomSet((dir / "enc.zip").u8string(), set, &error) && error.find("cifrado") != std::string::npos,
          "an encrypted program says so");

    // World Heroes Perfect (issue #172): an 8 MB pair of C ROMs, then three of 4 MB, each
    // in a place of 8 MB as MAME has them (at 8, 16 and 24 MB), the end of each place
    // empty. Here a pair of 128 KB and three of 64 KB, each chip's bytes its own number.
    {
        std::vector<std::pair<std::string, std::vector<uint8_t>>> files = {
            {"090-p1.p1", t.p1}, {"090-s1.s1", t.s1}, {"090-m1.m1", t.m1}, {"090-v1.v1", t.v1}};
        for (int chip = 1; chip <= 8; ++chip)
            files.push_back({"064-c" + std::to_string(chip) + ".c" + std::to_string(chip),
                             std::vector<uint8_t>(chip <= 2 ? 0x10000 : 0x8000, static_cast<uint8_t>(chip))});
        writeZip(dir / "whp.zip", files);
        error.clear();
        const bool read = readRomSet((dir / "whp.zip").u8string(), set, &error);
        check(read && set.c.size() == 0x70000, "the C ROMs end where the last pair does (whp): " + error);
        auto at = [&](size_t i) { return i < set.c.size() ? set.c[i] : -1; };
        check(at(0) == 1 && at(1) == 2 && at(0x1FFFF) == 2, "the first pair at 0");
        check(at(0x20000) == 3 && at(0x20001) == 4 && at(0x2FFFF) == 4 && at(0x30000) == 0 && at(0x3FFFF) == 0,
              "the second pair at its place, the rest of it empty");
        check(at(0x40000) == 5 && at(0x40001) == 6 && at(0x60000) == 7 && at(0x60001) == 8 && at(0x6FFFF) == 8,
              "the third and fourth pairs a place apart, not packed after the second");
    }
}

void testCalendar() {
    // 2026-11-29 10:20:30, a Sunday, read back a bit at a time.
    Calendar c;
    c.reset(1795947630);
    auto clockIn = [&](int command) {
        for (int i = 0; i < 4; ++i) {
            c.write((command >> i) & 1, false, false, 0);
            c.write((command >> i) & 1, true, false, 0);
        }
        c.write(false, false, true, 0);
        c.write(false, false, false, 0);
    };
    clockIn(0x3);  // time read
    uint64_t bits = 0;
    for (int i = 0; i < 48; ++i) {
        bits |= static_cast<uint64_t>(c.dataOut(0)) << i;
        c.write(false, true, false, 0);
        c.write(false, false, false, 0);
    }
    check((bits & 0xFF) == 0x30 && ((bits >> 8) & 0xFF) == 0x20 && ((bits >> 16) & 0xFF) == 0x10, "the calendar's time: 10:20:30");
    check(((bits >> 24) & 0xFF) == 0x29 && ((bits >> 32) & 0xF) == 0 && ((bits >> 36) & 0xF) == 11 && ((bits >> 40) & 0xFF) == 0x26,
          "and date: Sunday 29/11/26");
}

// The protection chips: told by the program, the NEO-SMA's bank from its scrambled word and
// its random numbers, King of Fighters '98's overlay and the NEO-PVC's colours and bank.
void testProtection() {
    std::vector<uint8_t> p(0x900000, 0);
    auto setNgh = [&](uint16_t n) { p[0x108] = static_cast<uint8_t>(n >> 8); p[0x109] = static_cast<uint8_t>(n); };
    setNgh(0x0256);
    check(Protection::detect(p) == Protection::Kind::Mslug3, "Metal Slug 3's 9 MB program has its NEO-SMA");
    setNgh(0x0001);
    check(Protection::detect(p) == Protection::Kind::None, "a game without one, none");
    Protection sma;
    sma.setup(Protection::Kind::Mslug3);
    uint32_t bank = 0;
    // Bank 5 is bits 0 and 2 of the bank number: the word's bits 14 and 15.
    check(sma.write16(0x2FFFE4, 0xC000, 0xFFFF, bank, 0x900000) && bank == 0x100000 + 0x090000, "the SMA's bank, unscrambled");
    uint16_t v = 0;
    check(sma.read16(0x2FE446, v, p, nullptr) && v == 0x9A37, "the SMA answers it is there");
    uint16_t a = 0, b = 0;
    sma.read16(0x2FFFF8, a, p, nullptr);
    sma.read16(0x2FFFFA, b, p, nullptr);
    check(a == 0x2345 && b == 0x468A, "its random numbers step on each read");
    check(!sma.read16(0x200000, v, p, nullptr), "the rest of the window is the program's");

    Protection kof98;
    kof98.setup(Protection::Kind::Kof98);
    check(!kof98.read16(0x100, v, p, nullptr), "King of Fighters '98: its header, at first");
    kof98.write16(0x20AAAA, 0x0090, 0xFFFF, bank, 0x600000);
    check(kof98.read16(0x100, v, p, nullptr) && v == 0x00C2, "and the overlay once asked for");

    Protection pvc;
    pvc.setup(Protection::Kind::Pvc);
    pvc.write16(0x2FFFE0, 0xFFFF, 0xFFFF, bank, 0x800000);  // a white, shadowed pen
    pvc.read16(0x2FFFE2, a, p, nullptr);
    pvc.read16(0x2FFFE4, b, p, nullptr);
    check(a == 0x1F1F && b == 0x011F, "the PVC unpacks a colour");
    pvc.write16(0x2FFFE8, a, 0xFFFF, bank, 0x800000);
    pvc.write16(0x2FFFEA, b, 0xFFFF, bank, 0x800000);
    pvc.read16(0x2FFFEC, v, p, nullptr);
    check(v == 0xFFFF, "and packs it again");
    bank = 0;
    pvc.write16(0x2FFFF0, 0x0000, 0xFFFF, bank, 0x800000);
    pvc.write16(0x2FFFF2, 0x2000, 0xFFFF, bank, 0x800000);
    check(bank == 0x100000 + 0x200000, "and switches the bank");
}

int peakOf(const std::vector<int16_t>& s, size_t from, size_t to) {
    int peak = 0;
    for (size_t i = from; i < to && i < s.size(); ++i) peak = std::max(peak, std::abs(static_cast<int>(s[i])));
    return peak;
}

// The music to VGM: what the recorder writes plays back the same, and the ripper finds the
// tests' sound program's one tune.
void testMusic() {
    Ym2610 ym;
    VgmRecorder rec;
    ym.onWrite = [&](int port, uint8_t reg, uint8_t value) { rec.write(port, reg, value, ym.clockPosition()); };
    auto set = [&](int port, uint8_t reg, uint8_t value) {
        ym.write(port * 2, reg);
        ym.write(port * 2 + 1, value);
    };
    set(0, 0x00, 64);  // the SSG's channel A, a square wave
    set(0, 0x01, 1);
    set(0, 0x07, 62);
    set(0, 0x08, 15);
    rec.begin(ym);  // the tone as the file's start
    ym.runUntil(8000000);
    set(0, 0x08, 0);  // a second in, quiet
    ym.runUntil(16000000);
    const std::vector<uint8_t> vgz = rec.finish({"t", "g", "n"}, 16000000, 0, {}, {});
    check(vgz.size() > 2 && vgz[0] == 0x1F && vgz[1] == 0x8B, "the VGM is gzipped (.vgz)");
    std::vector<int16_t> pcm;
    std::string error;
    check(renderVgm(vgz, 0, 44100, &pcm, &error), "and plays: " + error);
    check(pcm.size() + 16 >= 2 * 88200 && pcm.size() <= 2 * 88200 + 16, "for its two seconds (" + std::to_string(pcm.size()) + ")");
    check(peakOf(pcm, 2000, 80000) > 1000, "the tone it started with is heard");
    check(peakOf(pcm, 2 * 46000, pcm.size()) < 100, "and stops when the volume went to 0, a second in");
    check(!renderVgm({1, 2, 3}, 0, 44100, &pcm, &error), "what is not a VGM is not played");

    SongRipper::Options o;
    o.bootSeconds = 1;
    o.minSeconds = 1;
    o.maxSeconds = 6;
    o.first = 0x10;
    o.last = 0x11;
    std::vector<SongRipper::Song> songs;
    std::string report;
    error.clear();
    check(SongRipper::run(testSet(), testBios(), o, nullptr, &songs, &error, &report), "the ripper finds a song: " + error);
    check(songs.size() == 1, "one: the second number's is the same (" + std::to_string(songs.size()) + ")");
    if (songs.empty()) return;
    check(songs[0].number == 0x10 && songs[0].loopSeconds == 0, "the first number's, without a loop");
    check(std::abs(songs[0].seconds - 6) < 0.6, "recorded for as long as it may (" + std::to_string(songs[0].seconds) + " s)");
    check(renderVgm(songs[0].vgz, 0, 44100, &pcm, &error) && peakOf(pcm, 0, pcm.size()) > 1000, "its VGM plays the tone");
    pcm = SongRipper::render(songs[0]);
    check(pcm.size() / 2 > 44100 * 5 && peakOf(pcm, 0, pcm.size()) > 1000, "and its MP3's sound, once through (it ends)");
}


// A loop found from its notes though each time round they come on other channels, a little
// earlier or later and in another order: an intro of 3 s, then the same 6 s again and again.
void testNoteLoop() {
    NoteLoopFinder finder;
    constexpr uint64_t kHz = 8000000;
    uint64_t clock = 0;
    int turn = 0;
    auto w = [&](int port, uint8_t reg, uint8_t value) { finder.write({clock, static_cast<uint8_t>(port), reg, value}); };
    auto fm = [&](int note) {  // on the next of the four FM channels
        static const int kChannels[] = {1, 2, 5, 6};
        const int ch = kChannels[turn++ % 4], port = ch & 4 ? 1 : 0;
        w(port, static_cast<uint8_t>(0xA4 + (ch & 3)), static_cast<uint8_t>(0x20 + note / 8));
        w(port, static_cast<uint8_t>(0xA0 + (ch & 3)), static_cast<uint8_t>(note * 37));
        w(0, 0x28, static_cast<uint8_t>(0xF0 | ch));
    };
    auto drum = [&](int sample) {  // on the next of the six ADPCM-A channels
        const int ch = turn++ % 6;
        w(1, static_cast<uint8_t>(0x10 + ch), static_cast<uint8_t>(sample));
        w(1, static_cast<uint8_t>(0x18 + ch), 0);
        w(1, 0x00, static_cast<uint8_t>(1 << ch));
    };
    for (int n = 0; n < 12; ++n) {  // the intro: notes it never plays again
        clock = static_cast<uint64_t>(n) * kHz / 4;
        fm(100 + n);
    }
    NoteLoopFinder::Loop loop;
    bool found = false;
    for (int round = 0; round < 6 && !found; ++round)
        for (int n = 0; n < 24 && !found; ++n) {
            const uint64_t at = 3 * kHz + static_cast<uint64_t>(round) * 6 * kHz + static_cast<uint64_t>(n) * kHz / 4;
            clock = at + static_cast<uint64_t>((round * 7 + n) % 3) * 8000;  // up to 2 ms late
            if (round % 2) {
                drum(n % 3);
                fm(n);
            } else {
                fm(n);
                drum(n % 3);
            }
            found = finder.look(clock, &loop);
        }
    check(found, "a loop is found from the notes");
    check(loop.start >= 3 * kHz && loop.start < 3 * kHz + 16000, "starting after the intro (" + std::to_string(loop.start) + ")");
    check(loop.end - loop.start > 6 * kHz - 16000 && loop.end - loop.start < 6 * kHz + 16000,
          "6 s long (" + std::to_string(loop.end - loop.start) + ")");

    NoteLoopFinder other;
    bool repeats = false;
    for (int n = 0; n < 400; ++n) {
        clock = static_cast<uint64_t>(n) * kHz / 4;
        other.write({clock, 0, 0xA5, static_cast<uint8_t>(n % 7)});
        other.write({clock, 0, 0xA1, static_cast<uint8_t>(n)});
        other.write({clock, 0, 0x28, 0xF1});
        repeats = repeats || other.look(clock, &loop);
    }
    check(!repeats, "and none where the notes never repeat");
}

// The songs as scores: a VGM's key-ons as a MIDI's notes, and its instruments as a SoundFont.
void testScores() {
    Ym2610 ym;
    VgmRecorder rec;
    rec.begin(ym);
    uint64_t clock = 0;
    auto w = [&](int port, uint8_t reg, uint8_t value) { rec.write(port, reg, value, clock); };
    constexpr uint64_t kHz = 8000000;
    // An FM patch on the first channel (algorithm 7: four carriers), A4 and then A3.
    for (int slot = 0; slot < 4; ++slot) {
        w(0, static_cast<uint8_t>(0x31 + slot * 4), 0x01);  // multiple 1
        w(0, static_cast<uint8_t>(0x41 + slot * 4), slot == 0 ? 0 : 0x7F);
        w(0, static_cast<uint8_t>(0x51 + slot * 4), 0x1F);  // fastest attack
        w(0, static_cast<uint8_t>(0x81 + slot * 4), 0x0F);
    }
    w(0, 0xB1, 0x07);
    w(0, 0xB5, 0xC0);
    w(0, 0xA5, 4 << 3 | 1038 >> 8);
    w(0, 0xA1, 1038 & 0xFF);
    w(0, 0x28, 0xF1);
    // The SSG's first square at 440 Hz.
    w(0, 0x00, 284 & 0xFF);
    w(0, 0x01, 284 >> 8);
    w(0, 0x07, 0x3E);
    w(0, 0x08, 15);
    clock = kHz / 5;  // a drum: ADPCM-A's first channel
    w(1, 0x01, 0x3F);
    w(1, 0x08, 0xDF);
    w(1, 0x10, 0x00);
    w(1, 0x18, 0x00);
    w(1, 0x20, 0x01);
    w(1, 0x28, 0x00);
    w(1, 0x00, 0x01);
    clock = kHz * 3 / 10;  // ADPCM-B at half its fastest rate
    w(0, 0x12, 0x02);
    w(0, 0x13, 0x00);
    w(0, 0x14, 0x03);
    w(0, 0x15, 0x00);
    w(0, 0x19, 0x00);
    w(0, 0x1A, 0x80);
    w(0, 0x1B, 0xFF);
    w(0, 0x10, 0x80);
    clock = kHz / 2;
    w(0, 0x28, 0x01);
    w(0, 0x08, 0);
    clock = kHz;
    w(0, 0xA5, 4 << 3 | 519 >> 8);
    w(0, 0xA1, 519 & 0xFF);
    w(0, 0x28, 0xF1);
    std::vector<uint8_t> rom(0x1000);
    for (size_t i = 0; i < rom.size(); ++i) rom[i] = static_cast<uint8_t>(i * 97 + 13);
    const std::vector<uint8_t> vgz = rec.finish({"t", "g", "n"}, 2 * kHz, 0, rom, {});

    NeoGeoScores scores;
    check(!scores.add({1, 2, 3}), "what is not a VGM has no score");
    check(scores.add(vgz), "a song's VGM is read as notes");
    check(scores.fmPatches() == 1 && scores.drums() == 1 && scores.samplesB() == 1,
          "one FM patch (played twice), one drum and one ADPCM-B sample (" + std::to_string(scores.fmPatches()) + ", " +
              std::to_string(scores.drums()) + ", " + std::to_string(scores.samplesB()) + ")");
    const std::vector<uint8_t> mid = scores.midi(0, "t");
    auto has = [&mid](std::vector<uint8_t> bytes) { return std::search(mid.begin(), mid.end(), bytes.begin(), bytes.end()) != mid.end(); };
    check(mid.size() > 14 && std::string(mid.begin(), mid.begin() + 4) == "MThd", "the score is a MIDI file");
    check(has({0x90, 69}) && has({0x90, 57}), "the FM's A4 and A3 on the first channel");
    check(has({0x80, 69}), "the A4 ends at its key-off");
    check(has({0x94, 69}), "the SSG's A4 on the fifth");
    check(has({0x99, 0}), "the drum on the tenth, the kit's first key");
    check(has({0x97, 60}), "ADPCM-B on the eighth, at the key it was sampled at");
    check(has({0xB7, 0, 64}), "from its bank");

    const std::vector<uint8_t> sf2 = scores.soundFont("g");
    check(sf2.size() > 12 && std::string(sf2.begin(), sf2.begin() + 4) == "RIFF" && std::string(sf2.begin() + 8, sf2.begin() + 12) == "sfbk",
          "the instruments are a SoundFont");
    const std::string id = "phdr";
    const auto at = std::search(sf2.begin(), sf2.end(), id.begin(), id.end());
    check(at != sf2.end(), "with its presets");
    if (at == sf2.end()) return;
    const size_t p = static_cast<size_t>(at - sf2.begin()) + 8;
    const uint32_t size = sf2[p - 4] | sf2[p - 3] << 8 | sf2[p - 2] << 16 | static_cast<uint32_t>(sf2[p - 1]) << 24;
    check(size == 5 * 38, "four: the FM patch, the SSG, ADPCM-B and the drum kit (" + std::to_string(size / 38 - 1) + ")");
    const size_t eop = p + 4 * 38;
    check(sf2[eop + 24] == 4 && sf2[eop + 25] == 0, "and the last record after the last zone");
}

// The CMC and PCM2 encryptions undone as MAME does: known answers from MAME's own code
// (prot_cmc.cpp, prot_pcm2.cpp) on the same bytes.
void testDecryption() {
    std::vector<uint8_t> c = pattern(0x100000);
    cmc::decryptSprites(c, false, 0xAD);
    check(fnv(c) == 0xEA829145, "CMC42's sprites decrypt as MAME's");
    check(fnv(cmc::fixFromSprites(c, 0x20000)) == 0xC0099119, "and its fix layer comes from their end");
    c = pattern(0x100000);
    cmc::decryptSprites(c, true, 0x1E);
    check(fnv(c) == 0x5F7421B5, "CMC50's sprites too");
    std::vector<uint8_t> m = pattern(0x80000);
    cmc::decryptM1(m);
    check(fnv(m) == 0xEC0AC035, "CMC50's M1");
    std::vector<uint8_t> v = pattern(0x100000);
    cmc::pcm2Decrypt(v, 8);
    check(fnv(v) == 0x06B29DC5, "NEO-PCM2's samples");
    v = pattern(0x1000000);
    cmc::pcm2Swap(v, 2);
    check(fnv(v) == 0x0528F9C5, "and the later PCM2's");

    RomSet set;
    set.name = "mslug4h";
    set.c = pattern(0x100000);
    set.m = pattern(0x80000);
    set.vA = pattern(0x1000);
    RomSet other = set;
    other.name = "notagame";
    check(!cmc::decryptSet(other, ""), "a set MAME does not know as encrypted is left alone");
    check(other.s.empty() && other.c == pattern(0x100000), "as it was");
    check(cmc::decryptSet(set, "mslug4"), "Metal Slug 4 (a clone, by its name) is decrypted");
    check(set.s.size() == 0x80000 && fnv(set.m) == 0xEC0AC035, "with its 512 KB fix layer and its M1");
    RomSet byNgh = other;
    byNgh.p.assign(0x200, 0);
    byNgh.p[0x108] = 0x02;
    byNgh.p[0x109] = 0x62;  // The King of Fighters 2001
    check(cmc::decryptSet(byNgh, "") && byNgh.s.size() == 0x20000, "and a set renamed, by its program's NGH number");

    // The 68000's program, as MAME's region ends up (its words in the 68000's order).
    std::vector<uint8_t> p;
    const std::vector<uint8_t> sma = pattern(0x40000), p4 = pattern(0x400000);
    check(cmc::decryptProgram("kof99", {p4, p4}, &sma, p) && p.size() == 0x900000 && fnv(p) == 0x43EEBDC5,
          "the NEO-SMA's program (King of Fighters '99) decrypts as MAME's");
    check(!cmc::decryptProgram("kof99", {p4, p4}, nullptr, p), "not without the SMA's own ROM");
    check(cmc::decryptProgram("kof2002", {pattern(0x100000), p4}, nullptr, p) && fnv(p) == 0xDE2D9DC5,
          "KOF 2002's sections in their order");
    check(cmc::decryptProgram("mslug5", {p4, p4}, nullptr, p) && p.size() == 0x800000 && fnv(p) == 0xA21A6DC5,
          "the NEO-PVC's (Metal Slug 5)");
    check(cmc::decryptProgram("kof2003", {p4, p4, pattern(0x100000)}, nullptr, p) && p.size() == 0x900000 &&
              fnv(p) == 0xF21593C5,
          "and KOF 2003's, with its third chip");
    std::vector<uint8_t> plain = p4;
    std::memcpy(&plain[0x100], "EN-OEG", 6);
    check(!cmc::decryptProgram("mslug5", {plain, p4}, nullptr, p), "a set already decrypted is left as it is");
    check(!cmc::decryptProgram("mslug5b", {p4, p4}, nullptr, p), "and so are the bootlegs, scrambled their own way");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--write-sets") return writeSets(fs::u8path(argv[2])) ? 0 : 1;
    testMachine();
    testVideo();
    testMusic();
    testNoteLoop();
    testScores();
    testDecryption();
    const fs::path dir = fs::temp_directory_path() / "plumneo_tests";
    std::error_code ec;
    fs::create_directories(dir, ec);
    testFiles(dir);
    fs::remove_all(dir, ec);
    testCalendar();
    testProtection();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
