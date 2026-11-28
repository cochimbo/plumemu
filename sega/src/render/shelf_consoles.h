#pragma once

// plumsg's consoles on the 3D shelf: the Mega Drive, the 32X, the Mega CD, the Master System
// and the Game Gear, their plastic cases with a hinged lid and their cartridges (and the
// Mega CD's discs). The shelf (render/box_shelf.h) draws them with what is here and in
// shelf_consoles.cpp.

#include "core/system.h"
#include "render/console_models.h"

namespace plum {

using plumsg::buildCartridgeModel;
using plumsg::buildConsoleModel;
using plumsg::cartridgeShape;
using plumsg::CartridgeShape;
using plumsg::ConsoleModel;
using plumsg::ConsoleSystem;
using plumsg::kConsoleVertexFloats;
using plumsg::kSystemCount;

namespace shelf {
// Seconds, a box of that console opening and closing.
inline float openTime(ConsoleSystem) { return 0.9f; }
inline float closeTime(ConsoleSystem) { return 0.7f; }
// The manual, from how it lies in the open lid (turned this much) to its place in front.
inline float manualTurn(ConsoleSystem) { return -165.0f; }
inline float boxShine(ConsoleSystem) { return 0.6f; }  // a closed box on the shelf: glossy plastic
}  // namespace shelf

}  // namespace plum
