#pragma once

// The consoles of the library's 3D view, Sega's, Nintendo's, the PC Engine, the WonderSwans
// Atari's, the Neo Geo, the Neo Geo Pockets, the ColecoVision, the MSXs, the Virtual Boy and
// the Vectrex in one list: each
// core's own models (sega/, nintendo/, pcengine/, wonderswan/, atari/, neogeo/, ngpocket/,
// coleco/, msx/, virtualboy/ and vectrex/src/render, 13.5 cm = 1 in all), numbered one after the other.
#include <vector>

#include "../../../nintendo/src/render/console_models.h"
#include "../../../pcengine/src/render/console_models.h"
#include "../../../sega/src/render/console_models.h"
#include "../../../wonderswan/src/render/console_models.h"
#include "../../../atari/src/render/console_models.h"
#include "../../../neogeo/src/render/console_models.h"
#include "../../../ngpocket/src/render/console_models.h"
#include "../../../coleco/src/render/console_models.h"
#include "../../../msx/src/render/console_models.h"
#include "../../../virtualboy/src/render/console_models.h"
#include "../../../vectrex/src/render/console_models.h"
#include "../core/system.h"

namespace plumemu {

enum class ConsoleModel {
    MegaDrive, Mega32X, MegaCD, MegaCDTray, MasterSystem, GameGear,  // plumsg::ConsoleModel's
    GameBoy, GameBoyColor, Nes, Snes, GameBoyAdvance,                // plumnin::ConsoleModel's
    PcEngine,                                                        // plumpce::ConsoleModel's
    WonderSwan, WonderSwanColor,                                     // plumws::ConsoleModel's
    Atari2600, Atari7800, Lynx, Atari5200,                           // plumatari::ConsoleModel's
    NeoGeoAes,                                                       // plumneo::ConsoleModel's
    NeoGeoPocket, NeoGeoPocketColor,                                 // plumngp::ConsoleModel's
    ColecoVision,                                                    // plumcv::ConsoleModel's
    Msx, Msx2,                                                       // plummsx::ConsoleModel's
    VirtualBoy,                                                      // plumvb::ConsoleModel's
    Vectrex,                                                         // plumvec::ConsoleModel's
    Count
};
constexpr int kNintendoModelFirst = static_cast<int>(plumsg::ConsoleModel::Count);
constexpr int kPcEngineModelFirst = kNintendoModelFirst + static_cast<int>(plumnin::ConsoleModel::Count);
constexpr int kWonderSwanModelFirst = kPcEngineModelFirst + static_cast<int>(plumpce::ConsoleModel::Count);
constexpr int kAtariModelFirst = kWonderSwanModelFirst + static_cast<int>(plumws::ConsoleModel::Count);
constexpr int kNeoGeoModelFirst = kAtariModelFirst + static_cast<int>(plumatari::ConsoleModel::Count);
constexpr int kNeoGeoPocketModelFirst = kNeoGeoModelFirst + static_cast<int>(plumneo::ConsoleModel::Count);
constexpr int kColecoModelFirst = kNeoGeoPocketModelFirst + static_cast<int>(plumngp::ConsoleModel::Count);
constexpr int kMsxModelFirst = kColecoModelFirst + static_cast<int>(plumcv::ConsoleModel::Count);
constexpr int kVirtualBoyModelFirst = kMsxModelFirst + static_cast<int>(plummsx::ConsoleModel::Count);
constexpr int kVectrexModelFirst = kVirtualBoyModelFirst + static_cast<int>(plumvb::ConsoleModel::Count);
static_assert(static_cast<int>(ConsoleModel::GameBoy) == kNintendoModelFirst &&
              static_cast<int>(ConsoleModel::PcEngine) == kPcEngineModelFirst &&
              static_cast<int>(ConsoleModel::WonderSwan) == kWonderSwanModelFirst &&
              static_cast<int>(ConsoleModel::Atari2600) == kAtariModelFirst &&
              static_cast<int>(ConsoleModel::NeoGeoAes) == kNeoGeoModelFirst &&
              static_cast<int>(ConsoleModel::NeoGeoPocket) == kNeoGeoPocketModelFirst &&
              static_cast<int>(ConsoleModel::ColecoVision) == kColecoModelFirst &&
              static_cast<int>(ConsoleModel::Msx) == kMsxModelFirst &&
              static_cast<int>(ConsoleModel::VirtualBoy) == kVirtualBoyModelFirst &&
              static_cast<int>(ConsoleModel::Vectrex) == kVectrexModelFirst &&
              static_cast<int>(ConsoleModel::Count) == kVectrexModelFirst + static_cast<int>(plumvec::ConsoleModel::Count));
static_assert(plumsg::kConsoleVertexFloats == plumnin::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumpce::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumws::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumatari::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumneo::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumngp::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumcv::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plummsx::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumvb::kConsoleVertexFloats &&
              plumsg::kConsoleVertexFloats == plumvec::kConsoleVertexFloats);

inline bool vectrexModel(ConsoleModel m) { return static_cast<int>(m) >= kVectrexModelFirst; }
inline bool virtualBoyModel(ConsoleModel m) { return static_cast<int>(m) >= kVirtualBoyModelFirst && !vectrexModel(m); }
inline bool msxModel(ConsoleModel m) { return static_cast<int>(m) >= kMsxModelFirst && !virtualBoyModel(m); }
inline bool colecoModel(ConsoleModel m) { return static_cast<int>(m) >= kColecoModelFirst && !msxModel(m); }
inline bool neoGeoPocketModel(ConsoleModel m) { return static_cast<int>(m) >= kNeoGeoPocketModelFirst && static_cast<int>(m) < kColecoModelFirst; }
inline bool neoGeoModel(ConsoleModel m) { return static_cast<int>(m) >= kNeoGeoModelFirst && !neoGeoPocketModel(m); }
inline bool atariModel(ConsoleModel m) { return static_cast<int>(m) >= kAtariModelFirst && !neoGeoModel(m); }
inline bool wonderSwanModel(ConsoleModel m) { return static_cast<int>(m) >= kWonderSwanModelFirst && !atariModel(m); }
inline bool pcEngineModel(ConsoleModel m) { return static_cast<int>(m) >= kPcEngineModelFirst && !wonderSwanModel(m); }
inline bool nintendoModel(ConsoleModel m) { return static_cast<int>(m) >= kNintendoModelFirst && !pcEngineModel(m); }
inline ConsoleModel fromSega(plumsg::ConsoleModel m) { return static_cast<ConsoleModel>(m); }
inline ConsoleModel fromNintendo(plumnin::ConsoleModel m) {
    return static_cast<ConsoleModel>(kNintendoModelFirst + static_cast<int>(m));
}

constexpr int kConsoleVertexFloats = plumsg::kConsoleVertexFloats;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// The console a Nintendo game goes into (plumnin::consoleModelOf), the PC Engine, a WonderSwan, an Atari, the Neo Geo, a
// Neo Geo Pocket, the ColecoVision, an MSX, the Virtual Boy or the Vectrex.
ConsoleModel consoleModelOf(ConsoleSystem s);

// The cores measure their cartridges the same way.
using CartridgeShape = plumsg::CartridgeShape;
CartridgeShape cartridgeShape(ConsoleSystem s);
void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out);

}  // namespace plumemu
