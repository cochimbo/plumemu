#include "system.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "miniz.h"
#include "core/i18n.h"
#include "../../../nintendo/src/core/console.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../pcengine/src/core/pc_engine.h"
#include "../../../wonderswan/src/core/game_file.h"
#include "../../../wonderswan/src/core/wonderswan.h"
#include "../../../atari/src/core/atari2600.h"
#include "../../../atari/src/core/atari7800.h"
#include "../../../atari/src/core/lynx.h"
#include "../../../atari/src/core/atari5200.h"
#include "../../../atari/src/core/game_file.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../neogeo/src/core/neogeo.h"
#include "../../../ngpocket/src/core/game_file.h"
#include "../../../ngpocket/src/core/ngpocket.h"
#include "../../../coleco/src/core/colecovision.h"
#include "../../../coleco/src/core/game_file.h"
#include "../../../msx/src/core/game_file.h"
#include "../../../msx/src/core/msx.h"
#include "../../../virtualboy/src/core/game_file.h"
#include "../../../virtualboy/src/core/virtualboy.h"
#include "../../../vectrex/src/core/game_file.h"
#include "../../../vectrex/src/core/vectrex.h"
#include "../../../sega/src/core/cheats.h"

namespace plumemu {

namespace {

// The names of a zip's files, without unpacking them: only its central directory is read
// (at its end), not the whole file. Reading a Neo Geo set or a Game Boy Advance zip whole
// just for its names made scanning a big library take many seconds.
std::vector<std::string> zipNames(const std::string& path) {
    std::vector<std::string> names;
    std::error_code ec;
    if (std::filesystem::is_directory(std::filesystem::u8path(path), ec)) return names;
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return names;
    in.seekg(0, std::ios::end);
    const auto size = static_cast<mz_uint64>(in.tellg());
    if (size == 0 || size == static_cast<mz_uint64>(-1)) return names;
    mz_zip_archive zip{};
    zip.m_pRead = [](void* opaque, mz_uint64 offset, void* buf, size_t n) -> size_t {
        auto* file = static_cast<std::ifstream*>(opaque);
        file->clear();
        file->seekg(static_cast<std::streamoff>(offset));
        file->read(static_cast<char*>(buf), static_cast<std::streamsize>(n));
        return static_cast<size_t>(file->gcount());
    };
    zip.m_pIO_opaque = &in;
    if (!mz_zip_reader_init(&zip, size, 0)) return names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory) names.push_back(st.m_filename);
    }
    mz_zip_reader_end(&zip);
    return names;
}

bool isZip(const std::string& path) {
    std::string e = std::filesystem::u8path(path).extension().u8string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".zip";
}

bool hasBinInside(const std::vector<std::string>& names) {
    for (std::string n : names) {
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (n.size() >= 4 && n.compare(n.size() - 4, 4, ".bin") == 0) return true;
    }
    return false;
}

bool isSevenZip(const std::string& path) {
    std::string e = std::filesystem::u8path(path).extension().u8string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".7z";
}

Family current = Family::Sega;

}  // namespace

bool isNeoGeoPocketGame(const std::string& path) {
    if (plumngp::hasRomExtension(path)) return true;
    // A .zip whose first cartridge is the Neo Geo Pocket's.
    if (!plumnin::isGameFile(path)) return false;
    for (const std::string& name : zipNames(path)) {
        if (plumngp::hasRomExtension(name)) return true;
        if (plumnin::hasRomExtension(name) || plumpce::hasRomExtension(name) || plumws::hasRomExtension(name) ||
            plumatari::hasRomExtension(name) || plumcv::hasRomExtension(name) || plummsx::hasRomExtension(name) ||
            plumvb::hasRomExtension(name) || plumvec::hasRomExtension(name))
            return false;
    }
    return false;
}

