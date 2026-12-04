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
//
//   Metroid II: Return of Samus: the part of the map the camera can go over, whole. A map is
//   a ROM bank (9 to F, the one at D058): 16x16 screens of 16x16 metatiles (the screens'
//   pointers at 4000, a byte of flags each at 4200: bit 0 the camera stops at its right edge,
//   1 the left, 2 the top, 3 the bottom; each screen's 256 metatiles row by row). From the
//   screen the camera is on (FFC9 and FFCB), every screen it can scroll to, and those
//   between them in a row or a column (what it sees around a wall it doesn't cross). Rooms
//   of other parts of the game share the bank, behind doors, and are left out. The
//   metatiles' four tiles (top left, top right, bottom left, bottom right) are at DA00, the
//   tiles in VRAM, the shades as BGP has them.
//
//   The Legend of Zelda: Oracle of Seasons and Oracle of Ages (the first editions for the USA
//   and Australia): the overworld being walked, whole (Holodrum 16x16 rooms, Subrosia 11x8,
//   Labrynna 14x14 in the present and in the past), its rooms of 10x8 metatiles. For each
//   room the game's own loadTilesetData, loadTilesetAndRoomLayout (the metatiles at CF00,
//   their tiles and attributes in WRAM bank 3 at D000) and, when its tileset changes,
//   loadTilesetGraphics (the tiles in VRAM, the colours in WRAM bank 2 at DE80), with the
//   screen off; then the savestate taken before is put back. In Holodrum each room in its
//   part's season (roomPackData, roomPackSeasonTable). In a dungeon (groups 4 and 5), the
//   floor being walked: its 8x8 rooms as its map has them (WRAM bank 2 at DC00, 0x40 bytes
//   a floor), each a large one of 15x11 metatiles, and the camera's place in the room
//   (hCameraY, hCameraX).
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

// ---- Metroid II: Return of Samus.

constexpr uint16_t kM2GameMode = 0xFF9B, kM2Bank = 0xD058, kM2Metatiles = 0xDA00;
constexpr uint16_t kM2CameraY = 0xFFC8, kM2CameraX = 0xFFCA;  // pixel, then screen

// A byte of the map's bank, read from the cartridge as it is (4000-7FFF).
uint8_t m2Rom(const GameBoy& gb, int bank, uint16_t address) { return gb.romAt(static_cast<size_t>(bank) * 0x4000 + (address & 0x3FFF)); }

bool isMetroid2(Console& c) {
    GameBoy* gb = dynamic_cast<GameBoy*>(&c);
    if (!gb) return false;
    std::string t = gb->title();
    while (!t.empty() && (t.back() == ' ' || t.back() == '\0')) t.pop_back();
    return t == "METROID2";
}

struct M2Zone {
    int bank = 0;
    std::array<bool, 256> screens{};
    int left = 16, top = 16, right = 0, bottom = 0;  // in screens
    int first = 0;                                   // its first screen, row by row (its name)
};

