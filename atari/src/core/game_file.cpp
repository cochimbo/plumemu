#include "game_file.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "core/i18n.h"
#include "core/seven_zip.h"
#include "miniz.h"
#include "core/zip_limits.h"

namespace plumatari {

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

bool hasBinExtension(const std::string& path) { return lowerExtension(path) == ".bin"; }

// A .zip or a .7z.
bool isArchive(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".zip" || e == ".7z";
}

bool hasMark(const std::vector<uint8_t>& d, size_t at, const char* mark) {
    const size_t n = std::char_traits<char>::length(mark);
    return at + n <= d.size() && std::equal(mark, mark + n, d.begin() + static_cast<std::ptrdiff_t>(at));
}

// The first file in a zip that `want` takes, unpacked (false if it is bigger than `most`).
template <class Want>
bool firstInZip(const std::vector<uint8_t>& data, Want want, std::vector<uint8_t>& out, size_t most = SIZE_MAX) {
    if (plum::SevenZip::isSevenZip(data.data(), data.size())) {
        plum::SevenZip archive;
        if (!archive.open(data)) return false;
        for (size_t i = 0; i < archive.entries().size(); ++i) {
            const plum::SevenZip::Entry& e = archive.entries()[i];
            if (e.directory || !want(e.name)) continue;
            return e.size <= most && archive.extract(i, out);
        }
        return false;
    }
    mz_zip_archive zip{};
    if (data.empty() || !mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) return false;
    bool found = false;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip) && !found; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || !want(std::string(st.m_filename))) continue;
        if (st.m_uncomp_size > most) break;
        size_t size = 0;
        void* bytes = plum::extractZipEntry(&zip, i, &size);
        if (!bytes) continue;
        out.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size);
        mz_free(bytes);
        found = true;
    }
    mz_zip_reader_end(&zip);
    return found;
}

}  // namespace

bool hasRomExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".a26" || e == ".a78" || e == ".lnx" || e == ".lyx" || e == ".a52";
}

bool is5200Game(const std::string& path) {
    if (lowerExtension(path) == ".a52") return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return lowerExtension(name) == ".a52";
    return is5200Bin(path);
}

bool looks5200(const std::vector<uint8_t>& d) {
    const size_t n = d.size();
    if (n != 0x1000 && n != 0x2000 && n != 0x4000 && n != 0x8000) return false;
    // A Master System's or Game Gear's header.
    for (size_t at : {size_t{0x1FF0}, size_t{0x3FF0}, size_t{0x7FF0}})
        if (hasMark(d, at, "TMR SEGA")) return false;
    const uint8_t start = d[n - 1];
    auto digit = [](uint8_t b) { return b >= 0x50 && b <= 0x59; };
    return start >= 0x40 && start < 0xC0 && (d[n - 3] == 0xFF || (digit(d[n - 3]) && digit(d[n - 4])));
}

bool is5200Bin(const std::string& path) {
    std::error_code ec;
    if (hasBinExtension(path)) {
        const auto size = fs::file_size(fs::u8path(path), ec);
        if (ec || size > 0x8000) return false;
        std::vector<uint8_t> data;
        return readWhole(path, data) && looks5200(data);
    }
    if (!isArchive(path)) return false;
    std::vector<uint8_t> data, rom;
    if (!readWhole(path, data)) return false;
    return firstInZip(data, [](const std::string& name) { return hasBinExtension(name); }, rom, 0x8000) && looks5200(rom);
}

bool is7800Game(const std::string& path) {
    if (lowerExtension(path) == ".a78") return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return lowerExtension(name) == ".a78";
    return false;
}

bool isLynxGame(const std::string& path) {
    const std::string e = lowerExtension(path);
    if (e == ".lnx" || e == ".lyx") return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return lowerExtension(name) == ".lnx" || lowerExtension(name) == ".lyx";
    return false;
}

