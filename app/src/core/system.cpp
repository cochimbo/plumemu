#include "system.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "miniz.h"

namespace plumemu {

namespace {

// The names of a zip's files, without unpacking them.
std::vector<std::string> zipNames(const std::string& path) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    const std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::string> names;
    mz_zip_archive zip{};
    if (data.empty() || !mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) return names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory) names.push_back(st.m_filename);
    }
    mz_zip_reader_end(&zip);
    return names;
}

Family current = Family::Sega;

}  // namespace

Family familyOf(const std::string& path) {
    if (plumnin::hasRomExtension(path)) return Family::Nintendo;
    if (plumnin::isGameFile(path))  // a .zip: Nintendo's if it has one of its cartridges
        for (const std::string& name : zipNames(path))
            if (plumnin::hasRomExtension(name)) return Family::Nintendo;
    return Family::Sega;
}

bool isGameFile(const std::string& path) { return plumsg::isGameFile(path) || plumnin::isGameFile(path); }

void setFamily(Family family) { current = family; }
Family family() { return current; }

}  // namespace plumemu