bool m2Zone(GameBoy& gb, M2Zone& z) {
    const int mode = gb.peek(kM2GameMode);
    if (mode != 4 && mode != 8) return false;
    z.bank = gb.peek(kM2Bank);
    if (z.bank < 9 || z.bank > 15) return false;
    const int start = (gb.peek(kM2CameraY + 1) & 15) << 4 | (gb.peek(kM2CameraX + 1) & 15);
    std::array<bool, 256> reach{};
    std::vector<int> todo = {start};
    reach[static_cast<size_t>(start)] = true;
    while (!todo.empty()) {
        const int s = todo.back();
        todo.pop_back();
        const int flags = m2Rom(gb, z.bank, static_cast<uint16_t>(0x4200 + s)), x = s & 15, y = s >> 4;
        const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, -1, 1};
        for (int k = 0; k < 4; ++k) {
            if (flags >> k & 1) continue;
            const int nx = x + dx[k], ny = y + dy[k];
            if (nx < 0 || nx > 15 || ny < 0 || ny > 15) continue;
            const int n = ny * 16 + nx;
            if (!reach[static_cast<size_t>(n)]) reach[static_cast<size_t>(n)] = true, todo.push_back(n);
        }
    }
    z.screens = reach;
    for (int s = 0; s < 256; ++s) {
        if (reach[static_cast<size_t>(s)]) continue;
        const int x = s & 15, y = s >> 4;
        bool l = false, r = false, u = false, d = false;
        for (int k = 0; k < 16; ++k) {
            if (reach[static_cast<size_t>(y * 16 + k)]) (k < x ? l : r) |= k != x;
            if (reach[static_cast<size_t>(k * 16 + x)]) (k < y ? u : d) |= k != y;
        }
        if ((l && r) || (u && d)) z.screens[static_cast<size_t>(s)] = true;
    }
    z.first = -1;
    for (int s = 0; s < 256; ++s) {
        if (!z.screens[static_cast<size_t>(s)]) continue;
        if (z.first < 0) z.first = s;
        z.left = std::min(z.left, s & 15), z.right = std::max(z.right, (s & 15) + 1);
        z.top = std::min(z.top, s >> 4), z.bottom = std::max(z.bottom, (s >> 4) + 1);
    }
    return z.first >= 0;
}

std::string m2Name(const M2Zone& z) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "Mapa %X, zona %02X", z.bank, z.first);
    return buf;
}

std::string metroid2Name(Console& c) {
    M2Zone z;
    return m2Zone(static_cast<GameBoy&>(c), z) ? m2Name(z) : std::string();
}

bool readMetroid2(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    M2Zone z;
    if (!m2Zone(gb, z)) return false;
    const gb::Ppu& ppu = gb.ppu();
    const uint8_t lcdc = gb.peek(0xFF40);
    uint32_t shades[4];
    for (int i = 0; i < 4; ++i) shades[i] = ppu.dmgBgColour(i);  // through BGP
    uint8_t metatiles[0x200];
    for (int i = 0; i < 0x200; ++i) metatiles[i] = gb.peek(static_cast<uint16_t>(kM2Metatiles + i));
    const int width = (z.right - z.left) * 256, height = (z.bottom - z.top) * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, shades[0]);
    for (int s = 0; s < 256; ++s) {
        if (!z.screens[static_cast<size_t>(s)]) continue;
        const uint16_t screen = static_cast<uint16_t>(m2Rom(gb, z.bank, static_cast<uint16_t>(0x4000 + s * 2)) |
                                                      m2Rom(gb, z.bank, static_cast<uint16_t>(0x4001 + s * 2)) << 8);
        if (screen < 0x4000 || screen > 0x7F00) continue;
        const int ox = ((s & 15) - z.left) * 256, oy = ((s >> 4) - z.top) * 256;
        for (int i = 0; i < 256; ++i) {
            const int m = m2Rom(gb, z.bank, static_cast<uint16_t>(screen + i)) & 0x7F;
            for (int q = 0; q < 4; ++q) {
                const int t = metatiles[m * 4 + q];
                // Tiles from 8000, or (LCDC bit 4 clear) from 9000 counting -128 to 127.
                const int base = (lcdc & 0x10) ? t * 16 : 0x1000 + static_cast<int8_t>(t) * 16;
                const int px = ox + (i & 15) * 16 + (q & 1) * 8, py = oy + (i >> 4) * 16 + (q >> 1) * 8;
                for (int y = 0; y < 8; ++y) {
                    const uint8_t lo = ppu.vram[0][base + y * 2], hi = ppu.vram[0][base + y * 2 + 1];
                    for (int x = 0; x < 8; ++x) {
                        const int v = (lo >> (7 - x) & 1) | (hi >> (7 - x) & 1) << 1;
                        pixels[static_cast<size_t>(py + y) * width + px + x] = shades[v];
                    }
                }
            }
        }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, shades[0], m2Name(z)));
    return true;
}

bool metroid2Camera(Console& c, LevelCamera& camera) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    M2Zone z;
    if (!m2Zone(gb, z)) return false;
    camera.level = m2Name(z);
    // The camera's place is the middle of the screen (160x144, the bottom 16 lines the status bar).
    const int cy = (gb.peek(kM2CameraY + 1) & 15) * 256 + gb.peek(kM2CameraY);
    const int cx = (gb.peek(kM2CameraX + 1) & 15) * 256 + gb.peek(kM2CameraX);
    camera.x = cx - 80 - z.left * 256;
    camera.y = cy - 72 - z.top * 256;
    camera.width = 160;
    camera.height = 144;
    return true;
}

// ---- The Legend of Zelda: Oracle of Seasons and Oracle of Ages.

struct OracleGame {
    const char* title;
    bool seasons;
    uint16_t loadTilesetData, loadTilesetAndRoomLayout, loadTilesetGraphics;  // bank 0
    uint16_t group, room, loadingRoom, stateModifier;                         // wActiveGroup...
    uint16_t dungeon, mapPosition, floor, numFloors, baseFloor;               // wDungeonIndex...
    uint16_t cameraY, cameraX;                                                // hCameraY, hCameraX
};
// The first editions for the USA and Australia (their routines where the disassembly has them).
constexpr OracleGame kOracleOfSeasons = {"ZELDA DIN", true,   0x381A, 0x3836, 0x3737, 0xCC49, 0xCC4C, 0xCC4B,
                                         0xCC4E,      0xCC55, 0xCC56, 0xCC57, 0xCC5C, 0xCC5D, 0xFFA8, 0xFFAA};
constexpr OracleGame kOracleOfAges = {"ZELDA NAYRU", false,  0x3889, 0x38A5, 0x3796, 0xCC2D, 0xCC30, 0xCC2F,
                                      0xCC32,        0xCC39, 0xCC3A, 0xCC3B, 0xCC40, 0xCC41, 0xFFAA, 0xFFAC};
constexpr uint16_t kOrGameState = 0xC2EE, kOrMenu = 0xCBCB, kOrCompanion = 0xC610;
constexpr uint16_t kOrTilesetGfx = 0xCD20, kOrRoomLayout = 0xCF00, kOrTileMapping = 0xD000, kOrPalettes = 0xDE80;
constexpr uint16_t kOrDungeonLayout = 0xDC00;  // WRAM bank 2: 8x8 rooms a floor
constexpr int kOrLargeWidth = 240, kOrLargeHeight = 176;
// Seasons: each overworld room's part (roomPackData, 04:473C) and each part's season
// (roomPackSeasonTable, 01:7E50).
constexpr size_t kOrRoomPacks = 4 * 0x4000 + 0x073C, kOrPackSeasons = 0x7E50;

const OracleGame* oracleGame(Console& c) {
    GameBoy* gb = dynamic_cast<GameBoy*>(&c);
    if (!gb || c.system() != ConsoleSystem::GameBoyColor) return nullptr;
    std::string t = gb->title();
    while (!t.empty() && (t.back() == ' ' || t.back() == '\0')) t.pop_back();
    const OracleGame* g = t.rfind(kOracleOfSeasons.title, 0) == 0 ? &kOracleOfSeasons
                          : t.rfind(kOracleOfAges.title, 0) == 0 ? &kOracleOfAges
                                                                  : nullptr;
    if (!g) return nullptr;
    // loadTilesetAndRoomLayout: ldh a, [hRomBank]; push af; ld a, [wLoadedTilesetLayout]
    static const uint8_t sig[] = {0xF0, 0x97, 0xF5, 0xFA, 0x2A, 0xCD};
    for (int i = 0; i < 6; ++i)
        if (gb->romAt(static_cast<size_t>(g->loadTilesetAndRoomLayout + i)) != sig[i]) return nullptr;
    return g;
}

bool isOracle(Console& c) { return oracleGame(c) != nullptr; }

uint8_t peekWram(GameBoy& gb, int bank, uint16_t address) {
    const GameBoy::Banks saved = gb.banks();
    GameBoy::Banks b = saved;
    b.wram = static_cast<uint8_t>(bank);
    gb.setBanks(b);
    const uint8_t v = gb.peek(address);
    gb.setBanks(saved);
    return v;
}

// In a dungeon (groups 4 and 5, with its map): its floor's 8x8 rooms (0: none).
bool oracleInDungeon(GameBoy& gb, const OracleGame& g) {
    const int group = gb.peek(g.group);
    return (group == 4 || group == 5) && gb.peek(g.dungeon) != 0xFF && gb.peek(g.floor) < 4 && gb.peek(g.numFloors) > 0;
}

std::array<int, 64> oracleFloor(GameBoy& gb, const OracleGame& g) {
    std::array<int, 64> rooms;
    for (int i = 0; i < 64; ++i) rooms[static_cast<size_t>(i)] = peekWram(gb, 2, static_cast<uint16_t>(kOrDungeonLayout + gb.peek(g.floor) * 64 + i));
    return rooms;
}

void oracleFloorBounds(const std::array<int, 64>& rooms, int* left, int* top, int* right, int* bottom) {
    *left = 8, *top = 8, *right = 0, *bottom = 0;
    for (int i = 0; i < 64; ++i)
        if (rooms[static_cast<size_t>(i)])
            *left = std::min(*left, i & 7), *top = std::min(*top, i >> 3), *right = std::max(*right, (i & 7) + 1),
            *bottom = std::max(*bottom, (i >> 3) + 1);
}

// On the overworld (Holodrum or Subrosia; Labrynna's present or past) or in a dungeon
// (each floor of it), playing.
std::string oracleName(Console& c) {
    const OracleGame* g = oracleGame(c);
    if (!g) return {};
    GameBoy& gb = static_cast<GameBoy&>(c);
    if (gb.peek(kOrGameState) != 2 || gb.peek(kOrMenu) != 0) return {};
    const int group = gb.peek(g->group);
    if (oracleInDungeon(gb, *g)) {
        char buf[64];
        const int floors = gb.peek(g->numFloors), level = gb.peek(g->baseFloor) - 3 + gb.peek(g->floor);
        if (floors > 1 && level < 0) std::snprintf(buf, sizeof buf, "Mazmorra %d, piso B%d", gb.peek(g->dungeon), -level);
        else if (floors > 1) std::snprintf(buf, sizeof buf, "Mazmorra %d, piso %dF", gb.peek(g->dungeon), level + 1);
        else std::snprintf(buf, sizeof buf, "Mazmorra %d", gb.peek(g->dungeon));
        return buf;
    }
    if (group > 1) return {};
    if (g->seasons) return group ? "Subrosia" : "Holodrum";
    return group ? "Labrynna (pasado)" : "Labrynna (presente)";
}

// The overworld's rooms across and down (the rest of its group are rooms of elsewhere).
void oracleSize(const OracleGame& g, int group, int* across, int* down) {
    if (g.seasons) *across = group ? 11 : 16, *down = group ? 8 : 16;
    else *across = *down = 14;
}

// Holodrum's room's season, as the game picks it walking in: its part's (the one Link is in
// keeps the season it has now, the rod's; Horon Village the last one's; the animal's
// region the companion's).
int oracleSeason(GameBoy& gb, const OracleGame& g, int room) {
    const int now = gb.peek(g.stateModifier) & 3;
    const int pack = gb.romAt(kOrRoomPacks + static_cast<size_t>(room));
    if (pack == 0 || pack == gb.romAt(kOrRoomPacks + gb.peek(g.room))) return now;
    if (pack == 0xFF) return (gb.peek(kOrCompanion) - 0x0B + 1) & 3;
    if (pack >= 0xF0) return 1;
    return gb.romAt(kOrPackSeasons + static_cast<size_t>(pack)) & 3;
}

struct OracleRoom {
    int room = 0, x = 0, y = 0;  // where it goes, in pixels
    int season = 0;
};

// Lays out each room with the game's routines and draws it (10x8 metatiles, or 15x11 in a
// large one) where it goes.
bool oracleDraw(GameBoy& gb, const OracleGame& g, int group, const std::vector<OracleRoom>& rooms, std::vector<uint32_t>& pixels,
                int width, uint32_t* backdrop) {
    std::vector<uint8_t> state;
    if (!gb.saveState(state, true)) return false;
    const uint8_t lcdc = gb.peek(0xFF40);
    gb.poke(0xFF40, lcdc & 0x7F);
    bool ok = true;
    int loaded = -1;  // the tileset's graphics in VRAM (wTilesetUniqueGfx, wTilesetGfx, wTilesetPalette)
    uint32_t colours[32] = {};
    for (size_t k = 0; k < rooms.size() && ok; ++k) {
        const OracleRoom& r = rooms[k];
        gb.poke(g.group, static_cast<uint8_t>(group));
        gb.poke(g.room, static_cast<uint8_t>(r.room));
        gb.poke(g.loadingRoom, static_cast<uint8_t>(r.room));
        gb.poke(g.stateModifier, static_cast<uint8_t>(r.season));
        ok = callRoutine(gb, g.loadTilesetData) && callRoutine(gb, g.loadTilesetAndRoomLayout);
        if (!ok) break;
        const int gfx = gb.peek(kOrTilesetGfx) << 16 | gb.peek(kOrTilesetGfx + 1) << 8 | gb.peek(kOrTilesetGfx + 2);
        if (gfx != loaded) {
            if (!(ok = callRoutine(gb, g.loadTilesetGraphics))) break;
            loaded = gfx;
            for (int i = 0; i < 32; ++i)
                colours[i] = gbcColour(peekWram(gb, 2, static_cast<uint16_t>(kOrPalettes + i * 2)) |
                                       peekWram(gb, 2, static_cast<uint16_t>(kOrPalettes + i * 2 + 1)) << 8);
        }
        if (k == 0) *backdrop = colours[0];
        const bool large = group & 4;  // groups 4 to 7: 15x11 (initializeRoomBoundaryAndLoadAnimations)
        const int across = large ? 15 : 10, down = large ? 11 : 8;
        // The room's metatiles; each one's four tiles, then their four attributes.
        const auto& vram = gb.ppu().vram;
        for (int my = 0; my < down; ++my)
            for (int mx = 0; mx < across; ++mx) {
                const int m = gb.peek(static_cast<uint16_t>(kOrRoomLayout + my * 16 + mx));
                for (int q = 0; q < 4; ++q) {
                    const int tile = peekWram(gb, 3, static_cast<uint16_t>(kOrTileMapping + m * 8 + q));
                    const int attr = peekWram(gb, 3, static_cast<uint16_t>(kOrTileMapping + m * 8 + 4 + q));
                    const int offset = (lcdc & 0x10) ? tile * 16 : 0x1000 + static_cast<int8_t>(tile) * 16;
                    const uint8_t* data = &vram[(attr >> 3) & 1][offset];
                    const int px0 = r.x + mx * 16 + (q & 1) * 8, py0 = r.y + my * 16 + (q >> 1) * 8;
                    for (int py = 0; py < 8; ++py) {
                        const int sy = (attr & 0x40) ? 7 - py : py;
                        const uint8_t lo = data[sy * 2], hi = data[sy * 2 + 1];
                        for (int px = 0; px < 8; ++px) {
                            const int bit = (attr & 0x20) ? px : 7 - px;
                            const int v = ((lo >> bit) & 1) | ((hi >> bit) & 1) << 1;
                            pixels[static_cast<size_t>(py0 + py) * width + px0 + px] = colours[(attr & 7) * 4 + v];
                        }
                    }
                }
            }
    }
    std::string error;
    const bool restored = gb.loadState(state, &error);
    return ok && restored;
}

