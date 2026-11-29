#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "../core/system.h"

namespace plumemu {

// Finding the games of the library's folders, without the interface (Library::scan runs it
// on a thread of its own, plumemu-headless --scan-library to time it).
// Which files are games, and for which console, takes looking inside many of them (a zip's
// names, a Game Boy header, a Neo Geo set's chips, a PC Engine System Card's contents):
// seconds for a big library. What was found is kept in a file between runs (ScanCache), by
// each file's size and date, so the next start only looks into the files that changed.
struct ScannedGame {
    std::string path;
    ConsoleSystem system = ConsoleSystem::MegaDrive;
};

class ScanCache {
public:
    struct Entry {
        uint64_t size = 0;
        int64_t time = 0;  // its last write, in the filesystem clock's ticks
        bool game = false;  // a game (and not a BIOS)
        bool listed = false;  // a game file at all (a BIOS is one, but no game)
        ConsoleSystem system = ConsoleSystem::MegaDrive;
        // The files a .cue points to, or the .cue of an MSU-MD cartridge: in canonical form,
        // lowercased. They are no games of their own.
        std::vector<std::string> tracks;
    };

    // The file (in the cache folder). Entries from another version of plumemu are ignored:
    // a new one may tell other files apart.
    bool load(const std::string& file);
    bool save(const std::string& file) const;

    // By the file's path as listed (u8).
    std::unordered_map<std::string, Entry> files;
    // Each folder's signature (the names in it): a Neo Geo clone is a game only with its
    // parent beside it, and a cartridge's MSU-MD music is a .cue beside it, so when a
    // folder's names change its files are looked at again.
    std::unordered_map<std::string, uint64_t> folders;
};

struct ScanStats {
    size_t files = 0;     // game files listed
    size_t examined = 0;  // of them, looked into (not in the cache, or changed)
};

// The games of `folders` (and their subfolders, three deep), in no particular order, the
// .bin tracks a .cue points to and the BIOSes left out. `cache` (may be null) is used and
// brought up to date. `stop`, if set, ends the scan early (the result is then incomplete).
// `progress`, if set, counts the files done.
std::vector<ScannedGame> scanGames(const std::vector<std::string>& folders, ScanCache* cache,
                                   const std::atomic<bool>* stop = nullptr, std::atomic<int>* progress = nullptr,
                                   ScanStats* stats = nullptr);

}  // namespace plumemu
