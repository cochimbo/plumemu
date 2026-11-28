#include "game_console.h"

namespace plumemu {

plum::ConsoleBase& GameConsole::base() const {
    if (md_) return *md_;
    if (nin_) return *nin_;
    return *pce_;
}

ConsoleSystem GameConsole::system() const {
    if (nin_) return fromNintendo(nin_->system());
    if (pce_) return ConsoleSystem::PcEngine;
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
    else pce_->setCheats(cheats);
}

void GameConsole::setRegion(Region r) {
    if (md_) md_->setRegion(segaRegion(r));
    else if (nin_) nin_->setRegion(nintendoRegion(r));
    // The PC Engine's: Japan's or the TurboGrafx-16 (America's, and Europe's, which had no
    // console of its own), on Auto as the card is.
    else pce_->setJapanese(r == Region::Auto ? !pce_->turboGrafxCard() : r == Region::JapanNtsc);
}

const std::vector<int16_t>& GameConsole::samples() const {
    if (md_) return md_->audio().samples();
    if (nin_) return nin_->audio().samples();
    return pce_->audioSamples();
}

void GameConsole::clearSamples() {
    if (md_) md_->audio().clearSamples();
    else if (nin_) nin_->audio().clearSamples();
    else pce_->clearAudio();
}

bool GameConsole::stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
    return plumsg::MegaDrive::stateThumbnail(state, pixels, width, height) ||
           plumnin::Console::stateThumbnail(state, pixels, width, height) ||
           plumpce::PcEngine::stateThumbnail(state, pixels, width, height);
}

}  // namespace plumemu
