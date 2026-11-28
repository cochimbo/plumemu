// The PC Engine's game files: HuCards as .pce, alone or inside a .zip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumpce {

// "PC Engine", and the same for file and folder names.
constexpr const char* kSystemName = "PC Engine";
constexpr const char* kSystemKey = "PCEngine";

// A .pce file.
bool hasRomExtension(const std::string& path);
// A .pce, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The HuCard in a file: the file itself, or the first .pce of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

}  // namespace plumpce
