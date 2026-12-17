#include "game_file.h"

#include "core/game_file_util.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "core/i18n.h"

namespace plumcv {

namespace fs = std::filesystem;

namespace {

using plum::lowerExtension;
using plum::readWhole;

}  // namespace

bool hasRomExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".col" || e == ".cv";
}

std::vector<std::string> zipNames(const std::string& path) { return plum::zipFileNames(path); }

bool isGameFile(const std::string& path) { return plum::isGameFileBy(path, hasRomExtension); }

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    return plum::readGameFileBy(path, hasRomExtension, plum::tr("el .zip no tiene ningún cartucho de ColecoVision (.col)"), rom, error);
}

std::string findBiosBeside(const std::string& gamePath) {
    std::error_code ec;
    const auto lower = [](std::string t) {
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return t;
    };
    // The folders to look in, nearest first: the game's, its bios folder, then the same one up.
    std::vector<std::pair<fs::path, bool>> dirs;  // the folder, and whether it is a bios folder
    fs::path dir = fs::absolute(fs::u8path(gamePath), ec).parent_path();
    for (int up = 0; up < 2 && !dir.empty(); ++up, dir = dir.parent_path()) {
        dirs.emplace_back(dir, lower(dir.filename().u8string()) == "bios");
        for (const char* sub : {"bios", "BIOS", "Bios"})
            if (fs::is_directory(dir / sub, ec)) dirs.emplace_back(dir / sub, true);
        if (dir == dir.parent_path()) break;
    }
    for (const auto& [d, biosFolder] : dirs) {
        for (const char* name : {"coleco.rom", "COLECO.ROM", "Coleco.rom"}) {
            const fs::path p = d / name;
            if (fs::is_regular_file(p, ec) && fs::file_size(p, ec) == 0x2000) return p.u8string();
        }
        std::vector<fs::path> named;
        for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            const std::string n = lower(it->path().filename().u8string());
            if (n.find("coleco") == std::string::npos || (!biosFolder && n.find("bios") == std::string::npos)) continue;
            std::error_code e2;
            if (it->is_regular_file(e2) && fs::file_size(it->path(), e2) == 0x2000) named.push_back(it->path());
        }
        if (!named.empty()) return std::min_element(named.begin(), named.end())->u8string();
    }
    return {};
}

}  // namespace plumcv
