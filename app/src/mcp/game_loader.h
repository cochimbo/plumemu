#pragma once

// Opens a game file into the console that runs it, for programs without a window (the
// frontend does the same in app_main.cpp's openConsole, with its settings and its texts).
#include <memory>
#include <string>

#include "../core/game_console.h"

namespace plumemu {
namespace mcp {

// The firmware some consoles need, when it is not beside the game. Empty: look beside the
// game (coleco.rom, vectrex.bin, 5200.rom, neogeo.zip, bios folders) as the window does.
struct LoaderOptions {
    std::string neoGeoBios;      // neogeo.zip
    std::string neoGeoBiosKind;  // "aes" (default), "mvs" or "unibios"
    std::string colecoBios;      // coleco.rom
    std::string vectrexBios;     // vectrex.bin
    std::string atari5200Bios;   // 5200.rom (without it, plumemu's own)
    std::string lynxBoot;        // the Lynx's boot ROM (optional)
    std::string pceSystemCard;   // the PC Engine CD's System Card
};

// The console of the game at `path` (any of plumemu's), also making it the family
// plumemu's pads follow (setFamily). Null, with why in `error`, if it cannot be opened.
std::unique_ptr<GameConsole> openGameFile(const std::string& path, const LoaderOptions& options, std::string* error);

}  // namespace mcp
}  // namespace plumemu
