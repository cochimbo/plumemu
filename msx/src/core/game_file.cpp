#include "game_file.h"

#include "core/game_file_util.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

#include "core/i18n.h"

namespace plummsx {

namespace fs = std::filesystem;

namespace {

using plum::lowerExtension;
using plum::readWhole;

}  // namespace

bool hasRomExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".rom" || e == ".mx1" || e == ".mx2";
}

std::vector<std::string> zipNames(const std::string& path) { return plum::zipFileNames(path); }

bool isGameFile(const std::string& path) {
    // A .rom is not only the MSX's (a BIOS, a chip's program...): the MSX's start with "AB"
    // (at 0x4000 when the cartridge also fills 0x0000).
    if (lowerExtension(path) == ".rom") {
        std::ifstream in(fs::u8path(path), std::ios::binary);
        char head[2] = {};
        if (in.read(head, 2) && head[0] == 'A' && head[1] == 'B') return true;
        in.clear();
        return in.seekg(0x4000) && in.read(head, 2) && head[0] == 'A' && head[1] == 'B';
    }
    if (hasRomExtension(path)) return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return true;
    return false;
}

bool isMsx2Game(const std::string& path) {
    // The MSX2 plays the MSX's cartridges too, and a game cannot be told apart by its code:
    // every game goes on one but those said to be the first MSX's.
    std::string name = path;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lowerExtension(path) == ".mx1" || name.find("msx1") != std::string::npos || name.find("msx 1") != std::string::npos)
        return false;
    for (const std::string& inner : zipNames(path))
        if (lowerExtension(inner) == ".mx1") return false;
    return true;
}

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    return plum::readGameFileBy(path, hasRomExtension, plum::tr("el .zip no tiene ningún cartucho de MSX (.rom, .mx1, .mx2)"), rom, error);
}

}  // namespace plummsx
