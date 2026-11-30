#include "library_scan.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>
#include <thread>
#include <unordered_set>

#include "core/app_info.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../sega/src/core/system.h"

namespace plumemu {

namespace fs = std::filesystem;

namespace {

// Changed when what scanGames finds for a file changes (with plumemu's version, which
// also makes the cache be rebuilt, and the number of consoles: a build with a new console
// that keeps its version, as a local one does, would otherwise go on listing that
// console's games where the old build put them, the 5200's .bin as Mega Drive games).
constexpr int kScanVersion = 2;
constexpr int kMaxDepth = 3;  // subfolders scanned below the library folder

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// A console's BIOS kept with the games: by its name ("bios_CD_U.bin", "[BIOS] Mega-CD
// (Japan).bin", "syscard3.pce", "Super CD-ROM2 System V3.00 (J).pce"), or, for the PC
// Engine CD's System Cards, which have a game's extension, by what is in them; the Game
// Boy Advance's gba.bin by its name and size.
bool isBiosFile(const fs::path& path) {
    const std::string name = lower(path.filename().u8string());
    for (const char* word : {"bios", "syscard", "system card", "cd-rom system", "cd-rom2 system", "cd-rom\xc2\xb2 system",
                             "cd rom system", "cd rom2 system", "cdrom system", "cdrom2 system", "games express"})
        if (name.find(word) != std::string::npos) return true;
    // The Game Boy Advance's, by the other name it goes by: gba.bin, 16 KB.
    std::error_code ec;
    if (name == "gba.bin" && fs::file_size(path, ec) == 0x4000 && !ec) return true;
    return plumpce::isSystemCard(path.u8string()) || plumneo::isBiosFile(path.u8string());
}

std::string canonicalKey(const fs::path& p) {
    std::error_code ec;
    return lower(fs::weakly_canonical(p, ec).u8string());
}

// What a file is, looked into (what Library::scan did for each file).
ScanCache::Entry examine(const fs::path& p) {
    ScanCache::Entry e;
    const std::string path = p.u8string();
    if (!isGameFile(path)) return e;
    e.listed = true;
    if (isBiosFile(p)) return e;  // a BIOS is not a game
    e.game = true;
    if (lower(p.extension().u8string()) == ".cue")
        for (const std::string& t : plumsg::cueFiles(path)) e.tracks.push_back(canonicalKey(fs::u8path(t)));
    // An MSU-MD cartridge's .cue is its music, not a game of its own.
    else if (const std::string cue = plumsg::msuMdCue(path); !cue.empty())
        e.tracks.push_back(canonicalKey(fs::u8path(cue)));
    e.system = detectSystem(path);
    return e;
}

uint64_t fnv(uint64_t h, const std::string& s) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return (h ^ 0xff) * 1099511628211ull;
}

std::string header() {
    return "plumemu-library " + std::to_string(kScanVersion) + "." + std::to_string(kSystemCount) + " " +
           plum::appInfo().version;
}

bool systemByKey(const std::string& key, ConsoleSystem* s) {
    for (int i = 0; i < kSystemCount; ++i)
        if (key == systemKey(static_cast<ConsoleSystem>(i))) {
            *s = static_cast<ConsoleSystem>(i);
            return true;
        }
    return false;
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t tab; (tab = line.find('\t', start)) != std::string::npos; start = tab + 1)
        out.push_back(line.substr(start, tab - start));
    out.push_back(line.substr(start));
    return out;
}

}  // namespace

// One line per file: F, size, time, what it is (0 no game file, 1 a BIOS, 2 a game), its
// console, its path and its tracks; one per folder: D, its signature and its path.
bool ScanCache::load(const std::string& file) {
    files.clear();
    folders.clear();
    std::ifstream in(fs::u8path(file), std::ios::binary);
    std::string line;
    if (!in || !std::getline(in, line) || line != header()) return false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::vector<std::string> f = split(line);
        if (f.size() == 3 && f[0] == "D") {
            folders[f[2]] = std::strtoull(f[1].c_str(), nullptr, 16);
        } else if (f.size() >= 6 && f[0] == "F") {
            Entry e;
            e.size = std::strtoull(f[1].c_str(), nullptr, 10);
            e.time = std::strtoll(f[2].c_str(), nullptr, 10);
            e.listed = f[3] != "0";
            e.game = f[3] == "2";
            if (e.game && !systemByKey(f[4], &e.system)) continue;
            e.tracks.assign(f.begin() + 6, f.end());
            files[f[5]] = std::move(e);
        }
    }
    return true;
}

bool ScanCache::save(const std::string& file) const {
    std::error_code ec;
    const fs::path target = fs::u8path(file);
    fs::create_directories(target.parent_path(), ec);
    const fs::path temp = fs::u8path(file + ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << header() << '\n';
        char hex[24];
        for (const auto& [path, sig] : folders) {
            std::snprintf(hex, sizeof hex, "%llx", static_cast<unsigned long long>(sig));
            out << "D\t" << hex << '\t' << path << '\n';
        }
        for (const auto& [path, e] : files) {
            out << "F\t" << e.size << '\t' << e.time << '\t' << (e.game ? '2' : e.listed ? '1' : '0') << '\t'
                << (e.game ? systemKey(e.system) : "-") << '\t' << path;
            for (const std::string& t : e.tracks) out << '\t' << t;
            out << '\n';
        }
        if (!out.flush()) return false;
    }
    fs::rename(temp, target, ec);
    if (ec) fs::remove(temp, ec);
    return !ec;
}

std::vector<ScannedGame> scanGames(const std::vector<std::string>& folders, ScanCache* cache, const std::atomic<bool>* stop,
                                   std::atomic<int>* progress, ScanStats* stats) {
    auto stopped = [&] { return stop && stop->load(); };
    // The files, with their size and date (which listing a folder gives on Windows without
    // opening them), and each folder's signature.
    struct File {
        fs::path path;
        std::string key;
        uint64_t size;
        int64_t time;
        std::string folder;
        ScanCache::Entry entry;
        bool known = false;
    };
    std::vector<File> files;
    std::unordered_map<std::string, std::vector<std::string>> names;  // each folder's
    std::error_code ec;
    for (const std::string& folder : folders) {
        const fs::path root = fs::u8path(folder);
        if (folder.empty() || !fs::is_directory(root, ec)) continue;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end && !stopped(); it.increment(ec)) {
            if (it.depth() >= kMaxDepth) it.disable_recursion_pending();
            std::error_code fec;
            if (!it->is_regular_file(fec)) continue;
            File f;
            f.path = it->path();
            f.key = f.path.u8string();
            f.size = it->file_size(fec);
            f.time = static_cast<int64_t>(it->last_write_time(fec).time_since_epoch().count());
            f.folder = f.path.parent_path().u8string();
            names[f.folder].push_back(lower(f.path.filename().u8string()));
            files.push_back(std::move(f));
        }
        ec.clear();
    }
    std::unordered_map<std::string, uint64_t> signatures;
    for (auto& [folder, list] : names) {
        std::sort(list.begin(), list.end());
        uint64_t h = 1469598103934665603ull;
        for (const std::string& n : list) h = fnv(h, n);
        signatures[folder] = h;
    }

    // What the cache already knows: the files of the same size and date, in a folder whose
    // names did not change.
    std::vector<size_t> todo;
    for (size_t i = 0; i < files.size(); ++i) {
        File& f = files[i];
        if (cache) {
            const auto it = cache->files.find(f.key);
            const auto sig = cache->folders.find(f.folder);
            if (it != cache->files.end() && it->second.size == f.size && it->second.time == f.time &&
                sig != cache->folders.end() && sig->second == signatures[f.folder]) {
                f.entry = it->second;
                f.known = true;
                if (progress) ++*progress;
                continue;
            }
        }
        todo.push_back(i);
    }
    // The rest, looked into by a few threads: it is mostly waiting for the disk.
    {
        std::atomic<size_t> next{0};
        auto work = [&] {
            for (size_t n; !stopped() && (n = next++) < todo.size();) {
                File& f = files[todo[n]];
                try {
                    f.entry = examine(f.path);
                } catch (...) {  // (a file that cannot be read is no game)
                    f.entry = {};
                }
                f.entry.size = f.size;
                f.entry.time = f.time;
                f.known = true;
                if (progress) ++*progress;
            }
        };
        const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
        const size_t threads = std::min<size_t>(std::min(4u, cores), todo.size());
        std::vector<std::thread> pool;
        for (size_t t = 1; t < threads; ++t) pool.emplace_back(work);
        work();
        for (std::thread& t : pool) t.join();
    }
    if (stats) {
        stats->examined = todo.size();
        stats->files = 0;
    }
    if (stopped()) return {};

    if (cache) {
        cache->files.clear();
        cache->folders = signatures;
        for (const File& f : files) cache->files[f.key] = f.entry;
    }

    // The tracks a .cue points to are part of that disc, not games of their own; and the
    // same file listed twice (a folder inside another) is one game. The canonical path
    // takes opening the file on Windows: only for the files that may be one of those.
    std::unordered_set<std::string> tracks, trackNames;
    for (const File& f : files)
        for (const std::string& t : f.entry.tracks) {
            tracks.insert(t);
            trackNames.insert(lower(fs::u8path(t).filename().u8string()));
        }
    const bool overlap = folders.size() > 1;
    std::unordered_set<std::string> seen;
    std::vector<ScannedGame> out;
    for (const File& f : files) {
        if (!f.entry.listed) continue;
        if (stats) ++stats->files;
        if (!f.entry.game) continue;
        if (overlap || trackNames.count(lower(f.path.filename().u8string()))) {
            const std::string c = canonicalKey(f.path);
            if (tracks.count(c) || !seen.insert(c).second) continue;
        }
        out.push_back({f.key, f.entry.system});
    }
    return out;
}

}  // namespace plumemu
