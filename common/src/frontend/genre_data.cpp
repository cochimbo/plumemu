#include "frontend/genre_data.h"

#include <algorithm>
#include <utility>

namespace plum {

namespace {

const std::string kSubgenre = " / ";

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// libretro-database's genres and ScreenScraper's English names for them.
const std::pair<const char*, const char*> kLibretro[] = {
    {"Role-playing (RPG)", "Role Playing Game"},
    {"Racing", "Racing, Driving"},
    {"Board", "Board game"},
    {"Gambling", "Casino"},
    {"Sports with Animals", "Sports with animals"},
};

}  // namespace

std::vector<GenreName> ssGenreNames(const SsGame& game, const std::vector<std::string>& languages) {
    std::vector<GenreName> out;
    for (const auto& names : game.genres) {
        if (names.empty()) continue;
        std::string key, name;
        for (const auto& [language, text] : names)
            if (language == "en") key = text;
        for (const std::string& l : languages) {
            for (const auto& [language, text] : names)
                if (language == l) {
                    name = text;
                    break;
                }
            if (!name.empty()) break;
        }
        if (key.empty()) key = names.front().second;
        if (name.empty()) name = key;
        key = trimmed(key);
        name = trimmed(name);
        if (key.empty()) continue;
        if (std::none_of(out.begin(), out.end(), [&](const GenreName& g) { return g.key == key; })) out.push_back({key, name});
    }
    return out;
}

std::string genreParent(const std::string& key) {
    const size_t at = key.find(kSubgenre);
    return at == std::string::npos || at == 0 ? std::string() : key.substr(0, at);
}

std::string libretroGenreKey(const std::string& genre) {
    for (const auto& [libretro, ss] : kLibretro)
        if (genre == libretro) return ss;
    return genre;
}

const char* libretroGenreOf(const std::string& key) {
    for (const auto& [libretro, ss] : kLibretro)
        if (key == ss) return libretro;
    return nullptr;
}

std::vector<std::string> splitGenres(const std::string& text) {
    std::vector<std::string> out;
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find(';', from);
        if (to == std::string::npos) to = text.size();
        std::string tag = trimmed(text.substr(from, to - from));
        if (!tag.empty() && std::find(out.begin(), out.end(), tag) == out.end()) out.push_back(std::move(tag));
        from = to + 1;
    }
    return out;
}

std::string joinGenres(const std::vector<std::string>& keys) {
    std::string out;
    for (const std::string& k : keys) {
        if (k.empty()) continue;
        if (!out.empty()) out += "; ";
        out += k;
    }
    return out;
}

bool genresMatch(const std::vector<std::string>& tags, const std::vector<std::string>& chosen, bool all) {
    if (chosen.empty()) return true;
    for (const std::string& c : chosen) {
        const bool has = std::find(tags.begin(), tags.end(), c) != tags.end();
        if (all && !has) return false;
        if (!all && has) return true;
    }
    return all;
}

std::vector<std::string> withParents(const std::vector<std::string>& keys) {
    std::vector<std::string> out;
    auto add = [&out](const std::string& k) {
        if (!k.empty() && std::find(out.begin(), out.end(), k) == out.end()) out.push_back(k);
    };
    for (const std::string& k : keys) {
        add(genreParent(k));
        add(k);
    }
    return out;
}

}  // namespace plum
