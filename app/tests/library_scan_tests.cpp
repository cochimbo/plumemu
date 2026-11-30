// The library's scan (frontend/library_scan.h): which files are games, and what the cache
// of a scan keeps for the next one. With --bench FOLDER... [--cache FILE], times a scan of
// those folders instead (as plumemu does at start), twice with the cache.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/app_info.h"
#include "frontend/library_scan.h"
#include "miniz.h"

namespace fs = std::filesystem;
using namespace plumemu;

static int failures = 0;
#define CHECK(c)                                                               \
    do {                                                                       \
        if (!(c)) {                                                            \
            std::fprintf(stderr, "%s:%d: falla %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static void write(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << data;
}

// A zip with one stored (not compressed) file, as a zip tool writes it.
static std::string zipOf(const std::string& name, const std::string& data) {
    auto u16 = [](std::string& s, uint16_t v) { s += static_cast<char>(v & 0xFF), s += static_cast<char>(v >> 8); };
    auto u32 = [&](std::string& s, uint32_t v) { u16(s, static_cast<uint16_t>(v)), u16(s, static_cast<uint16_t>(v >> 16)); };
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(data.data()), data.size()));
    const uint32_t size = static_cast<uint32_t>(data.size());
    std::string z;
    u32(z, 0x04034b50), u16(z, 10), u16(z, 0), u16(z, 0), u16(z, 0), u16(z, 0), u32(z, crc), u32(z, size), u32(z, size);
    u16(z, static_cast<uint16_t>(name.size())), u16(z, 0);
    z += name + data;
    const uint32_t central = static_cast<uint32_t>(z.size());
    u32(z, 0x02014b50), u16(z, 20), u16(z, 10), u16(z, 0), u16(z, 0), u16(z, 0), u16(z, 0), u32(z, crc), u32(z, size), u32(z, size);
    u16(z, static_cast<uint16_t>(name.size())), u16(z, 0), u16(z, 0), u16(z, 0), u16(z, 0), u32(z, 0), u32(z, 0);
    z += name;
    const uint32_t centralSize = static_cast<uint32_t>(z.size()) - central;
    u32(z, 0x06054b50), u16(z, 0), u16(z, 0), u16(z, 1), u16(z, 1), u32(z, centralSize), u32(z, central), u16(z, 0);
    return z;
}

static std::map<std::string, ConsoleSystem> byName(const std::vector<ScannedGame>& games) {
    std::map<std::string, ConsoleSystem> out;
    for (const ScannedGame& g : games) out[fs::u8path(g.path).filename().u8string()] = g.system;
    return out;
}

