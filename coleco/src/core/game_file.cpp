#include "game_file.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"
#include "miniz.h"
#include "core/zip_limits.h"

namespace plumcv {

namespace fs = std::filesystem;

namespace {

std::string lowerExtension(const std::string& path) {
    std::string e = fs::u8path(path).extension().u8string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}

bool readWhole(const std::string& path, std::vector<uint8_t>& out) {
    std::error_code ec;
    if (fs::is_directory(fs::u8path(path), ec)) return false;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace

bool hasRomExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".col" || e == ".cv";
}

std::vector<std::string> zipNames(const std::string& path) {
    std::vector<std::string> names;
    if (lowerExtension(path) != ".zip") return names;
    std::vector<uint8_t> data;
    mz_zip_archive zip{};
    if (!readWhole(path, data) || data.empty() || !mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) return names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory) names.push_back(st.m_filename);
    }
    mz_zip_reader_end(&zip);
    return names;
}

bool isGameFile(const std::string& path) {
    if (hasRomExtension(path)) return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return true;
    return false;
}

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    std::vector<uint8_t> data;
    if (!readWhole(path, data)) {
        if (error) *error = plum::tr("no se pudo leer el archivo");
        return false;
    }
    if (lowerExtension(path) != ".zip") {
        rom = std::move(data);
        return true;
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) {
        if (error) *error = plum::tr("el .zip está dañado");
        return false;
    }
    bool found = false;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip) && !found; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || !hasRomExtension(st.m_filename)) continue;
        size_t size = 0;
        void* bytes = plum::extractZipEntry(&zip, i, &size);
        if (!bytes) continue;
        rom.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size);
        mz_free(bytes);
        found = true;
    }
    mz_zip_reader_end(&zip);
    if (!found && error) *error = plum::tr("el .zip no tiene ningún cartucho de ColecoVision (.col)");
    return found;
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