Family familyOf(const std::string& path) {
    if (plumpce::hasRomExtension(path)) return Family::PcEngine;
    if (plumngp::hasRomExtension(path)) return Family::NeoGeo;
    if (plumws::hasRomExtension(path)) return Family::WonderSwan;
    if (plumatari::hasRomExtension(path)) return Family::Atari;
    if (plumcv::hasRomExtension(path)) return Family::Coleco;
    if (plumvb::hasRomExtension(path)) return Family::VirtualBoy;
    // A Vectrex cartridge, or a .bin that starts as one ("g GCE").
    if (plumvec::hasRomExtension(path) || plumvec::isCartridgeBin(path)) return Family::Vectrex;
    // A .rom is the MSX's when it has an MSX cartridge's header (else it is no game).
    if (plummsx::hasRomExtension(path) && plummsx::isGameFile(path)) return Family::Msx;
    if (plumpce::isCdGame(path)) return Family::PcEngine;
    if (plumneo::isSetFile(path)) return Family::NeoGeo;  // a .zip with a set's chips
    if (plumnin::hasRomExtension(path)) return Family::Nintendo;
    // A .bin (alone or zipped) is the Mega Drive's or the Master System's, unless a 2600 or 5200 cartridge is in it.
    // (It unpacks a zip to look: only when there is a .bin in it.)
    if ((!isZip(path) || hasBinInside(zipNames(path))) && (plumatari::is5200Bin(path) || plumatari::is2600Bin(path)))
        return Family::Atari;
    // A .7z: Atari's or Nintendo's, as the first cartridge in it.
    if (isSevenZip(path))
        for (const std::string& name : plumatari::zipNames(path)) {
            if (plumatari::hasRomExtension(name)) return Family::Atari;
            if (plumnin::hasRomExtension(name)) return Family::Nintendo;
            if (plumvec::hasRomExtension(name)) return Family::Vectrex;
        }
    if (plumnin::isGameFile(path))  // a .zip: Nintendo's, the PC Engine's, the WonderSwan's or Atari's if it has one of their games
        for (const std::string& name : zipNames(path)) {
            if (plumnin::hasRomExtension(name)) return Family::Nintendo;
            if (plumpce::hasRomExtension(name)) return Family::PcEngine;
            if (plumws::hasRomExtension(name)) return Family::WonderSwan;
            if (plumatari::hasRomExtension(name)) return Family::Atari;
            if (plumngp::hasRomExtension(name)) return Family::NeoGeo;
            if (plumcv::hasRomExtension(name)) return Family::Coleco;
            if (plummsx::hasRomExtension(name)) return Family::Msx;
            if (plumvb::hasRomExtension(name)) return Family::VirtualBoy;
            if (plumvec::hasRomExtension(name)) return Family::Vectrex;
        }
    return Family::Sega;
}

const char* systemName(ConsoleSystem s) {
    switch (familyOf(s)) {
        case Family::Nintendo: return plumnin::systemName(toNintendo(s));
        case Family::PcEngine: return s == ConsoleSystem::PcEngineCd ? plumpce::kCdSystemName : plumpce::kSystemName;
        case Family::WonderSwan: return s == ConsoleSystem::WonderSwanColor ? plumws::kColorSystemName : plumws::kSystemName;
        case Family::Atari:
            return s == ConsoleSystem::Lynx        ? plumatari::kLynxSystemName
                   : s == ConsoleSystem::Atari7800 ? plumatari::k7800SystemName
                   : s == ConsoleSystem::Atari5200 ? plumatari::k5200SystemName
                                                   : plumatari::kSystemName;
        case Family::NeoGeo:
            return s == ConsoleSystem::NeoGeoPocketColor ? plumngp::kColorSystemName
                   : s == ConsoleSystem::NeoGeoPocket    ? plumngp::kSystemName
                                                         : plumneo::kSystemName;
        case Family::Coleco: return plumcv::kSystemName;
        case Family::Msx: return s == ConsoleSystem::Msx2 ? plummsx::kMsx2SystemName : plummsx::kSystemName;
        case Family::VirtualBoy: return plumvb::kSystemName;
        case Family::Vectrex: return plumvec::kSystemName;
        default: return plumsg::systemName(toSega(s));
    }
}

