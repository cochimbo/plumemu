#include "level_games.h"

#include <cctype>
#include <iterator>

namespace plumemu {

namespace {

struct LevelGame {
    ConsoleSystem system;
    const char* title;
};

// Each title as its file is named (No-Intro), compared without case, spaces or signs.
constexpr LevelGame kGames[] = {
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog"},
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog 2"},
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog 3"},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles"},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles + Sonic The Hedgehog 2"},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles + Sonic The Hedgehog 3"},
    {ConsoleSystem::MegaDrive, "Sonic 3 & Knuckles"},
    {ConsoleSystem::Nes, "Super Mario Bros."},
    {ConsoleSystem::Nes, "The Legend of Zelda"},
    {ConsoleSystem::Nes, "Metroid"},
    {ConsoleSystem::Nes, "Mega Man 2"},
    {ConsoleSystem::Nes, "Super Mario Bros. 3"},
    {ConsoleSystem::Snes, "Super Metroid"},
    {ConsoleSystem::Snes, "Super Mario World"},
    {ConsoleSystem::GameBoyColor, "The Legend of Zelda - Link's Awakening DX"},
};

std::string normalized(const std::string& s) {
    std::string out;
    for (const char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

bool hasLevelMaps(ConsoleSystem system, const std::string& title) {
    const std::string t = normalized(title);
    for (const LevelGame& g : kGames)
        if (g.system == system && normalized(g.title) == t) return true;
    return false;
}

}  // namespace plumemu
