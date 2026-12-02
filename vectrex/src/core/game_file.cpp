#include "game_file.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"
#include "miniz.h"

namespace plumvec {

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
    return e == ".vec" || e == ".gam";
}

bool looksLikeCartridge(const uint8_t* data, size_t size) {
    return size >= 5 && data[0] == 'g' && data[1] == ' ' && data[2] == 'G' && data[3] == 'C' && data[4] == 'E';
}

bool hasCartridgeHeader(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    uint8_t head[5] = {};
    if (!in.read(reinterpret_cast<char*>(head), sizeof head)) return false;
    return looksLikeCartridge(head, sizeof head);
}

bool isCartridgeBin(const std::string& path) { return lowerExtension(path) == ".bin" && hasCartridgeHeader(path); }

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
    if (isCartridgeBin(path)) return true;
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
        void* bytes = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
        if (!bytes) continue;
        rom.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size);
        mz_free(bytes);
        found = true;
    }
    mz_zip_reader_end(&zip);
    if (!found && error) *error = plum::tr("el .zip no tiene ningún cartucho de Vectrex (.vec)");
    return found;
}

}  // namespace plumvec
