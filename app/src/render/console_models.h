#pragma once

// The consoles of the library's 3D view, Sega's, Nintendo's and the PC Engine in one list:
// each core's own models (sega/, nintendo/ and pcengine/src/render, 13.5 cm = 1 in all),
// numbered one after the other.
#include <vector>

#include "../../../nintendo/src/render/console_models.h"
#include "../../../pcengine/src/render/console_models.h"
#include "../../../sega/src/render/console_models.h"
#include "../core/system.h"

namespace plumemu {

enum class ConsoleModel {
    MegaDrive, Mega32X, MegaCD, MegaCDTray, MasterSystem, GameGear,  // plumsg::ConsoleModel's
    GameBoy, GameBoyColor, Nes, Snes,                                // plumnin::ConsoleModel's
    PcEngine,                                                        // plumpce::ConsoleModel's
    Count
};
constexpr int kNintendoModelFirst = static_cast<int>(plumsg::ConsoleModel::Count);
constexpr int kPcEngineModelFirst = kNintendoModelFirst + static_cast<int>(plumnin::ConsoleModel::Count);
static_assert(static_cast<int>(ConsoleModel::GameBoy) == kNintendoModelFirst &&
              static_cast<int>(ConsoleModel::PcEngine) == kPcEngineModelFirst &&
              static_cast<int>(ConsoleModel::Count) == kPcEngineModelFirst + static_cast<int>(plumpce::ConsoleModel::Count));
static_assert(plumsg::kConsoleVertexFloats == plumnin::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumpce::kConsoleVertexFloats);

inline bool pcEngineModel(ConsoleModel m) { return static_cast<int>(m) >= kPcEngineModelFirst; }
inline bool nintendoModel(ConsoleModel m) { return static_cast<int>(m) >= kNintendoModelFirst && !pcEngineModel(m); }
inline ConsoleModel fromSega(plumsg::ConsoleModel m) { return static_cast<ConsoleModel>(m); }
inline ConsoleModel fromNintendo(plumnin::ConsoleModel m) {
    return static_cast<ConsoleModel>(kNintendoModelFirst + static_cast<int>(m));
}

constexpr int kConsoleVertexFloats = plumsg::kConsoleVertexFloats;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// The console a Nintendo game goes into (plumnin::consoleModelOf), or the PC Engine.
ConsoleModel consoleModelOf(ConsoleSystem s);

// The cores measure their cartridges the same way.
using CartridgeShape = plumsg::CartridgeShape;
CartridgeShape cartridgeShape(ConsoleSystem s);
void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out);

}  // namespace plumemu
