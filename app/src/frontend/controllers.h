#pragma once

// What each console has to play with: how many ports for pads it has (none on a handheld,
// whose controls are part of it), what can be plugged into each one that plumemu
// emulates, and what its own buttons are called, by the place of the program's pad
// (PadSlot) that drives each one.
#include <array>
#include <string>
#include <vector>

#include "../../../nintendo/src/core/pad.h"
#include "../../../sega/src/core/io.h"
#include "../core/system.h"
#include "buttons.h"

namespace plumemu {

// What can be plugged into a port, on any console (each takes only its own).
enum class Device : uint8_t {
    Pad6,         // Mega Drive's 6-button pad
    Pad3,         // Mega Drive's 3-button pad
    None,         // nothing plugged in
    Menacer,      // Sega's light gun (Mega Drive, Mega CD)
    Justifier,    // Konami's light gun (Mega Drive, Mega CD)
    SmsPad,       // the Master System's pad (two buttons)
    LightPhaser,  // the Master System's light gun
    Paddle,       // the Japanese Master System's paddle
    Pad,          // a Nintendo pad
    Zapper,       // the NES's light gun
    SuperScope,   // the Super Nintendo's
    Multitap,     // the PC Engine's five-player adapter (TurboTap)
    Count
};
constexpr int kDeviceCount = static_cast<int>(Device::Count);

// Its word in plumemu.ini ("6", "3", "none", "menacer"...), and the device a word names.
const char* deviceIni(Device d);
bool deviceFromIni(const std::string& word, Device* out);
// Its name in the menus, and what to say of it on console `s` (nullptr: nothing), both to tr().
const char* deviceName(Device d);
const char* deviceTip(Device d, ConsoleSystem s);
// The cores' own kinds of what is plugged in.
plumsg::PadType segaPadType(Device d);
plumnin::PadType nintendoPadType(Device d);

// A port plumemu emulates: what can be plugged into it (the first is what a console has
// out of the box), or, when nothing else can, what is always there.
struct PortInfo {
    std::vector<Device> choices;  // empty: `fixed` is all it takes
    const char* fixed = nullptr;  // to tr()
};

// The pads of a console.
struct ConsoleControls {
    // The console's ports for pads, as it was sold (0: a handheld, with its controls built in).
    int realPorts = 0;
    // The ports plumemu plays with (two players at most).
    std::vector<PortInfo> ports;
    // Something more to say (to tr()), or nullptr.
    const char* note = nullptr;
    // The console's button each place of the pad drives (PadSlot order), to tr(); nullptr:
    // none, that place is not used on it.
    std::array<const char*, static_cast<size_t>(PadSlot::Count)> buttons{};
};
const ConsoleControls& consoleControls(ConsoleSystem s);
// Whether anything else can be plugged into one of its ports.
bool hasPortChoices(ConsoleSystem s);

// What is plugged into the first two ports of each console.
using PortDevices = std::array<Device, 2>;
using AllPorts = std::array<PortDevices, kSystemCount>;
AllPorts defaultPorts();
// Whether `d` can go in that port of that console.
bool portTakes(ConsoleSystem s, int port, Device d);

}  // namespace plumemu
