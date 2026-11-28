// The WonderSwan's game files: cartridges as .ws (the WonderSwan's) and .wsc (the Color's),
// alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumws {

// "WonderSwan" and "WonderSwan Color", and the same for file and folder names.
constexpr const char* kSystemName = "WonderSwan";
constexpr const char* kSystemKey = "WonderSwan";
constexpr const char* kColorSystemName = "WonderSwan Color";
constexpr const char* kColorSystemKey = "WonderSwanColor";

// A .ws or .wsc file.
bool hasRomExtension(const std::string& path);
// A .ws or .wsc, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// A game for the Color: a .wsc, or a .zip whose first cartridge is one.
bool isColorGame(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The cartridge in a file: the file itself, or the first .ws/.wsc of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumws
