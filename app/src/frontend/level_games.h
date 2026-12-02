#pragma once

// The games whose levels plumemu can read whole (Mapas de niveles, Leer el nivel del
// juego): the readers are sega/src/core/level_reader.h and nintendo/src/core/level_reader.h.
// The library marks them with a map; a game joins this list when its reader does.
#include <string>

#include "../core/system.h"

namespace plumemu {

// By the game's title as the library names it (the file's name without its tags).
bool hasLevelMaps(ConsoleSystem system, const std::string& title);

// Each of them, as Ayuda > Juegos con mapas lists it: its title and what is seen of it (a
// text in Spanish, for tr()).
struct LevelMapGame {
    ConsoleSystem system;
    const char* title;
    const char* what;
};
const LevelMapGame* levelMapGames(size_t& count);

}  // namespace plumemu
