#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/system.h"
#include "frontend/genre_data.h"

namespace PLUM_APP_NAMESPACE {

// The genres ScreenScraper gave the library's games, read from the ficha.json it keeps of
// each one (see ScreenScraper): nothing is asked of the internet. A worker thread reads the
// sheets; update() hands what it read to the main thread, a few hundred games at a time.
// It also keeps each genre's name in the program's language, as the sheets say it.
class GenreIndex {
public:
    struct Rom {
        std::string path, stem;
        ConsoleSystem system{};
    };

    GenreIndex();
    ~GenreIndex();
    GenreIndex(const GenreIndex&) = delete;
    GenreIndex& operator=(const GenreIndex&) = delete;

    // ScreenScraper's media folder (ScreenScraper::setFolder's).
    void setMediaFolder(const std::string& folder) { mediaFolder_ = folder; }
    // The program's language ("es"): the sheets are read again in a new one.
    void setLanguage(const std::string& language);

    // Reads the sheets of `roms` (the whole library), forgetting the others'.
    void read(std::vector<Rom> roms);
    // Reads one game's again (ScreenScraper has just downloaded it).
    void refresh(const Rom& rom);

    // ScreenScraper's genres of the game at `path` (keys, see genre_data.h); null while it
    // has no sheet or it was not read yet.
    const std::vector<std::string>* genres(const std::string& path) const;
    // The name to show for a genre: as a sheet said it, else libretro-database's in the
    // program's texts (for tr()), else the key itself.
    std::string name(const std::string& key) const;
    // Goes up each time genres() or name() may answer something new.
    unsigned version() const { return version_; }
    bool busy() const;

    // Main thread, once a frame.
    void update();

private:
    struct Read {
        std::string path;
        bool known = false;  // it has a sheet
        std::vector<GenreName> genres;
    };

    void work();

    std::string mediaFolder_;
    std::string language_ = "es";
    std::vector<Rom> roms_;  // the last read()'s, to read again in another language
    std::unordered_map<std::string, std::vector<std::string>> genres_;  // by path
    std::unordered_map<std::string, std::string> names_;               // by key
    unsigned version_ = 0;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::pair<unsigned, Rom>> tasks_;  // the generation each was asked in
    std::deque<std::pair<unsigned, std::vector<Read>>> replies_;
    std::vector<std::string> languages_;  // the worker's
    unsigned generation_ = 0;             // a read() drops what an earlier one had left
    int pending_ = 0;
    bool stop_ = false;
    std::thread worker_;
};

}  // namespace PLUM_APP_NAMESPACE
