// The MSX's game files: cartridges as .rom (or .mx1 for the MSX, .mx2 for the MSX2), alone
// or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plummsx {

// "MSX" and "MSX2", and the same for file and folder names.
constexpr const char* kSystemName = "MSX";
constexpr const char* kSystemKey = "MSX";
constexpr const char* kMsx2SystemName = "MSX2";
constexpr const char* kMsx2SystemKey = "MSX2";

// A .rom, .mx1 or .mx2 file.
bool hasRomExtension(const std::string& path);
// One of those (a .rom only with an MSX cartridge's header), or a .zip with one inside (it
// looks).
bool isGameFile(const std::string& path);
// A game to play on an MSX2, which plays the first MSX's cartridges too: all but a .mx1 and
// those in a folder named for the first MSX ("msx1", "MSX 1 ROMs"...).
bool isMsx2Game(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first cartridge of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plummsx
