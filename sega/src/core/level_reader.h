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
//
//   Sonic 2: 128x128 chunks at 0xFF0000 (8x8 blocks each), the layout at 0xFF8000 (16 rows
//   of 0x100 bytes, the foreground's 0x80 and the background's in turn) and the blocks at
//   0xFF9000. In two-player mode the VDP shows 8x16 tiles (interlace), a block's top two.
//
//   Sonic 3 and Sonic & Knuckles: the same chunks and blocks; the layout at 0xFF8000 starts
//   with the planes' widths and heights, then a pointer to each row. What the VDP does not
//   hold the art of now (an act's opening stretch drawn with other tiles) comes out wrong.
//
//   Sonic the Hedgehog for the Master System: the act's layout of 32x32 blocks at C000, its
//   blocks' tiles in the ROM where the act's header says (see readSonicSms).
//
//   Wonder Boy III: The Dragon's Trap: the room's blocks at CB00, unpacked by the game, and
//   the blocks' tiles in the ROM (see readWonderBoy3).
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

// The level being played's name (as its scenes are named), empty when there is none now.
std::string levelName(const MegaDrive& md);

// Where the screen is in the level being played, in the level's pixels.
struct LevelCamera {
    std::string level;  // its name, as readLevel names its scenes
    int x = 0, y = 0, width = 0, height = 0;
};
bool readCamera(MegaDrive& md, LevelCamera& camera);

}  // namespace plumsg
