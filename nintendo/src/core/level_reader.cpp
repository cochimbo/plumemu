#include "level_reader.h"

#include <iterator>

#include "level_reader_games.h"
#include "nes/nes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// ---- Super Mario Bros. (the World cartridge): where its routines and tables are.

constexpr uint16_t kInitializeArea = 0x8FE4, kIncrementColumnPos = 0x92DB, kAreaParserCore = 0x93FC;
constexpr uint16_t kMetatileLow = 0x8B08, kMetatileHigh = 0x8B0C;  // a table per palette
constexpr uint16_t kWorldAddrOffsets = 0x9CB4, kAreaAddrOffsets = 0x9CBC;
// Per area type, where its areas start in the tables of their data's addresses.
constexpr uint16_t kAreaDataHOffsets = 0x9D28, kAreaDataAddrLow = 0x9D2C, kAreaDataAddrHigh = 0x9D4E;
// RAM.
constexpr uint16_t kOperMode = 0x0770, kOperModeTask = 0x0772, kAreaType = 0x074E, kAreaPointer = 0x0750;
constexpr uint16_t kEntrancePage = 0x0751, kAltEntranceControl = 0x0752, kHalfwayPage = 0x075B;
constexpr uint16_t kLevelNumber = 0x075C, kWorldNumber = 0x075F, kAreaNumber = 0x0760;
constexpr uint16_t kCurrentPageLoc = 0x0725, kAreaDataOffset = 0x072C, kAreaData = 0x00E7;
constexpr uint16_t kMetatileBuffer = 0x06A1;  // a column: 13 metatiles, from the screen's line 32
constexpr uint16_t kScreenLeftPage = 0x071A, kScreenLeftX = 0x071C;

// Where a routine called alone returns to: nothing runs there.
constexpr uint16_t kTrap = 0xFEA0;

bool isSuperMarioBros(const Nes& nes) {
    // The start of InitializeArea (ldy #$4b: jsr InitializeMemory), IncrementColumnPos
    // (inc CurrentColumnPos) and AreaParserCore (lda BackloadingFlag).
    const struct {
        uint16_t at;
        uint8_t bytes[3];
    } marks[] = {{kInitializeArea, {0xA0, 0x4B, 0x20}}, {kIncrementColumnPos, {0xEE, 0x26, 0x07}}, {kAreaParserCore, {0xAD, 0x28, 0x07}}};
    for (const auto& m : marks)
        for (int i = 0; i < 3; ++i)
            if (nes.peek(static_cast<uint16_t>(m.at + i)) != m.bytes[i]) return false;
    return true;
}

// The game is running a level (on the title screen, its demo of 1-1).
bool inLevel(const Nes& nes) { return nes.peek(kOperMode) <= 1 && nes.peek(kOperModeTask) == 3; }

// The area being played, as AreaPointer names it (area type in bits 5-6, its number in
// 0-4), -1 if not found. Not AreaPointer itself: the game sets it to where a pipe goes as
// soon as the pipe comes near. Found from where the area's data is (AreaData, two bytes
// past its header while it is parsed).
int currentArea(const Nes& nes) {
    const int type = nes.peek(kAreaType) & 3;
    const int data = nes.peek(kAreaData) | nes.peek(kAreaData + 1) << 8;
    const int first = nes.peek(static_cast<uint16_t>(kAreaDataHOffsets + type));
    for (int i = 0; i < 32 && first + i < 0x22; ++i) {
        const uint16_t at = static_cast<uint16_t>(first + i);
        const int start = nes.peek(static_cast<uint16_t>(kAreaDataAddrLow + at)) | nes.peek(static_cast<uint16_t>(kAreaDataAddrHigh + at)) << 8;
        if (data == start + 2 || data == start) return type << 5 | i;
    }
    return -1;
}

std::string marioLevelName(const Nes& nes) {
    if (!isSuperMarioBros(nes) || !inLevel(nes)) return {};
    const int world = nes.peek(kWorldNumber), level = nes.peek(kLevelNumber), area = currentArea(nes);
    if (world > 7 || level > 3 || area < 0) return {};
    std::string name = "World " + std::to_string(world + 1) + "-" + std::to_string(level + 1);
    // An area other than the level's own (a bonus room under it, the sky...): its kind.
    const uint8_t main = nes.peek(static_cast<uint16_t>(
        kAreaAddrOffsets + static_cast<uint8_t>(nes.peek(static_cast<uint16_t>(kWorldAddrOffsets + world)) + nes.peek(kAreaNumber))));
    if ((main & 0x7F) != area) {
        static const char* const kinds[] = {"water", "overworld", "underground", "castle"};
        name += std::string(" (") + kinds[area >> 5] + " " + std::to_string(area & 0x1F) + ")";
    }
    return name;
}

// Calls `routine` as JSR would, with the interrupts held off, until it returns.
bool call(Nes& nes, uint16_t routine) {
    Nes::Cpu c = nes.cpu();
    c.sp = 0xFF;  // InitializeMemory leaves 0x160-0x1FF alone
    const uint16_t back = kTrap - 1;
    nes.poke(0x01FF, back >> 8);
    nes.poke(0x01FE, back & 0xFF);
    c.sp = 0xFD;
    c.pc = routine;
    c.p |= 0x04;
    nes.setCpu(c);
    nes.holdInterrupts(true);
    for (int n = 0; n < 200000; ++n) {
        if (nes.cpu().pc == kTrap) return true;
        nes.stepInstruction();
    }
    return false;
}

bool readMario(Nes& nes, std::vector<LevelMap::Scene>& scenes) {
    const std::string name = marioLevelName(nes);
    if (name.empty()) return false;
    std::vector<uint8_t> state;
    if (!nes.saveState(state, true)) return false;

    // The area from its start: no halfway point, no other entrance page.
    nes.poke(kAreaPointer, static_cast<uint8_t>(currentArea(nes)));
    nes.poke(kHalfwayPage, 0);
    nes.poke(kAltEntranceControl, 0);
    nes.poke(kEntrancePage, 0);
    std::vector<std::array<uint8_t, 13>> columns;
    bool ok = call(nes, kInitializeArea);
    // Until a page past the one where the area's objects end (its castle, its pipe...).
    int lastPage = -1;
    constexpr int kMaxColumns = 16 * 64;
    while (ok && static_cast<int>(columns.size()) < kMaxColumns) {
        ok = call(nes, kAreaParserCore);
        if (!ok) break;
        std::array<uint8_t, 13> column{};
        for (int i = 0; i < 13; ++i) column[static_cast<size_t>(i)] = nes.peek(static_cast<uint16_t>(kMetatileBuffer + i));
        columns.push_back(column);
        const uint16_t data = static_cast<uint16_t>(nes.peek(kAreaData) | nes.peek(kAreaData + 1) << 8);
        const int page = nes.peek(kCurrentPageLoc);
        if (lastPage < 0 && nes.peek(static_cast<uint16_t>(data + nes.peek(kAreaDataOffset))) == 0xFD) lastPage = page;
        ok = call(nes, kIncrementColumnPos);
        if (lastPage >= 0 && nes.peek(kCurrentPageLoc) > lastPage + 1) break;
    }
    // The metatiles' patterns and colours as the PPU has them now, before going back.
    const nes::Ppu& ppu = nes.ppu();
    std::string error;
    const bool restored = nes.loadState(state, &error);
    nes.holdInterrupts(false);
    if (!ok || !restored || columns.empty()) return false;

    const uint16_t patterns = (ppu.control() & 0x10) ? 0x1000 : 0x0000;
    const int width = static_cast<int>(columns.size()) * 16, height = 240;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (size_t c = 0; c < columns.size(); ++c)
        for (int r = 0; r < 13; ++r) {
            const uint8_t m = columns[c][static_cast<size_t>(r)];
            const int palette = m >> 6;
            const uint16_t table = static_cast<uint16_t>(nes.peek(static_cast<uint16_t>(kMetatileLow + palette)) |
                                                         nes.peek(static_cast<uint16_t>(kMetatileHigh + palette)) << 8);
            for (int t = 0; t < 4; ++t) {
                // Top left, bottom left, top right, bottom right.
                const uint8_t tile = nes.peek(static_cast<uint16_t>(table + (m & 0x3F) * 4 + t));
                const int x0 = static_cast<int>(c) * 16 + (t >> 1) * 8, y0 = 32 + r * 16 + (t & 1) * 8;
                for (int y = 0; y < 8; ++y) {
                    const uint16_t row = static_cast<uint16_t>(patterns + tile * 16 + y);
                    const uint8_t lo = ppu.memory(row), hi = ppu.memory(static_cast<uint16_t>(row + 8));
                    for (int x = 0; x < 8; ++x) {
                        const int v = ((lo >> (7 - x)) & 1) | ((hi >> (7 - x)) & 1) << 1;
                        if (v)
                            pixels[static_cast<size_t>(y0 + y) * width + x0 + x] =
                                ppu.colour(ppu.memory(static_cast<uint16_t>(0x3F00 + palette * 4 + v)));
                    }
                }
            }
        }
    scenes.push_back(gameScene(std::move(pixels), width, height, ppu.colour(ppu.memory(0x3F00)), name));
    return true;
}

