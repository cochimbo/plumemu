#include "system.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "miniz.h"
#include "core/i18n.h"
#include "../../../nintendo/src/core/console.h"
#include "../../../sega/src/core/cheats.h"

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

const char* systemName(ConsoleSystem s) {
    return familyOf(s) == Family::Nintendo ? plumnin::systemName(toNintendo(s)) : plumsg::systemName(toSega(s));
}

const char* systemKey(ConsoleSystem s) {
    static const char* const kKeys[] = {"MegaDrive", "32X", "MegaCD", "MasterSystem", "GameGear"};
    return familyOf(s) == Family::Nintendo ? plumnin::systemKey(toNintendo(s)) : kKeys[static_cast<int>(s)];
}

ConsoleSystem detectSystem(const std::string& path) {
    return familyOf(path) == Family::Nintendo ? fromNintendo(plumnin::detectSystem(path)) : fromSega(plumsg::detectSystem(path));
}

bool isGameFile(const std::string& path) { return plumsg::isGameFile(path) || plumnin::isGameFile(path); }

plum::CheatDecoder cheatDecoderFor(ConsoleSystem s) {
    if (familyOf(s) == Family::Nintendo) return plumnin::cheatDecoderFor(toNintendo(s));
    const bool sms = s == ConsoleSystem::MasterSystem || s == ConsoleSystem::GameGear;
    return [sms](const std::string& code, plum::CheatPatch* out, std::string* error) {
        return plumsg::decodeCheat(code, out, error, sms);
    };
}

const char* cheatFormatsFor(ConsoleSystem s) {
    if (familyOf(s) == Family::Nintendo) return plumnin::cheatFormatsFor(toNintendo(s));
    if (s == ConsoleSystem::MasterSystem || s == ConsoleSystem::GameGear)
        return N_("Game Genie (3A8-6CF-E66) o Action Replay (00C0-1205)");
    return N_("Game Genie (ABCD-EFGH) o Action Replay (FF0A12:0009)");
}

void setFamily(Family family) { current = family; }
Family family() { return current; }

}  // namespace plumemu
