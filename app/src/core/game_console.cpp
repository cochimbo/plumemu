#include "game_console.h"

namespace plumemu {

plum::ConsoleBase& GameConsole::base() const {
    if (md_) return *md_;
    if (nin_) return *nin_;
    if (pce_) return *pce_;
    if (ws_) return *ws_;
    if (a78_) return *a78_;
    if (a52_) return *a52_;
    if (lynx_) return *lynx_;
    if (neo_) return *neo_;
    if (ngp_) return *ngp_;
    if (cv_) return *cv_;
    if (msx_) return *msx_;
    if (vb_) return *vb_;
    if (vec_) return *vec_;
    return *vcs_;
}

ConsoleSystem GameConsole::system() const {
    if (nin_) return fromNintendo(nin_->system());
    if (pce_) return pce_->cdMode() ? ConsoleSystem::PcEngineCd : ConsoleSystem::PcEngine;
    if (ws_) return ws_->color() ? ConsoleSystem::WonderSwanColor : ConsoleSystem::WonderSwan;
    if (vcs_) return ConsoleSystem::Atari2600;
    if (a78_) return ConsoleSystem::Atari7800;
    if (a52_) return ConsoleSystem::Atari5200;
    if (lynx_) return ConsoleSystem::Lynx;
    if (neo_) return ConsoleSystem::NeoGeo;
    if (ngp_) return ngp_->color() ? ConsoleSystem::NeoGeoPocketColor : ConsoleSystem::NeoGeoPocket;
    if (cv_) return ConsoleSystem::ColecoVision;
    if (msx_) return msx_->msx2() ? ConsoleSystem::Msx2 : ConsoleSystem::Msx;
    if (vb_) return ConsoleSystem::VirtualBoy;
    if (vec_) return ConsoleSystem::Vectrex;
    const plumsg::MegaDrive& md = *md_;
    if (md.isGameGear()) return ConsoleSystem::GameGear;
    if (md.isMasterSystem()) return ConsoleSystem::MasterSystem;
    if (md.isMegaCd()) return ConsoleSystem::MegaCD;
    if (md.is32x()) return ConsoleSystem::Mega32X;
    return ConsoleSystem::MegaDrive;
}

void GameConsole::setCheats(const std::vector<plum::CheatPatch>& cheats) {
    if (md_) md_->setCheats(cheats);
    else if (nin_) nin_->setCheats(cheats);
    else if (pce_) pce_->setCheats(cheats);
    else if (ws_) ws_->setCheats(cheats);
    else if (a78_) a78_->setCheats(cheats);
    else if (a52_) a52_->setCheats(cheats);
    else if (lynx_) lynx_->setCheats(cheats);
    else if (neo_) neo_->setCheats(cheats);
    else if (ngp_) ngp_->setCheats(cheats);
    else if (cv_) cv_->setCheats(cheats);
    else if (msx_) msx_->setCheats(cheats);
    else if (vb_) vb_->setCheats(cheats);
    else if (vec_) vec_->setCheats(cheats);
    else vcs_->setCheats(cheats);
}

void GameConsole::setRegion(Region r) {
    if (md_) md_->setRegion(segaRegion(r));
    else if (nin_) nin_->setRegion(nintendoRegion(r));
    // The PC Engine's: Japan's or the TurboGrafx-16 (America's, and Europe's, which had no
    // console of its own), on Auto as the card is.
    else if (pce_) pce_->setJapanese(r == Region::Auto ? !pce_->turboGrafxCard() : r == Region::JapanNtsc);
    // The WonderSwan was sold in Japan only: it has no region. A 2600 is NTSC or PAL as the
    // game's frames are, a 7800 as its cartridge's header says, the 5200 is NTSC only; the Lynx has none. The Neo
    // Geo's is in its BIOS. The Neo Geo Pocket's BIOS speaks Japanese in Japan, English
    // elsewhere (Auto: English). The ColecoVision and the MSX run at 60 Hz everywhere here.
    else if (ngp_) ngp_->setJapanese(r == Region::JapanNtsc);
}

const std::vector<int16_t>& GameConsole::samples() const {
    if (md_) return md_->audio().samples();
    if (nin_) return nin_->audio().samples();
    if (pce_) return pce_->audioSamples();
    if (ws_) return ws_->audioSamples();
    if (a78_) return a78_->audioSamples();
    if (a52_) return a52_->audioSamples();
    if (lynx_) return lynx_->audioSamples();
    if (neo_) return neo_->audioSamples();
    if (ngp_) return ngp_->audioSamples();
    if (cv_) return cv_->audioSamples();
    if (msx_) return msx_->audioSamples();
    if (vb_) return vb_->audioSamples();
    if (vec_) return vec_->audioSamples();
    return vcs_->audioSamples();
}

void GameConsole::clearSamples() {
    if (md_) md_->audio().clearSamples();
    else if (nin_) nin_->audio().clearSamples();
    else if (pce_) pce_->clearAudio();
    else if (ws_) ws_->clearAudio();
    else if (a78_) a78_->clearAudio();
    else if (a52_) a52_->clearAudio();
    else if (lynx_) lynx_->clearAudio();
    else if (neo_) neo_->clearAudio();
    else if (ngp_) ngp_->clearAudio();
    else if (cv_) cv_->clearAudio();
    else if (msx_) msx_->clearAudio();
    else if (vb_) vb_->clearAudio();
    else if (vec_) vec_->clearAudio();
    else vcs_->clearAudio();
}

bool GameConsole::stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
    return plumsg::MegaDrive::stateThumbnail(state, pixels, width, height) ||
           plumnin::Console::stateThumbnail(state, pixels, width, height) ||
           plumpce::PcEngine::stateThumbnail(state, pixels, width, height) ||
           plumws::WonderSwan::stateThumbnail(state, pixels, width, height) ||
           plumatari::Atari2600::stateThumbnail(state, pixels, width, height) ||
           plumatari::Atari7800::stateThumbnail(state, pixels, width, height) ||
           plumatari::Atari5200::stateThumbnail(state, pixels, width, height) ||
           plumatari::Lynx::stateThumbnail(state, pixels, width, height) ||
           plumneo::NeoGeo::stateThumbnail(state, pixels, width, height) ||
           plumngp::NeoGeoPocket::stateThumbnail(state, pixels, width, height) ||
           plumcv::ColecoVision::stateThumbnail(state, pixels, width, height) ||
           plummsx::Msx::stateThumbnail(state, pixels, width, height) ||
           plumvb::VirtualBoy::stateThumbnail(state, pixels, width, height) ||
           plumvec::Vectrex::stateThumbnail(state, pixels, width, height);
}

}  // namespace plumemu