bool marioCamera(const Nes& nes, LevelCamera& camera) {
    camera.level = marioLevelName(nes);
    if (camera.level.empty()) return false;
    camera.x = nes.peek(kScreenLeftPage) * 256 + nes.peek(kScreenLeftX);
    camera.y = 0;
    camera.width = 256;
    camera.height = 240;
    return true;
}

// Every game with a reader, looked through in this order.
const LevelGame* const kLevelGames[] = {&kSuperMarioBros, &kZelda,           &kMetroid,       &kMegaMan2, &kMegaMan3, &kMegaMan4, &kMegaMan5, &kMegaMan6, &kSuperMarioBros3, &kYoshisIsland,
                                        &kSuperMetroid,   &kSuperMarioWorld, &kLinksAwakening, &kPokemon, &kCastlevania, &kLinkToThePast, &kSuperCastlevania4, &kDonkeyKongCountry, &kMinishCap, &kPokemonGsc, &kPokemonGba, &kMetroidGba, &kCastlevaniaGba, &kCastlevaniaCotm, &kMetroid2, &kZeldaOracles, &kWarioLand4, &kMegaManX, &kIllusionOfGaia};

const LevelGame* gameOf(Console& console) {
    for (const LevelGame* g : kLevelGames)
        if (g->detect(console)) return g;
    return nullptr;
}

}  // namespace

const LevelGame kSuperMarioBros = {
    "Super Mario Bros.",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isSuperMarioBros(*nes);
    },
    [](Console& c) { return marioLevelName(static_cast<const Nes&>(c)); },
    [](Console& c, std::vector<LevelMap::Scene>& scenes) { return readMario(static_cast<Nes&>(c), scenes); },
    [](Console& c, LevelCamera& camera) { return marioCamera(static_cast<const Nes&>(c), camera); },
};

LevelMap::Scene gameScene(std::vector<uint32_t> pixels, int width, int height, uint32_t backdrop, const std::string& name,
                          bool background) {
    LevelMap::Scene s = LevelMap::sceneOf(std::move(pixels), width, height, backdrop);
    s.name = name;
    s.fromGame = true;
    s.background = background;
    return s;
}

std::string levelReaderFor(Console& console) {
    const LevelGame* g = gameOf(console);
    return g ? g->name : std::string();
}

bool readLevel(Console& console, std::vector<plum::LevelMap::Scene>& scenes) {
    scenes.clear();
    const LevelGame* g = gameOf(console);
    return g && !g->levelName(console).empty() && g->read(console, scenes) && !scenes.empty();
}

bool readCamera(Console& console, LevelCamera& camera) {
    const LevelGame* g = gameOf(console);
    return g && g->camera(console, camera) && !camera.level.empty();
}

}  // namespace plumnin
