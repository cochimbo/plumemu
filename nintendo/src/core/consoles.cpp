#include "console.h"
#include "gb/gb.h"
#include "nes/nes.h"
#include "snes/snes.h"
#include "gba/gba.h"
#include "core/i18n.h"

namespace plumnin {

// The consoles are added here as they are emulated: the Game Boy and Game Boy Color
// first, then the NES, then the Super Nintendo, then the Game Boy Advance.
namespace {

bool gameBoy(ConsoleSystem s) { return s == ConsoleSystem::GameBoy || s == ConsoleSystem::GameBoyColor; }

}  // namespace

bool emulated(ConsoleSystem s) {
    return gameBoy(s) || s == ConsoleSystem::Nes || s == ConsoleSystem::Snes || s == ConsoleSystem::GameBoyAdvance;
}

std::unique_ptr<Console> createConsole(ConsoleSystem s) {
    if (gameBoy(s)) return std::make_unique<GameBoy>();
    if (s == ConsoleSystem::Nes) return std::make_unique<Nes>();
    if (s == ConsoleSystem::Snes) return std::make_unique<Snes>();
    if (s == ConsoleSystem::GameBoyAdvance) return std::make_unique<GameBoyAdvance>();
    return nullptr;
}

CheatDecoder cheatDecoderFor(ConsoleSystem s) {
    if (gameBoy(s)) return GameBoy::decoder();
    if (s == ConsoleSystem::Nes) return Nes::decoder();
    if (s == ConsoleSystem::Snes) return Snes::decoder();
    if (s == ConsoleSystem::GameBoyAdvance) return GameBoyAdvance::decoder();
    return {};
}

const char* cheatFormatsFor(ConsoleSystem s) {
    if (gameBoy(s)) return GameBoy::cheatFormats();
    if (s == ConsoleSystem::Nes) return Nes::cheatFormats();
    if (s == ConsoleSystem::Snes) return Snes::cheatFormats();
    if (s == ConsoleSystem::GameBoyAdvance) return GameBoyAdvance::cheatFormats();
    return "";
}

std::unique_ptr<Console> openGame(const std::string& path, std::string* error) {
    const ConsoleSystem system = detectSystem(path);
    std::unique_ptr<Console> console = createConsole(system);
    if (!console) {
        if (error) *error = trf("plumnin todavía no emula la %s.", systemName(system));
        return nullptr;
    }
    if (!console->loadRom(path, error)) return nullptr;
    return console;
}

}  // namespace plumnin