const char* systemKey(ConsoleSystem s) {
    static const char* const kKeys[] = {"MegaDrive", "32X", "MegaCD", "MasterSystem", "GameGear"};
    switch (familyOf(s)) {
        case Family::Nintendo: return plumnin::systemKey(toNintendo(s));
        case Family::PcEngine: return s == ConsoleSystem::PcEngineCd ? plumpce::kCdSystemKey : plumpce::kSystemKey;
        case Family::WonderSwan: return s == ConsoleSystem::WonderSwanColor ? plumws::kColorSystemKey : plumws::kSystemKey;
        case Family::Atari:
            return s == ConsoleSystem::Lynx        ? plumatari::kLynxSystemKey
                   : s == ConsoleSystem::Atari7800 ? plumatari::k7800SystemKey
                   : s == ConsoleSystem::Atari5200 ? plumatari::k5200SystemKey
                                                   : plumatari::kSystemKey;
        case Family::NeoGeo:
            return s == ConsoleSystem::NeoGeoPocketColor ? plumngp::kColorSystemKey
                   : s == ConsoleSystem::NeoGeoPocket    ? plumngp::kSystemKey
                                                         : plumneo::kSystemKey;
        case Family::Coleco: return plumcv::kSystemKey;
        case Family::Msx: return s == ConsoleSystem::Msx2 ? plummsx::kMsx2SystemKey : plummsx::kSystemKey;
        case Family::VirtualBoy: return plumvb::kSystemKey;
        case Family::Vectrex: return plumvec::kSystemKey;
        default: return kKeys[static_cast<int>(s)];
    }
}

ConsoleSystem detectSystem(const std::string& path) {
    switch (familyOf(path)) {
        case Family::Nintendo:
            // A zip's console by the name of its first cartridge, as plumnin::detectSystem
            // decides it, but without unpacking it (a Game Boy Advance game is up to 32 MB);
            // a .gb (maybe a Color game) is looked into.
            if (isZip(path))
                for (const std::string& name : zipNames(path)) {
                    if (!plumnin::hasRomExtension(name)) continue;
                    std::string e = std::filesystem::u8path(name).extension().u8string();
                    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (e == ".gba") return ConsoleSystem::GameBoyAdvance;
                    if (e == ".nes") return ConsoleSystem::Nes;
                    if (e == ".sfc" || e == ".smc" || e == ".fig" || e == ".swc") return ConsoleSystem::Snes;
                    if (e == ".gbc" || e == ".cgb") return ConsoleSystem::GameBoyColor;
                    break;
                }
            return fromNintendo(plumnin::detectSystem(path));
        case Family::PcEngine: return plumpce::isCdGame(path) ? ConsoleSystem::PcEngineCd : ConsoleSystem::PcEngine;
        case Family::WonderSwan: return plumws::isColorGame(path) ? ConsoleSystem::WonderSwanColor : ConsoleSystem::WonderSwan;
        case Family::Atari:
            return plumatari::isLynxGame(path)   ? ConsoleSystem::Lynx
                   : plumatari::is7800Game(path) ? ConsoleSystem::Atari7800
                   : plumatari::is5200Game(path) ? ConsoleSystem::Atari5200
                                                 : ConsoleSystem::Atari2600;
        case Family::NeoGeo:
            if (!isNeoGeoPocketGame(path)) return ConsoleSystem::NeoGeo;
            return plumngp::isColorGame(path) ? ConsoleSystem::NeoGeoPocketColor : ConsoleSystem::NeoGeoPocket;
        case Family::Coleco: return ConsoleSystem::ColecoVision;
        case Family::Msx: return plummsx::isMsx2Game(path) ? ConsoleSystem::Msx2 : ConsoleSystem::Msx;
        case Family::VirtualBoy: return ConsoleSystem::VirtualBoy;
        case Family::Vectrex: return ConsoleSystem::Vectrex;
        default: return fromSega(plumsg::detectSystem(path));
    }
}

bool isGameFile(const std::string& path) {
    // A Neo Geo set's chips are no other console's game, even when the set cannot be played
    // (a clone without its parent).
    if (plumneo::isSetFile(path)) return plumneo::isGameFile(path);
    return plumsg::isGameFile(path) || plumnin::isGameFile(path) || plumpce::isGameFile(path) || plumws::isGameFile(path) ||
           plumatari::isGameFile(path) || plumneo::isGameFile(path) || plumngp::isGameFile(path) ||
           plumcv::isGameFile(path) || plummsx::isGameFile(path) || plumvb::isGameFile(path) ||
           plumvec::isGameFile(path);
}

