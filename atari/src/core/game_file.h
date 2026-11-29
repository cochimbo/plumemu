// The Atari consoles' game files: 2600 cartridges as .a26, alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumatari {

// "Atari 2600", and the same for file and folder names.
constexpr const char* kSystemName = "Atari 2600";
constexpr const char* kSystemKey = "Atari2600";

// A .a26 file.
bool hasRomExtension(const std::string& path);
// A .a26, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first .a26 of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumatari
