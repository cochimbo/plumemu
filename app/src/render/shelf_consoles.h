#pragma once

// plumemu's consoles on the 3D shelf: Sega's, in plastic cases with a hinged lid, and
// Nintendo's, in card boxes with a tuck flap, with their cartridges (and the Mega CD's
// discs). The shelf (render/box_shelf.h) draws them with what is here and in
// shelf_consoles.cpp.

#include "../core/system.h"
#include "render/console_models.h"

namespace plum {

using plumemu::buildCartridgeModel;
using plumemu::buildConsoleModel;
using plumemu::cartridgeShape;
using plumemu::CartridgeShape;
using plumemu::ConsoleModel;
using plumemu::consoleModelOf;
using plumemu::ConsoleSystem;
using plumemu::kConsoleVertexFloats;
using plumemu::kSystemCount;

namespace shelf {
inline bool cardBox(ConsoleSystem s) { return plumemu::familyOf(s) == plumemu::Family::Nintendo; }
// Seconds, a box of that console opening and closing.
inline float openTime(ConsoleSystem s) { return cardBox(s) ? 1.5f : 0.9f; }
inline float closeTime(ConsoleSystem s) { return cardBox(s) ? 1.1f : 0.7f; }
// The manual, from how it lies in the open lid or stands in the box (turned this much)
// to its place in front.
inline float manualTurn(ConsoleSystem s) { return cardBox(s) ? -180.0f : -165.0f; }
// A closed box on the shelf: card, or glossy plastic.
inline float boxShine(ConsoleSystem s) { return cardBox(s) ? 0.25f : 0.6f; }
}  // namespace shelf

}  // namespace plum
