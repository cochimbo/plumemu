#include "game_console.h"

namespace plumemu {

plum::ConsoleBase& GameConsole::base() const {
    if (md_) return *md_;
    return *nin_;
}

ConsoleSystem GameConsole::system() const {
    if (nin_) return fromNintendo(nin_->system());
    const plumsg::MegaDrive& md = *md_;
    if (md.isGameGear()) return ConsoleSystem::GameGear;
    if (md.isMasterSystem()) return ConsoleSystem::MasterSystem;
    if (md.isMegaCd()) return ConsoleSystem::MegaCD;
    if (md.is32x()) return ConsoleSystem::Mega32X;
    return ConsoleSystem::MegaDrive;
}

void GameConsole::setCheats(const std::vector<plum::CheatPatch>& cheats) {
    if (md_) md_->setCheats(cheats);
    else nin_->setCheats(cheats);
}

void GameConsole::setRegion(Region r) {
    if (md_) md_->setRegion(segaRegion(r));
    else nin_->setRegion(nintendoRegion(r));
}

const std::vector<int16_t>& GameConsole::samples() const { return md_ ? md_->audio().samples() : nin_->audio().samples(); }

void GameConsole::clearSamples() {
    if (md_) md_->audio().clearSamples();
    else nin_->audio().clearSamples();
}

bool GameConsole::stateThumbnail(const std::vector<uint8_t>& state, std::vector<uint32_t>& pixels, int* width, int* height) {
    return plumsg::MegaDrive::stateThumbnail(state, pixels, width, height) ||
           plumnin::Console::stateThumbnail(state, pixels, width, height);
}

}  // namespace plumemu
