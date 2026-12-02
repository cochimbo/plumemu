// The Virtual Boy's game files: cartridges as .vb (or .vboy), alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumvb {

// "Virtual Boy", and the same for file and folder names.
constexpr const char* kSystemName = "Virtual Boy";
constexpr const char* kSystemKey = "VirtualBoy";

// A .vb or .vboy file.
bool hasRomExtension(const std::string& path);
// One of those, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first cartridge of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumvb
