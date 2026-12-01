// Level readers for Game Boy games (level_reader.h).
//
//   The Legend of Zelda: Link's Awakening DX (the first edition, 1.0): Koholint's
//   overworld, its 16x16 rooms of 10x8 objects (16x16 pixels each). For each room the game's
//   own LoadRoom (00:30F4) lays its objects out in wRoomObjects, and LoadRoomTilemap
//   (00:309B) writes their tiles and the Color's attributes to the background map at 9800,
//   with the screen switched off so that nothing stops it; then the savestate taken before
//   is put back. The pictures: the tiles in VRAM now, but for the 32 at 9000 that change
//   with the part of the island (OverworldTilesetsTable, 20:6E73; the tiles themselves in
//   bank 2F at 4000 + 256 * the tileset), and each room's colours (OverworldPaletteMap,
//   21:42EF, says which of the OverworldPalettes, 21:42B1).
#include <cstdio>
#include <cstring>

#include "gb/gb.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// Where a routine called from the reader comes back: an address no code runs from.
constexpr uint16_t kTrap = 0xFEA0;

// Calls the routine at `routine` with interrupts off until it returns.
bool callRoutine(GameBoy& gb, uint16_t routine) {
    GameBoy::Cpu c = gb.cpu();
    c.sp = static_cast<uint16_t>(c.sp - 2);
    gb.poke(c.sp, kTrap & 0xFF);
    gb.poke(static_cast<uint16_t>(c.sp + 1), kTrap >> 8);
    c.pc = routine;
    c.ime = false;
    gb.setCpu(c);
    for (int n = 0; n < 2000000; ++n) {
        if (gb.cpu().pc == kTrap) return true;
        gb.stepInstruction();
    }
    return false;
}

// A byte of the ROM's bank `bank` at `address` (4000-7FFF), mapping it for the moment.
uint8_t romByte(GameBoy& gb, int bank, uint16_t address) {
    const GameBoy::Banks saved = gb.banks();
    GameBoy::Banks b = saved;
    b.cart.romBank = static_cast<uint16_t>(bank);
    gb.setBanks(b);
    const uint8_t v = gb.peek(address);
    gb.setBanks(saved);
    return v;
}

uint32_t gbcColour(int c) {
    auto ch = [](int v) { return static_cast<uint32_t>(v << 3 | v >> 2); };
    return 0xFF000000u | ch(c & 31) << 16 | ch((c >> 5) & 31) << 8 | ch((c >> 10) & 31);
}

// ---- Link's Awakening DX.

constexpr uint16_t kLoadRoom = 0x30F4, kLoadRoomTilemap = 0x309B;
constexpr uint16_t kMapRoom = 0xFFF6, kIsIndoor = 0xDBA5, kGameplayType = 0xDB95, kGameplaySubtype = 0xDB96;
constexpr uint16_t kWorldTileset = 0xFF94;
constexpr int kRoomWidth = 160, kRoomHeight = 128;
constexpr int kTilesetKeep = 0x0F, kTilesetCameraShop = 0x1A, kRoomCameraShop = 0x37;

bool isLinksAwakening(Console& c) {
    GameBoy* gb = dynamic_cast<GameBoy*>(&c);
    if (!gb || c.system() != ConsoleSystem::GameBoyColor) return false;
    static const uint8_t title[] = {'Z', 'E', 'L', 'D', 'A', 0};
    for (int i = 0; i < 6; ++i)
        if (gb->peek(static_cast<uint16_t>(0x134 + i)) != title[i]) return false;
    // The first edition: its LoadRoom (ld a, IEF_VBLANK; ldh [rIE], a) and LoadRoomTilemap
    // (call SwitchToObjectsTilemapBank) where this reader calls them.
    static const uint8_t loadRoom[] = {0x3E, 0x01, 0xE0, 0xFF}, tilemap[] = {0xCD, 0x05, 0x39};
    for (int i = 0; i < 4; ++i)
        if (gb->peek(static_cast<uint16_t>(kLoadRoom + i)) != loadRoom[i]) return false;
    for (int i = 0; i < 3; ++i)
        if (gb->peek(static_cast<uint16_t>(kLoadRoomTilemap + i)) != tilemap[i]) return false;
    return gb->peek(0x14C) == 0;
}

// Walking about the overworld (not in a house, a cave or a dungeon, nor on the
// inventory).
std::string laName(Console& c) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    if (gb.peek(kIsIndoor) != 0 || gb.peek(kGameplayType) != 0x0B || gb.peek(kGameplaySubtype) != 0x07) return {};
    return "Isla Koholint";
}

// The overworld tileset of room `room`, as SelectRoomTilesets picks it (0x0F: the one
// already loaded stays).
int laTileset(GameBoy& gb, int room) {
    const int r = room == 0x07 ? 0x08 : room;  // the room right of the egg: the next one's
    const int index = ((r >> 2) & 0xF8) | ((r >> 1) & 0x07);
    int t = romByte(gb, 0x20, static_cast<uint16_t>(0x6E73 + index));
    if (t == kTilesetCameraShop && room != kRoomCameraShop) t = kTilesetKeep;
    return t;
}

bool readLinksAwakening(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const std::string name = laName(c);
    if (name.empty()) return false;
    const uint8_t lcdc = gb.peek(0xFF40);
    const int currentTileset = gb.peek(kWorldTileset);
    uint8_t vram[2][0x2000];
    std::memcpy(vram, gb.ppu().vram, sizeof vram);

    // Each room's tiles and attributes, 20x16, from the game's routines.
    struct Room {
        uint8_t tiles[16][20], attrs[16][20];
    };
    std::vector<Room> rooms(256);
    std::vector<uint8_t> state;
    if (!gb.saveState(state, true)) return false;
    bool ok = true;
    gb.poke(0xFF40, lcdc & 0x7F);
    for (int r = 0; r < 256 && ok; ++r) {
        gb.poke(kMapRoom, static_cast<uint8_t>(r));
        ok = callRoutine(gb, kLoadRoom) && callRoutine(gb, kLoadRoomTilemap);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 20; ++x) {
                rooms[r].tiles[y][x] = gb.ppu().vram[0][0x1800 + y * 32 + x];
                rooms[r].attrs[y][x] = gb.ppu().vram[1][0x1800 + y * 32 + x];
            }
    }
    std::string error;
    const bool restored = gb.loadState(state, &error);
    if (!ok || !restored) return false;

    // The tileset each room is seen with: where the table keeps the one already loaded,
    // the room's left neighbour's (or the one above), as walking in from there.
    int tileset[256];
    for (int r = 0; r < 256; ++r) {
        int t = laTileset(gb, r);
        if (t == kTilesetKeep) t = (r & 15) ? tileset[r - 1] : r >= 16 ? tileset[r - 16] : currentTileset;
        tileset[r] = t;
    }
    std::vector<uint8_t> tilesetBytes[256];
    auto tilesFor = [&](int t) -> const std::vector<uint8_t>& {
        std::vector<uint8_t>& bytes = tilesetBytes[t & 0xFF];
        if (bytes.empty()) {
            bytes.resize(0x200);
            for (int i = 0; i < 0x200; ++i) bytes[i] = romByte(gb, 0x2F, static_cast<uint16_t>(((0x40 + t) << 8) + i));
        }
        return bytes;
    };

    const int width = 16 * kRoomWidth, height = 16 * kRoomHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    uint32_t backdrop = 0;
    for (int r = 0; r < 256; ++r) {
        // The room's colours: 8 palettes of 4.
        const int which = romByte(gb, 0x21, static_cast<uint16_t>(0x42EF + r));
        const uint16_t at = static_cast<uint16_t>(romByte(gb, 0x21, static_cast<uint16_t>(0x42B1 + which * 2)) |
                                                  romByte(gb, 0x21, static_cast<uint16_t>(0x42B2 + which * 2)) << 8);
        uint32_t colours[32];
        for (int i = 0; i < 32; ++i)
            colours[i] = gbcColour(romByte(gb, 0x21, static_cast<uint16_t>(at + i * 2)) |
                                   romByte(gb, 0x21, static_cast<uint16_t>(at + i * 2 + 1)) << 8);
        if (r == 0) backdrop = colours[0];
        const std::vector<uint8_t>& regional = tileset[r] == 0xFF ? std::vector<uint8_t>() : tilesFor(tileset[r]);

        const int x0 = (r & 15) * kRoomWidth, y0 = (r >> 4) * kRoomHeight;
        for (int ty = 0; ty < 16; ++ty)
            for (int tx = 0; tx < 20; ++tx) {
                const int tile = rooms[r].tiles[ty][tx], attr = rooms[r].attrs[ty][tx];
                const int bank = (attr >> 3) & 1;
                const int offset = (lcdc & 0x10) ? tile * 16 : 0x1000 + static_cast<int8_t>(tile) * 16;
                const uint8_t* data = &vram[bank][offset];
                if (bank == 0 && offset >= 0x1000 && offset < 0x1200 && !regional.empty()) data = &regional[offset - 0x1000];
                for (int py = 0; py < 8; ++py) {
                    const int sy = (attr & 0x40) ? 7 - py : py;
                    const uint8_t lo = data[sy * 2], hi = data[sy * 2 + 1];
                    for (int px = 0; px < 8; ++px) {
                        const int bit = (attr & 0x20) ? px : 7 - px;
                        const int v = ((lo >> bit) & 1) | ((hi >> bit) & 1) << 1;
                        pixels[static_cast<size_t>(y0 + ty * 8 + py) * width + x0 + tx * 8 + px] = colours[(attr & 7) * 4 + v];
                    }
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, backdrop, name));
    return true;
}

bool laCamera(Console& c, LevelCamera& camera) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    camera.level = laName(c);
    if (camera.level.empty()) return false;
    const int room = gb.peek(kMapRoom);
    camera.x = (room & 15) * kRoomWidth;
    camera.y = (room >> 4) * kRoomHeight;
    camera.width = kRoomWidth;
    camera.height = kRoomHeight;
    return true;
}

}  // namespace

const LevelGame kLinksAwakening = {"The Legend of Zelda: Link's Awakening DX", isLinksAwakening, laName, readLinksAwakening,
                                   laCamera};

}  // namespace plumnin
