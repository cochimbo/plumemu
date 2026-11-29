// The Atari consoles' game files: 2600 cartridges as .a26, 7800 ones as .a78 and Lynx ones
// as .lnx (or headerless .lyx), alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumatari {

// "Atari 2600", and the same for file and folder names.
constexpr const char* kSystemName = "Atari 2600";
constexpr const char* kSystemKey = "Atari2600";
constexpr const char* k7800SystemName = "Atari 7800";
constexpr const char* k7800SystemKey = "Atari7800";
constexpr const char* kLynxSystemName = "Atari Lynx";
constexpr const char* kLynxSystemKey = "AtariLynx";

// A .a26, .a78, .lnx or .lyx file.
bool hasRomExtension(const std::string& path);
// A 7800 game: a .a78, or a .zip whose first cartridge is one.
bool is7800Game(const std::string& path);
// A Lynx game: a .lnx or .lyx, or a .zip whose first cartridge is one.
bool isLynxGame(const std::string& path);
// One of those, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first cartridge in a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumatari
