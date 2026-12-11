#pragma once

// Mapas de niveles read from the game itself, for the WonderSwan games plumemu knows the
// levels of (as sega/src/core/level_reader.h and the others do for theirs): Final Fantasy
// and Final Fantasy II.
#include <string>
#include <vector>

#include "core/level_map.h"

namespace plumws {

class WonderSwan;

// The game's name if the game loaded is one whose levels can be read, else empty.
std::string levelReaderFor(WonderSwan& ws);

// The area being played, as a scene named after it. False when there is none now.
bool readLevel(WonderSwan& ws, std::vector<plum::LevelMap::Scene>& scenes);

// Where the screen is in the area being played, in its pixels.
struct LevelCamera {
    std::string level;  // its name, as readLevel names its scene
    int x = 0, y = 0, width = 0, height = 0;
};
bool readCamera(WonderSwan& ws, LevelCamera& camera);

}  // namespace plumws
