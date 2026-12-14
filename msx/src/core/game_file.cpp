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

namespace plummsx {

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
    return e == ".rom" || e == ".mx1" || e == ".mx2";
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
    if (!found && error) *error = plum::tr("el .zip no tiene ningún cartucho de MSX (.rom, .mx1, .mx2)");
    return found;
}

}  // namespace plummsx
