#include "game_file.h"

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"
#include "core/seven_zip.h"
#include "miniz.h"
#include "core/zip_limits.h"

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

bool isCartridgeFile(const std::string& path) {
    const std::string e = lowerExtension(path);
    return (e == ".vec" || e == ".gam" || e == ".bin") && hasCartridgeHeader(path);
}

std::vector<std::string> zipNames(const std::string& path) {
    std::vector<std::string> names;
    const std::string e = lowerExtension(path);
    if (e != ".zip" && e != ".7z") return names;
    std::vector<uint8_t> data;
    if (!readWhole(path, data) || data.empty()) return names;
    if (e == ".7z") {
        plum::SevenZip archive;
        if (archive.open(std::move(data)))
            for (const plum::SevenZip::Entry& en : archive.entries())
                if (!en.directory) names.push_back(en.name);
        return names;
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) return names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory) names.push_back(st.m_filename);
    }
    mz_zip_reader_end(&zip);
    return names;
}

int dumpRank(const std::string& name) {
    // GoodTools' marks: [b] a bad dump, [h] or a hack, [o] an overdump, [a] another version.
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (n.find("[b") != std::string::npos) return 4;
    if (n.find("[h") != std::string::npos || n.find("hack") != std::string::npos) return 3;
    if (n.find("[o") != std::string::npos) return 2;
    if (n.find('[') != std::string::npos) return 1;
    return 0;
}

bool isGameFile(const std::string& path) {
    if (isCartridgeFile(path)) return true;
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
    const std::string e = lowerExtension(path);
    if (e != ".zip" && e != ".7z") {
        rom = std::move(data);
        return true;
    }
    // Of the cartridges inside, the good dump (a set has its bad dumps and hacks with it).
    if (plum::SevenZip::isSevenZip(data.data(), data.size())) {
        plum::SevenZip archive;
        if (!archive.open(std::move(data), error)) return false;
        size_t best = SIZE_MAX;
        for (size_t i = 0; i < archive.entries().size(); ++i) {
            const plum::SevenZip::Entry& en = archive.entries()[i];
            if (en.directory || !hasRomExtension(en.name)) continue;
            if (best == SIZE_MAX || dumpRank(en.name) < dumpRank(archive.entries()[best].name)) best = i;
        }
        if (best == SIZE_MAX) {
            if (error) *error = plum::tr("el .7z no tiene ningún cartucho de Vectrex (.vec)");
            return false;
        }
        return archive.extract(best, rom, error);
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) {
        if (error) *error = plum::tr("el .zip está dañado");
        return false;
    }
    int best = -1;
    std::string bestName;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || !hasRomExtension(st.m_filename)) continue;
        if (best < 0 || dumpRank(st.m_filename) < dumpRank(bestName)) best = static_cast<int>(i), bestName = st.m_filename;
    }
    bool found = false;
    if (best >= 0) {
        size_t size = 0;
        void* bytes = plum::extractZipEntry(&zip, static_cast<mz_uint>(best), &size);
        if (bytes) {
            rom.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size);
            mz_free(bytes);
            found = true;
        }
    }
    mz_zip_reader_end(&zip);
    if (!found && error) *error = plum::tr("el .zip no tiene ningún cartucho de Vectrex (.vec)");
    return found;
}

}  // namespace plumvec