bool readOracle(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const OracleGame* g = oracleGame(c);
    const std::string name = oracleName(c);
    if (!g || name.empty()) return false;
    GameBoy& gb = static_cast<GameBoy&>(c);
    const int group = gb.peek(g->group);
    std::vector<OracleRoom> rooms;
    int width, height;
    if (oracleInDungeon(gb, *g)) {
        const std::array<int, 64> floor = oracleFloor(gb, *g);
        int left, top, right, bottom;
        oracleFloorBounds(floor, &left, &top, &right, &bottom);
        if (right <= left) return false;
        const int cellW = kOrLargeWidth, cellH = kOrLargeHeight;
        for (int i = 0; i < 64; ++i)
            if (floor[static_cast<size_t>(i)])
                rooms.push_back({floor[static_cast<size_t>(i)], ((i & 7) - left) * cellW, ((i >> 3) - top) * cellH, gb.peek(g->stateModifier)});
        width = (right - left) * cellW, height = (bottom - top) * cellH;
    } else {
        int across, down;
        oracleSize(*g, group, &across, &down);
        for (int r = 0; r < 256; ++r)
            if ((r & 15) < across && (r >> 4) < down)
                rooms.push_back({r, (r & 15) * kRoomWidth, (r >> 4) * kRoomHeight,
                                 g->seasons && group == 0 ? oracleSeason(gb, *g, r) : gb.peek(g->stateModifier)});
        width = across * kRoomWidth, height = down * kRoomHeight;
    }
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    uint32_t backdrop = 0xFF000000u;
    if (!oracleDraw(gb, *g, group, rooms, pixels, width, &backdrop)) return false;
    scenes.push_back(gameScene(std::move(pixels), width, height, gb.peek(g->dungeon) != 0xFF ? 0xFF000000u : backdrop, name));
    return true;
}

bool oracleCamera(Console& c, LevelCamera& camera) {
    const OracleGame* g = oracleGame(c);
    camera.level = oracleName(c);
    if (!g || camera.level.empty()) return false;
    GameBoy& gb = static_cast<GameBoy&>(c);
    camera.width = kRoomWidth;
    camera.height = kRoomHeight;
    const int scrollY = gb.peek(g->cameraY), scrollX = gb.peek(g->cameraX);
    if (oracleInDungeon(gb, *g)) {
        int left, top, right, bottom;
        oracleFloorBounds(oracleFloor(gb, *g), &left, &top, &right, &bottom);
        const int cellW = kOrLargeWidth, cellH = kOrLargeHeight;
        const int at = gb.peek(g->mapPosition) & 63;
        camera.x = ((at & 7) - left) * cellW + scrollX;
        camera.y = ((at >> 3) - top) * cellH + scrollY;
        return true;
    }
    const int room = gb.peek(g->room);
    camera.x = (room & 15) * kRoomWidth;
    camera.y = (room >> 4) * kRoomHeight;
    return true;
}

}  // namespace

const LevelGame kLinksAwakening = {"The Legend of Zelda: Link's Awakening DX", isLinksAwakening, laName, readLinksAwakening,
                                   laCamera};
const LevelGame kMetroid2 = {"Metroid II: Return of Samus", isMetroid2, metroid2Name, readMetroid2, metroid2Camera};
const LevelGame kZeldaOracles = {"The Legend of Zelda: Oracle of Seasons / Oracle of Ages", isOracle, oracleName, readOracle,
                                 oracleCamera};

}  // namespace plumnin