static int bench(const std::vector<std::string>& folders, const std::string& cacheFile) {
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point a) {
        return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - a).count());
    };
    for (int run = 0; run < 3; ++run) {
        ScanCache cache;
        const Clock::time_point start = Clock::now();
        const bool cached = run > 0 && !cacheFile.empty();
        if (cached) cache.load(cacheFile);
        ScanStats stats;
        const std::vector<ScannedGame> games = scanGames(folders, run == 0 && cacheFile.empty() ? nullptr : &cache, nullptr, nullptr, &stats);
        if (!cacheFile.empty()) cache.save(cacheFile);
        std::printf("%s: %zu juegos, %zu archivos mirados por dentro, %lld ms\n",
                    run == 0 ? "sin caché" : "con caché", games.size(), stats.examined, ms(start));
        if (run == 0) {
            // PLUM_SCAN_LIST=1: every game found, to compare two versions' scans.
            if (std::getenv("PLUM_SCAN_LIST"))
                for (const ScannedGame& g : games) std::fprintf(stderr, "%s\t%s\n", systemKey(g.system), g.path.c_str());
            std::map<std::string, int> count;
            for (const ScannedGame& g : games) ++count[systemKey(g.system)];
            for (const auto& [k, n] : count) std::printf("  %s: %d\n", k.c_str(), n);
            if (!cacheFile.empty()) fs::remove(fs::u8path(cacheFile));
        }
        if (cacheFile.empty()) break;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) {
        std::vector<std::string> folders;
        std::string cache;
        for (int i = 2; i < argc; ++i) {
            if (std::strcmp(argv[i], "--cache") == 0 && i + 1 < argc) cache = argv[++i];
            else folders.push_back(argv[i]);
        }
        return bench(folders, cache);
    }
    const fs::path root = fs::u8path(argc > 1 ? argv[1] : "library_scan_test");
    fs::remove_all(root);
    const fs::path games = root / "juegos";
    write(games / "Mario (E).nes", std::string("NES\x1a", 4) + std::string(0x4000, '\0'));
    write(games / "gba" / "Wario Land 4 (E).zip", zipOf("Wario Land 4 (E).gba", std::string(0x200, '\x55')));
    write(games / "cd" / "Sonic CD (E).cue", "FILE \"Sonic CD (E).bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n");
    write(games / "cd" / "Sonic CD (E).bin", std::string(2352, '\0'));  // the disc's track: no game of its own
    write(games / "[BIOS] Mega-CD (Europe).bin", std::string(0x20000, '\0'));
    write(games / "leeme.txt", "hola");

    const std::map<std::string, ConsoleSystem> expected = {
        {"Mario (E).nes", ConsoleSystem::Nes},
        {"Wario Land 4 (E).zip", ConsoleSystem::GameBoyAdvance},
        {"Sonic CD (E).cue", ConsoleSystem::MegaCD},
    };
    const std::vector<std::string> folders = {games.u8string()};
    // Without a cache, with an empty one, and with the one saved by that.
    CHECK(byName(scanGames(folders, nullptr)) == expected);
    ScanCache cache;
    ScanStats stats;
    CHECK(byName(scanGames(folders, &cache, nullptr, nullptr, &stats)) == expected);
    CHECK(stats.files == 5);  // the BIOS and the track are game files, but no games
    CHECK(stats.examined == 6);
    const std::string file = (root / "cache" / "library.txt").u8string();
    CHECK(cache.save(file));
    ScanCache again;
    CHECK(again.load(file));
    CHECK(again.files.size() == cache.files.size());
    std::atomic<int> progress{0};
    CHECK(byName(scanGames(folders, &again, nullptr, &progress, &stats)) == expected);
    CHECK(stats.examined == 0);
    CHECK(progress == 6);

    // A file that changes is looked into again; a folder with a new file, all of it.
    write(games / "Mario (E).nes", std::string("NES\x1a", 4) + std::string(0x8000, '\0'));
    CHECK(byName(scanGames(folders, &again, nullptr, nullptr, &stats)) == expected);
    CHECK(stats.examined == 1);
    write(games / "gba" / "Golden Sun (E).zip", zipOf("Golden Sun (E).gba", std::string(0x200, '\x66')));
    std::map<std::string, ConsoleSystem> more = expected;
    more["Golden Sun (E).zip"] = ConsoleSystem::GameBoyAdvance;
    CHECK(byName(scanGames(folders, &again, nullptr, nullptr, &stats)) == more);
    CHECK(stats.examined == 2);
    // A file gone is gone from the cache too.
    fs::remove(games / "leeme.txt");
    CHECK(byName(scanGames(folders, &again, nullptr, nullptr, &stats)) == more);
    CHECK(again.files.size() == 6);

    // Another version's cache is not used.
    write(fs::u8path(file), "plumemu-library 0 antigua\nF\t1\t1\t2\tNES\tx.nes\n");
    CHECK(!again.load(file));
    CHECK(again.files.empty());
    // Nor one of this same version from before a console was added (its games were
    // another console's then: the 5200's .bin, the Mega Drive's).
    write(fs::u8path(file), std::string("plumemu-library 1 ") + plum::appInfo().version + "\nF\t1\t1\t2\tMegaDrive\tx.bin\n");
    CHECK(!again.load(file));
    CHECK(again.files.empty());

    // A stopped scan finds nothing (and leaves the cache as it was).
    std::atomic<bool> stop{true};
    CHECK(scanGames(folders, &cache, &stop).empty());

    if (failures) std::fprintf(stderr, "%d fallos\n", failures);
    else std::printf("library_scan: todo bien\n");
    return failures ? 1 : 0;
}
