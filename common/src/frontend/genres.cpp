#include "frontend/genres.h"

#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"
#include "frontend/game_info_data.h"
#include "frontend/screenscraper_data.h"

namespace PLUM_APP_NAMESPACE {

namespace fs = std::filesystem;

namespace {

constexpr size_t kBatch = 200;  // games read before handing them over

bool readSheet(const std::string& file, std::string& out) {
    std::ifstream in(fs::u8path(file), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace

GenreIndex::GenreIndex() : worker_(&GenreIndex::work, this) {}

GenreIndex::~GenreIndex() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    worker_.join();
}

void GenreIndex::setLanguage(const std::string& language) {
    if (language == language_) return;
    language_ = language;
    if (!roms_.empty()) read(roms_);
}

void GenreIndex::read(std::vector<Rom> roms) {
    roms_ = roms;
    genres_.clear();
    names_.clear();
    ++version_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++generation_;
        languages_ = ssLanguages(language_);
        tasks_.clear();
        replies_.clear();
        for (Rom& r : roms) tasks_.emplace_back(generation_, std::move(r));
        pending_ = static_cast<int>(tasks_.size());
    }
    wake_.notify_one();
}

void GenreIndex::refresh(const Rom& rom) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.emplace_front(generation_, rom);
        ++pending_;
    }
    wake_.notify_one();
}

const std::vector<std::string>* GenreIndex::genres(const std::string& path) const {
    const auto it = genres_.find(path);
    return it == genres_.end() ? nullptr : &it->second;
}

std::string GenreIndex::name(const std::string& key) const {
    if (const auto it = names_.find(key); it != names_.end()) return it->second;
    const char* libretro = libretroGenreOf(key);
    if (const char* own = genreName(libretro ? libretro : key)) return tr(own);
    return key;
}

bool GenreIndex::busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pending_ > 0 || !replies_.empty();
}

void GenreIndex::update() {
    std::deque<std::pair<unsigned, std::vector<Read>>> replies;
    unsigned generation;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        replies.swap(replies_);
        generation = generation_;
    }
    for (auto& [g, batch] : replies) {
        if (g != generation) continue;
        for (Read& r : batch) {
            if (!r.known) {
                genres_.erase(r.path);
                continue;
            }
            std::vector<std::string> keys;
            for (const GenreName& n : r.genres) {
                keys.push_back(n.key);
                names_[n.key] = n.name;
                // "Plataformas / Corre y Salta": the genre's name is its first part.
                const std::string parent = genreParent(n.key);
                const size_t at = n.name.find(" / ");
                if (!parent.empty() && at != std::string::npos && at > 0) names_.emplace(parent, n.name.substr(0, at));
            }
            genres_[r.path] = std::move(keys);
        }
        ++version_;
    }
}

void GenreIndex::work() {
    std::vector<Read> batch;
    unsigned batchGeneration = 0;
    for (;;) {
        std::pair<unsigned, Rom> task;
        std::vector<std::string> languages;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            // What was read so far goes to the main thread when there is no more to read,
            // or a new read() leaves it behind.
            if (!batch.empty() && (tasks_.empty() || tasks_.front().first != batchGeneration)) {
                replies_.emplace_back(batchGeneration, std::move(batch));
                batch.clear();
            }
            wake_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
            if (stop_) return;
            task = std::move(tasks_.front());
            tasks_.pop_front();
            languages = languages_;
        }
        batchGeneration = task.first;
        Read r;
        r.path = task.second.path;
        const std::string dir = ssGameFolder(mediaFolder_, static_cast<int>(task.second.system), task.second.stem);
        std::string text;
        if (!dir.empty() && readSheet(dir + "ficha.json", text)) {
            const SsAnswer a = parseSsAnswer(200, text);
            if (a.result == SsAnswer::Ok && !a.games.empty()) {
                r.known = true;
                r.genres = ssGenreNames(a.games.front(), languages);
            }
        }
        batch.push_back(std::move(r));
        std::lock_guard<std::mutex> lock(mutex_);
        --pending_;
        if (batch.size() >= kBatch) {
            replies_.emplace_back(batchGeneration, std::move(batch));
            batch.clear();
        }
    }
}

}  // namespace PLUM_APP_NAMESPACE
