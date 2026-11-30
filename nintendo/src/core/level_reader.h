#pragma once

// Mapas de niveles read from the game itself, for the NES games plumemu knows the levels of
// (the Mega Drive's are sega/src/core/level_reader.h):
//
//   Super Mario Bros.: a level is a list of objects (a row of bricks, a pipe, a staircase,
//   a hole...) the game lays column by column, as the screen scrolls, into a column of
//   16x16 metatiles. plumemu has the game itself do it: from a savestate it calls the
//   game's InitializeArea and then its AreaParserCore once per column, from the area's
//   start to its end, reads each column of metatiles, and goes back to where the game was.
//   The metatiles' tiles are the game's tables; their patterns and colours, the PPU's.
#include <string>
#include <vector>

#include "core/level_map.h"

namespace plumnin {

class Nes;

// The game's name if the game loaded is one whose levels can be read, else empty.
std::string levelReaderFor(const Nes& nes);

// The area being played, as a scene named after its level. False when there is none now
// (another game, the title screen, between levels).
bool readLevel(Nes& nes, std::vector<plum::LevelMap::Scene>& scenes);

// Where the screen is in the area being played, in its pixels.
struct LevelCamera {
    std::string level;  // its name, as readLevel names its scene
    int x = 0, y = 0, width = 0, height = 0;
};
bool readCamera(const Nes& nes, LevelCamera& camera);

}  // namespace plumnin
