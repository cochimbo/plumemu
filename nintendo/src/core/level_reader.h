#pragma once

// Mapas de niveles read from the game itself, for the Nintendo games plumemu knows the
// levels of (the Mega Drive's are sega/src/core/level_reader.h). Each game's reader is in
// its own file (level_reader_*.cpp, listed in level_reader_games.h):
//
//   Super Mario Bros.: a level is a list of objects (a row of bricks, a pipe, a staircase,
//   a hole...) the game lays column by column, as the screen scrolls, into a column of
//   16x16 metatiles. plumemu has the game itself do it: from a savestate it calls the
//   game's InitializeArea and then its AreaParserCore once per column, from the area's
//   start to its end, reads each column of metatiles, and goes back to where the game was.
//   The metatiles' tiles are the game's tables; their patterns and colours, the PPU's.
//
//   The Legend of Zelda, Metroid, Mega Man 2 (NES), Super Metroid, Super Mario World, Mega Man X, X2 and X3 (SNES)
//   Metroid II (Game Boy), Link's Awakening DX, Oracle of Seasons and Oracle of Ages, Pokémon
//   Gold, Silver and Crystal (Game Boy Color), Pokémon Ruby, Sapphire, Emerald, FireRed and LeafGreen, Metroid Fusion, Metroid:
//   Zero Mission, Castlevania: Aria of Sorrow and Harmony of Dissonance, Wario Land 4 (Game Boy Advance):
//   see their files.
#include <string>
#include <vector>

#include "core/level_map.h"

namespace plumnin {

class Console;

// The game's name if the game loaded is one whose levels can be read, else empty.
std::string levelReaderFor(Console& console);

// The area being played, as a scene named after its level (and its background as another,
// marked background, for the games that keep one). False when there is none now (another
// game, the title screen, between levels).
bool readLevel(Console& console, std::vector<plum::LevelMap::Scene>& scenes);

// Where the screen is in the area being played, in its pixels.
struct LevelCamera {
    std::string level;  // its name, as readLevel names its scene
    int x = 0, y = 0, width = 0, height = 0;
};
bool readCamera(Console& console, LevelCamera& camera);

}  // namespace plumnin
