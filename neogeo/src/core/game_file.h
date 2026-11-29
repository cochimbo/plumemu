// The Neo Geo's game files: MAME's sets, a .zip with the cartridge's chips one file each
// (201-p1.p1, 201-s1.s1, 201-m1.m1, 201-v1.v1, 201-c1.c1...), and the BIOS set (neogeo.zip)
// with the console's own ROMs. plumemu brings neither.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumneo {

constexpr const char* kSystemName = "Neo Geo";
constexpr const char* kSystemKey = "NeoGeo";

// The cartridge's chips, as the console sees them.
struct RomSet {
    std::string name;            // the set's name: the zip's, without .zip ("mslug")
    std::vector<uint8_t> p;      // the 68000's program, its bytes in the 68000's order
    std::vector<uint8_t> s;      // the fix layer's tiles
    std::vector<uint8_t> m;      // the Z80's program
    std::vector<uint8_t> vA;     // ADPCM-A's samples
    std::vector<uint8_t> vB;     // ADPCM-B's, when they are apart (empty: the same as vA)
    std::vector<uint8_t> c;      // the sprites' tiles, each pair of chips interleaved
    uint32_t crc = 0;            // of all of them, for savestates and netplay
};

// The console's ROMs: the 68000's BIOS, the fix layer's font (SFIX), the Z80's (SM1, an
// MVS's) and the L0 ROM with the sprites' vertical shrink.
enum class BiosKind : uint8_t { Aes = 0, Mvs = 1, Unibios = 2 };
struct Bios {
    std::vector<uint8_t> rom;
    std::vector<uint8_t> sfix, sm1, lo;
    std::string romName;  // the file it came from ("neo-epo.bin")
    bool mvs = false;     // an arcade (MVS) BIOS, not a home console's (AES)
};

// A .zip with a Neo Geo game in it: a P ROM (.p1, or -p1 in the name) and the rest of a
// set's chips. Not the BIOS's neogeo.zip.
bool isGameFile(const std::string& path);
// A .zip of a set's chips, whole or not (a clone without its parent beside it): a Neo
// Geo's, not any other console's game, even when it cannot be played.
bool isSetFile(const std::string& path);
// A Neo Geo BIOS set: a .zip with the 68000's BIOS, SFIX and the L0 ROM.
bool isBiosFile(const std::string& path);

// Reads a set. A clone (kof98a) takes what its zip lacks from its parent's (kof98), when
// that is in the same folder. False, with why, if it is not a game or misses chips.
bool readRomSet(const std::string& path, RomSet& set, std::string* error);
// Reads the BIOS set: the BIOS of that kind if it has one (the first it has otherwise),
// SFIX, SM1 and L0. False, with why.
bool readBios(const std::string& path, BiosKind kind, Bios& bios, std::string* error);
// Where neogeo.zip is when it is not set: beside the game, or one folder up.
std::string findBiosBeside(const std::string& gamePath);
// A game's name by its set's ("mslug": "Metal Slug - Super Vehicle-001"); the set's own if
// it is not known.
std::string setTitle(const std::string& set);

}  // namespace plumneo
