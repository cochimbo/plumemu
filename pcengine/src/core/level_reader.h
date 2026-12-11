#pragma once

// Mapas de niveles read from the game itself, for the PC Engine games plumemu knows the
// levels of (as sega/src/core/level_reader.h and nintendo/src/core/level_reader.h do for
// theirs):
//
//   Neutopia II (the American card): the overworld whole, its 16x16 screens of 16x12
//   blocks. Each screen's blocks are read from the cartridge as the game reads them (see
//   level_reader.cpp); the tiles and colours of each part of the world are loaded with
//   the game's own routines, and then the savestate taken before is put back. Its houses
//   and caves and its two maps of labyrinths, the same way.
//
//   Dragon's Curse (the American card): each room whole, all its screens side by side, as
//   the game unpacks them, with the room's own tiles and colours.
#include <string>
#include <vector>

#include "core/level_map.h"

namespace plumpce {

class PcEngine;

// The game's name if the game loaded is one whose levels can be read, else empty.
std::string levelReaderFor(PcEngine& pce);

// The area being played, as a scene named after it. False when there is none now
// (another game, the title screen, indoors).
bool readLevel(PcEngine& pce, std::vector<plum::LevelMap::Scene>& scenes);

// Where the screen is in the area being played, in its pixels.
struct LevelCamera {
    std::string level;  // its name, as readLevel names its scene
    int x = 0, y = 0, width = 0, height = 0;
};
bool readCamera(PcEngine& pce, LevelCamera& camera);

}  // namespace plumpce