plum::CheatDecoder cheatDecoderFor(ConsoleSystem s) {
    if (familyOf(s) == Family::PcEngine) return plumpce::decodeCheat;
    if (familyOf(s) == Family::Coleco) return plumcv::decodeCheat;
    if (familyOf(s) == Family::Msx) return plummsx::decodeCheat;
    if (familyOf(s) == Family::VirtualBoy) return plumvb::decodeCheat;
    if (familyOf(s) == Family::Vectrex) return plumvec::decodeCheat;
    if (isNeoGeoPocket(s)) return plumngp::decodeCheat;
    if (familyOf(s) == Family::NeoGeo) return plumneo::decodeCheat;
    if (familyOf(s) == Family::WonderSwan) return plumws::decodeCheat;
    if (s == ConsoleSystem::Lynx) return plumatari::decodeCheatLynx;
    if (s == ConsoleSystem::Atari7800) return plumatari::decodeCheat7800;
    if (s == ConsoleSystem::Atari5200) return plumatari::decodeCheat5200;
    if (familyOf(s) == Family::Atari) return plumatari::decodeCheat;
    if (familyOf(s) == Family::Nintendo) return plumnin::cheatDecoderFor(toNintendo(s));
    const bool sms = s == ConsoleSystem::MasterSystem || s == ConsoleSystem::GameGear;
    return [sms](const std::string& code, plum::CheatPatch* out, std::string* error) {
        return plumsg::decodeCheat(code, out, error, sms);
    };
}

const char* cheatFormatsFor(ConsoleSystem s) {
    if (familyOf(s) == Family::PcEngine) return N_("una dirección de la RAM y su byte (F80123:09)");
    if (familyOf(s) == Family::Coleco) return N_("una dirección de la RAM y su byte (7010:09)");
    if (familyOf(s) == Family::Msx) return N_("una dirección de la RAM y su byte (E010:09)");
    if (familyOf(s) == Family::VirtualBoy) return N_("una dirección de la RAM y su byte (1A2B:09)");
    if (familyOf(s) == Family::Vectrex) return N_("una dirección de la RAM y su byte (C880:09)");
    if (isNeoGeoPocket(s)) return N_("una dirección de la RAM y su byte (4A2B:09)");
    if (familyOf(s) == Family::NeoGeo) return N_("una dirección de la RAM y su byte (10FD80:09)");
    if (familyOf(s) == Family::WonderSwan) return N_("una dirección de la RAM y su byte (1A2B:09)");
    if (s == ConsoleSystem::Lynx) return N_("una dirección de la RAM y su byte (0310:09)");
    if (s == ConsoleSystem::Atari7800) return N_("una dirección de la RAM y su byte (1805:09)");
    if (s == ConsoleSystem::Atari5200) return N_("una dirección de la RAM y su byte (0310:09)");
    if (familyOf(s) == Family::Atari) return N_("una dirección de la RAM y su byte (85:09)");
    if (familyOf(s) == Family::Nintendo) return plumnin::cheatFormatsFor(toNintendo(s));
    if (s == ConsoleSystem::MasterSystem || s == ConsoleSystem::GameGear)
        return N_("Game Genie (3A8-6CF-E66) o Action Replay (00C0-1205)");
    return N_("Game Genie (ABCD-EFGH) o Action Replay (FF0A12:0009)");
}

void setFamily(Family family) { current = family; }
Family family() { return current; }

bool songsSupported(ConsoleSystem s, bool disc) {
    if (disc) return false;
    switch (s) {
    case ConsoleSystem::MegaDrive:
    case ConsoleSystem::Mega32X:
    case ConsoleSystem::MasterSystem:
    case ConsoleSystem::GameGear:
    case ConsoleSystem::GameBoy:
    case ConsoleSystem::GameBoyColor:
    case ConsoleSystem::Nes:
    case ConsoleSystem::Snes:
    case ConsoleSystem::NeoGeo:
    case ConsoleSystem::GameBoyAdvance:
    case ConsoleSystem::PcEngine:
    case ConsoleSystem::WonderSwan:
    case ConsoleSystem::WonderSwanColor:
    case ConsoleSystem::Lynx: return true;
    default: return false;
    }
}

bool songsRippedByApp(ConsoleSystem s, bool disc) {
    if (disc) return false;
    switch (s) {
    case ConsoleSystem::NeoGeo:
    case ConsoleSystem::GameBoyAdvance:
    case ConsoleSystem::PcEngine:
    case ConsoleSystem::WonderSwan:
    case ConsoleSystem::WonderSwanColor:
    case ConsoleSystem::Lynx: return true;
    default: return false;
    }
}

}  // namespace plumemu
