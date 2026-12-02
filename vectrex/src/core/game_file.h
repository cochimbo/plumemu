// The Vectrex's game files: cartridges as .vec (or .gam), alone or inside a .zip or a .7z,
// and the .bin ones that start as a Vectrex cartridge does ("g GCE").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace plumvec {

// "Vectrex", and the same for file and folder names.
constexpr const char* kSystemName = "Vectrex";
constexpr const char* kSystemKey = "Vectrex";

// A .vec or .gam file.
bool hasRomExtension(const std::string& path);
// A cartridge's start: "g GCE" (its copyright line, which the BIOS checks).
bool looksLikeCartridge(const uint8_t* data, size_t size);
// A file that starts like that, and a .bin that does.
bool hasCartridgeHeader(const std::string& path);
bool isCartridgeBin(const std::string& path);
// A .vec, .gam or .bin that starts as a cartridge (a BIOS saved as .vec does not).
bool isCartridgeFile(const std::string& path);
// One of those, or a .zip or .7z with a .vec inside (it looks).
bool isGameFile(const std::string& path);
// The names of the files in a .zip or a .7z (empty if it is neither).
std::vector<std::string> zipNames(const std::string& path);
// How far a dump's name says it is from the good one (0 the good one; [a], [o], hacks, [b]).
int dumpRank(const std::string& name);
// The cartridge in a file: the file itself, or the best cartridge of a .zip or .7z (the
// good dump before its variants, hacks and bad dumps). False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumvec
