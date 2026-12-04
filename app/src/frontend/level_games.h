#pragma once

// The games whose levels plumemu can read whole (Mapas de niveles, Leer el nivel del
// juego): the readers are sega/src/core/level_reader.h, nintendo/src/core/level_reader.h and
// pcengine/src/core/level_reader.h.
// The library marks them with a map; a game joins this list when its reader does.
#include <string>

#include "../core/system.h"

namespace plumemu {

// By the game's title as the library names it (the file's name without its tags), and
// for the games whose reader knows only the American cartridge, by the file's name (its
// stem) too: it must say USA, (U) or (UE).
bool hasLevelMaps(ConsoleSystem system, const std::string& title, const std::string& stem);

// Each of them, as Ayuda > Juegos con mapas lists it: its title and what is seen of it (a
// text in Spanish, for tr()).
struct LevelMapGame {
    ConsoleSystem system;
    const char* title;
    const char* what;
    bool americanOnly = false;  // the reader knows only the American cartridge
};
const LevelMapGame* levelMapGames(size_t& count);

}  // namespace plumemu
