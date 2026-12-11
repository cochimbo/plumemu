#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../core/system.h"
#include "frontend/library_scan.h"
#include "frontend/texture_cache.h"

namespace plumemu {

// The game library: the games of one or more folders (and their subfolders), each with
// the console it is for (any of the nine) and its box art.
// Covers are looked for in the user's own covers folder, next to the ROMs (same name
// .png/.jpg, or in a caratulas, covers or boxart folder there) and in what was
// downloaded from ScreenScraper, the only place plumemu downloads them from (see
// ScreenScraper). A few worker threads find and decode the covers (or read them back,
// already decoded and shrunk, from the TextureCache); update() turns the decoded ones
// into OpenGL textures on the main thread.
class Library {
public:
    // For the detail panel's screenshots: a cover's decoding (shrunk to the covers'
    // height) and its upload as a texture (into `texture` if not 0; returns it).
    static bool decodeImage(const std::vector<uint8_t>& data, std::vector<uint32_t>& pixels, int* width, int* height);
    static unsigned int uploadTexture(unsigned int texture, const std::vector<uint32_t>& pixels, int width, int height);

    enum class Cover { Unknown, Pending, Missing, Ready };
    struct Game {
        std::string path;   // the ROM
        std::string stem;   // its file name without extension
        std::string title;  // the name to show
        std::string tags;   // region, revision...
        std::string key;    // searchKey() of title and tags
        ConsoleSystem system = ConsoleSystem::MegaDrive;
        Cover cover = Cover::Unknown;
        unsigned int texture = 0;
        int width = 0, height = 0;
        // The cartridge's label (or the disc's), for the 3D boxes: 0 if there is none.
        unsigned int label = 0;
        int labelWidth = 0, labelHeight = 0;
        // The colours of the cover's front, for the faces of a 3D box that the cover does
        // not have: all of it, and the strip along its left edge.
        float tint[3] = {0, 0, 0}, edge[3] = {0, 0, 0};
        bool tinted = false;
    };

    Library();
    ~Library();
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    // Where the games' own covers go (ending in a separator): the ones picked by hand
    // and copies of ScreenScraper's.
    void setCoversFolder(const std::string& folder) { coversFolder_ = folder; }
    // ScreenScraper's media folder (ScreenScraper::setFolder's): a game's cover and label
    // are looked for there too, last.
    void setMediaFolder(const std::string& folder) { mediaFolder_ = folder; }
    // Where the decoded covers are kept between runs (ending in a separator), see
    // TextureCache; what the scans found goes beside it (cache/library.txt, see ScanCache).
    // Set before scan().
    void setCacheFolder(const std::string& folder);
    // Starts listing the games of `folders` on a thread of its own (see scanGames): the
    // games found replace games() in an update() once it is done, and their covers are
    // looked for then. The .bin tracks a .cue points to are part of that disc, not games
    // of their own.
    void scan(const std::vector<std::string>& folders);
    // Waits for the scan under way, if any, and uses what it found (for what needs the
    // whole library at once: the music batch, downloading the media of every game).
    void finishScan();
    const std::vector<std::string>& folders() const { return folders_; }
    bool scanned() const { return scanned_; }
    // While a scan is under way, and how many files it has looked at.
    bool scanning() const { return scanner_.joinable(); }
    int scanProgress() const { return scanProgress_.load(); }
    // Goes up each time games() is replaced: indices into the old one mean nothing then.
    unsigned changes() const { return changes_; }
    std::vector<Game>& games() { return games_; }

    // How many covers are still being looked for.
    int pending() const { return pending_.load(); }
    // Looks for the covers of these games (indices into games()) before the others',
    // the first one first: the ones on screen.
    void prioritize(const std::vector<size_t>& games);

    // Uses an image of the user's own (PNG or JPEG, "Carátula desde imagen..." in its
    // menu) as `game`'s cover, copied to the covers folder like a downloaded one.
    // False, with the reason in *error, if it is not an image or cannot be saved.
    bool coverFromFile(size_t game, const std::string& file, std::string* error);
    // Uses an image of the user's as the label on `game`'s cartridge (or its disc), saved
    // in the covers folder's "etiquetas" folder, where labels are looked for first; then
    // in an "etiquetas", "labels" or "Named_Labels" folder next to the game.
    bool labelFromFile(size_t game, const std::string& file, std::string* error);
    // Uses images downloaded for the game at `path` (ScreenScraper's): a cover (or a whole
    // sleeve) and a label, either may be empty. Unless `replace`, only where the game has
    // none, or a sleeve where it only has a front.
    void useDownloaded(const std::string& path, const std::vector<uint8_t>& cover, const std::vector<uint8_t>& label, bool replace);
    // Main thread, once a frame: uploads as many decoded covers as textures as fit in
    // `budgetMs` milliseconds (at least one).
    void update(int budgetMs = 3);
    void clearTextures();

private:
    struct Job {
        size_t index;
        unsigned generation;
        std::string path, stem;
        ConsoleSystem system;
    };
    struct Result {
        size_t index;
        unsigned generation;
        bool found;
        std::vector<uint32_t> pixels;
        int width, height;
        std::vector<uint32_t> label;
        int labelWidth = 0, labelHeight = 0;
        float tint[3] = {0, 0, 0}, edge[3] = {0, 0, 0};
        bool tinted = false;
    };

    void work();
    // The scan's thread: the games of folders_ with their names, in title order.
    void scanWork(std::vector<std::string> folders);
    // Main thread: the finished scan's games become games() (and its thread is joined).
    void takeScan();
    // Reads and decodes the image at `path`, from the cache if it is there; *key is
    // its key in the cache (0 if it has none).
    bool loadImage(const std::string& path, std::vector<uint32_t>& pixels, int* width, int* height, uint64_t* key) const;
    bool findLocal(const Job& job, std::string* coverPath) const;
    bool findLabel(const Job& job, std::string* labelPath) const;
    // The first of `kinds` (portada.png...) in the game's ScreenScraper folder.
    bool findMedia(const Job& job, std::initializer_list<const char*> kinds, std::string* path) const;
    void queue(Job job);
    // Saves a PNG or JPEG as `game`'s cover, replacing any other one of its in the covers
    // folder, and loads it again.
    bool saveCover(size_t game, const std::vector<uint8_t>& image, std::string* error, bool label = false);

    std::string systemCovers(ConsoleSystem s) const;

    std::vector<std::string> folders_;
    std::string coversFolder_;
    std::string mediaFolder_;
    bool scanned_ = false;
    std::vector<Game> games_;
    unsigned generation_ = 0;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    std::atomic<int> pending_{0};
    bool stop_ = false;
    std::vector<std::thread> workers_;
    TextureCache cache_;
    std::thread scanner_;
    std::atomic<bool> scanStop_{false};
    std::atomic<bool> scanDone_{false};
    std::atomic<int> scanProgress_{0};
    std::vector<Game> scannedGames_;  // the scan's, once scanDone_
    ScanCache scanCache_;             // the scan thread's
    bool scanCacheLoaded_ = false;
    std::string scanCacheFile_;
    unsigned changes_ = 0;
    // The cache's images this scan used: once all its covers are in, the rest are deleted.
    std::vector<uint64_t> usedKeys_;
    bool pruned_ = true;
};

}  // namespace plumemu
