#pragma once

// The level readers of level_reader.h, one per game (or per family of games), each in its
// own file: level_reader.cpp says which one a game has.
#include <cstdint>
#include <string>
#include <vector>

#include "core/level_map.h"
#include "level_reader.h"

namespace plumnin {

class Console;

struct LevelGame {
    const char* name;
    bool (*detect)(Console& console);
    // The level being played (empty name: none now), its scenes, and where the screen is.
    std::string (*levelName)(Console& console);
    bool (*read)(Console& console, std::vector<plum::LevelMap::Scene>& scenes);
    bool (*camera)(Console& console, LevelCamera& camera);
};

extern const LevelGame kSuperMarioBros;
extern const LevelGame kZelda;
extern const LevelGame kMetroid;
extern const LevelGame kMegaMan2;
extern const LevelGame kMegaMan3;
extern const LevelGame kMegaMan4;
extern const LevelGame kMegaMan5;
extern const LevelGame kMegaMan6;
extern const LevelGame kSuperMarioBros3;
extern const LevelGame kYoshisIsland;
extern const LevelGame kSuperMetroid;
extern const LevelGame kSuperMarioWorld;
extern const LevelGame kLinksAwakening;
extern const LevelGame kPokemon;
extern const LevelGame kCastlevania;
extern const LevelGame kLinkToThePast;
extern const LevelGame kSuperCastlevania4;
extern const LevelGame kDonkeyKongCountry;
extern const LevelGame kMinishCap;
extern const LevelGame kPokemonGsc;
extern const LevelGame kPokemonGba;
extern const LevelGame kMetroidGba;
extern const LevelGame kCastlevaniaGba;
extern const LevelGame kCastlevaniaCotm;
extern const LevelGame kIllusionOfGaia;
extern const LevelGame kMetroid2;
extern const LevelGame kZeldaOracles;
extern const LevelGame kWarioLand4;
extern const LevelGame kMegaManX;

// A finished picture as a scene read from the game.
plum::LevelMap::Scene gameScene(std::vector<uint32_t> pixels, int width, int height, uint32_t backdrop, const std::string& name,
                                bool background = false);

}  // namespace plumnin
