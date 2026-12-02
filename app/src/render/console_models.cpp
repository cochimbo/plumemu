#include "render/console_models.h"

namespace plumemu {

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    if (vectrexModel(model))
        plumvec::buildConsoleModel(static_cast<plumvec::ConsoleModel>(static_cast<int>(model) - kVectrexModelFirst), out);
    else if (virtualBoyModel(model))
        plumvb::buildConsoleModel(static_cast<plumvb::ConsoleModel>(static_cast<int>(model) - kVirtualBoyModelFirst), out);
    else if (msxModel(model))
        plummsx::buildConsoleModel(static_cast<plummsx::ConsoleModel>(static_cast<int>(model) - kMsxModelFirst), out);
    else if (colecoModel(model))
        plumcv::buildConsoleModel(static_cast<plumcv::ConsoleModel>(static_cast<int>(model) - kColecoModelFirst), out);
    else if (neoGeoPocketModel(model))
        plumngp::buildConsoleModel(static_cast<plumngp::ConsoleModel>(static_cast<int>(model) - kNeoGeoPocketModelFirst), out);
    else if (neoGeoModel(model))
        plumneo::buildConsoleModel(static_cast<plumneo::ConsoleModel>(static_cast<int>(model) - kNeoGeoModelFirst), out);
    else if (atariModel(model))
        plumatari::buildConsoleModel(static_cast<plumatari::ConsoleModel>(static_cast<int>(model) - kAtariModelFirst), out);
    else if (wonderSwanModel(model))
        plumws::buildConsoleModel(static_cast<plumws::ConsoleModel>(static_cast<int>(model) - kWonderSwanModelFirst), out);
    else if (pcEngineModel(model))
        plumpce::buildConsoleModel(static_cast<plumpce::ConsoleModel>(static_cast<int>(model) - kPcEngineModelFirst), out);
    else if (nintendoModel(model))
        plumnin::buildConsoleModel(static_cast<plumnin::ConsoleModel>(static_cast<int>(model) - kNintendoModelFirst), out);
    else
        plumsg::buildConsoleModel(static_cast<plumsg::ConsoleModel>(model), out);
}

ConsoleModel consoleModelOf(ConsoleSystem s) {
    if (familyOf(s) == Family::PcEngine) return ConsoleModel::PcEngine;
    if (s == ConsoleSystem::WonderSwan) return ConsoleModel::WonderSwan;
    if (s == ConsoleSystem::WonderSwanColor) return ConsoleModel::WonderSwanColor;
    if (s == ConsoleSystem::Atari2600) return ConsoleModel::Atari2600;
    if (s == ConsoleSystem::Atari7800) return ConsoleModel::Atari7800;
    if (s == ConsoleSystem::Lynx) return ConsoleModel::Lynx;
    if (s == ConsoleSystem::Atari5200) return ConsoleModel::Atari5200;
    if (s == ConsoleSystem::NeoGeo) return ConsoleModel::NeoGeoAes;
    if (s == ConsoleSystem::NeoGeoPocket) return ConsoleModel::NeoGeoPocket;
    if (s == ConsoleSystem::NeoGeoPocketColor) return ConsoleModel::NeoGeoPocketColor;
    if (s == ConsoleSystem::ColecoVision) return ConsoleModel::ColecoVision;
    if (s == ConsoleSystem::Msx) return ConsoleModel::Msx;
    if (s == ConsoleSystem::Msx2) return ConsoleModel::Msx2;
    if (s == ConsoleSystem::VirtualBoy) return ConsoleModel::VirtualBoy;
    if (s == ConsoleSystem::Vectrex) return ConsoleModel::Vectrex;
    return fromNintendo(plumnin::consoleModelOf(toNintendo(s)));
}

CartridgeShape cartridgeShape(ConsoleSystem s) {
    if (familyOf(s) == Family::Sega) return plumsg::cartridgeShape(toSega(s));
    if (familyOf(s) == Family::PcEngine) {
        const plumpce::CartridgeShape c = plumpce::hucardShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::WonderSwan) {
        const plumws::CartridgeShape c = plumws::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::Coleco) {
        const plumcv::CartridgeShape c = plumcv::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::VirtualBoy) {
        const plumvb::CartridgeShape c = plumvb::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::Vectrex) {
        const plumvec::CartridgeShape c = plumvec::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::Msx) {
        const plummsx::CartridgeShape c = plummsx::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (isNeoGeoPocket(s)) {
        const plumngp::CartridgeShape c = plumngp::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::NeoGeo) {
        const plumneo::CartridgeShape c = plumneo::cartridgeShape();
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    if (familyOf(s) == Family::Atari) {
        const plumatari::CartridgeShape c = s == ConsoleSystem::Lynx        ? plumatari::lynxCartridgeShape()
                                            : s == ConsoleSystem::Atari5200 ? plumatari::cartridgeShape5200()
                                                                            : plumatari::cartridgeShape(s == ConsoleSystem::Atari7800);
        return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
    }
    const plumnin::CartridgeShape c = plumnin::cartridgeShape(toNintendo(s));
    return {c.w, c.h, c.d, c.labelW, c.labelH, c.labelY, c.insert, c.slotW};
}

void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out) {
    if (familyOf(s) == Family::Sega) plumsg::buildCartridgeModel(toSega(s), out);
    else if (familyOf(s) == Family::PcEngine) plumpce::buildHuCardModel(out);
    else if (familyOf(s) == Family::WonderSwan) plumws::buildCartridgeModel(s == ConsoleSystem::WonderSwanColor, out);
    else if (familyOf(s) == Family::Coleco) plumcv::buildCartridgeModel(out);
    else if (familyOf(s) == Family::Msx) plummsx::buildCartridgeModel(out);
    else if (familyOf(s) == Family::VirtualBoy) plumvb::buildCartridgeModel(out);
    else if (familyOf(s) == Family::Vectrex) plumvec::buildCartridgeModel(out);
    else if (isNeoGeoPocket(s)) plumngp::buildCartridgeModel(s == ConsoleSystem::NeoGeoPocketColor, out);
    else if (familyOf(s) == Family::NeoGeo) plumneo::buildCartridgeModel(out);
    else if (s == ConsoleSystem::Lynx) plumatari::buildLynxCartridgeModel(out);
    else if (s == ConsoleSystem::Atari5200) plumatari::buildCartridgeModel5200(out);
    else if (familyOf(s) == Family::Atari) plumatari::buildCartridgeModel(out, s == ConsoleSystem::Atari7800);
    else plumnin::buildCartridgeModel(toNintendo(s), out);
}

}  // namespace plumemu
