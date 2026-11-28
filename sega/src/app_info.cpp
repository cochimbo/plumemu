#include "core/app_info.h"

#include <iterator>

#include "core/pad_state.h"
#include "core/system.h"
#include "core/systems.h"

// The version comes from CMake (PLUM_VERSION: the release's, else git describe's).
#ifndef PLUM_VERSION
#define PLUM_VERSION "dev"
#endif

namespace plum {

const AppInfo& appInfo() {
    static const AppInfo info{"plumsg", PLUM_VERSION, "plumsg", "plumsg", "plumsg.ini", "https://github.com/cochimbo/plumemu",
                              "(*.md, *.gen, *.smd, *.bin, *.32x, *.sms, *.gg, *.zip, *.cue, *.chd, *.iso)",
                              "*.md;*.gen;*.smd;*.bin;*.32x;*.sms;*.gg;*.zip;*.cue;*.chd;*.iso",
                              plumsg::isGameFile, "Game Genie ABCD-EFGH o Action Replay FF0A12:0009"};
    return info;
}

// The consoles as the code both programs share sees them (core/systems.h), in the
// order of ConsoleSystem.
namespace {
const SystemInfo kSystems[] = {
    {"Mega Drive", "MegaDrive", 1, "Sega - Mega Drive - Genesis", "Sega - Mega Drive - Genesis"},
    {"32X", "32X", 19, "Sega - 32X", "Sega - 32X"},
    {"Mega CD", "MegaCD", 20, nullptr, "Sega - Mega-CD - Sega CD"},
    {"Master System", "MasterSystem", 2, "Sega - Master System - Mark III", "Sega - Master System - Mark III"},
    {"Game Gear", "GameGear", 21, "Sega - Game Gear", "Sega - Game Gear"},
};
static_assert(std::size(kSystems) == plumsg::kSystemCount);
}  // namespace

int systemCount() { return plumsg::kSystemCount; }

const PadButtons& padButtons() {
    static const PadButtons kButtons = {&PadState::up, &PadState::down, &PadState::left, &PadState::right,
                                        &PadState::a, &PadState::b, &PadState::c, &PadState::start,
                                        &PadState::x, &PadState::y, &PadState::z, &PadState::mode};
    return kButtons;
}

const SystemInfo* systemInfo(int system) {
    return system >= 0 && system < plumsg::kSystemCount ? &kSystems[system] : nullptr;
}

}  // namespace plum