std::vector<std::string> zipNames(const std::string& path) {
    std::vector<std::string> names;
    if (!isArchive(path)) return names;
    std::vector<uint8_t> data;
    if (lowerExtension(path) == ".7z") {
        plum::SevenZip archive;
        if (readWhole(path, data) && archive.open(std::move(data)))
            for (const plum::SevenZip::Entry& e : archive.entries())
                if (!e.directory) names.push_back(e.name);
        return names;
    }
    mz_zip_archive zip{};
    if (!readWhole(path, data) || data.empty() || !mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) return names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory) names.push_back(st.m_filename);
    }
    mz_zip_reader_end(&zip);
    return names;
}

bool looks2600(const std::vector<uint8_t>& d) {
    const size_t n = d.size();
    if (n != 0x800 && n != 0x1000 && n != 0x2000 && n != 0x3000 && n != 0x4000 && n != 0x8000 && n != 0x10000) return false;
    // A Mega Drive's header, and a Master System's or Game Gear's.
    if (hasMark(d, 0x100, "SEGA")) return false;
    for (size_t at : {size_t{0x1FF0}, size_t{0x3FF0}, size_t{0x7FF0}})
        if (hasMark(d, at, "TMR SEGA")) return false;
    const size_t bank = std::min<size_t>(n, 0x1000);
    for (size_t end = bank; end <= n; end += bank)
        if (!(d[end - 3] & 0x10)) return false;
    return true;
}

bool is2600Bin(const std::string& path) {
    std::error_code ec;
    if (hasBinExtension(path)) {
        const auto size = fs::file_size(fs::u8path(path), ec);
        if (ec || size > 0x10000) return false;
        std::vector<uint8_t> data;
        return readWhole(path, data) && looks2600(data);
    }
    if (!isArchive(path)) return false;
    std::vector<uint8_t> data, rom;
    if (!readWhole(path, data)) return false;
    return firstInZip(data, [](const std::string& name) { return hasRomExtension(name) || hasBinExtension(name); }, rom,
                      0x10000) &&
           looks2600(rom);
}

bool isGameFile(const std::string& path) {
    if (hasRomExtension(path)) return true;
    for (const std::string& name : zipNames(path))
        if (hasRomExtension(name)) return true;
    return is2600Bin(path) || is5200Bin(path);
}

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    std::vector<uint8_t> data;
    if (!readWhole(path, data)) {
        if (error) *error = plum::tr("no se pudo leer el archivo");
        return false;
    }
    if (!isArchive(path)) {
        rom = std::move(data);
        return true;
    }
    if (plum::SevenZip::isSevenZip(data.data(), data.size())) {
        plum::SevenZip archive;
        if (!archive.open(data, error)) return false;
        // A cartridge with its own extension first; else a 2600 one as a .bin.
        for (const bool bin : {false, true})
            for (size_t i = 0; i < archive.entries().size(); ++i) {
                const plum::SevenZip::Entry& e = archive.entries()[i];
                if (e.directory || !(bin ? hasBinExtension(e.name) : hasRomExtension(e.name))) continue;
                if (!archive.extract(i, rom, error)) return false;
                if (!bin || looks2600(rom) || looks5200(rom)) return true;
                break;
            }
        if (error) *error = plum::tr("el .7z no tiene ningún cartucho de Atari (.a26, .a78, .lnx, .a52)");
        return false;
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) {
        if (error) *error = plum::tr("el .zip está dañado");
        return false;
    }
    mz_zip_reader_end(&zip);
    // A cartridge with its own extension first; else a 2600 one as a .bin.
    const bool found = firstInZip(data, [](const std::string& name) { return hasRomExtension(name); }, rom) ||
                       (firstInZip(data, [](const std::string& name) { return hasBinExtension(name); }, rom) && (looks2600(rom) || looks5200(rom)));
    if (!found && error) *error = plum::tr("el .zip no tiene ningún cartucho de Atari (.a26, .a78, .lnx, .a52)");
    return found;
}

}  // namespace plumatari
