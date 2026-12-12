#include "game_loader.h"

#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../../../atari/src/core/game_file.h"
#include "../../../coleco/src/core/game_file.h"
#include "../../../msx/src/core/game_file.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../ngpocket/src/core/game_file.h"
#include "../../../nintendo/src/core/gba/gba.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../vectrex/src/core/game_file.h"
#include "../../../virtualboy/src/core/game_file.h"
#include "../../../wonderswan/src/core/game_file.h"

namespace plumemu {
namespace mcp {

namespace {

bool readFile(const std::string& path, std::vector<uint8_t>& data) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool isFile(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

void fail(std::string* error, const std::string& why) {
    if (error) *error = why;
}

// The firmware `chosen` names, else `name` beside the game.
std::string firmware(const std::string& chosen, const std::string& game, const char* name) {
    if (!chosen.empty()) return chosen;
    const std::filesystem::path beside = std::filesystem::u8path(game).parent_path() / name;
    return isFile(beside) ? beside.u8string() : std::string();
}

template <class T>
std::unique_ptr<GameConsole> wrap(std::unique_ptr<T> console, Family family) {
    setFamily(family);
    return std::make_unique<GameConsole>(std::move(console));
}

}  // namespace

std::unique_ptr<GameConsole> openGameFile(const std::string& path, const LoaderOptions& o, std::string* error) {
    if (!isFile(std::filesystem::u8path(path)) && !std::filesystem::is_directory(std::filesystem::u8path(path))) {
        fail(error, "the file does not exist: " + path);
        return nullptr;
    }
    const Family family = familyOf(path);
    switch (family) {
        case Family::PcEngine: {
            auto next = std::make_unique<plumpce::PcEngine>();
            if (plumpce::isCdGame(path)) {
                std::string card = o.pceSystemCard.empty() ? firmware("", path, "syscard3.pce") : o.pceSystemCard;
                if (card.empty()) {
                    fail(error, "a PC Engine CD needs its System Card: pass system_card (or put syscard3.pce beside the game)");
                    return nullptr;
                }
                if (!plumpce::openCdGame(*next, path, card, error)) return nullptr;
            } else {
                std::vector<uint8_t> rom;
                if (!plumpce::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
            }
            return wrap(std::move(next), family);
        }
        case Family::WonderSwan: {
            std::vector<uint8_t> rom;
            auto next = std::make_unique<plumws::WonderSwan>();
            if (!plumws::readGameFile(path, rom, error)) return nullptr;
            next->setColor(plumws::isColorGame(path) || plumws::readCartridgeInfo(rom).color);
            if (!next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Coleco: {
            std::vector<uint8_t> rom, bios;
            auto next = std::make_unique<plumcv::ColecoVision>();
            const std::string biosPath = !o.colecoBios.empty() ? o.colecoBios : plumcv::findBiosBeside(path);
            if (biosPath.empty()) {
                fail(error, "a ColecoVision game needs its BIOS (coleco.rom): pass coleco_bios or put it beside the game");
                return nullptr;
            }
            if (!readFile(biosPath, bios)) {
                fail(error, "cannot read the ColecoVision BIOS " + biosPath);
                return nullptr;
            }
            if (!next->setBios(std::move(bios), error)) return nullptr;
            if (!plumcv::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Msx: {
            std::vector<uint8_t> rom;
            auto next = std::make_unique<plummsx::Msx>();
            if (!plummsx::readGameFile(path, rom, error)) return nullptr;
            next->setMsx2(plummsx::isMsx2Game(path));
            if (!next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::VirtualBoy: {
            std::vector<uint8_t> rom;
            auto next = std::make_unique<plumvb::VirtualBoy>();
            if (!plumvb::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Vectrex: {
            std::vector<uint8_t> rom, bios;
            auto next = std::make_unique<plumvec::Vectrex>();
            const std::string biosPath = firmware(o.vectrexBios, path, "vectrex.bin");
            if (biosPath.empty() || !readFile(biosPath, bios)) {
                fail(error, "the Vectrex needs its BIOS (8 KB): pass vectrex_bios or put vectrex.bin beside the game");
                return nullptr;
            }
            if (!next->setBios(std::move(bios), error)) return nullptr;
            if (!plumvec::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::NeoGeo: {
            if (isNeoGeoPocketGame(path)) {
                std::vector<uint8_t> rom;
                auto next = std::make_unique<plumngp::NeoGeoPocket>();
                if (!plumngp::readGameFile(path, rom, error)) return nullptr;
                next->setColor(plumngp::isColorGame(path) || plumngp::readCartridgeInfo(rom).color);
                if (!next->loadRom(std::move(rom), error)) return nullptr;
                return wrap(std::move(next), family);
            }
            const std::string biosPath = !o.neoGeoBios.empty() ? o.neoGeoBios : plumneo::findBiosBeside(path);
            if (biosPath.empty()) {
                fail(error, "a Neo Geo game needs its BIOS (neogeo.zip): pass neogeo_bios or put it beside the game");
                return nullptr;
            }
            plumneo::BiosKind kind = plumneo::BiosKind::Aes;
            if (o.neoGeoBiosKind == "mvs") kind = plumneo::BiosKind::Mvs;
            else if (o.neoGeoBiosKind == "unibios") kind = plumneo::BiosKind::Unibios;
            plumneo::Bios bios;
            if (!plumneo::readBios(biosPath, kind, bios, error)) return nullptr;
            plumneo::RomSet set;
            if (!plumneo::readRomSet(path, set, error)) return nullptr;
            auto next = std::make_unique<plumneo::NeoGeo>();
            next->setBios(std::move(bios));
            next->setClock(static_cast<int64_t>(std::time(nullptr)));
            if (!next->loadGame(std::move(set), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Atari: {
            std::vector<uint8_t> rom;
            if (plumatari::isLynxGame(path)) {
                std::vector<uint8_t> boot;
                auto next = std::make_unique<plumatari::Lynx>();
                if (!o.lynxBoot.empty() && readFile(o.lynxBoot, boot)) next->setBios(boot);
                if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
                return wrap(std::move(next), family);
            }
            if (plumatari::is5200Game(path)) {
                std::vector<uint8_t> bios;
                auto next = std::make_unique<plumatari::Atari5200>();
                const std::string biosPath = firmware(o.atari5200Bios, path, "5200.rom");
                if (!biosPath.empty() && readFile(biosPath, bios) && !next->setBios(std::move(bios), error)) return nullptr;
                if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
                return wrap(std::move(next), family);
            }
            if (plumatari::is7800Game(path)) {
                auto next = std::make_unique<plumatari::Atari7800>();
                if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
                return wrap(std::move(next), family);
            }
            auto next = std::make_unique<plumatari::Atari2600>();
            if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Nintendo: {
            std::unique_ptr<plumnin::Console> next = plumnin::openGame(path, error);
            if (!next) return nullptr;
            return wrap(std::move(next), family);
        }
        case Family::Sega: break;
    }
    auto md = std::make_unique<plumsg::MegaDrive>();
    setFamily(Family::Sega);
    if (!md->loadRom(path, error)) return nullptr;
    return std::make_unique<GameConsole>(std::move(md));
}

}  // namespace mcp
}  // namespace plumemu
