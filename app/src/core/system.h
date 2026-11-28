#pragma once

// plumemu's consoles: Sega's (the sega/ core, namespace plumsg) and Nintendo's (the
// nintendo/ core, namespace plumnin), in one list. A console's number is its plumsg
// ConsoleSystem (0-4), or its plumnin ConsoleSystem plus kNintendoFirst (5-8).
#include <string>

#include "../../../sega/src/core/system.h"
#include "../../../nintendo/src/core/system.h"

namespace plumemu {

// Which core runs a game.
enum class Family { Sega, Nintendo };

constexpr int kNintendoFirst = plumsg::kSystemCount;
constexpr int kSystemCount = plumsg::kSystemCount + plumnin::kSystemCount;

inline int systemNumber(plumsg::ConsoleSystem s) { return static_cast<int>(s); }
inline int systemNumber(plumnin::ConsoleSystem s) { return kNintendoFirst + static_cast<int>(s); }
inline Family familyOfSystem(int system) { return system >= kNintendoFirst ? Family::Nintendo : Family::Sega; }

// The core that opens `path`, by its name: a Game Boy, NES or Super Nintendo cartridge
// (.gb .gbc .cgb .nes .sfc .smc, or a .zip with one inside) is Nintendo's, anything else
// Sega's (which says so if it cannot open it either).
Family familyOf(const std::string& path);
// A file either core opens.
bool isGameFile(const std::string& path);

// The family of the game being run, for what the common code asks of "the program's"
// pad (padButtons): its 12 buttons are Sega's or Nintendo's. Sega's until set.
void setFamily(Family family);
Family family();

}  // namespace plumemu
