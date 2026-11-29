// The PC Engine's game files: HuCards as .pce, alone or inside a .zip; and CD-ROM² discs
// as .cue (with their .bin) or .chd.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumpce {

class PcEngine;

// "PC Engine", and the same for file and folder names.
constexpr const char* kSystemName = "PC Engine";
constexpr const char* kSystemKey = "PCEngine";
// "PC Engine CD", and the same for file and folder names.
constexpr const char* kCdSystemName = "PC Engine CD";
constexpr const char* kCdSystemKey = "PCEngineCD";

// A .pce file.
bool hasRomExtension(const std::string& path);
// A .pce, or a .zip with one inside (it looks).
bool isGameFile(const std::string& path);
// A PC Engine CD System Card (or the Games Express card): the CD's BIOS, a HuCard that
// holds the mark it looks for on discs. Not a game of its own.
bool isSystemCard(const std::vector<uint8_t>& rom);
// The same for a .pce file, alone or in a .zip (it reads only files of a card's size).
bool isSystemCard(const std::string& path);
// The names of the files in a zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipNames(const std::string& path);
// The HuCard in a file: the file itself, or the first .pce of a zip. False, with why.
bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error);

// A .cue or .chd: a disc, the PC Engine's or the Mega CD's.
bool hasDiscExtension(const std::string& path);
// A PC Engine CD-ROM² disc: its first data track says "PC Engine CD-ROM SYSTEM" (it looks,
// and remembers what it found for each file).
bool isCdGame(const std::string& path);
// A CD game into `pce`: the disc at `discPath` with the System Card at `systemCard` (a .pce,
// alone or in a .zip; empty: not chosen yet). False, with why: a missing card says it is
// the BIOS that is missing.
bool openCdGame(PcEngine& pce, const std::string& discPath, const std::string& systemCard, std::string* error);

}  // namespace plumpce
