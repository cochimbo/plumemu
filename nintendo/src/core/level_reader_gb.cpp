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
#include <algorithm>
#include <array>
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
constexpr uint16_t kMapRoom = 0xFFF6, kMapId = 0xFFF7, kSideScrolling = 0xFFF9, kIsIndoor = 0xDBA5;
constexpr uint16_t kGameplayType = 0xDB95, kGameplaySubtype = 0xDB96, kIndoorRoom = 0xDBAE, kHasInstrument7 = 0xDB6B;
constexpr uint16_t kWorldTileset = 0xFF94, kWarps = 0xD401;  // wWarpStructs: 4 of 5 bytes (category, map, room, x, y)
constexpr int kRoomWidth = 160, kRoomHeight = 128;
constexpr int kTilesetKeep = 0x0F, kTilesetCameraShop = 0x1A, kRoomCameraShop = 0x37;
constexpr int kColorDungeon = 0xFF, kEaglesTower = 0x06, kWindFishsEgg = 0x08;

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

// In a dungeon (one of the eight, the egg or the Color Dungeon), seen from above: its map.
bool laInDungeon(GameBoy& gb) {
    const int map = gb.peek(kMapId);
    return gb.peek(kIsIndoor) == 1 && gb.peek(kSideScrolling) == 0 && (map <= kWindFishsEgg || map == kColorDungeon);
}

// Walking about the overworld or a dungeon (not in a house or a cave, nor on the inventory).
std::string laName(Console& c) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    if (gb.peek(kGameplayType) != 0x0B || gb.peek(kGameplaySubtype) != 0x07) return {};
    if (gb.peek(kIsIndoor) == 0) return "Isla Koholint";
    if (!laInDungeon(gb)) return {};
    static const char* const dungeons[] = {"Nivel 1: Tail Cave",      "Nivel 2: Bottle Grotto", "Nivel 3: Key Cavern",
                                           "Nivel 4: Angler's Tunnel", "Nivel 5: Catfish's Maw", "Nivel 6: Face Shrine",
                                           "Nivel 7: Eagle's Tower",   "Nivel 8: Turtle Rock",   "Wind Fish's Egg"};
    const int map = gb.peek(kMapId);
    return map == kColorDungeon ? "Color Dungeon" : dungeons[map];
}

// The dungeon's 8x8 grid of rooms (MapLayout0..., 14:4220 and on; 0 where there is none,
// but for the Color Dungeon's first room), as the game finds wIndoorRoom with it.
std::array<int, 64> laLayout(GameBoy& gb) {
    const int map = gb.peek(kMapId);
    uint16_t at = static_cast<uint16_t>(0x4220 + map * 64);
    if (map == kColorDungeon) at = 0x44E0;
    else if (map == kEaglesTower && (gb.peek(kHasInstrument7) & 0x04)) at = 0x4520;  // after the tower falls
    std::array<int, 64> rooms;
    for (int i = 0; i < 64; ++i) {
        const int room = romByte(gb, 0x14, static_cast<uint16_t>(at + i));
        rooms[static_cast<size_t>(i)] = room || (map == kColorDungeon && i == 1) ? room : -1;
    }
    return rooms;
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

// A dungeon room's own 16 tiles at 9000 (IndoorsTilesetsTable, 20:6EB3, a page further on
// for the maps whose rooms are the second group's; FF: the ones loaded stay), from bank 2D
// at 5000 + 256 * the tileset.
int laIndoorTileset(GameBoy& gb, int room) {
    const int map = gb.peek(kMapId);
    if (map == kColorDungeon) return 0xFF;
    const uint16_t table = static_cast<uint16_t>(0x6EB3 + (map >= 0x06 && map < 0x1A ? 0x100 : 0));
    return romByte(gb, 0x20, static_cast<uint16_t>(table + room));
}

struct LaRoom {
    int room = 0, x = 0, y = 0;  // where it goes, in rooms
    int indoor = -1;             // in a dungeon, where its map has it (wIndoorRoom)
    uint8_t tiles[16][20] = {}, attrs[16][20] = {};
    // The rooms its stairs lead down to, seen from the side (warps of category 2: map, room).
    std::vector<std::pair<int, int>> sideWarps;
};

// Lays out each room with the game's routines and reads the background map it leaves.
bool laLayRooms(GameBoy& gb, std::vector<LaRoom>& rooms) {
    std::vector<uint8_t> state;
    if (!gb.saveState(state, true)) return false;
    bool ok = true;
    gb.poke(0xFF40, gb.peek(0xFF40) & 0x7F);
    for (LaRoom& r : rooms) {
        gb.poke(kMapRoom, static_cast<uint8_t>(r.room));
        // Indoors, LoadRoom takes the room from where it is on the dungeon's map.
        if (r.indoor >= 0) gb.poke(kIndoorRoom, static_cast<uint8_t>(r.indoor));
        for (int i = 0; i < 20; ++i) gb.poke(static_cast<uint16_t>(kWarps + i), 0);
        ok = callRoutine(gb, kLoadRoom) && callRoutine(gb, kLoadRoomTilemap);
        if (!ok) break;
        for (int k = 0; k < 4; ++k)
            if (gb.peek(static_cast<uint16_t>(kWarps + k * 5)) == 2)
                r.sideWarps.push_back({gb.peek(static_cast<uint16_t>(kWarps + k * 5 + 1)), gb.peek(static_cast<uint16_t>(kWarps + k * 5 + 2))});
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 20; ++x) {
                r.tiles[y][x] = gb.ppu().vram[0][0x1800 + y * 32 + x];
                r.attrs[y][x] = gb.ppu().vram[1][0x1800 + y * 32 + x];
            }
    }
    std::string error;
    const bool restored = gb.loadState(state, &error);
    return ok && restored;
}

// A room's 20x16 tiles at (x0, y0): the tiles in VRAM, but for the 9000 ones `regional`
// has (if any), in the colours given (8 palettes of 4).
void laDrawRoom(const LaRoom& r, const uint8_t (&vram)[2][0x2000], uint8_t lcdc, const std::vector<uint8_t>& regional,
                const uint32_t (&colours)[32], std::vector<uint32_t>& pixels, int width, int x0, int y0) {
    for (int ty = 0; ty < 16; ++ty)
        for (int tx = 0; tx < 20; ++tx) {
            const int tile = r.tiles[ty][tx], attr = r.attrs[ty][tx];
            const int bank = (attr >> 3) & 1;
            const int offset = (lcdc & 0x10) ? tile * 16 : 0x1000 + static_cast<int8_t>(tile) * 16;
            const uint8_t* data = &vram[bank][offset];
            if (bank == 0 && offset >= 0x1000 && offset < 0x1000 + static_cast<int>(regional.size())) data = &regional[offset - 0x1000];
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

bool readLaOverworld(GameBoy& gb, const std::string& name, std::vector<LevelMap::Scene>& scenes) {
    const uint8_t lcdc = gb.peek(0xFF40);
    const int currentTileset = gb.peek(kWorldTileset);
    uint8_t vram[2][0x2000];
    std::memcpy(vram, gb.ppu().vram, sizeof vram);
    std::vector<LaRoom> rooms(256);
    for (int r = 0; r < 256; ++r) rooms[static_cast<size_t>(r)].room = r, rooms[static_cast<size_t>(r)].x = r & 15, rooms[static_cast<size_t>(r)].y = r >> 4;
    if (!laLayRooms(gb, rooms)) return false;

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
    const std::vector<uint8_t> none;
    for (int r = 0; r < 256; ++r) {
        // The room's colours (OverworldPaletteMap says which of the OverworldPalettes).
        const int which = romByte(gb, 0x21, static_cast<uint16_t>(0x42EF + r));
        const uint16_t at = static_cast<uint16_t>(romByte(gb, 0x21, static_cast<uint16_t>(0x42B1 + which * 2)) |
                                                  romByte(gb, 0x21, static_cast<uint16_t>(0x42B2 + which * 2)) << 8);
        uint32_t colours[32];
        for (int i = 0; i < 32; ++i)
            colours[i] = gbcColour(romByte(gb, 0x21, static_cast<uint16_t>(at + i * 2)) |
                                   romByte(gb, 0x21, static_cast<uint16_t>(at + i * 2 + 1)) << 8);
        if (r == 0) backdrop = colours[0];
        laDrawRoom(rooms[static_cast<size_t>(r)], vram, lcdc, tileset[r] == 0xFF ? none : tilesFor(tileset[r]), colours, pixels,
                   width, (r & 15) * kRoomWidth, (r >> 4) * kRoomHeight);
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, backdrop, name));
    return true;
}

// The dungeon's rooms' columns and rows from its layout, and its corner.
void laDungeonBounds(const std::array<int, 64>& layout, int* left, int* top, int* right, int* bottom) {
    *left = 8, *top = 8, *right = 0, *bottom = 0;
    for (int i = 0; i < 64; ++i)
        if (layout[static_cast<size_t>(i)] >= 0)
            *left = std::min(*left, i & 7), *top = std::min(*top, i >> 3), *right = std::max(*right, (i & 7) + 1),
            *bottom = std::max(*bottom, (i >> 3) + 1);
}

bool readLaDungeon(GameBoy& gb, const std::string& name, std::vector<LevelMap::Scene>& scenes) {
    const uint8_t lcdc = gb.peek(0xFF40);
    uint8_t vram[2][0x2000];
    std::memcpy(vram, gb.ppu().vram, sizeof vram);
    // The dungeon's colours are the same in all its rooms: the ones on screen now.
    uint32_t colours[32];
    const uint8_t* pal = gb.ppu().bgPalettes();
    for (int i = 0; i < 32; ++i) colours[i] = gbcColour(pal[i * 2] | pal[i * 2 + 1] << 8);

    const std::array<int, 64> layout = laLayout(gb);
    int left, top, right, bottom;
    laDungeonBounds(layout, &left, &top, &right, &bottom);
    if (right <= left) return false;
    std::vector<LaRoom> rooms;
    for (int i = 0; i < 64; ++i)
        if (layout[static_cast<size_t>(i)] >= 0) {
            LaRoom r;
            r.room = layout[static_cast<size_t>(i)], r.indoor = i, r.x = (i & 7) - left, r.y = (i >> 3) - top;
            rooms.push_back(r);
        }
    if (!laLayRooms(gb, rooms)) return false;

    const int width = (right - left) * kRoomWidth, height = (bottom - top) * kRoomHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    std::vector<uint8_t> tilesetBytes[256];
    const std::vector<uint8_t> none;
    // The rooms seen from the side: where stairs lead (a warp of category 2), and the rooms
    // next to those that keep the tiles loaded (the passage goes on). They are drawn with
    // the side view's 128 tiles at 9000 (bank 2D: 7000 in Eagle's Tower, 7800 elsewhere).
    const int map = gb.peek(kMapId);
    std::vector<bool> side(64, false);
    std::vector<int> pending;
    for (const LaRoom& r : rooms)
        for (const auto& w : r.sideWarps)
            for (int i = 0; i < 64; ++i)
                if (w.first == map && layout[static_cast<size_t>(i)] == w.second && !side[static_cast<size_t>(i)])
                    side[static_cast<size_t>(i)] = true, pending.push_back(i);
    for (size_t k = 0; k < pending.size(); ++k) {
        const int i = pending[k];
        for (const int step : {-1, 1, -8, 8}) {
            if ((step == -1 && (i & 7) == 0) || (step == 1 && (i & 7) == 7)) continue;
            const int n = i + step;
            if (n < 0 || n >= 64 || side[static_cast<size_t>(n)] || layout[static_cast<size_t>(n)] < 0) continue;
            if (laIndoorTileset(gb, layout[static_cast<size_t>(n)]) != 0xFF) continue;
            side[static_cast<size_t>(n)] = true;
            pending.push_back(n);
        }
    }
    std::vector<uint8_t> sideTiles(0x800);
    for (int i = 0; i < 0x800; ++i)
        sideTiles[static_cast<size_t>(i)] = romByte(gb, 0x2D, static_cast<uint16_t>((map == kEaglesTower ? 0x7000 : 0x7800) + i));

    // A room whose table keeps the tiles loaded is seen with a neighbour's, walking in.
    auto tilesetAt = [&](int i) { return i >= 0 && i < 64 && layout[static_cast<size_t>(i)] >= 0 ? laIndoorTileset(gb, layout[static_cast<size_t>(i)]) : 0xFF; };
    const int current = gb.peek(kWorldTileset);
    for (const LaRoom& r : rooms) {
        int t = laIndoorTileset(gb, r.room);
        for (const int step : {-1, 1, -8, 8}) {
            if (t != 0xFF) break;
            if ((step == -1 && (r.indoor & 7) == 0) || (step == 1 && (r.indoor & 7) == 7)) continue;
            t = tilesetAt(r.indoor + step);
        }
        if (t == 0xFF) t = current;
        if (side[static_cast<size_t>(r.indoor)]) {
            laDrawRoom(r, vram, lcdc, sideTiles, colours, pixels, width, r.x * kRoomWidth, r.y * kRoomHeight);
            continue;
        }
        if (t != 0xFF && tilesetBytes[t].empty()) {
            tilesetBytes[t].resize(0x100);
            for (int i = 0; i < 0x100; ++i) tilesetBytes[t][static_cast<size_t>(i)] = romByte(gb, 0x2D, static_cast<uint16_t>(((0x50 + t) << 8) + i));
        }
        laDrawRoom(r, vram, lcdc, t == 0xFF ? none : tilesetBytes[t], colours, pixels, width, r.x * kRoomWidth, r.y * kRoomHeight);
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000u, name));
    return true;
}

bool readLinksAwakening(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const std::string name = laName(c);
    if (name.empty()) return false;
    return gb.peek(kIsIndoor) ? readLaDungeon(gb, name, scenes) : readLaOverworld(gb, name, scenes);
}

bool laCamera(Console& c, LevelCamera& camera) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    camera.level = laName(c);
    if (camera.level.empty()) return false;
    camera.width = kRoomWidth;
    camera.height = kRoomHeight;
    if (gb.peek(kIsIndoor)) {
        int left, top, right, bottom;
        laDungeonBounds(laLayout(gb), &left, &top, &right, &bottom);
        const int at = gb.peek(kIndoorRoom) & 63;
        camera.x = ((at & 7) - left) * kRoomWidth;
        camera.y = ((at >> 3) - top) * kRoomHeight;
        return true;
    }
    const int room = gb.peek(kMapRoom);
    camera.x = (room & 15) * kRoomWidth;
    camera.y = (room >> 4) * kRoomHeight;
    return true;
}

}  // namespace

const LevelGame kLinksAwakening = {"The Legend of Zelda: Link's Awakening DX", isLinksAwakening, laName, readLinksAwakening,
                                   laCamera};

}  // namespace plumnin
