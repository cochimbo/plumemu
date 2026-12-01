#pragma once

// Small pictures of the consoles' pads and of what else goes in their ports, drawn with
// ImGui's shapes (no image files): for Opciones > Controles, the Consola menu and a game's
// options.
#include "imgui.h"

#include "controllers.h"

namespace plumemu {

enum class PadIcon : uint8_t {
    MegaDrive6, MegaDrive3, MasterSystem, Nes, Snes, PcEngine, Multitap, GameBoy, Landscape, WonderSwan,
    Joystick, Keypad, ArcadeStick, Pistol, SuperScope, Paddle, Empty
};

// What is in that port of that console; what a console has as its own pad (or built in).
PadIcon padIcon(Device d, ConsoleSystem s);
PadIcon padIcon(ConsoleSystem s);

// The picture in a box `height` tall (and 1.6 times as wide) at the cursor, as an item.
void padIconItem(PadIcon icon, float height);
// The same at `pos` in `draw`, without taking room.
void drawPadIcon(ImDrawList* draw, ImVec2 pos, float height, PadIcon icon);

}  // namespace plumemu
