#pragma once

#include "plum.h"

#include <string>
#include <vector>

#include "frontend/screenscraper_data.h"

namespace plum {

// The genres the library filters by, as tags: a game has several (ScreenScraper gives up to
// six, with subgenres: "Platform / Run & Jump"), each known by a key and shown by its name
// in the program's language. The key is ScreenScraper's English name, so that the genres
// of libretro-database (one per game, in English too) and the sheets read in another
// language are the same tags; the user's own tags are their own key. No SDL here, so the
// tests can use it.

struct GenreName {
    std::string key;   // "Platform / Run & Jump", or the user's own tag
    std::string name;  // "Plataformas / Corre y Salta"
};

// The genres of a game ScreenScraper knows, in the order it gives them: the English name
// as the key and the name in the first of `languages` it has (else English, else the first).
std::vector<GenreName> ssGenreNames(const SsGame& game, const std::vector<std::string>& languages);

// The genre of a subgenre ("Platform" for "Platform / Run & Jump"), empty for a genre.
std::string genreParent(const std::string& key);

// libretro-database's genre ("Role-playing (RPG)") as ScreenScraper's key ("Role Playing
// Game"); the same text if it has no other.
std::string libretroGenreKey(const std::string& genre);
// The other way, for a name to show when no sheet has said one: the libretro-database
// genre that `key` comes from, or null.
const char* libretroGenreOf(const std::string& key);

// Tags written down: "Platform; Fighting / Versus; Mis favoritos" (';' cannot be in one).
std::vector<std::string> splitGenres(const std::string& text);
std::string joinGenres(const std::vector<std::string>& keys);

// Whether a game with `tags` passes a filter of `chosen` ones: with `all`, it has every one of
// them; else at least one. An empty filter lets every game through.
bool genresMatch(const std::vector<std::string>& tags, const std::vector<std::string>& chosen, bool all);

// `keys` with the genre of each subgenre added (once, before its first subgenre) and
// without repeats.
std::vector<std::string> withParents(const std::vector<std::string>& keys);

}  // namespace plum
