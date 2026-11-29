#pragma once

// The consoles of the library's 3D view, Sega's, Nintendo's, the PC Engine, the WonderSwans
// and the Atari 2600 in one list: each core's own models (sega/, nintendo/, pcengine/,
// wonderswan/ and atari/src/render, 13.5 cm = 1 in all), numbered one after the other.
#include <vector>

#include "../../../nintendo/src/render/console_models.h"
#include "../../../pcengine/src/render/console_models.h"
#include "../../../sega/src/render/console_models.h"
#include "../../../wonderswan/src/render/console_models.h"
#include "../../../atari/src/render/console_models.h"
#include "../core/system.h"

namespace plumemu {

enum class ConsoleModel {
    MegaDrive, Mega32X, MegaCD, MegaCDTray, MasterSystem, GameGear,  // plumsg::ConsoleModel's
    GameBoy, GameBoyColor, Nes, Snes,                                // plumnin::ConsoleModel's
    PcEngine,                                                        // plumpce::ConsoleModel's
    WonderSwan, WonderSwanColor,                                     // plumws::ConsoleModel's
    Atari2600,                                                       // plumatari::ConsoleModel's
    Count
};
constexpr int kNintendoModelFirst = static_cast<int>(plumsg::ConsoleModel::Count);
constexpr int kPcEngineModelFirst = kNintendoModelFirst + static_cast<int>(plumnin::ConsoleModel::Count);
constexpr int kWonderSwanModelFirst = kPcEngineModelFirst + static_cast<int>(plumpce::ConsoleModel::Count);
constexpr int kAtariModelFirst = kWonderSwanModelFirst + static_cast<int>(plumws::ConsoleModel::Count);
static_assert(static_cast<int>(ConsoleModel::GameBoy) == kNintendoModelFirst &&
              static_cast<int>(ConsoleModel::PcEngine) == kPcEngineModelFirst &&
              static_cast<int>(ConsoleModel::WonderSwan) == kWonderSwanModelFirst &&
              static_cast<int>(ConsoleModel::Atari2600) == kAtariModelFirst &&
              static_cast<int>(ConsoleModel::Count) == kAtariModelFirst + static_cast<int>(plumatari::ConsoleModel::Count));
static_assert(plumsg::kConsoleVertexFloats == plumnin::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumpce::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumws::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumatari::kConsoleVertexFloats);

inline bool atariModel(ConsoleModel m) { return static_cast<int>(m) >= kAtariModelFirst; }
inline bool wonderSwanModel(ConsoleModel m) { return static_cast<int>(m) >= kWonderSwanModelFirst && !atariModel(m); }
inline bool pcEngineModel(ConsoleModel m) { return static_cast<int>(m) >= kPcEngineModelFirst && !wonderSwanModel(m); }
inline bool nintendoModel(ConsoleModel m) { return static_cast<int>(m) >= kNintendoModelFirst && !pcEngineModel(m); }
inline ConsoleModel fromSega(plumsg::ConsoleModel m) { return static_cast<ConsoleModel>(m); }
inline ConsoleModel fromNintendo(plumnin::ConsoleModel m) {
    return static_cast<ConsoleModel>(kNintendoModelFirst + static_cast<int>(m));
}

constexpr int kConsoleVertexFloats = plumsg::kConsoleVertexFloats;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// The console a Nintendo game goes into (plumnin::consoleModelOf), the PC Engine, a WonderSwan or the Atari 2600.
ConsoleModel consoleModelOf(ConsoleSystem s);

// The cores measure their cartridges the same way.
using CartridgeShape = plumsg::CartridgeShape;
CartridgeShape cartridgeShape(ConsoleSystem s);
void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out);

}  // namespace plumemu
