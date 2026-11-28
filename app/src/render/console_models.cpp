#include "render/console_models.h"

namespace plumemu {

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    if (nintendoModel(model))
        plumnin::buildConsoleModel(static_cast<plumnin::ConsoleModel>(static_cast<int>(model) - kNintendoModelFirst), out);
    else
        plumsg::buildConsoleModel(static_cast<plumsg::ConsoleModel>(model), out);
}

ConsoleModel consoleModelOf(ConsoleSystem s) { return fromNintendo(plumnin::consoleModelOf(toNintendo(s))); }

CartridgeShape cartridgeShape(ConsoleSystem s) {
    if (familyOf(s) == Family::Sega) return plumsg::cartridgeShape(toSega(s));
    const plumnin::CartridgeShape c = plumnin::cartridgeShape(toNintendo(s));
    return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
}

void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out) {
    if (familyOf(s) == Family::Sega) plumsg::buildCartridgeModel(toSega(s), out);
    else plumnin::buildCartridgeModel(toNintendo(s), out);
}

}  // namespace plumemu
