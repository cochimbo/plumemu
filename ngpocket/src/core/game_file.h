// The Neo Geo Pocket's game files: cartridges as .ngp (the black and white Neo Geo Pocket's)
// and .ngc or .npc (the Color's), alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumngp {

// "Neo Geo Pocket" and "Neo Geo Pocket Color", and the same for file and folder names.
constexpr const char* kSystemName = "Neo Geo Pocket";
constexpr const char* kSystemKey = "NeoGeoPocket";
constexpr const char* kColorSystemName = "Neo Geo Pocket Color";
constexpr const char* kColorSystemKey = "NeoGeoPocketColor";

// A .ngp, .ngc or .npc file.
bool hasRomExtension(const std::string& path);
// One of those, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// A game for the Color: a .ngc or .npc, or a .zip whose first cartridge is one.
bool isColorGame(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first cartridge of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumngp
