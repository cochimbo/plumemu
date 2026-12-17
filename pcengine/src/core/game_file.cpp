#include "game_file.h"

#include "core/game_file_util.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

#include "core/cd_image.h"
#include "pc_engine.h"
#include "core/i18n.h"

namespace plumpce {

namespace fs = std::filesystem;

namespace {

using plum::lowerExtension;
using plum::readWhole;

}  // namespace

bool hasRomExtension(const std::string& path) { return lowerExtension(path) == ".pce"; }

std::vector<std::string> zipNames(const std::string& path) { return plum::zipFileNames(path); }

bool isGameFile(const std::string& path) { return plum::isGameFileBy(path, hasRomExtension); }

namespace {
constexpr char kCdMark[] = "PC Engine CD-ROM SYSTEM";
}  // namespace

bool isSystemCard(const std::vector<uint8_t>& rom) {
    return std::search(rom.begin(), rom.end(), kCdMark, kCdMark + sizeof kCdMark - 1) != rom.end();
}

bool isSystemCard(const std::string& path) {
    // System Cards are 256 KB (with a copier's header, a little more); a .zip of one, less.
    std::error_code ec;
    const auto size = fs::file_size(fs::u8path(path), ec);
    if (ec || size > 0x40200 || !isGameFile(path)) return false;
    std::vector<uint8_t> rom;
    return readGameFile(path, rom, nullptr) && isSystemCard(rom);
}

bool readGameFile(const std::string& path, std::vector<uint8_t>& rom, std::string* error) {
    return plum::readGameFileBy(path, hasRomExtension, plum::tr("el .zip no tiene ninguna HuCard (.pce)"), rom, error);
}

bool hasDiscExtension(const std::string& path) {
    const std::string e = lowerExtension(path);
    return e == ".cue" || e == ".chd";
}

bool isCdGame(const std::string& path) {
    if (!hasDiscExtension(path)) return false;
    static std::mutex lock;
    static std::map<std::string, bool> known;
    {
        std::lock_guard<std::mutex> g(lock);
        auto it = known.find(path);
        if (it != known.end()) return it->second;
    }
    bool found = false;
    plum::CdImage disc;
    std::string error;
    if (disc.open(path, &error)) {
        // The boot sectors at the start of the first data track carry NEC's and Hudson's names.
        for (const plum::CdImage::Track& t : disc.tracks()) {
            if (t.audio) continue;
            uint8_t data[2048];
            for (int32_t s = 0; s < 2 && !found; ++s) {
                disc.readData(t.start + s, data);
                static const char kMark[] = "PC Engine CD-ROM SYSTEM";
                for (size_t i = 0; i + sizeof kMark - 1 <= sizeof data && !found; ++i)
                    found = std::memcmp(data + i, kMark, sizeof kMark - 1) == 0;
            }
            break;
        }
    }
    std::lock_guard<std::mutex> g(lock);
    known[path] = found;
    return found;
}

bool openCdGame(PcEngine& pce, const std::string& discPath, const std::string& systemCard, std::string* error) {
    if (systemCard.empty()) {
        if (error)
            *error = plum::tr("Los discos de PC Engine CD necesitan la BIOS de la consola, la System Card (un archivo .pce "
                              "como syscard3.pce), y plumemu no la incluye: indica dónde la tienes en Consola > BIOS.");
        return false;
    }
    std::vector<uint8_t> card;
    std::string why;
    if (!readGameFile(systemCard, card, &why)) {
        if (error) *error = plum::trf("No se pudo leer la BIOS de la PC Engine CD (%s): %s", systemCard.c_str(), why.c_str());
        return false;
    }
    auto disc = std::make_unique<plum::CdImage>();
    if (!disc->open(discPath, error)) return false;
    return pce.loadCd(std::move(card), std::move(disc), error);
}

}  // namespace plumpce
