#pragma once

// Mapas de niveles read from the game itself: for the games plumemu knows the levels of,
// the level being played is drawn whole from what the game keeps in memory (its layout,
// its blocks, the tiles in the VDP's memory and the palette), not pieced together from
// what went by on screen (plum::LevelMap). Each game keeps its levels its own way, so
// each one is known on its own:
//
//   Sonic the Hedgehog: the act's layout of 256x256 chunks at 0xFFA400 (8 rows of 64,
//   the foreground's and the background's in turn), the chunks at 0xFF0000 (16x16 blocks
//   each) and the 16x16 blocks at 0xFFB000 (2x2 tiles each), all decompressed there when
//   the act starts; the act at 0xFFFE10.
#include <string>
#include <vector>

#include "core/level_map.h"

namespace plumsg {

class MegaDrive;

// The game's name if the game loaded is one whose levels can be read, else empty.
std::string levelReaderFor(const MegaDrive& md);

// The level being played: its foreground and its background as a scene apart (marked
// background), both named after the level. False when there is none now (another game,
// the title screen, a level still loading).
bool readLevel(MegaDrive& md, std::vector<plum::LevelMap::Scene>& scenes);

}  // namespace plumsg
