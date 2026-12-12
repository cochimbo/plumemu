#include "render/box_shelf.h"

#include "render/box_shelf_draw.h"

#include <algorithm>
#include <cmath>

// plumemu's part of the 3D shelf (render/box_shelf.h): Sega's plastic cases (the Mega Drive's,
// the 32X's, the Mega CD's, the Master System's and the Game Gear's) and Nintendo's card boxes
// (the Game Boy's, the Game Boy Color's, the NES's and the Super Nintendo's), their cartridges,
// discs and consoles. Each part is the one of sega/src/render/shelf_consoles.cpp or of
// nintendo/src/render/shelf_consoles.cpp, by the console's family. The PC Engine's HuCards
// come in plastic cases like Sega's games, so they take Sega's parts, with their own
// console and the way a HuCard goes into it.

namespace plum {

using namespace shelf;
using plumemu::Family;
using plumemu::familyOf;

namespace sega_parts {

constexpr float kLidOpen = 165.0f;  // degrees, all the way open


// The models that come with plumsg (or the user's own of the same consoles): how they are
// turned and where their slots are, once standing centred on the floor.
struct ModelFile {
    ConsoleModel model;
    const char* file;
    float width, turn;  // 13.5 cm = 1
    float slot[3];
    const float* led;   // its power light, if the model shows where (and its tilt)
    float ledTilt;
    const float* box;   // the console's own bounds in the file, when it has more (its pads)
};
const float kMegaDriveLed[3] = {0.206f, 0.415f, 0.42f};
// The Master System by dark_igorek, CC BY 4.0, with its two pads plugged in in front (in metres).
const float kMasterSystemBox[6] = {-0.184f, 0.0f, -0.091f, 0.184f, 0.07f, 0.085f};
// plumsg's own Game Gear (tools/models/gamegear.py): its bounds, its power light on the
// glass left of the screen, its screen (middle and size) and its slot's top.
const float kGameGearBox[6] = {-0.105f, 0.0f, -0.02f, 0.105f, 0.11f, 0.02f};
const float kGameGearLed[3] = {-47.5f / 135.0f, 77.4f / 135.0f, 17.75f / 135.0f};
const float kGameGearScreen[4] = {69.8f / 135.0f, 17.75f / 135.0f, 67.0f / 135.0f, 50.9f / 135.0f};
const float kGameGearSlotY = 110.0f / 135.0f;
// plumsg's own Mega-CD (tools/models/megacd.py), 280 mm wide like the Mega Drive on it:
// its body's bounds (the cover at its right stands out of them), also the tray's, which
// is saved closed in the same place.
const float kMegaCdBox[6] = {-0.14f, 0.0f, -0.10733f, 0.14f, 0.0672f, 0.10733f};
// plumsg's own 32X (tools/models/mega32x.py): its origin is where it meets the Mega
// Drive's slot, under the middle of its own slot, whose mouth is 65 mm over it.
const float kMega32xBox[6] = {-0.105f, 0.0f, -0.06f, 0.105f, 0.068f, 0.06f};
const ModelFile kModelFiles[] = {
    // The Mega Drive by synthetic worlds (Jon Blenky), CC BY 4.0: its slot is behind the
    // dome, its power light on the plate in front of it.
    {ConsoleModel::MegaDrive, "megadrive.glb", 278.0f / 135.0f, 0.0f, {0.206f, 0.43f, -0.306f}, kMegaDriveLed, 12.9f, nullptr},
    {ConsoleModel::MasterSystem, "mastersystem.glb", 365.0f / 135.0f, 0.0f, {plumsg::ConsoleLayout::kSmsSlotX, plumsg::ConsoleLayout::kSmsSlotY,
     plumsg::ConsoleLayout::kSmsSlotZ}, nullptr, 0.0f, kMasterSystemBox},
    {ConsoleModel::GameGear, "gamegear.glb", 210.0f / 135.0f, 0.0f, {0.0f, kGameGearSlotY, plumsg::ConsoleLayout::kGgSlotZ},
     kGameGearLed, 90.0f, kGameGearBox},
    {ConsoleModel::Mega32X, "mega32x.glb", 210.0f / 135.0f, 0.0f, {0, 65.0f / 135.0f, 0}, nullptr, 0.0f, kMega32xBox},
    {ConsoleModel::MegaCD, "megacd.glb", 280.0f / 135.0f, 0.0f, {0, 0, 0}, nullptr, 0.0f, kMegaCdBox},
    {ConsoleModel::MegaCDTray, "megacd-tray.glb", 280.0f / 135.0f, 0.0f, {0, 0, 0}, nullptr, 0.0f, kMegaCdBox},
    // The TurboGrafx-16 by tudor13mai, CC BY 4.0 (turned to lie flat): 356 mm wide, its
    // HuCard bay at the front, at the right: the card lies on its floor, 31 mm up.
    {ConsoleModel::PcEngine, "turbografx16.glb", 356.0f / 135.0f, 0.0f, {0.664f, 0.241f, 0.786f}, nullptr, 0.0f, nullptr},
    // The Vectrex by Sanic Team Model Archive, CC BY 4.0: 241 mm wide, its screen standing
    // up in front (it comes with a game's picture on it, which the shelf covers), the
    // cartridge going in from its right side, at the raised part at the back.
    {ConsoleModel::Vectrex, "vectrex.glb", 241.0f / 135.0f, 0.0f, {0.0f, 2.2f, -0.45f}, nullptr, 0.0f, nullptr},
};

// Where things are on plumsg's own Mega-CD, in the millimetres megacd.py measures in
// (scaled by kOwnCd to the real size, 13.5 cm = 1): its height, where the Mega Drive stands
// on it (flat on its top, its right side in the cover at the right), how far the tray comes
// out, where the disc lies on it, closed, and its READY and ACCESS windows (middle, size).
constexpr float kOwnCd = 280.0f / 300.0f / 135.0f;
constexpr float kOwnCdHeight = 72.0f * kOwnCd;
constexpr float kOwnCdMdX = -0.5f * kOwnCd, kOwnCdMdZ = -4.0f * kOwnCd;
constexpr float kOwnTrayTravel = 140.0f * kOwnCd;
constexpr float kOwnDisc[3] = {-44.0f * kOwnCd, 38.0f * kOwnCd, 26.5f * kOwnCd};
constexpr float kOwnReady[4] = {56.2f * kOwnCd, 38.85f * kOwnCd, 23.0f * kOwnCd, 6.3f * kOwnCd};
constexpr float kOwnAccess[4] = {103.95f * kOwnCd, 38.85f * kOwnCd, 23.9f * kOwnCd, 6.3f * kOwnCd};
constexpr float kOwnLightsZ = 114.9f * kOwnCd;
// Where a PC Engine CD's disc lies on the TurboGrafx-16: on its lid, left of the HuCard bay.
constexpr float kPceDisc[3] = {-0.3f, 0.375f, 0.3f};

// The cartridges' models: how to turn them to stand with the label to the front, where
// their texture has the label (which a scan replaces) and the picture in it (which a
// cover replaces), the label's quarter turns in the texture and the picture's shape.
struct CartridgeFile {
    ConsoleSystem system;
    const char* file;
    float turnX, turnZ;
    float label[4], picture[4];
    int labelTurn;
    float pictureAspect;  // width / height
    float pictureMiddle;  // how far down the cover the part shown on it is centred
    float turnY = 0;      // first, to straighten a model that comes turned in its file
};
const CartridgeFile kCartridgeFiles[] = {
    // The Mega Drive's by Naser, CC BY 4.0: the picture and title above the "MEGA DRIVE"
    // band of its European label.
    {ConsoleSystem::MegaDrive, "megadrive-cartridge.glb", 0, 0, {0.125f, 0.617f, 0.623f, 0.967f}, {0.125f, 0.662f, 0.623f, 0.967f}, 0, 1.8f, 0.45f},
    // The Master System's, from dark_igorek's model: lying on its back, its label (R-Type's)
    // turned on its side in the texture (whose coordinates there run from 1 to 2). The
    // label is a strip along the top, where a cover's title goes. The file has it turned
    // 7.8 degrees, which would leave it crooked in its box.
    {ConsoleSystem::MasterSystem, "mastersystem-cartridge.glb", 90, 0, {1.473f, 0.0f, 1.552f, 0.40f}, {1.473f, 0.0f, 1.552f, 0.40f}, 1, 4.5f, 0.12f, -7.8f},
    // The Game Gear's, plumsg's own: standing, its label (55.6 x 38.4 mm) the whole texture.
    {ConsoleSystem::GameGear, "gamegear-cartridge.glb", 0, 0, {0, 0, 1, 1}, {0, 0, 1, 1}, 0, 1.45f, 0.45f},
};

}  // namespace sega_parts

namespace nintendo_parts {

constexpr float kCard = 0.006f;      // the cardboard's thickness
constexpr float kFlapOpen = 115.0f;  // degrees, the end flap all the way open


// The models that come with plumnin (assets/models, made by tools/models/prepare.py), or the
// user's own of the same consoles: their real width, how they are turned to face +z, and
// the console's own bounds in the file when it has more (the NES's pad). Where their slots,
// screens and lights are, once stood on the floor, is in ConsoleLayout, the same as the
// built-in models'.
struct ModelFile {
    ConsoleModel model;
    const char* file;
    float width, turn;  // 13.5 cm = 1
    const float* box;
};
// The NES by RadioactiveAG, CC BY 4.0: front to -x, its pad and cable beside it.
const float kNesBox[6] = {1.4406f, 0.0033f, -0.031f, 4.5931f, 1.2683f, 4.0864f};
const ModelFile kModelFiles[] = {
    // The Game Boy by lokeig (CC BY-NC 4.0), the Game Boy Color by Wikiti (CC BY 4.0) and the
    // Super Nintendo by quick_loop (CC BY 4.0), all of them already facing +z.
    {ConsoleModel::GameBoy, "gameboy.glb", 90.0f / 135.0f, 0.0f, nullptr},
    {ConsoleModel::GameBoyColor, "gameboycolor.glb", 78.0f / 135.0f, 0.0f, nullptr},
    {ConsoleModel::Nes, "nes.glb", 254.0f / 135.0f, 90.0f, kNesBox},
    {ConsoleModel::Snes, "snes.glb", 200.0f / 135.0f, 0.0f, nullptr},
};

// Each power light: where it is (ConsoleLayout), and how it is tilted towards the front.
struct Led {
    const float* at;
    float tilt;
};
Led ledOf(ConsoleModel m) {
    using L = plumnin::ConsoleLayout;
    switch (m) {
        case ConsoleModel::GameBoyColor: return {L::kGbcLed, 90.0f};
        case ConsoleModel::Nes: return {L::kNesLed, 90.0f};
        case ConsoleModel::Snes: return {L::kSnesLed, 25.0f};  // on the slope of its front
        case ConsoleModel::GameBoyAdvance: return {L::kGbaLed, 90.0f};
        default: return {L::kGbLed, 90.0f};
    }
}

// The cartridges' models: how to turn them to stand with the label to the front, where
// their texture has the label (which a scan replaces) and the picture in it (which a
// cover replaces), the label's quarter turns in the texture and the picture's shape.
struct CartridgeFile {
    ConsoleSystem system;
    const char* file;
    float turnX, turnZ;
    float label[4], picture[4];
    int labelTurn;
    float pictureAspect;  // width / height
    float pictureMiddle;  // how far down the cover the part shown on it is centred
    float turnY = 0;      // first, to straighten a model that comes turned in its file
    int labelImage = -1;  // the texture with the label, when it has more
    int headerImage = -1;  // the texture of a strip with the model's own game's title, to be left plain
};
const CartridgeFile kCartridgeFiles[] = {
    // The Game Boy's, from lokeig's model: the one in the slot (standing, its label to the
    // back), with the look of the Tetris one beside it. Its label fills the lower part.
    {ConsoleSystem::GameBoy, "gameboy-cartridge.glb", 0, 0, {0.005f, 0.532f, 0.325f, 0.84f}, {0.005f, 0.532f, 0.325f, 0.84f}, 0,
     1.04f, 0.45f, 180.0f},
    // A Game Boy Color game's, the same in black (the Color's model has only the top of one).
    {ConsoleSystem::GameBoyColor, "gameboycolor-cartridge.glb", 0, 0, {0.005f, 0.532f, 0.325f, 0.84f}, {0.005f, 0.532f, 0.325f, 0.84f},
     0, 1.04f, 0.45f, 180.0f},
    // The NES's, from RadioactiveAG's: lying on its back, its top end to -z. Its label (Punch-
    // Out!!'s) is a texture of its own, the third the model reads (after the shell's normal
    // map and colour), all of it.
    {ConsoleSystem::Nes, "nes-cartridge.glb", 90, 0, {0, 0, 1, 1}, {0, 0, 1, 1}, 0, 0.61f, 0.5f, 0.0f, 2, 3},
    // The Super Nintendo's, from SomeKevin's: standing, its label to the back; the label
    // (a European one) is the long one across its top, mirrored in the texture.
    {ConsoleSystem::Snes, "snes-cartridge.glb", 0, 0, {0.006f, 0.078f, 0.486f, 0.236f}, {0.006f, 0.078f, 0.486f, 0.236f}, 2,
     2.7f, 0.4f, 180.0f},
    // The Game Boy Advance's, from Vxcl's model (CC BY 4.0): its label is a texture of its own
    // (the fifth the model reads), the label (Mario Kart's) in the middle of it.
    {ConsoleSystem::GameBoyAdvance, "gameboyadvance-cartridge.glb", 0, 0, {0.156f, 0.296f, 0.86f, 0.66f}, {0.156f, 0.296f, 0.86f, 0.66f}, 0,
     1.93f, 0.45f, -90.0f, 4},
};


// The front of each system's box, width / height: the NES's (12.7 x 18.2 cm), the Game
// Boy's (12.7 cm square), the Super Nintendo's lying on its side (18 x 12.7 cm).
float frontAspect(ConsoleSystem s) {
    switch (s) {
        case ConsoleSystem::Nes: return 12.7f / 18.2f;
        case ConsoleSystem::Snes: return 18.0f / 12.7f;
        default: return 1.0f;  // the Game Boy's, square
    }
}


// A Super Nintendo box lying down opens at its right end, the others at the top.
bool opensAtSide(ConsoleSystem s, float w, float h) { return s == ConsoleSystem::Snes && w > h; }

// 0 in .. 1 the holder out as far as it goes.
float trayOut(float open) { return smooth((open - 0.3f) / 0.25f); }

// 0 standing .. 1 an NES box on its side, to be opened.
float tipped(ConsoleSystem s, float open) { return s == ConsoleSystem::Nes ? smooth(open / 0.15f) : 0.0f; }

}  // namespace nintendo_parts

namespace {
bool nintendo(ConsoleSystem s) { return familyOf(s) == Family::Nintendo; }
bool pcEngine(ConsoleSystem s) { return familyOf(s) == Family::PcEngine; }
bool wonderSwan(ConsoleSystem s) { return familyOf(s) == Family::WonderSwan; }
// A Neo Geo Pocket game's box is a small cardboard one, as a WonderSwan game's.
bool smallBox(ConsoleSystem s) { return wonderSwan(s) || isNeoGeoPocket(s); }
// An Atari 2600, 5200 or 7800 game's box: a cardboard one standing up, 14 x 19 x 3.8 cm.
constexpr float kVcsBoxW = 14.0f / 13.5f, kVcsBoxH = 19.0f / 13.5f, kVcsBoxD = 3.8f / 13.5f;
// The consoles whose games come in a box like that: Atari's, the ColecoVision and the Vectrex.
bool vcsBox(ConsoleSystem s) {
    return familyOf(s) == Family::Atari || familyOf(s) == Family::Coleco || familyOf(s) == Family::Vectrex;
}
// A Virtual Boy game's box: a little wider than tall, 16.2 x 14 x 3.8 cm (its front, as
// ScreenScraper's whole sleeves have it, 1.16 times as wide as tall).
bool vbBox(ConsoleSystem s) { return familyOf(s) == Family::VirtualBoy; }
constexpr float kVbBoxW = 16.2f / 13.5f, kVbBoxH = 14.0f / 13.5f, kVbBoxD = 2.0f / 13.5f;
// The Game Boy family's boxes (Game Boy, Color and Advance): about as wide as tall, 1.8 cm deep.
constexpr float kGbBoxH = 12.7f / 13.5f;

// How a whole sleeve is laid out, side by side as The Cover Project's are: its front's (and
// its back's) width and its spine's, over its height. Measured on their scans: the Game
// Boy family's and the Virtual Boy's spine is a seventh of the height (the Virtual Boy's
// fronts 1.12 times as wide), the NES's a fifth.
struct SleeveShape {
    float front, spine;
};
// From the sleeve's own width over height: the spine is what two fronts of the system's
// box leave of it, when that is about as thick as the system's boxes are; a region's box
// with another front (a Japanese Game Boy one, 0.85 times as wide as tall) has the
// system's spine and a front as wide as is left.
SleeveShape sleeveShape(ConsoleSystem s, float aspect) {
    SleeveShape d{1.0f, 0.14f};
    // An NES one: its scans have faces of 0.68 of the height and a spine of 0.235 (real seams,
    // found when the library loads them, see sleeve_seams.h); the boxes' side is a little
    // narrower than that, 0.2.
    if (s == ConsoleSystem::Nes) d = {0.70f, 0.20f};
    else if (s == ConsoleSystem::Snes) d = {18.0f / 12.7f, 3.8f / 12.7f};
    else if (familyOf(s) == Family::VirtualBoy) d = {1.12f, 0.14f};
    // A Japanese Game Boy sleeve (1.9 times as wide as tall): fronts 0.857 times as wide as
    // tall and a spine of 0.183 (seams measured on its scans).
    if (d.front == 1.0f && aspect < 2.0f && aspect > 1.7f) d.spine = 0.183f;
    const float left = aspect - 2 * d.front;
    if (left >= d.spine * 0.7f && left <= d.spine * 1.45f) d.spine = left;
    d.front = std::max(0.3f, (aspect - d.spine) / 2);
    return d;
}
// A game on a disc: the Mega CD's and the PC Engine CD's.
bool cdDisc(ConsoleSystem s) { return s == ConsoleSystem::MegaCD || s == ConsoleSystem::PcEngineCd; }
// A WonderSwan game's box: a cardboard one standing up, 10.2 x 13.3 x 2.3 cm.
constexpr float kWsBoxW = 10.2f / 13.5f, kWsBoxH = 13.3f / 13.5f, kWsBoxD = 2.3f / 13.5f;
}  // namespace

void BoxShelf::loadConsoleModels(const std::vector<std::string>& folders) {
    {
        using namespace sega_parts;
        for (const CartridgeFile& f : kCartridgeFiles) {
            for (const std::string& folder : folders) {
                GltfModel model;
                std::string error;
                if (!loadGltf(folder + f.file, model, &error)) continue;
                setCartridgeModel(f.system, model, f.turnX, f.turnZ, f.label, f.picture, f.labelTurn, f.pictureAspect, f.pictureMiddle, f.turnY);
                break;
            }
        }
        // The room's television, stood on its foot and scaled to its real width.
        for (const std::string& folder : folders) {
            GltfModel model;
            std::string error;
            if (!loadGltf(folder + "television.glb", model, &error)) continue;
            Custom& c = custom_[kRoomCustom];
            upload(c, model);
            const float cx = (model.min[0] + model.max[0]) / 2, cz = (model.min[2] + model.max[2]) / 2;
            const float k = model.max[0] > model.min[0] ? kTelevisionWidth / (model.max[0] - model.min[0]) : 1;
            c.fit = scale(k, k, k) * translate(-cx, -model.min[1], -cz);
            break;
        }
        for (const ModelFile& m : kModelFiles) {
            for (const std::string& folder : folders) {
                GltfModel model;
                std::string error;
                if (!loadGltf(folder + m.file, model, &error)) continue;
                if (m.box) {
                    std::copy(m.box, m.box + 3, model.min);
                    std::copy(m.box + 3, m.box + 6, model.max);
                }
                setConsoleModel(m.model, model, m.width, m.turn, m.slot, m.led, m.ledTilt);
                break;
            }
        }
    }
    {
        using namespace nintendo_parts;
        for (const CartridgeFile& f : kCartridgeFiles) {
            for (const std::string& folder : folders) {
                GltfModel model;
                std::string error;
                if (!loadGltf(folder + f.file, model, &error)) continue;
                setCartridgeModel(f.system, model, f.turnX, f.turnZ, f.label, f.picture, f.labelTurn, f.pictureAspect, f.pictureMiddle, f.turnY,
                                  f.labelImage, f.headerImage);
                break;
            }
        }
        for (const ModelFile& m : kModelFiles) {
            for (const std::string& folder : folders) {
                GltfModel model;
                std::string error;
                if (!loadGltf(folder + m.file, model, &error)) continue;
                if (m.box) {
                    std::copy(m.box, m.box + 3, model.min);
                    std::copy(m.box + 3, m.box + 6, model.max);
                }
                const Led l = ledOf(m.model);
                const float none[3] = {0, 0, 0};
                setConsoleModel(m.model, model, m.width, m.turn, none, l.at, l.tilt);
                break;
            }
        }
    }
}

BoxShelf::Size BoxShelf::boxSize(const Item& item) {
    if (nintendo(item.system)) {
        using namespace nintendo_parts;
        Size s;
        switch (item.system) {
            case ConsoleSystem::Nes: s = {12.7f / 13.5f, 18.2f / 13.5f, 3.8f / 13.5f}; break;
            case ConsoleSystem::Snes: s = {18.0f / 13.5f, 12.7f / 13.5f, 3.8f / 13.5f}; break;
            default: s = {kGbBoxH, kGbBoxH, 0.14f * kGbBoxH}; break;  // about square, 1.8 cm deep
        }
        const bool known = item.texture && item.width > 0 && item.height > 0;
        // The Game Boy family's, as wide and as thick as the cover says: a whole sleeve has
        // its front and its spine in it, a front alone its shape.
        if (known && (item.system == ConsoleSystem::GameBoy || item.system == ConsoleSystem::GameBoyColor ||
                      item.system == ConsoleSystem::GameBoyAdvance)) {
            const float aspect = static_cast<float>(item.width) / static_cast<float>(item.height);
            if (coverFront(item.width, item.height, item.system) > 0) {
                const SleeveShape sh = sleeveShape(item.system, aspect);
                s.w = std::clamp(sh.front, 0.7f, 1.3f) * kGbBoxH;
                s.d = sh.spine * kGbBoxH;
            } else {
                s.w = std::clamp(aspect, 0.7f, 1.3f) * kGbBoxH;
            }
        }
        // A whole sleeve scanned on its side says the box is 2.8 cm deep.
        if (item.system == ConsoleSystem::Snes && item.texture && item.width > 0 && item.height > 0 &&
            coverFrontRect(item.width, item.height, item.system)[2] < 0.5f)
            s.d = 2.8f / 13.5f;
        // A Super Nintendo cover taller than wide (a Super Famicom one) gets a box standing
        // up, as tall as the other is wide and as narrow as its front.
        if (item.system == ConsoleSystem::Snes && item.texture && item.width > 0 && item.height > 0) {
            const std::array<float, 4> r = coverFrontRect(item.width, item.height, item.system);
            const float aspect = static_cast<float>(item.width) * (r[2] - r[0]) / (static_cast<float>(item.height) * (r[3] - r[1]));
            if (aspect < 0.9f) s = {std::max(0.45f, aspect) * 18.0f / 13.5f, 18.0f / 13.5f, 3.8f / 13.5f};
        }
        // An NES cover whose front is wider than the American box's (a European one) gets a
        // box as wide, so as not to squash it.
        if (item.system == ConsoleSystem::Nes && item.texture && item.width > 0 && item.height > 0) {
            const std::array<float, 4> r = coverFrontRect(item.width, item.height, item.system);
            const float aspect = static_cast<float>(item.width) * (r[2] - r[0]) / (static_cast<float>(item.height) * (r[3] - r[1]));
            if (aspect > 12.7f / 18.2f) s.w = std::min(aspect, 0.85f) * 18.2f / 13.5f;
            // As deep as the sleeve's spine says.
            if (coverFront(item.width, item.height, item.system) > 0)
                s.d = sleeveShape(item.system, static_cast<float>(item.width) / static_cast<float>(item.height)).spine * s.h;
        }
        return s;
    }
    using namespace sega_parts;
    Size s;
    // A HuCard's case is a jewel case 1.4 cm thick (14.2 x 12.5 cm), unless its cover is
    // a tall one (a TurboGrafx-16 one's), which gets the tall box.
    const bool hucard = pcEngine(item.system) && item.system != ConsoleSystem::PcEngineCd;
    if (hucard) {
        const float aspect = item.texture && item.width > 0 && item.height > 0
                                 ? (static_cast<float>(item.width) * (1 - coverFront(item.width, item.height, item.system))) /
                                       static_cast<float>(item.height)
                                 : 14.2f / 12.5f;
        if (aspect < 0.85f) return s;
        s.h = 12.5f / 13.5f;
        s.w = std::clamp(aspect * s.h, 0.8f, 1.25f);
        s.d = 1.4f / 13.5f;
        return s;
    }
    if (smallBox(item.system)) return {kWsBoxW, kWsBoxH, kWsBoxD};
    if (vcsBox(item.system)) return {kVcsBoxW, kVcsBoxH, kVcsBoxD};
    if (vbBox(item.system)) {
        // As wide as its cover's front says (a front alone, or the front of a whole sleeve).
        if (!item.texture || item.width <= 0 || item.height <= 0) return {kVbBoxW, kVbBoxH, kVbBoxD};
        const float f = coverFront(item.width, item.height, item.system);
        const float aspect = static_cast<float>(item.width) * (1 - f) / static_cast<float>(item.height);
        // And as deep as its spine, when it is a whole sleeve.
        const float depth =
            f > 0 ? sleeveShape(item.system, static_cast<float>(item.width) / static_cast<float>(item.height)).spine * kVbBoxH : kVbBoxD;
        return {std::clamp(aspect, 0.7f, 1.5f) * kVbBoxH, kVbBoxH, std::clamp(depth, 0.05f, 0.3f)};
    }
    if (!cdDisc(item.system) || !item.texture || item.width <= 0 || item.height <= 0) return s;
    // The front's shape, from the cover (half of a whole sleeve, less the spine).
    const float w = static_cast<float>(item.width), h = static_cast<float>(item.height);
    const float f = coverFront(item.width, item.height, item.system);
    const float aspect = (f > 0 ? w * (1 - f) : w) / h;
    if (aspect < 0.85f) return s;  // the tall box, as a Mega Drive's
    // A jewel case: 14.2 x 12.5 x 1 cm.
    s.h = 12.5f / 13.5f;
    s.w = std::clamp(aspect * s.h, 0.8f, 1.25f);
    s.d = 0.075f;
    return s;
}

bool BoxShelf::lyingOnShelf(const Item& item) {
    if (item.system != ConsoleSystem::Snes || !item.texture || item.width <= 0 || item.height <= 0) return false;
    const Sleeve cover = sleeve(item.width, item.height, item.system);
    return cover.top[2] > cover.top[0] && cover.top[3] > cover.top[1] && nintendo_parts::opensAtSide(item.system, boxSize(item).w, boxSize(item).h);
}

BoxShelf::Size BoxShelf::shelfFootprint(const Item& item, const Size& s) {
    return lyingOnShelf(item) ? Size{s.h, s.w, s.d} : s;
}

BoxShelf::Mat4 BoxShelf::heldBox() const {
    if (nintendo(system_)) {
        using namespace nintendo_parts;
        // Out of the shelf towards the viewer, then over to the front, turning to show its
        // cover; aside to the left once its cartridge is out.
        const Vec3 s = shelfSpot(selected_);
        const float t1 = smooth(take_ / 0.4f), t2 = smooth((take_ - 0.3f) / 0.7f);
        // An NES one, too tall to slide its holder out upwards in view, is first tipped onto
        // its side, its top end to the right.
        const float aside = system_ == ConsoleSystem::Nes ? 0.55f : 0.35f;
        const Vec3 out{s.x, s.y, kShelfZ + 1.1f}, front{stageX_ - aside * smooth(open_), 0.1f, 0};
        const Vec3 a{lerp(s.x, out.x, t1), lerp(s.y, out.y, t1), lerp(s.z, out.z, t1)};
        const Vec3 p{lerp(a.x, front.x, t2), lerp(a.y, front.y, t2), lerp(a.z, front.z, t2)};
        return translate(p.x, p.y, p.z) * rotateY(90 * (1 - t2)) * rotation(boxTurn_) * rotateZ(-90 * tipped(system_, open_));
    }
    using namespace sega_parts;
    // Out of the shelf towards the viewer, then over to the front, turning to show its
    // cover; aside to the left once its cartridge is out.
    const Vec3 s = shelfSpot(selected_);
    const float t1 = smooth(take_ / 0.4f), t2 = smooth((take_ - 0.3f) / 0.7f);
    const Vec3 out{s.x, s.y, kShelfZ + 1.1f}, front{stageX_ - 0.35f * smooth(open_), 0.1f, 0};
    const Vec3 a{lerp(s.x, out.x, t1), lerp(s.y, out.y, t1), lerp(s.z, out.z, t1)};
    const Vec3 p{lerp(a.x, front.x, t2), lerp(a.y, front.y, t2), lerp(a.z, front.z, t2)};
    return translate(p.x, p.y, p.z) * rotateY(90 * (1 - t2)) * rotation(boxTurn_);
}

BoxShelf::Mat4 BoxShelf::heldCartridge() const {
    if (nintendo(system_)) {
        using namespace nintendo_parts;
        // Pulled out of its holder through the open end, then up in front of the box, facing
        // the viewer.
        const Mat4 in = cartridgeInBox(heldBox(), system_, held_);
        const float s = smooth((open_ - 0.65f) / 0.35f);
        if (s <= 0) return in;
        const Vec3 out{stageX_ + 0.45f, 0.1f, 1.3f};
        const Vec3 p{lerp(in[12], out.x, s), lerp(in[13], out.y, s) + std::sin(s * kPi) * 0.25f, lerp(in[14], out.z, s)};
        // From lying as the box does to the way it is turned.
        const Quat from = boxTurn_ * quatZ(-90 * tipped(system_, open_));
        return translate(p.x, p.y, p.z) * rotation(towards(from, cartTurn_, s));
    }
    using namespace sega_parts;
    // Lifted out of the box and up in front of it, facing the viewer.
    const Mat4 in = cartridgeInBox(heldBox(), system_, held_);
    const float s = smooth((open_ - 0.35f) / 0.65f);
    if (s <= 0) return in;
    const Vec3 out{stageX_ + 0.45f, 0.1f, 1.3f};
    const Vec3 p{lerp(in[12], out.x, s), lerp(in[13], out.y, s) + std::sin(s * kPi) * 0.25f, lerp(in[14], out.z, s)};
    return translate(p.x, p.y, p.z) * rotation(towards(kNoTurn, cartTurn_, s));
}

BoxShelf::Mat4 BoxShelf::cartridgeInBox(const Mat4& box, ConsoleSystem s, const Size& size) const {
    if (nintendo(s)) {
        using namespace nintendo_parts;
        // It stands in the holder in front of the manual, its label to the front, its contacts
        // down and its top a little below the open end; the holder slides out with it, then it
        // is pulled out the rest of the way.
        const CartridgeShape c = cartridgeShape(s);
        const bool side = opensAtSide(s, size.w, size.h);
        const float length = side ? size.w : size.h, along = side ? c.w : c.h;
        const float tray = trayOut(open_) * length * 0.4f, pull = smooth((open_ - 0.5f) / 0.2f) * along * 0.75f;
        const float at = length / 2 - kCard - 0.03f - along / 2 + tray + pull;  // its middle along the way out
        const float z = -size.d / 2 + kCard + 0.012f + kCard + c.d / 2;
        return box * (side ? translate(at, 0, z) : translate(0, at, z));
    }
    using namespace sega_parts;
    // The disc on its hub in the upper half (in the middle of a jewel case); a cartridge
    // lies in the lower half, its label to the front and its contacts down, as in the console.
    if (cdDisc(s)) return box * translate(0, size.h > 1.2f ? 0.16f : 0.0f, -size.d / 2 + kWall + 0.02f);
    const CartridgeShape c = cartridgeShape(s);
    // A HuCard in the middle of its holder (in the upper half of a tall box).
    if (pcEngine(s)) return box * translate(0, size.h > 1.2f ? 0.16f : 0.0f, -size.d / 2 + kWall + 0.006f + c.d / 2);
    return box * translate(0, -size.h / 2 + kWall + 0.1f + c.h / 2, -size.d / 2 + kWall + 0.006f + c.d / 2);
}

float BoxShelf::coverFront(int width, int height, ConsoleSystem system) {
    if (nintendo(system)) {
        using namespace nintendo_parts;
        if (width <= 0 || height <= 0) return 0;
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        // A whole sleeve is the back, the spine and the front side by side, so it is told by
        // being well wider than a front.
        const float aspect = frontAspect(system);
        // The front is half of what the spine leaves, the spine being as wide as the box is
        // deep: told by that and not by the front's shape, which differs between regions'
        // boxes (a wider NES front would otherwise leave a strip of itself in the spine).
        if (w >= h * aspect * 1.6f) return std::clamp(1 - sleeveShape(system, w / h).front * h / w, 0.0f, 0.9f);
        // A Super Famicom one (ScreenScraper's): its fronts stand up, 0.55 times as wide as
        // tall, so a whole sleeve is about 1.26 times as wide as tall.
        if (system == ConsoleSystem::Snes && w >= h * 1.2f && w < h * 1.35f) return std::clamp(1 - 0.551f * h / w, 0.0f, 0.9f);
        return 0;
    }
    using namespace sega_parts;
    if (width <= 0 || height <= 0) return 0;
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    if (system == ConsoleSystem::MegaCD || pcEngine(system)) {
        // A jewel case's front is about as wide as tall, so a sleeve is told by being well
        // wider; its front is half of it but for the spine (about an eighth of its height).
        if (w < h * 1.35f) return 0;
        return std::clamp(1 - (w - 0.12f * h) / 2 / w, 0.0f, 0.9f);
    }
    if (vbBox(system)) {
        // A whole sleeve (ScreenScraper's, 2.38 times as wide as tall): back, a thin spine
        // (about a fifteenth of its height) and the front, which is half of the rest.
        if (w < h * 1.8f) return 0;
        return std::clamp(1 - sleeveShape(system, w / h).front * h / w, 0.0f, 0.9f);
    }
    if (width < height * 6 / 5) return 0;
    if (smallBox(system)) return std::clamp(1 - kWsBoxW / kWsBoxH * h / w, 0.0f, 0.9f);
    if (vcsBox(system))
        return std::clamp(1 - kVcsBoxW / kVcsBoxH * h / w, 0.0f, 0.9f);
    return std::clamp(1 - kBoxW / kBoxH * h / w, 0.0f, 0.9f);
}

bool BoxShelf::spineFromEdge(ConsoleSystem system) { return nintendo(system); }

bool BoxShelf::coverTurned(int width, int height, ConsoleSystem system) {
    if (system != ConsoleSystem::Snes || width <= 0 || height <= 0) return false;
    // (Not a front alone, lying down as it is, 1.42; nor a Super Famicom sleeve, 1.26, its
    // faces standing up as they should; nor one of The Cover Project's, side by side as it
    // is and well over twice as wide: see coverFront.)
    const float a = static_cast<float>(width) / static_cast<float>(height);
    return a >= 1.5f && a < 1.75f;
}

std::array<float, 4> BoxShelf::coverFrontRect(int width, int height, ConsoleSystem system) {
    if (system == ConsoleSystem::Snes && width > 0 && height > 0 && coverTurned(height, width, system)) {
        // Turned back: back, spine and front from the top down, each as wide as the image.
        // The spine is 2.8 cm of the 18 the box is wide (seams measured on the scans: the
        // back's text ends at 0.451 of the height and the front's band starts at 0.547); the
        // front is half of what is left.
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        const float front = (h - w * 2.8f / 18.0f) / 2;
        // The front is the half of it that is the other way up (its tops to the right where
        // the back's are to the left), so its rectangle is read from the bottom right corner
        // (u0 > u1), which turns it half a turn.
        return {1, 1, 0, 1 - std::clamp(front / h, 0.2f, 0.9f)};
    }
    return {coverFront(width, height, system), 0, 1, 1};
}

BoxShelf::Vec3 BoxShelf::boxColour(ConsoleSystem s) {
    if (nintendo(s)) {
        using namespace nintendo_parts;
        switch (s) {
            case ConsoleSystem::GameBoyColor: return {0.85f, 0.83f, 0.78f};
            case ConsoleSystem::Nes: return {0.07f, 0.07f, 0.08f};
            case ConsoleSystem::Snes: return {0.09f, 0.09f, 0.1f};
            default: return {0.82f, 0.8f, 0.75f};
        }
    }
    using namespace sega_parts;
    return {0.045f, 0.045f, 0.055f};
}

float BoxShelf::boxOpening() const {
    if (nintendo(system_)) {
        using namespace nintendo_parts;
        return open_;
    }
    using namespace sega_parts;
    return smooth(open_ / 0.6f);
}

BoxShelf::Mat4 BoxShelf::addBox(const std::vector<Item>& items, int index, const Mat4& place, float lid, bool withManual) {
    if (nintendo(items[static_cast<size_t>(index)].system)) {
        using namespace nintendo_parts;
        const float open = lid;
        // A box of thin card, closed by a tuck flap at one end: the top of an NES or Game Boy
        // one, the right end of a Super Nintendo one lying down. Open, the flap swings back,
        // and the card holder inside, with the manual behind the cartridge, slides out a way.
        const Item& item = items[static_cast<size_t>(index)];
        const Size S = boxSize(item);
        const float bw = S.w, bh = S.h, bd = S.d;  // this box's own
        auto add = [&](const Mat4& m, Vec3 colour, float shine, int texFaces = 0) {
            Part p;
            p.model = place * m;
            p.colour = colour;
            p.shine = shine;
            p.texture = item.texture;
            p.texFaces = item.texture ? texFaces : 0;
            p.box = index;
            parts_.push_back(p);
        };
        const Vec3 card = boxColour(item.system);
        const float cardShine = 0.25f;
        // With a whole sleeve its back and spine are printed on the box (one scanned stacked
        // has a back but no spine to show); else the spine takes the colours of the front's
        // edge next to it, stretched, and not a strip of the picture.
        const Sleeve cover = sleeve(item.width, item.height, item.system);
        const bool wrap = cover.spine[2] > cover.spine[0];
        const bool hasBack = cover.back[2] > cover.back[0] && cover.back[3] > cover.back[1];
        const bool hasTop = cover.top[2] > cover.top[0] && cover.top[3] > cover.top[1];
        // What a cover with only its front leaves bare is painted in its colours: the back
        // with the front's (a little darker), the sides with those along its edge.
        // (darker than the front, so that the sides and the back are told apart from it)
        const Vec3 backColour = item.tinted ? Vec3{item.tint[0] * 0.6f, item.tint[1] * 0.6f, item.tint[2] * 0.6f} : card;
        const Vec3 sideColour = item.tinted ? Vec3{item.edge[0] * 0.7f, item.edge[1] * 0.7f, item.edge[2] * 0.7f} : card;
        const bool side = opensAtSide(item.system, S.w, S.h);
        // The front, the back and the spine (left), then the other sides but the open end.
        add(translate(0, 0, bd / 2 - kCard / 2) * scale(bw, bh, kCard), item.texture ? Vec3{1, 1, 1} : card, cardShine, 1 << 4);
        parts_.back().texRect = cover.front;
        add(translate(0, 0, -bd / 2 + kCard / 2) * scale(bw, bh, kCard), hasBack ? Vec3{1, 1, 1} : backColour, cardShine, hasBack ? 1 << 5 : 0);
        parts_.back().texRect = cover.back;
        add(translate(-bw / 2 + kCard / 2, 0, 0) * scale(kCard, bh, bd - 2 * kCard), wrap ? Vec3{1, 1, 1} : sideColour, cardShine, wrap ? 1 << 1 : 0);
        parts_.back().texRect = cover.spine;
        if (!side) add(translate(bw / 2 - kCard / 2, 0, 0) * scale(kCard, bh, bd - 2 * kCard), sideColour, cardShine);
        if (side) add(translate(0, bh / 2 - kCard / 2, 0) * scale(bw - 2 * kCard, kCard, bd - 2 * kCard), sideColour, cardShine);
        // A Super Nintendo box's spine runs along its bottom edge, where both the front and
        // the back of the sleeve meet it: read from the far corner, its letters' tops
        // towards the back.
        add(translate(0, -bh / 2 + kCard / 2, 0) * scale(bw - 2 * kCard, kCard, bd - 2 * kCard), side && hasTop ? Vec3{1, 1, 1} : sideColour,
            cardShine, side && hasTop ? 1 << 3 : 0);
        if (side && hasTop) parts_.back().texRect = {cover.top[2], cover.top[3], cover.top[0], cover.top[1]};
        // The open end, seen with the way out as +y: across it ew, along the way out length.
        const float ew = side ? bh : bw, length = side ? bw : bh;
        const Mat4 end = side ? translate(bw / 2, 0, 0) * rotateZ(-90) : translate(0, bh / 2, 0);
        // The flap, on its fold at the back, and the tongue at its end tucked down inside the
        // front; opening, the flap swings up and back and the tongue straightens.
        const float f = smooth((open - 0.12f) / 0.2f);
        const Mat4 flap = end * translate(0, -kCard / 2, -bd / 2 + kCard / 2) * rotateX(-kFlapOpen * f);
        add(flap * translate(0, 0, bd / 2 - kCard / 2) * scale(ew, kCard, bd - kCard), card, cardShine);
        const float tongue = std::min(0.12f, length * 0.12f);
        add(flap * translate(0, 0, bd - 2 * kCard) * rotateX(lerp(90.0f, 20.0f, f)) * translate(0, 0, tongue / 2) *
                scale(ew - 4 * kCard, kCard, tongue),
            card, cardShine);
        // The holder: a board at the back with a rail down each side and a ledge across the
        // bottom, sliding out along the way out.
        const float out = trayOut(open_) * length * 0.4f;
        const Vec3 holderColour = item.system == ConsoleSystem::Nes ? Vec3{0.1f, 0.1f, 0.11f} : Vec3{0.9f, 0.89f, 0.86f};
        const float hw = ew - 2 * kCard - 0.004f, hl = length - 2 * kCard - 0.004f;
        const float boardZ = -bd / 2 + kCard + 0.012f + kCard / 2;  // the manual lies behind it
        const Mat4 holder = end * translate(0, -kCard - 0.002f - hl / 2 + out, 0);
        const float railZ = (boardZ + bd / 2 - kCard - 0.002f) / 2, railD = bd / 2 - kCard - 0.002f - boardZ;
        if (out > 0.0005f || open > 0.001f) {
            add(holder * translate(0, 0, boardZ) * scale(hw, hl, kCard), holderColour, 0.15f);
            const CartridgeShape c = cartridgeShape(item.system);
            const float across = side ? c.h : c.w, rail = std::max(0.02f, (hw - across) / 2 - 0.004f);
            add(holder * translate(-hw / 2 + rail / 2, 0, railZ) * scale(rail, hl, railD), holderColour, 0.15f);
            add(holder * translate(hw / 2 - rail / 2, 0, railZ) * scale(rail, hl, railD), holderColour, 0.15f);
            add(holder * translate(0, -hl / 2 + 0.015f, railZ) * scale(hw, 0.03f, railD), holderColour, 0.15f);
        }
        // The manual behind the board, its cover to the front. As the box opens it slides out
        // sideways past the spine, so that more than half of it shows beside the box.
        const float mz = -bd / 2 + kCard + 0.006f;
        const float mw = bw * 0.86f, mh = bh * 0.88f;
        const float slide = smooth((open - 0.35f) / 0.4f);
        // An NES box is tipped onto its side as it opens, so the world's left is its bottom edge.
        const bool tip = item.system == ConsoleSystem::Nes;
        const float mx = tip ? lerp(0.0f, -(bw - mw) / 2, slide) : lerp(0.0f, -bw / 2 - 0.05f * mw, slide);
        const float my = tip ? lerp(0.0f, -bh / 2 - 0.05f * mh, slide) : lerp(0.0f, -(bh - mh) / 2, slide);
        const Mat4 manual = translate(mx, my, mz) * rotateY(180);
        if (withManual && open > 0.001f) {
            add(manual * scale(bw * 0.86f, bh * 0.88f, 0.006f), {0.86f, 0.84f, 0.78f}, 0.1f, 1 << 5);
            parts_.back().texRect = cover.front;
            if (item.manual && index == selected_) {
                parts_.back().manual = true;
                if (!pages_.empty() && pages_[0].texture) {
                    parts_.back().texture = pages_[0].texture;
                    parts_.back().texFaces = 1 << 5;
                    parts_.back().texRect = {0, 0, 1, 1};
                    parts_.back().colour = {1, 1, 1};
                }
            }
        }
        return place * manual;
    }
    using namespace sega_parts;
    const Item& item = items[static_cast<size_t>(index)];
    const Size S = boxSize(item);
    const float bw = S.w, bh = S.h, bd = S.d;  // this box's own
    auto add = [&](const Mat4& m, Vec3 colour, float shine, int texFaces = 0) {
        Part p;
        p.model = place * m;
        p.colour = colour;
        p.shine = shine;
        p.texture = item.texture;
        p.texFaces = item.texture ? texFaces : 0;
        p.box = index;
        parts_.push_back(p);
    };
    const Vec3 plastic{0.045f, 0.045f, 0.055f};
    const float inner = bd - kWall;
    // With a whole sleeve its back and spine go round the tray.
    const Sleeve cover = sleeve(item.width, item.height, item.system);
    const bool wrap = cover.spine[2] > cover.spine[0];
    // The tray: its back and four walls, open at the front.
    add(translate(0, 0, -bd / 2 + kWall / 2) * scale(bw, bh, kWall), plastic, 0.6f, wrap ? 1 << 5 : 0);
    parts_.back().texRect = cover.back;
    add(translate(-bw / 2 + kWall / 2, 0, -kWall / 2) * scale(kWall, bh, inner), plastic, 0.6f, wrap ? 1 << 1 : 0);
    parts_.back().texRect = cover.spine;
    add(translate(bw / 2 - kWall / 2, 0, -kWall / 2) * scale(kWall, bh, inner), plastic, 0.6f);
    add(translate(0, bh / 2 - kWall / 2, -kWall / 2) * scale(bw - 2 * kWall, kWall, inner), plastic, 0.6f);
    add(translate(0, -bh / 2 + kWall / 2, -kWall / 2) * scale(bw - 2 * kWall, kWall, inner), plastic, 0.6f);
    // Without a cover the lid takes the console's colour.
    Vec3 lidColour{0.16f, 0.17f, 0.2f};
    switch (item.system) {
        case ConsoleSystem::Mega32X: lidColour = {0.45f, 0.1f, 0.08f}; break;
        case ConsoleSystem::MasterSystem: lidColour = {0.85f, 0.85f, 0.85f}; break;
        case ConsoleSystem::GameGear: lidColour = {0.25f, 0.12f, 0.35f}; break;
        case ConsoleSystem::MegaCD: lidColour = {0.1f, 0.2f, 0.4f}; break;
        case ConsoleSystem::PcEngine: lidColour = {0.82f, 0.82f, 0.8f}; break;
        case ConsoleSystem::PcEngineCd: lidColour = {0.12f, 0.12f, 0.13f}; break;
        case ConsoleSystem::WonderSwan: lidColour = {0.85f, 0.85f, 0.83f}; break;
        case ConsoleSystem::WonderSwanColor: lidColour = {0.3f, 0.42f, 0.62f}; break;
        case ConsoleSystem::Atari2600: lidColour = {0.36f, 0.2f, 0.09f}; break;
        case ConsoleSystem::Atari7800: lidColour = {0.55f, 0.56f, 0.58f}; break;
        case ConsoleSystem::Atari5200: lidColour = {0.08f, 0.08f, 0.09f}; break;
        case ConsoleSystem::Lynx: lidColour = {0.1f, 0.1f, 0.11f}; break;
        case ConsoleSystem::NeoGeo: lidColour = {0.09f, 0.09f, 0.1f}; break;
        case ConsoleSystem::NeoGeoPocket: lidColour = {0.16f, 0.16f, 0.18f}; break;
        case ConsoleSystem::NeoGeoPocketColor: lidColour = {0.62f, 0.63f, 0.66f}; break;
        case ConsoleSystem::ColecoVision: lidColour = {0.08f, 0.08f, 0.09f}; break;
        case ConsoleSystem::Msx:
        case ConsoleSystem::Msx2: lidColour = {0.1f, 0.1f, 0.11f}; break;
        case ConsoleSystem::VirtualBoy: lidColour = {0.5f, 0.04f, 0.05f}; break;
        case ConsoleSystem::Vectrex: lidColour = {0.06f, 0.06f, 0.07f}; break;
        default: break;
    }
    const Mat4 hinge = translate(-bw / 2, 0, bd / 2 - kWall / 2) * rotateY(-lid * kLidOpen);
    add(hinge * translate(bw / 2, 0, 0) * scale(bw, bh, kWall), item.texture ? plastic : lidColour, 0.7f, 1 << 4);
    parts_.back().texRect = cover.front;
    const Mat4 manual = hinge * translate(bw / 2, 0, -kWall / 2 - 0.004f);
    if (lid <= 0.001f) return place * manual;
    // Inside: the manual on the lid (its own cover once it is drawn), the holder and the game.
    if (withManual) {
        add(manual * scale(bw * 0.86f, bh * 0.88f, 0.006f), {0.86f, 0.84f, 0.78f}, 0.1f, 1 << 5);
        parts_.back().texRect = cover.front;
        if (item.manual && index == selected_) {
            parts_.back().manual = true;
            if (!pages_.empty() && pages_[0].texture) {
                parts_.back().texture = pages_[0].texture;
                parts_.back().texFaces = 1 << 5;
                parts_.back().texRect = {0, 0, 1, 1};
                parts_.back().colour = {1, 1, 1};
            }
        }
    }
    add(translate(0, 0, -bd / 2 + kWall + 0.003f) * scale(bw - 2 * kWall, bh - 2 * kWall, 0.006f),
        {0.11f, 0.11f, 0.13f}, 0.3f);
    return place * manual;
}

BoxShelf::Mat4 BoxShelf::addConsole(const Item& item, float light, float rise, float tray) {
    if (nintendo(item.system)) {
        using namespace nintendo_parts;
        using L = plumnin::ConsoleLayout;
        const ConsoleSystem s = item.system;
        const ConsoleModel m = consoleModelOf(s);
        const Mat4 base = translate(stageX_, kFloorY + rise, kConsoleZ);
        // The console's own model when it was given one, else the built-in.
        const Custom& own = custom_[static_cast<int>(m)];
        Part p;
        p.colour = {1, 1, 1};
        p.shine = 0.45f;
        if (own.vao) {
            p.model = base * own.fit;
            p.custom = static_cast<int>(m);
        } else {
            p.model = base;
            p.mesh = static_cast<int>(m);
        }
        parts_.push_back(p);
        // The power light: dark red on the built-in model, lit once the game is in.
        const Led l = ledOf(m);
        if (light > 0 || !own.vao) {
            Part led;
            led.model = base * translate(l.at[0], l.at[1], l.at[2]) * rotateX(l.tilt - 90) * scale(0.03f, 0.03f, 0.004f);
            led.colour = light > 0 ? Vec3{1.0f, 0.12f, 0.08f} : Vec3{0.22f, 0.03f, 0.03f};
            led.glow = light > 0 ? 1.6f : 0.0f;
            led.shine = 0.6f;
            led.cylinder = true;
            parts_.push_back(led);
        }
        const CartridgeShape c = cartridgeShape(s);
        switch (s) {
            case ConsoleSystem::Nes:
                // Lying on its back in the door, pushed down: its label up, its top end out.
                return translate(L::kNesDoor[0], kFloorY + L::kNesDoor[1] - L::kNesDown, kConsoleZ + L::kNesDoor[2] - L::kNesIn) *
                       rotateY(180) * rotateX(-90);
            case ConsoleSystem::Snes:
                return translate(L::kSnesSlot[0], kFloorY + L::kSnesSlot[1] + c.h / 2 - c.insert, kConsoleZ + L::kSnesSlot[2]);
            default: {
                // A Game Boy's (and an Advance's) screen shows the game's cover once it is on.
                const bool advance = s == ConsoleSystem::GameBoyAdvance;
                const bool color = s == ConsoleSystem::GameBoyColor || advance;
                const float* sc = advance ? L::kGbaScreen : color ? L::kGbcScreen : L::kGbScreen;
                const float* slot = advance ? L::kGbaSlot : color ? L::kGbcSlot : L::kGbSlot;
                const float frontZ = advance ? L::kGbaFrontZ : color ? L::kGbcFrontZ : L::kGbFrontZ;
                Part screen;
                screen.model = base * translate(sc[0], sc[1], frontZ + 0.002f) * scale(sc[2], sc[3], 0.002f);
                screen.colour = color ? Vec3{0.05f, 0.06f, 0.05f} : Vec3{0.42f, 0.47f, 0.2f};
                screen.shine = 1.0f;
                if (light > 0 && item.texture) {
                    screen.texture = item.texture;
                    screen.texFaces = 1 << 4;
                    screen.texRect = sleeve(item.width, item.height, item.system).front;
                    screen.colour = {1, 1, 1};
                    screen.glow = 0.6f;
                }
                parts_.push_back(screen);
                return translate(slot[0], kFloorY + slot[1] + c.h / 2 - c.insert, kConsoleZ + slot[2]);
            }
        }
    }
    using namespace sega_parts;
    using L = plumsg::ConsoleLayout;
    const ConsoleSystem s = item.system;
    const Mat4 base = translate(stageX_, kFloorY + rise, kConsoleZ);
    // The console's own model when it was given one, else the built-in.
    auto mesh = [&](ConsoleModel m, const Mat4& at) {
        Part p;
        p.colour = {1, 1, 1};
        p.shine = 0.45f;
        const Custom& c = custom_[static_cast<int>(m)];
        if (c.vao) {
            p.model = base * at * c.fit;
            p.custom = static_cast<int>(m);
        } else {
            p.model = base * at;
            p.mesh = static_cast<int>(m);
        }
        parts_.push_back(p);
        // Its own power light, lit (the model shows it off).
        if (c.vao && c.hasLed && light > 0) {
            Part l;
            l.model = base * at * translate(c.led[0], c.led[1], c.led[2]) * rotateX(c.ledTilt - 90) * scale(0.022f, 0.022f, 0.002f);
            l.colour = {1.0f, 0.12f, 0.08f};
            l.glow = 1.6f;
            l.cylinder = true;
            parts_.push_back(l);
        }
    };
    // Where its slot is: the given model's, or the built-in's.
    auto slotOf = [&](ConsoleModel m, float x, float y, float z) {
        const Custom& c = custom_[static_cast<int>(m)];
        return c.vao ? Vec3{c.slot[0], c.slot[1], c.slot[2]} : Vec3{x, y, z};
    };
    // The power light: dark red, lit once the game is in.
    auto led = [&](const float* at, bool front) {
        Part p;
        p.model = base * translate(at[0], at[1], at[2]) * (front ? scale(0.03f, 0.03f, 0.006f) : scale(0.035f, 0.006f, 0.035f));
        p.colour = light > 0 ? Vec3{1.0f, 0.12f, 0.08f} : Vec3{0.22f, 0.03f, 0.03f};
        p.glow = light > 0 ? 1.6f : 0.0f;
        p.shine = 0.6f;
        parts_.push_back(p);
    };
    const CartridgeShape c = cartridgeShape(s);
    switch (s) {
        case ConsoleSystem::PcEngine: {
            // The HuCard lying on its back in the slot at the front, its contacts in, its
            // label up and the end that stays out to the viewer.
            using P = plumpce::ConsoleLayout;
            mesh(ConsoleModel::PcEngine, identity());
            const Vec3 slot = slotOf(ConsoleModel::PcEngine, P::kSlot[0], P::kSlot[1], P::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y, kConsoleZ + slot.z + P::kOut - c.h / 2) * rotateY(180) * rotateX(-90);
        }
        case ConsoleSystem::PcEngineCd:
            // The disc goes on the TurboGrafx-16, lying on its lid.
            mesh(ConsoleModel::PcEngine, identity());
            return translate(kPceDisc[0], kFloorY + kPceDisc[1], kConsoleZ + kPceDisc[2]) * rotateX(-90);
        case ConsoleSystem::WonderSwan:
        case ConsoleSystem::WonderSwanColor: {
            // Standing on its bottom edge, held horizontally; the cartridge goes into the
            // recess at its back from above, its label to the back, and the screen shows the
            // game's cover once it is on.
            using W = plumws::ConsoleLayout;
            const bool color = s == ConsoleSystem::WonderSwanColor;
            mesh(color ? ConsoleModel::WonderSwanColor : ConsoleModel::WonderSwan, identity());
            if (!custom_[static_cast<int>(color ? ConsoleModel::WonderSwanColor : ConsoleModel::WonderSwan)].vao) led(W::kLed, true);
            const float* sc = color ? W::kWscScreen : W::kWsScreen;
            Part screen;
            screen.model = base * translate(sc[0], sc[1], W::kDepth / 2 + 0.003f) * scale(sc[2], sc[3], 0.002f);
            screen.colour = color ? Vec3{0.05f, 0.06f, 0.07f} : Vec3{0.5f, 0.53f, 0.47f};
            screen.shine = 1.0f;
            if (light > 0 && item.texture) {
                screen.texture = item.texture;
                screen.texFaces = 1 << 4;
                screen.texRect = sleeve(item.width, item.height, item.system).front;
                screen.colour = {1, 1, 1};
                screen.glow = 0.6f;
            }
            parts_.push_back(screen);
            return translate(W::kSlot[0], kFloorY + W::kSlot[1] + c.h / 2 - c.insert, kConsoleZ + W::kSlot[2]);
        }
        case ConsoleSystem::NeoGeo: {
            // The cartridge goes into the slot on the raised deck at the back, its label to the front.
            using N = plumneo::ConsoleLayout;
            mesh(ConsoleModel::NeoGeoAes, identity());
            if (!custom_[static_cast<int>(ConsoleModel::NeoGeoAes)].vao) led(N::kLed, true);
            const Vec3 slot = slotOf(ConsoleModel::NeoGeoAes, N::kSlot[0], N::kSlot[1], N::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::NeoGeoPocket:
        case ConsoleSystem::NeoGeoPocketColor: {
            // Standing on its bottom edge like a WonderSwan: the cartridge goes into the
            // recess at its back from above, its label to the back, and the screen shows the
            // game's cover once it is on.
            using G = plumngp::ConsoleLayout;
            const ConsoleModel m = s == ConsoleSystem::NeoGeoPocketColor ? ConsoleModel::NeoGeoPocketColor : ConsoleModel::NeoGeoPocket;
            mesh(m, identity());
            if (!custom_[static_cast<int>(m)].vao) led(G::kLed, true);
            Part screen;
            screen.model = base * translate(G::kScreen[0], G::kScreen[1], G::kDepth / 2 + 0.003f) * scale(G::kScreen[2], G::kScreen[3], 0.002f);
            screen.colour = s == ConsoleSystem::NeoGeoPocketColor ? Vec3{0.05f, 0.06f, 0.07f} : Vec3{0.5f, 0.53f, 0.47f};
            screen.shine = 1.0f;
            if (light > 0 && item.texture) {
                screen.texture = item.texture;
                screen.texFaces = 1 << 4;
                screen.texRect = sleeve(item.width, item.height, item.system).front;
                screen.colour = {1, 1, 1};
                screen.glow = 0.6f;
            }
            parts_.push_back(screen);
            return translate(G::kSlot[0], kFloorY + G::kSlot[1] + c.h / 2 - c.insert, kConsoleZ + G::kSlot[2]);
        }
        case ConsoleSystem::ColecoVision: {
            // The cartridge goes into the slot on the right of its deck, its label to the front.
            using C = plumcv::ConsoleLayout;
            mesh(ConsoleModel::ColecoVision, identity());
            const Vec3 slot = slotOf(ConsoleModel::ColecoVision, C::kSlot[0], C::kSlot[1], C::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Msx:
        case ConsoleSystem::Msx2: {
            // Into the slot behind the keys, its label to the front.
            using M = plummsx::ConsoleLayout;
            const ConsoleModel m = s == ConsoleSystem::Msx2 ? ConsoleModel::Msx2 : ConsoleModel::Msx;
            mesh(m, identity());
            const Vec3 slot = slotOf(m, M::kSlot[0], M::kSlot[1], M::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::VirtualBoy: {
            // On its stand; the cartridge goes into the unit from below at the back, its label
            // to the front, and hangs under it.
            using V = plumvb::ConsoleLayout;
            mesh(ConsoleModel::VirtualBoy, identity());
            const Vec3 slot = slotOf(ConsoleModel::VirtualBoy, V::kSlot[0], V::kSlot[1], V::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Vectrex: {
            // Standing up, its screen in front, which shows the game's cover once it is on; the
            // cartridge goes in from above, its label to the front.
            using V = plumvec::ConsoleLayout;
            mesh(ConsoleModel::Vectrex, identity());
            const bool own = custom_[static_cast<int>(ConsoleModel::Vectrex)].vao != 0;
            {
                // The built-in's screen, or the glass of the given model (measured on it, in
                // this scale): a little in front of the picture it comes with, so that it
                // is dark while the console is empty and shows the cover once it is on.
                Part screen;
                screen.model = own ? base * translate(0.0f, 1.68f, 0.585f) * scale(1.185f, 1.766f, 0.002f)
                                   : base * translate(V::kScreen[0], V::kScreen[1], V::kDepth / 2 + 0.004f) *
                                         scale(V::kScreen[2], V::kScreen[3], 0.002f);
                screen.colour = {0.03f, 0.035f, 0.04f};
                screen.shine = 1.0f;
                if (light > 0 && item.texture) {
                    screen.texture = item.texture;
                    screen.texFaces = 1 << 4;
                    screen.texRect = sleeve(item.width, item.height, item.system).front;
                    screen.colour = {1, 1, 1};
                    screen.glow = 0.6f;
                }
                parts_.push_back(screen);
            }
            if (own) {
                // The model's cartridge goes in from the right side of the raised part at the
                // back, lying on its side: its contacts to the left, its label to the front.
                return translate(0.8926f + c.h / 2 - c.insert, kFloorY + 2.2f, kConsoleZ - 0.45f) * rotateZ(-90);
            }
            const Vec3 slot = slotOf(ConsoleModel::Vectrex, V::kSlot[0], V::kSlot[1], V::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Atari2600: {
            // The cartridge goes into the slot in the middle of its deck, its label to the front.
            using A = plumatari::ConsoleLayout;
            mesh(ConsoleModel::Atari2600, identity());
            const Vec3 slot = slotOf(ConsoleModel::Atari2600, A::kSlot[0], A::kSlot[1], A::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Atari7800: {
            using A = plumatari::ConsoleLayout7800;
            mesh(ConsoleModel::Atari7800, identity());
            const Vec3 slot = slotOf(ConsoleModel::Atari7800, A::kSlot[0], A::kSlot[1], A::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Atari5200: {
            // Into the slot in the middle of its top, its label to the front.
            using A = plumatari::ConsoleLayout5200;
            mesh(ConsoleModel::Atari5200, identity());
            const Vec3 slot = slotOf(ConsoleModel::Atari5200, A::kSlot[0], A::kSlot[1], A::kSlot[2]);
            return translate(slot.x, kFloorY + slot.y + c.h / 2 - c.insert, kConsoleZ + slot.z);
        }
        case ConsoleSystem::Lynx: {
            // Standing on its bottom edge like a WonderSwan: the card goes into the top of
            // its right grip from above, its label to the back, and the screen shows the
            // game's cover once it is on.
            using X = plumatari::ConsoleLayoutLynx;
            mesh(ConsoleModel::Lynx, identity());
            if (!custom_[static_cast<int>(ConsoleModel::Lynx)].vao) led(X::kLed, true);
            Part screen;
            screen.model = base * translate(X::kScreen[0], X::kScreen[1], X::kDepth / 2 + 0.006f) * scale(X::kScreen[2], X::kScreen[3], 0.002f);
            screen.colour = {0.04f, 0.05f, 0.05f};
            screen.shine = 1.0f;
            if (light > 0 && item.texture) {
                screen.texture = item.texture;
                screen.texFaces = 1 << 4;
                screen.texRect = sleeve(item.width, item.height, item.system).front;
                screen.colour = {1, 1, 1};
                screen.glow = 0.6f;
            }
            parts_.push_back(screen);
            return translate(X::kSlot[0], kFloorY + X::kSlot[1] + c.h / 2 - c.insert, kConsoleZ + X::kSlot[2]);
        }
        case ConsoleSystem::GameGear: {
            mesh(ConsoleModel::GameGear, identity());
            // Its own model's screen and slot, or the built-in's.
            const bool own = custom_[static_cast<int>(ConsoleModel::GameGear)].vao != 0;
            if (!own) led(L::kGgLed, true);
            const float sy = own ? kGameGearScreen[0] : L::kGgScreenY, sz = own ? kGameGearScreen[1] : L::kGgScreenZ;
            const float sw = own ? kGameGearScreen[2] : L::kGgScreenW, sh = own ? kGameGearScreen[3] : L::kGgScreenH;
            // The screen shows the game's cover once it is on.
            Part screen;
            screen.model = base * translate(0, sy, sz) * scale(sw, sh, 0.002f);
            screen.colour = {0.05f, 0.07f, 0.06f};
            screen.shine = 1.0f;
            if (light > 0 && item.texture) {
                screen.texture = item.texture;
                screen.texFaces = 1 << 4;
                screen.texRect = sleeve(item.width, item.height, item.system).front;
                screen.glow = 0.6f;
            }
            parts_.push_back(screen);
            const float slotY = own ? kGameGearSlotY : L::kGgSlotY;
            return translate(0, kFloorY + slotY + c.h / 2 - c.insert, kConsoleZ + L::kGgSlotZ);
        }
        case ConsoleSystem::MasterSystem:
            mesh(ConsoleModel::MasterSystem, identity());
            if (!custom_[static_cast<int>(ConsoleModel::MasterSystem)].vao) led(L::kSmsLed, false);
            return translate(L::kSmsSlotX, kFloorY + L::kSmsSlotY + c.h / 2 - c.insert, kConsoleZ + L::kSmsSlotZ);
        case ConsoleSystem::MegaCD: {
            // The Mega-CD under the Mega Drive, its tray sliding out of the front.
            if (custom_[static_cast<int>(ConsoleModel::MegaCD)].vao && custom_[static_cast<int>(ConsoleModel::MegaCDTray)].vao) {
                mesh(ConsoleModel::MegaCD, identity());
                mesh(ConsoleModel::MegaDrive, translate(kOwnCdMdX, kOwnCdHeight, kOwnCdMdZ));
                const float out = kOwnTrayTravel * tray;
                mesh(ConsoleModel::MegaCDTray, translate(0, 0, out));
                // READY lights green once the disc is in, ACCESS red while it is read.
                if (light > 0) {
                    for (const float* w : {kOwnReady, kOwnAccess}) {
                        Part p;
                        p.model = base * translate(w[0], w[1], kOwnLightsZ) * scale(w[2], w[3], 0.002f);
                        p.colour = w == kOwnReady ? Vec3{0.45f, 0.8f, 0.55f} : Vec3{0.9f, 0.5f, 0.35f};
                        p.glow = 0.12f * light;
                        p.shine = 0.6f;
                        parts_.push_back(p);
                    }
                }
                return translate(kOwnDisc[0], kFloorY + kOwnDisc[1] + 0.006f, kConsoleZ + kOwnDisc[2] + out) * rotateX(-90);
            }
            mesh(ConsoleModel::MegaCD, identity());
            mesh(ConsoleModel::MegaDrive, translate(L::kCdMdX, L::kCdHeight, L::kCdMdZ));
            led(L::kCdLed, true);
            const float z = L::kTrayZ + L::kTrayTravel * tray;
            mesh(ConsoleModel::MegaCDTray, translate(L::kTrayX, L::kTrayY, z));
            return translate(L::kTrayX, kFloorY + L::kTrayY + 0.006f, kConsoleZ + z) * rotateX(-90);
        }
        case ConsoleSystem::Mega32X: {
            mesh(ConsoleModel::MegaDrive, identity());
            const Vec3 md = slotOf(ConsoleModel::MegaDrive, L::kMdSlotX, L::kMdSlotY, L::kMdSlotZ);
            mesh(ConsoleModel::Mega32X, translate(md.x, md.y, md.z));
            if (!custom_[static_cast<int>(ConsoleModel::MegaDrive)].vao) led(L::kMdLed, false);
            const Vec3 x = slotOf(ConsoleModel::Mega32X, 0, L::k32xSlotY, 0);
            return translate(md.x + x.x, kFloorY + md.y + x.y + c.h / 2 - c.insert, kConsoleZ + md.z + x.z);
        }
        default: {
            mesh(ConsoleModel::MegaDrive, identity());
            if (!custom_[static_cast<int>(ConsoleModel::MegaDrive)].vao) led(L::kMdLed, false);
            const Vec3 md = slotOf(ConsoleModel::MegaDrive, L::kMdSlotX, L::kMdSlotY, L::kMdSlotZ);
            return translate(md.x, kFloorY + md.y + c.h / 2 - c.insert, kConsoleZ + md.z);
        }
    }
}

void BoxShelf::addInsertion(const Item& item, float light, float rise, float t) {
    if (nintendo(item.system)) {
        using namespace nintendo_parts;
        const Mat4 inConsole = translate(stageX_, 0, 0) * addConsole(item, light, rise, 0);
        // The cartridge's way: up from where it was held, over to above the slot in an arc,
        // then down into it. Into an NES it goes lying on its back, in through the door, and
        // then it is pushed down.
        const bool nes = system_ == ConsoleSystem::Nes;
        const Mat4 start = heldCartridge();
        const Vec3 p0{start[12], start[13], start[14]}, p1{p0.x, p0.y + 0.15f, p0.z};
        const Vec3 p3{inConsole[12], inConsole[13], inConsole[14]};
        const Vec3 in{p3.x, p3.y + (nes ? plumnin::ConsoleLayout::kNesDown : 0.0f), p3.z};
        const Vec3 p2 = nes ? Vec3{in.x, in.y, in.z + plumnin::ConsoleLayout::kNesIn + cartridgeShape(system_).h / 2 + 0.08f}
                            : Vec3{p3.x, p3.y + cartridgeShape(system_).insert + 0.12f, p3.z};
        Vec3 p;
        if (t < 0.25f) {
            const float s = smooth(t / 0.25f);
            p = {lerp(p0.x, p1.x, s), lerp(p0.y, p1.y, s), lerp(p0.z, p1.z, s)};
        } else if (t < 0.7f) {
            const float s = smooth((t - 0.25f) / 0.45f);
            p = {lerp(p1.x, p2.x, s), lerp(p1.y, p2.y, s) + std::sin(s * kPi) * 0.2f, lerp(p1.z, p2.z, s)};
        } else if (nes) {
            // In, then down.
            const float s = smooth((t - 0.7f) / 0.2f), d = smooth((t - 0.9f) / 0.1f);
            p = {in.x, lerp(in.y, p3.y, d), lerp(p2.z, in.z, s)};
        } else {
            const float s = smooth((t - 0.7f) / 0.3f);
            p = {p3.x, lerp(p2.y, p3.y, s), p3.z};
        }
        // Into an NES on its back, its top end to the viewer; into a Game Boy with its label to
        // the back, the top of it showing.
        const float lay = nes ? -90.0f * smooth((t - 0.25f) / 0.45f) : 0.0f;
        const bool handheld = system_ == ConsoleSystem::GameBoy || system_ == ConsoleSystem::GameBoyColor ||
                              system_ == ConsoleSystem::GameBoyAdvance;
        const float spin = nes || handheld ? 180.0f * smooth((t - 0.25f) / 0.45f) : 0.0f;
        addCartridge(item, translate(p.x, p.y, p.z) * rotateY(spin) * rotation(cartTurn_) * rotateX(lay));
        return;
    }
    if (pcEngine(item.system) && item.system != ConsoleSystem::PcEngineCd) {
        // The HuCard's way: up from where it was held, over in an arc to in front of the
        // slot, turning to lie on its back, then in.
        const Mat4 inConsole = translate(stageX_, 0, 0) * addConsole(item, light, rise, 0);
        const Mat4 start = heldCartridge();
        const Vec3 p0{start[12], start[13], start[14]}, p1{p0.x, p0.y + 0.15f, p0.z};
        const Vec3 p3{inConsole[12], inConsole[13], inConsole[14]};
        const Vec3 p2{p3.x, p3.y, p3.z + cartridgeShape(system_).insert + 0.1f};
        Vec3 p;
        if (t < 0.25f) {
            const float s = smooth(t / 0.25f);
            p = {lerp(p0.x, p1.x, s), lerp(p0.y, p1.y, s), lerp(p0.z, p1.z, s)};
        } else if (t < 0.7f) {
            const float s = smooth((t - 0.25f) / 0.45f);
            p = {lerp(p1.x, p2.x, s), lerp(p1.y, p2.y, s) + std::sin(s * kPi) * 0.2f, lerp(p1.z, p2.z, s)};
        } else {
            const float s = smooth((t - 0.7f) / 0.3f);
            p = {p3.x, p3.y, lerp(p2.z, p3.z, s)};
        }
        const float turn = smooth((t - 0.25f) / 0.45f);
        addCartridge(item, translate(p.x, p.y, p.z) * rotateY(180 * turn) * rotation(cartTurn_) * rotateX(-90 * turn));
        return;
    }
    using namespace sega_parts;
    // The Mega-CD's tray opens for the disc and closes with it.
    const float tray = smooth((t - 0.1f) / 0.2f) * (1 - smooth((t - 0.84f) / 0.14f));
    const Mat4 inConsole = translate(stageX_, 0, 0) * addConsole(item, light, rise, tray);
    // The cartridge's way: up from where it was held, over to above the slot in an arc,
    // then down into it. A disc turns to lie flat on the way.
    const Mat4 start = heldCartridge();
    const Vec3 p0{start[12], start[13], start[14]}, p1{p0.x, p0.y + 0.15f, p0.z};
    const float above = cdDisc(system_) ? 0.3f : cartridgeShape(system_).insert + 0.12f;
    const Vec3 p3{inConsole[12], inConsole[13], inConsole[14]}, p2{p3.x, p3.y + above, p3.z};
    Vec3 p;
    if (t < 0.25f) {
        const float s = smooth(t / 0.25f);
        p = {lerp(p0.x, p1.x, s), lerp(p0.y, p1.y, s), lerp(p0.z, p1.z, s)};
    } else if (t < 0.75f) {
        const float s = smooth((t - 0.25f) / 0.5f);
        p = {lerp(p1.x, p2.x, s), lerp(p1.y, p2.y, s) + std::sin(s * kPi) * 0.2f, lerp(p1.z, p2.z, s)};
    } else {
        // Into the slot; the disc drops onto the tray and rides in on it.
        const float s = smooth((t - 0.75f) / (cdDisc(system_) ? 0.08f : 0.25f));
        p = {p3.x, lerp(p2.y, p3.y, s), p3.z};
    }
    const float turn = cdDisc(system_) ? -90.0f * smooth((t - 0.25f) / 0.5f) : 0.0f;
    // A Game Gear's cartridge goes in with its label to the back, the top of it showing, and
    // a WonderSwan's, a Neo Geo Pocket's and a Lynx's into the back, their labels outwards.
    const bool back = system_ == ConsoleSystem::GameGear || smallBox(system_) || system_ == ConsoleSystem::Lynx;
    const float spin = back ? 180.0f * smooth((t - 0.25f) / 0.5f) : 0.0f;
    addCartridge(item, translate(p.x, p.y, p.z) * rotateY(spin) * rotation(cartTurn_) * rotateX(turn));
}

void BoxShelf::consoleView(ConsoleSystem s, Vec3* eye, Vec3* target) {
    if (nintendo(s)) {
        using namespace nintendo_parts;
        *eye = {0.15f, 0.55f, 4.3f}, *target = {0.0f, -0.05f, 1.6f};  // a Game Boy, standing
        switch (s) {
            case ConsoleSystem::GameBoyColor: *eye = {0.15f, 0.5f, 4.2f}, *target = {0.0f, -0.1f, 1.6f}; break;
            case ConsoleSystem::Nes: *eye = {0.5f, 1.3f, 5.6f}, *target = {0.0f, -0.35f, 1.7f}; break;
            case ConsoleSystem::Snes: *eye = {0.35f, 1.1f, 5.1f}, *target = {0.0f, -0.35f, 1.5f}; break;
            case ConsoleSystem::GameBoyAdvance: *eye = {0.2f, 0.45f, 4.4f}, *target = {0.0f, -0.25f, 1.6f}; break;
            default: break;
        }
        return;
    }
    using namespace sega_parts;
    *eye = {0.3f, 0.9f, 4.9f}, *target = {0.1f, -0.35f, 1.5f};
    switch (s) {
        case ConsoleSystem::Mega32X: *eye = {0.35f, 1.3f, 5.5f}, *target = {0.1f, -0.05f, 1.4f}; break;
        case ConsoleSystem::MegaCD: *eye = {0.5f, 1.2f, 5.9f}, *target = {0.0f, -0.25f, 1.9f}; break;
        case ConsoleSystem::MasterSystem: *eye = {0.4f, 1.0f, 5.5f}, *target = {0.2f, -0.35f, 1.4f}; break;
        case ConsoleSystem::GameGear: *eye = {0.15f, 0.5f, 4.3f}, *target = {0.0f, -0.12f, 1.6f}; break;
        case ConsoleSystem::PcEngine:  // the TurboGrafx-16
        case ConsoleSystem::PcEngineCd: *eye = {0.4f, 1.0f, 5.2f}, *target = {0.1f, -0.45f, 1.6f}; break;
        case ConsoleSystem::WonderSwan:
        case ConsoleSystem::WonderSwanColor: *eye = {0.4f, 0.4f, 3.9f}, *target = {0.0f, -0.4f, 1.6f}; break;
        case ConsoleSystem::Atari2600: *eye = {0.4f, 1.4f, 5.8f}, *target = {0.0f, -0.3f, 1.5f}; break;
        case ConsoleSystem::Atari7800: *eye = {0.4f, 1.3f, 5.5f}, *target = {0.0f, -0.3f, 1.5f}; break;
        case ConsoleSystem::Atari5200: *eye = {0.5f, 1.6f, 6.4f}, *target = {0.0f, -0.25f, 1.4f}; break;
        case ConsoleSystem::Lynx: *eye = {0.4f, 0.4f, 4.1f}, *target = {0.0f, -0.4f, 1.6f}; break;
        case ConsoleSystem::NeoGeo: *eye = {0.4f, 1.4f, 6.0f}, *target = {0.0f, -0.25f, 1.5f}; break;
        case ConsoleSystem::NeoGeoPocket:
        case ConsoleSystem::NeoGeoPocketColor: *eye = {0.4f, 0.45f, 4.0f}, *target = {0.0f, -0.4f, 1.6f}; break;
        case ConsoleSystem::ColecoVision: *eye = {0.6f, 1.3f, 5.6f}, *target = {0.2f, -0.3f, 1.5f}; break;
        case ConsoleSystem::Msx:
        case ConsoleSystem::Msx2: *eye = {0.6f, 1.4f, 6.0f}, *target = {0.2f, -0.3f, 1.4f}; break;
        case ConsoleSystem::VirtualBoy: *eye = {0.6f, 1.5f, 6.4f}, *target = {0.0f, 0.2f, 1.4f}; break;
        case ConsoleSystem::Vectrex: *eye = {0.8f, 2.2f, 7.4f}, *target = {0.0f, 0.6f, 1.3f}; break;
        default: break;
    }
}

bool BoxShelf::addDisc(const Item& item, Part p, const Mat4& place) {
    if (!cdDisc(item.system)) return false;
    const unsigned int art = item.label ? item.label : item.texture;
    // A 12 cm disc, 1.2 mm thick, its label printed with the cover; the hole in the middle.
    // A jewel case's square front shows a whole disc's worth of it.
    if (!item.label && boxSize(item).h < 1.2f) {
        std::array<float, 4>& r = p.texRect;
        const float fw = (r[2] - r[0]) * static_cast<float>(item.width), fh = static_cast<float>(item.height);
        if (fw > fh) {
            const float cut = (1 - fh / fw) * (r[2] - r[0]) / 2;
            r[0] += cut, r[2] -= cut;
        }
    }
    p.model = place * scale(0.889f, 0.889f, 0.009f);
    p.colour = {0.78f, 0.79f, 0.84f};
    p.shine = 1.0f;
    p.cylinder = true;
    p.texture = art;
    p.texFaces = art ? 1 << 4 : 0;
    parts_.push_back(p);
    // The disc's back, seen when it is turned: the mirror drawn in code (discBack_).
    p.model = place * translate(0, 0, -0.0001f) * scale(0.889f, 0.889f, 0.009f);
    p.colour = {1, 1, 1};
    p.shine = 1.0f;
    p.texture = discBack_;
    p.texFaces = 1 << 5;
    p.texRect = {0, 0, 1, 1};
    parts_.push_back(p);
    p.texture = 0;
    p.texFaces = 0;
    p.model = place * scale(0.111f, 0.111f, 0.02f);
    p.colour = {kBackground[0], kBackground[1], kBackground[2]};
    p.shine = 0;
    parts_.push_back(p);
    return true;
}

}  // namespace plum
