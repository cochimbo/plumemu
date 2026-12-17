#include "game_file.h"

#include "core/game_file_util.h"

#include <filesystem>

#include "core/i18n.h"

namespace plumngp {

namespace fs = std::filesystem;

namespace {

using plum::lowerExtension;
using plum::readWhole;

}  // namespace

bool hasRomExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".ngp" || e == ".ngc" || e == ".npc";
}

std::vector<std::string> zipNames(const std::string& path) { return plum::zipFileNames(path); }

bool isGameFile(const std::string& path) { return plum::isGameFileBy(path, hasRomExtension); }

bool isColorGame(const std::string& path) {
    if (hasRomExtension(path)) return lowerExtension(path) != ".ngp";
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return lowerExtension(name) != ".ngp";
    return false;
}

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    return plum::readGameFileBy(path, hasRomExtension, plum::tr("el .zip no tiene ningún cartucho de Neo Geo Pocket (.ngp, .ngc)"), rom, error);
}

}  // namespace plumngp
