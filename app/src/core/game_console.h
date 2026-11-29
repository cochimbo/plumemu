#pragma once

// The console plumemu runs a game on: Sega's (the sega/ core's MegaDrive, which is also
// the 32X, the Mega CD, the Master System and the Game Gear), one of Nintendo's (the
// nintendo/ core's Console: Game Boy, Game Boy Color, NES or Super Nintendo), the PC Engine
// (the pcengine/ core's PcEngine), the WonderSwan (the wonderswan/ core's WonderSwan, also
// the Color), Atari's (the atari/ core's Atari2600, Atari7800 and Lynx), the Neo Geo (the
// neogeo/ core's NeoGeo) or the Neo Geo Pocket (the ngpocket/ core's NeoGeoPocket, also the
// Color). The common main loop
// (common/src/frontend/main.cpp) sees it as one console;
// what only one family has is reached through sega(), nintendo(), pcEngine(), wonderSwan()
// atari2600(), atari7800(), lynx(), neoGeo() and neoGeoPocket().
#include <memory>
#include <string>
#include <vector>

#include "../../../nintendo/src/core/console.h"
#include "../../../pcengine/src/core/pc_engine.h"
#include "../../../sega/src/core/megadrive.h"
#include "../../../wonderswan/src/core/wonderswan.h"
#include "../../../atari/src/core/atari2600.h"
#include "../../../atari/src/core/atari7800.h"
#include "../../../atari/src/core/lynx.h"
#include "../../../neogeo/src/core/neogeo.h"
#include "../../../ngpocket/src/core/ngpocket.h"
#include "core/cheat_list.h"
#include "system.h"

namespace plumemu {

class GameConsole {
public:
    explicit GameConsole(std::unique_ptr<plumsg::MegaDrive> md) : md_(std::move(md)) {}
    explicit GameConsole(std::unique_ptr<plumnin::Console> console) : nin_(std::move(console)) {}
    explicit GameConsole(std::unique_ptr<plumpce::PcEngine> pce) : pce_(std::move(pce)) {}
    explicit GameConsole(std::unique_ptr<plumws::WonderSwan> ws) : ws_(std::move(ws)) {}
    explicit GameConsole(std::unique_ptr<plumatari::Atari2600> vcs) : vcs_(std::move(vcs)) {}
    explicit GameConsole(std::unique_ptr<plumatari::Atari7800> a) : a78_(std::move(a)) {}
    explicit GameConsole(std::unique_ptr<plumatari::Lynx> l) : lynx_(std::move(l)) {}
    explicit GameConsole(std::unique_ptr<plumneo::NeoGeo> n) : neo_(std::move(n)) {}
    explicit GameConsole(std::unique_ptr<plumngp::NeoGeoPocket> p) : ngp_(std::move(p)) {}

    Family family() const {
        return md_ ? Family::Sega : nin_ ? Family::Nintendo : pce_ ? Family::PcEngine : ws_ ? Family::WonderSwan : neo_ || ngp_ ? Family::NeoGeo : Family::Atari;
    }
    // The console of each family; null when it is another one.
    plumsg::MegaDrive* sega() const { return md_.get(); }
    plumnin::Console* nintendo() const { return nin_.get(); }
    plumpce::PcEngine* pcEngine() const { return pce_.get(); }
    plumws::WonderSwan* wonderSwan() const { return ws_.get(); }
    plumatari::Atari2600* atari2600() const { return vcs_.get(); }
    plumatari::Atari7800* atari7800() const { return a78_.get(); }
    plumatari::Lynx* lynx() const { return lynx_.get(); }
    plumneo::NeoGeo* neoGeo() const { return neo_.get(); }
    plumngp::NeoGeoPocket* neoGeoPocket() const { return ngp_.get(); }
    plum::ConsoleBase& base() const;
    operator plum::ConsoleBase&() const { return base(); }
    // The console the game is for (a Mega Drive's while it has none).
    ConsoleSystem system() const;

    void reset() { base().reset(); }
    void runFrame() { base().runFrame(); }
    const plum::VideoFrame& frame() const { return base().frame(); }
    double refreshRate() const { return base().refreshRate(); }
    void setSampleRate(double hz) { base().setSampleRate(hz); }
    void setPads(const plum::PadState& one, const plum::PadState& two) { base().setPads(one, two); }
    void setDrawing(bool on) { base().setDrawing(on); }
    bool runAhead(int frames) { return base().runAhead(frames); }
    bool saveState(std::vector<uint8_t>& out, bool quick = false) { return base().saveState(out, quick); }
    bool loadState(const std::vector<uint8_t>& in, std::string* error) { return base().loadState(in, error); }
    void setCheats(const std::vector<plum::CheatPatch>& cheats);
    void setRegion(Region r);
    // The sound made since the last clearSamples(), as audio().samples() (the loop's way
    // of asking both cores).
    GameConsole& audio() { return *this; }
    const std::vector<int16_t>& samples() const;
    void clearSamples();
    // The picture in a savestate file of any core.
    static bool stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height);

private:
    std::unique_ptr<plumsg::MegaDrive> md_;
    std::unique_ptr<plumnin::Console> nin_;
    std::unique_ptr<plumpce::PcEngine> pce_;
    std::unique_ptr<plumws::WonderSwan> ws_;
    std::unique_ptr<plumatari::Atari2600> vcs_;
    std::unique_ptr<plumatari::Atari7800> a78_;
    std::unique_ptr<plumatari::Lynx> lynx_;
    std::unique_ptr<plumneo::NeoGeo> neo_;
    std::unique_ptr<plumngp::NeoGeoPocket> ngp_;
};

}  // namespace plumemu
