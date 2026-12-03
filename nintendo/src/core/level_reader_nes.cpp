// Level readers for NES games (level_reader.h), besides Super Mario Bros.'s
// (level_reader.cpp). As that one does, they have the game itself lay its screens out: from
// a savestate, the game's own routine that builds a screen is called for each one with the
// bank that holds it mapped in, what it built is read, and the game goes back to where it
// was. The tiles' patterns and the colours are the PPU's at that moment.
//
//   The Legend of Zelda: the whole overworld (16x8 screens) or the whole dungeon being
//   played. LayOutRoom (bank 5) lays a room's 32x22 tiles at 6530 (a column at a time) and
//   FillPlayAreaAttrs its palettes at 0530 (the nametable's attribute bytes), for the room
//   in RoomId (EB). A dungeon's rooms are the ones its map (LevelInfo_SubmenuMapMask) marks.
//
//   Metroid: the whole area being played (Brinstar, Norfair...). The world map (32x32
//   screens, a room number each, FF for none) is at 7000; SetupRoom (EA2B) draws the room in
//   RoomNumber (5A) into the room RAM (6000 or 6400: a nametable and its attributes) from
//   the area's bank, mapped while it is played. Which screens are the area's: see
//   metroidAreaScreens.
//
//   Mega Man 2: the whole stage being played (a Robot Master's or one of Wily's castle),
//   read from its bank (the stage's number, 002A, its low 3 bits): a screen is 8x8 blocks
//   of 32x32 (64 bytes from 0500, a column after another), a block four 16x16 tiles (4
//   bytes from 0000: top left, bottom left, top right, bottom right) and its palettes (a
//   byte from 0400, as the nametable's attributes), and a 16x16 tile n is the patterns 4n
//   to 4n+3. The screens follow each
//   other in sections that scroll sideways (3400: a byte per section, its screens after the
//   first in the low 5 bits, and how the next one is reached: 20 to the right, 40 down,
//   80 up).
//
//   Super Mario Bros. 3: the level being played, or the map of the world being played. The
//   game lays the whole level out in Tile_Mem (6000: screens of 16x27 tiles, 1B0 bytes each,
//   or 16x15 tiles, F0 bytes, in vertical levels) and the map in its rows 16 to 26. A tile is
//   four patterns, from the tileset's bank (four tables of 256 bytes at A000: top left,
//   bottom left, top right, bottom right), and its palette is its top two bits. The patterns
//   are read from the CHR ROM banks the game selects for the play area (PatTable_BankSel,
//   0719), since the status bar's interrupt changes them while the frame is drawn.
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

#include "level_reader_games.h"
#include "nes/nes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// Where a routine called alone returns to: nothing runs there.
constexpr uint16_t kTrap = 0xFEA0;

// Calls `routine` as JSR would, with A set and the interrupts held off, until it returns.
bool callRoutine(Nes& nes, uint16_t routine, uint8_t a = 0) {
    Nes::Cpu c = nes.cpu();
    c.sp = 0xFF;
    const uint16_t back = kTrap - 1;
    nes.poke(0x01FF, back >> 8);
    nes.poke(0x01FE, back & 0xFF);
    c.sp = 0xFD;
    c.pc = routine;
    c.a = a;
    c.p |= 0x04;
    nes.setCpu(c);
    nes.holdInterrupts(true);
    for (int n = 0; n < 400000; ++n) {
        if (nes.cpu().pc == kTrap) return true;
        nes.stepInstruction();
    }
    return false;
}

// Maps the 16 KB bank `bank` at 8000-BFFF (the mapper is not told: the state is put back).
void mapBank16(Nes& nes, int bank) {
    nes::Mapper::Banks b = nes.banks();
    b.prg[0] = static_cast<uint32_t>(bank) * 0x4000;
    b.prg[1] = b.prg[0] + 0x2000;
    nes.setBanks(b);
}

// `bytes` (-1: any byte) found in 8000-BFFF, its address; 0 if not.
uint16_t findCode(const Nes& nes, std::initializer_list<int> bytes) {
    const std::vector<int> pattern(bytes);
    for (uint32_t at = 0x8000; at + pattern.size() <= 0xC000; ++at) {
        size_t i = 0;
        while (i < pattern.size() && (pattern[i] < 0 || nes.peek(static_cast<uint16_t>(at + i)) == pattern[i])) ++i;
        if (i == pattern.size()) return static_cast<uint16_t>(at);
    }
    return 0;
}

// `text` at `at` (in the bank always mapped).
bool hasText(const Nes& nes, uint16_t at, const char* text) {
    for (int i = 0; text[i]; ++i)
        if (nes.peek(static_cast<uint16_t>(at + i)) != static_cast<uint8_t>(text[i])) return false;
    return true;
}

// One 8x8 background tile as the PPU has it now, with palette `palette` (0-3), at (x, y).
// Colour 0 is left as it was (transparent).
void nesTile(const Nes& nes, uint8_t tile, int palette, std::vector<uint32_t>& out, int width, int x, int y) {
    const nes::Ppu& ppu = nes.ppu();
    const uint16_t patterns = (ppu.control() & 0x10) ? 0x1000 : 0x0000;
    for (int ty = 0; ty < 8; ++ty) {
        const uint16_t row = static_cast<uint16_t>(patterns + tile * 16 + ty);
        const uint8_t lo = ppu.memory(row), hi = ppu.memory(static_cast<uint16_t>(row + 8));
        for (int tx = 0; tx < 8; ++tx) {
            const int v = ((lo >> (7 - tx)) & 1) | ((hi >> (7 - tx)) & 1) << 1;
            if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = ppu.colour(ppu.memory(static_cast<uint16_t>(0x3F00 + palette * 4 + v)));
        }
    }
}

uint32_t nesBackdrop(const Nes& nes) { return nes.ppu().colour(nes.ppu().memory(0x3F00)); }

// ---- The Legend of Zelda.

constexpr uint16_t kZeldaCurLevel = 0x0010, kZeldaGameMode = 0x0012, kZeldaRoomId = 0x00EB;
constexpr uint16_t kZeldaTiles = 0x6530, kZeldaAttrs = 0x0530;
constexpr uint16_t kZeldaMapRotation = 0x6BAB, kZeldaMapMask = 0x6BBD;
constexpr int kZeldaRoomWidth = 256, kZeldaRoomHeight = 176;  // the play area: 32x22 tiles

bool isZelda(const Nes& nes) { return hasText(nes, 0xFFEB, "ZELDA"); }

// Playing (mode 5) or going from a room to the next (7), in the overworld or a dungeon.
bool zeldaPlaying(const Nes& nes) {
    const int mode = nes.peek(kZeldaGameMode);
    return (mode == 5 || mode == 7) && nes.peek(kZeldaCurLevel) <= 9;
}

std::string zeldaName(Console& c) {
    const Nes& nes = static_cast<const Nes&>(c);
    if (!zeldaPlaying(nes)) return {};
    const int level = nes.peek(kZeldaCurLevel);
    return level == 0 ? "Hyrule" : "Nivel " + std::to_string(level);
}

// The rooms of the dungeon being played: those its map shows (the map's columns turned by
// its rotation, as the submenu draws it).
bool zeldaRoomInLevel(const Nes& nes, int room) {
    if (nes.peek(kZeldaCurLevel) == 0) return true;
    const int column = room & 15, row = room >> 4;
    const int shown = (column + nes.peek(kZeldaMapRotation)) & 15;
    return (nes.peek(static_cast<uint16_t>(kZeldaMapMask + shown)) & (0x80 >> row)) != 0;
}

bool readZelda(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Nes& nes = static_cast<Nes&>(c);
    const std::string name = zeldaName(c);
    if (name.empty()) return false;
    std::vector<uint8_t> state;
    if (!nes.saveState(state, true)) return false;

    // The routines, in bank 5: LayOutRoom (jsr PatchColumnDirectoryForCellar, lda CurLevel,
    // beq to the overworld's, lda #$F6, sta $0A) and FillPlayAreaAttrs (tay, lda
    // LevelBlockAttrsA,y, and #3, tax).
    mapBank16(nes, 5);
    uint16_t layOut = findCode(nes, {0xA5, 0x10, 0xF0, -1, 0xA9, 0xF6, 0x85, 0x0A});
    if (layOut) layOut = static_cast<uint16_t>(layOut - 3);
    const uint16_t fillAttrs = findCode(nes, {0xA8, 0xB9, 0x7E, 0x68, 0x29, 0x03, 0xAA, 0xBD});

    struct Room {
        int id;
        std::array<uint8_t, 32 * 22> tiles;
        std::array<uint8_t, 0x30> attrs;
    };
    std::vector<Room> rooms;
    bool ok = layOut && fillAttrs;
    for (int id = 0; ok && id < 128; ++id) {
        if (!zeldaRoomInLevel(nes, id)) continue;
        Room r{id, {}, {}};
        nes.poke(kZeldaRoomId, static_cast<uint8_t>(id));
        mapBank16(nes, 5);
        ok = callRoutine(nes, fillAttrs, static_cast<uint8_t>(id));
        mapBank16(nes, 5);
        ok = ok && callRoutine(nes, layOut);
        if (!ok) break;
        for (size_t i = 0; i < r.tiles.size(); ++i) r.tiles[i] = nes.peek(static_cast<uint16_t>(kZeldaTiles + i));
        for (size_t i = 0; i < r.attrs.size(); ++i) r.attrs[i] = nes.peek(static_cast<uint16_t>(kZeldaAttrs + i));
        rooms.push_back(r);
    }
    std::string error;
    const bool restored = nes.loadState(state, &error);
    nes.holdInterrupts(false);
    if (!ok || !restored || rooms.empty()) return false;

    const int width = 16 * kZeldaRoomWidth, height = 8 * kZeldaRoomHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (const Room& r : rooms) {
        const int x0 = (r.id & 15) * kZeldaRoomWidth, y0 = (r.id >> 4) * kZeldaRoomHeight;
        for (int col = 0; col < 32; ++col)
            for (int row = 0; row < 22; ++row) {
                // The play area starts on the nametable's 9th row: its attribute rows are
                // 32 pixels from there, each byte four 16x16 squares.
                const uint8_t attr = r.attrs[static_cast<size_t>((row / 4) * 8 + col / 4)];
                const int shift = ((row / 2) & 1) * 4 + ((col / 2) & 1) * 2;
                nesTile(nes, r.tiles[static_cast<size_t>(col * 22 + row)], (attr >> shift) & 3, pixels, width, x0 + col * 8, y0 + row * 8);
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, nesBackdrop(nes), name));
    return true;
}

bool zeldaCamera(Console& c, LevelCamera& camera) {
    const Nes& nes = static_cast<const Nes&>(c);
    camera.level = zeldaName(c);
    if (camera.level.empty()) return false;
    const int room = nes.peek(kZeldaRoomId) & 0x7F;
    camera.x = (room & 15) * kZeldaRoomWidth;
    camera.y = (room >> 4) * kZeldaRoomHeight;
    camera.width = kZeldaRoomWidth;
    camera.height = kZeldaRoomHeight;
    return true;
}

// ---- Metroid.

constexpr uint16_t kMetroidSetupRoom = 0xEA2B, kMetroidWorldMap = 0x7000, kMetroidSpecialItems = 0x9598;
constexpr uint16_t kMetroidGameMode = 0x001D, kMetroidMainRoutine = 0x001E, kMetroidRoomRamHigh = 0x003A;
constexpr uint16_t kMetroidScrollDir = 0x0049, kMetroidMapY = 0x004F, kMetroidMapX = 0x0050, kMetroidRoomNumber = 0x005A;
constexpr uint16_t kMetroidArea = 0x0074, kMetroidScrollY = 0x00FC, kMetroidScrollX = 0x00FD;

bool isMetroid(const Nes& nes) {
    // SetupRoom (lda RoomNumber, cmp #$FF, beq) and GetRoomNum (lda ScrollDir, lsr, beq).
    const uint8_t setup[] = {0xA5, 0x5A, 0xC9, 0xFF, 0xF0}, room[] = {0xA5, 0x49, 0x4A, 0xF0};
    for (size_t i = 0; i < sizeof setup; ++i)
        if (nes.peek(static_cast<uint16_t>(kMetroidSetupRoom + i)) != setup[i]) return false;
    for (size_t i = 0; i < sizeof room; ++i)
        if (nes.peek(static_cast<uint16_t>(0xE720 + i)) != room[i]) return false;
    return true;
}

// The game is running (not the title, the password screen or the pause).
bool metroidPlaying(const Nes& nes) {
    return nes.peek(kMetroidGameMode) == 0 && nes.peek(kMetroidMainRoutine) == 3 && (nes.peek(kMetroidArea) & 0x0F) <= 4;
}

std::string metroidName(Console& c) {
    const Nes& nes = static_cast<const Nes&>(c);
    if (!metroidPlaying(nes)) return {};
    static const char* const areas[] = {"Brinstar", "Norfair", "Kraid", "Tourian", "Ridley"};
    return areas[nes.peek(kMetroidArea) & 0x0F];
}

uint8_t metroidRoomAt(const Nes& nes, int x, int y) { return nes.peek(static_cast<uint16_t>(kMetroidWorldMap + y * 32 + x)); }

// Draws the screen at `at` of the world map with the area's bank `bank`: its nametable
// (and attributes) as SetupRoom leaves it in the room RAM. The caller puts the state back.
bool metroidDraw(Nes& nes, int bank, int at, std::array<uint8_t, 0x400>& ram) {
    mapBank16(nes, bank);
    nes.poke(kMetroidMapX, static_cast<uint8_t>(at & 31));
    nes.poke(kMetroidMapY, static_cast<uint8_t>(at >> 5));
    nes.poke(kMetroidRoomNumber, metroidRoomAt(nes, at & 31, at >> 5));
    if (!callRoutine(nes, kMetroidSetupRoom)) return false;
    const uint16_t base = static_cast<uint16_t>(nes.peek(kMetroidRoomRamHigh) << 8);
    for (size_t i = 0; i < ram.size(); ++i) ram[i] = nes.peek(static_cast<uint16_t>(base + i));
    return true;
}

// Samus gets through a tile (or can blast it): 80 and up, as the game's collision test
// says (A0 is a door's opening, FF nothing).
bool metroidOpen(uint8_t tile) { return tile >= 0x80; }

// The area's screens. The world map does not say which area a screen is in (each area's
// bank draws whatever room numbers it is asked for), so they are found from screens that
// are surely the area's: its special items table (9598 in its bank: per map row, its Y and
// the next row's entry, then the items of its screens: X, how far the next one is (FF:
// none), the type, 4 for an elevator...). From those, the screens Samus can get to, drawn
// with the area's bank: sideways where both screens leave a row open at their shared edge
// (a door's opening or a corridor going on), up or down where both leave a column open (a
// shaft), never up or down out of an elevator (the next area is there). Where only the
// shaft is open, the screen past it is the wall that closes it, seen when scrolling: it is
// kept, but not gone on from. Kept for the next calls (the camera asks every frame) while
// the game and the area stay.
std::vector<int> metroidAreaScreens(Nes& nes) {
    // The area's bank: Brinstar's is 1, Norfair's 2, Tourian's 3, Kraid's 4, Ridley's 5.
    static const int bankOf[] = {1, 2, 4, 3, 5};
    const int bank = bankOf[nes.peek(kMetroidArea) & 0x0F];
    static const Nes* cachedNes = nullptr;
    static int cachedBank = 0;
    static std::vector<uint8_t> cachedMap;
    static std::vector<int> cached;
    std::vector<uint8_t> worldMap(32 * 32);
    for (int at = 0; at < 32 * 32; ++at) worldMap[static_cast<size_t>(at)] = metroidRoomAt(nes, at & 31, at >> 5);
    if (cachedNes == &nes && cachedBank == bank && cachedMap == worldMap) return cached;

    std::vector<bool> elevator(32 * 32, false), seen(32 * 32, false), wall(32 * 32, false);
    std::vector<int> queue;
    const nes::Mapper::Banks banks = nes.banks();
    mapBank16(nes, bank);
    uint16_t row = static_cast<uint16_t>(nes.peek(kMetroidSpecialItems) | nes.peek(kMetroidSpecialItems + 1) << 8);
    for (int rows = 0; rows < 40 && row >= 0x8000 && row < 0xC000; ++rows) {
        const int y = nes.peek(row);
        uint16_t item = static_cast<uint16_t>(row + 3);
        for (int items = 0; items < 40; ++items) {
            const int x = nes.peek(item), next = nes.peek(static_cast<uint16_t>(item + 1));
            if (x < 32 && y < 32) {
                const size_t at = static_cast<size_t>(y * 32 + x);
                if ((nes.peek(static_cast<uint16_t>(item + 2)) & 0x0F) == 4) elevator[at] = true;
                if (!seen[at] && worldMap[at] != 0xFF) seen[at] = true, queue.push_back(static_cast<int>(at));
            }
            if (next == 0xFF) break;
            item = static_cast<uint16_t>(item + next);
        }
        const uint16_t following =
            static_cast<uint16_t>(nes.peek(static_cast<uint16_t>(row + 1)) | nes.peek(static_cast<uint16_t>(row + 2)) << 8);
        if (following == 0xFFFF) break;
        row = following;
    }
    nes.setBanks(banks);
    if (queue.empty()) return {};

    std::vector<uint8_t> state;
    if (!nes.saveState(state, true)) return {};
    std::vector<std::array<uint8_t, 0x400>> drawn(32 * 32);
    std::vector<bool> isDrawn(32 * 32, false);
    bool ok = true;
    auto screen = [&](int at) -> const std::array<uint8_t, 0x400>& {
        const size_t i = static_cast<size_t>(at);
        if (!isDrawn[i]) {
            // A room the bank cannot draw stays closed.
            if (!metroidDraw(nes, bank, at, drawn[i])) {
                drawn[i].fill(0);
                std::string error;
                ok = nes.loadState(state, &error);
            }
            isDrawn[i] = true;
        }
        return drawn[i];
    };
    for (size_t i = 0; i < queue.size() && ok; ++i) {
        const int at = queue[i], x = at & 31, y = at >> 5;
        if (wall[static_cast<size_t>(at)]) continue;
        const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
        for (int d = 0; d < 4 && ok; ++d) {
            if (dy[d] && elevator[static_cast<size_t>(at)]) continue;
            const int nx = x + dx[d], ny = y + dy[d];
            if (nx < 0 || nx > 31 || ny < 0 || ny > 31) continue;
            const int n = ny * 32 + nx;
            if (seen[static_cast<size_t>(n)] || worldMap[static_cast<size_t>(n)] == 0xFF) continue;
            const std::array<uint8_t, 0x400>& a = screen(at);
            const std::array<uint8_t, 0x400>& b = screen(n);
            bool open = false, halfOpen = false;
            if (dx[d]) {
                const int ca = dx[d] > 0 ? 31 : 0, cb = 31 - ca;
                for (int r = 2; r < 28 && !open; ++r) open = metroidOpen(a[r * 32 + ca]) && metroidOpen(b[r * 32 + cb]);
            } else {
                const int ra = dy[d] > 0 ? 29 : 0, rb = 29 - ra;
                for (int col = 2; col < 30 && !open; ++col) {
                    open = metroidOpen(a[ra * 32 + col]) && metroidOpen(b[rb * 32 + col]);
                    halfOpen = halfOpen || metroidOpen(a[ra * 32 + col]);
                }
            }
            if (!open && !halfOpen) continue;
            seen[static_cast<size_t>(n)] = true;
            wall[static_cast<size_t>(n)] = !open;
            queue.push_back(n);
        }
    }
    std::string error;
    const bool restored = nes.loadState(state, &error);
    nes.holdInterrupts(false);
    if (!ok || !restored) return {};
    std::sort(queue.begin(), queue.end());
    cachedNes = &nes, cachedBank = bank, cachedMap = worldMap, cached = queue;
    return queue;
}

// The map column and row the area's screens start at.
void metroidCorner(const std::vector<int>& screens, int* left, int* top) {
    *left = 31, *top = 31;
    for (const int at : screens) *left = std::min(*left, at & 31), *top = std::min(*top, at >> 5);
}

bool readMetroid(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Nes& nes = static_cast<Nes&>(c);
    const std::string name = metroidName(c);
    if (name.empty()) return false;
    const std::vector<int> screens = metroidAreaScreens(nes);
    if (screens.empty()) return false;
    std::vector<uint8_t> state;
    if (!nes.saveState(state, true)) return false;
    const nes::Mapper::Banks banks = nes.banks();

    struct Screen {
        int at;
        std::array<uint8_t, 0x400> ram;  // the nametable and its attributes
    };
    std::vector<Screen> drawn;
    bool ok = true;
    for (const int at : screens) {
        nes.setBanks(banks);
        nes.poke(kMetroidMapX, static_cast<uint8_t>(at & 31));
        nes.poke(kMetroidMapY, static_cast<uint8_t>(at >> 5));
        nes.poke(kMetroidRoomNumber, metroidRoomAt(nes, at & 31, at >> 5));
        if (!(ok = callRoutine(nes, kMetroidSetupRoom))) break;
        Screen s{at, {}};
        const uint16_t ram = static_cast<uint16_t>(nes.peek(kMetroidRoomRamHigh) << 8);
        for (size_t i = 0; i < s.ram.size(); ++i) s.ram[i] = nes.peek(static_cast<uint16_t>(ram + i));
        drawn.push_back(s);
    }
    std::string error;
    const bool restored = nes.loadState(state, &error);
    nes.holdInterrupts(false);
    if (!ok || !restored || drawn.empty()) return false;

    // The picture covers the area's screens, from the top left one (as the camera counts).
    int left, top;
    metroidCorner(screens, &left, &top);
    int right = 0, bottom = 0;
    for (const Screen& s : drawn) right = std::max(right, (s.at & 31) + 1), bottom = std::max(bottom, (s.at >> 5) + 1);
    const int width = (right - left) * 256, height = (bottom - top) * 240;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (const Screen& s : drawn) {
        const int x0 = ((s.at & 31) - left) * 256, y0 = ((s.at >> 5) - top) * 240;
        for (int row = 0; row < 30; ++row)
            for (int col = 0; col < 32; ++col) {
                const uint8_t attr = s.ram[static_cast<size_t>(0x3C0 + (row / 4) * 8 + col / 4)];
                const int shift = ((row / 2) & 1) * 4 + ((col / 2) & 1) * 2;
                nesTile(nes, s.ram[static_cast<size_t>(row * 32 + col)], (attr >> shift) & 3, pixels, width, x0 + col * 8, y0 + row * 8);
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, nesBackdrop(nes), name));
    return true;
}

bool metroidCamera(Console& c, LevelCamera& camera) {
    Nes& nes = static_cast<Nes&>(c);
    camera.level = metroidName(c);
    if (camera.level.empty()) return false;
    // The map position is the screen the scroll starts from; it goes on to the right (or
    // down) of it.
    const std::vector<int> screens = metroidAreaScreens(nes);
    if (screens.empty()) return false;
    int left, top;
    metroidCorner(screens, &left, &top);
    // Scrolling right (3) or down (1), the map position is the screen coming in at the
    // right or the bottom once the scroll is under way; left (2) or up (0), the one at the
    // left or the top.
    const int dir = nes.peek(kMetroidScrollDir) & 3;
    const int scrollX = nes.peek(kMetroidScrollX), scrollY = nes.peek(kMetroidScrollY);
    if (dir >= 2) {
        camera.x = (nes.peek(kMetroidMapX) - (dir == 3 && scrollX ? 1 : 0) - left) * 256 + scrollX;
        camera.y = (nes.peek(kMetroidMapY) - top) * 240;
    } else {
        camera.x = (nes.peek(kMetroidMapX) - left) * 256;
        camera.y = (nes.peek(kMetroidMapY) - (dir == 1 && scrollY ? 1 : 0) - top) * 240 + scrollY;
    }
    camera.width = 256;
    camera.height = 240;
    return true;
}

// ---- Mega Man 2.

constexpr uint16_t kMegaManStage = 0x002A, kMegaManScreen = 0x0020, kMegaManScrollX = 0x001F;
constexpr uint16_t kMegaManSection = 0x0038, kMegaManSectionFirst = 0x0014, kMegaManSectionLast = 0x0015;
constexpr uint16_t kMegaManSections = 0xB400;
constexpr int kMegaManScreenHeight = 240;

bool isMegaMan2(const Nes& nes) {
    // The fixed bank's routine that reads a stage's sections (lda $2A, and #7, jsr $C000,
    // lda $B400,y).
    const uint8_t code[] = {0xA5, 0x2A, 0x29, 0x07, 0x20, 0x00, 0xC0, 0xB9, 0x00, 0xB4};
    for (size_t i = 0; i < sizeof code; ++i)
        if (nes.peek(static_cast<uint16_t>(0xC7A4 + i)) != code[i]) return false;
    return true;
}

struct MegaManScreen {
    int number, x, y;  // in screens
};

// The stage's screens, where each one is. Empty when not in a stage. A Wily stage (8 to
// 13) is in the bank of the Robot Master's stage 8 below it, after it: its sections follow
// that stage's in the table, and its screens' numbers follow that stage's screens.
std::vector<MegaManScreen> megaManLayout(Nes& nes) {
    std::vector<MegaManScreen> screens;
    const int stage = nes.peek(kMegaManStage);
    if (stage > 13) return screens;
    const nes::Mapper::Banks banks = nes.banks();
    mapBank16(nes, stage & 7);
    // In a stage: the section being played is where the game says, as long as the table.
    const int section = nes.peek(kMegaManSection), first = nes.peek(kMegaManSectionFirst), last = nes.peek(kMegaManSectionLast);
    const int screen = nes.peek(kMegaManScreen);
    const bool playing = section < 0x40 && first <= screen && screen <= last &&
                         last - first == (nes.peek(static_cast<uint16_t>(kMegaManSections + section)) & 0x1F);
    int x = 0, y = 0, number = 0;
    // A stage ends with a section that leads nowhere; a Wily stage starts after the first.
    int skip = stage > 7 ? 1 : 0;
    for (int s = 0; playing && s < 0x40 && number < 0x40; ++s) {
        const uint8_t b = nes.peek(static_cast<uint16_t>(kMegaManSections + s));
        if (b == 0xFF) break;
        const bool lastOne = (b & 0xE0) == 0;
        if (skip) {
            number += (b & 0x1F) + 1;
            if (lastOne) --skip;
            continue;
        }
        for (int i = 0; i <= (b & 0x1F) && number < 0x40; ++i) {
            if (i) ++x;
            screens.push_back({number++, x, y});
        }
        if (b & 0x20) ++x;
        else if (b & 0x40) ++y;
        else if (b & 0x80) --y;
        else break;
    }
    // The section being played must be the stage's (else it is another stage's table).
    if (playing && stage > 7) {
        bool found = false;
        for (const MegaManScreen& m : screens) found = found || m.number == screen;
        if (!found) screens.clear();
    }
    nes.setBanks(banks);
    return screens;
}

std::string megaManName(Console& c) {
    Nes& nes = static_cast<Nes&>(c);
    if (megaManLayout(nes).empty()) return {};
    static const char* const stages[] = {"Heat Man", "Air Man", "Wood Man", "Bubble Man", "Quick Man", "Flash Man", "Metal Man", "Crash Man"};
    const int stage = nes.peek(kMegaManStage);
    if (stage > 7) return "Castillo de Wily " + std::to_string(stage - 7);
    return std::string("Fase de ") + stages[stage];
}

bool readMegaMan2(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Nes& nes = static_cast<Nes&>(c);
    const std::vector<MegaManScreen> layout = megaManLayout(nes);
    if (layout.empty()) return false;
    const std::string name = megaManName(c);
    int left = 0, top = 0, right = 0, bottom = 0;
    for (const MegaManScreen& s : layout)
        left = std::min(left, s.x), top = std::min(top, s.y), right = std::max(right, s.x + 1), bottom = std::max(bottom, s.y + 1);
    const int width = (right - left) * 256, height = (bottom - top) * kMegaManScreenHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    const nes::Mapper::Banks banks = nes.banks();
    mapBank16(nes, nes.peek(kMegaManStage) & 7);
    for (const MegaManScreen& s : layout) {
        const int x0 = (s.x - left) * 256, y0 = (s.y - top) * kMegaManScreenHeight;
        for (int col = 0; col < 8; ++col)
            for (int row = 0; row < 8; ++row) {
                const uint8_t block = nes.peek(static_cast<uint16_t>(0x8500 + s.number * 64 + col * 8 + row));
                const uint8_t attr = nes.peek(static_cast<uint16_t>(0x8400 + block));
                for (int q = 0; q < 4; ++q) {
                    // Top left, bottom left, top right, bottom right.
                    const int qx = q >> 1, qy = q & 1;
                    const uint8_t tile = nes.peek(static_cast<uint16_t>(0x8000 + block * 4 + q));
                    const int palette = (attr >> (qy * 4 + qx * 2)) & 3;
                    for (int t = 0; t < 4; ++t) {
                        const int tx = t >> 1, ty = t & 1;  // 4n top left, 4n+1 bottom left...
                        const int px = col * 32 + qx * 16 + tx * 8, py = row * 32 + qy * 16 + ty * 8;
                        if (py >= kMegaManScreenHeight) continue;
                        nesTile(nes, static_cast<uint8_t>(tile * 4 + t), palette, pixels, width, x0 + px, y0 + py);
                    }
                }
            }
    }
    nes.setBanks(banks);
    scenes.push_back(gameScene(std::move(pixels), width, height, nesBackdrop(nes), name));
    return true;
}

bool megaManCamera(Console& c, LevelCamera& camera) {
    Nes& nes = static_cast<Nes&>(c);
    const std::vector<MegaManScreen> layout = megaManLayout(nes);
    if (layout.empty()) return false;
    camera.level = megaManName(c);
    int left = 0, top = 0;
    for (const MegaManScreen& s : layout) left = std::min(left, s.x), top = std::min(top, s.y);
    const int screen = nes.peek(kMegaManScreen);
    for (const MegaManScreen& s : layout)
        if (s.number == screen) {
            camera.x = (s.x - left) * 256 + nes.peek(kMegaManScrollX);
            camera.y = (s.y - top) * kMegaManScreenHeight;
        }
    camera.width = 256;
    camera.height = kMegaManScreenHeight;
    return true;
}


// ---- Super Mario Bros. 3.

constexpr uint16_t kSmb3TileMem = 0x6000, kSmb3Tileset = 0x070A, kSmb3PageC000 = 0x071F, kSmb3World = 0x0727;
constexpr uint16_t kSmb3Width = 0x0022, kSmb3Vertical = 0x03EF, kSmb3Layout = 0x0061;
constexpr uint16_t kSmb3Objects = 0x0065, kSmb3ObjectsOrig = 0x7D7B;
constexpr uint16_t kSmb3PatternBanks = 0x0719;
constexpr uint16_t kSmb3ScrollX = 0x00FD, kSmb3ScreenX = 0x0012, kSmb3ScreenY = 0x0013, kSmb3LevelScrollY = 0x0543;
// The world map's 9 rows (and the frame round them) are rows 16 to 26 of Tile_Mem.
constexpr int kSmb3MapRows = 11, kSmb3MapFirstRow = 16, kSmb3LevelRows = 27, kSmb3VerticalRows = 15;

// The 8 KB bank `bank` of the program at A000-BFFF (the state is put back by the caller).
void mapBank8(Nes& nes, int bank) {
    nes::Mapper::Banks b = nes.banks();
    b.prg[1] = static_cast<uint32_t>(bank) * 0x2000;
    nes.setBanks(b);
}

// `bytes` in the 8 KB bank `bank` (mapped at A000): their address, 0 if not there.
uint16_t findInBank8(Nes& nes, int bank, std::initializer_list<int> bytes) {
    const nes::Mapper::Banks saved = nes.banks();
    mapBank8(nes, bank);
    const std::vector<int> pattern(bytes);
    uint16_t found = 0;
    for (uint32_t at = 0xA000; !found && at + pattern.size() <= 0xC000; ++at) {
        size_t i = 0;
        while (i < pattern.size() && nes.peek(static_cast<uint16_t>(at + i)) == pattern[i]) ++i;
        if (i == pattern.size()) found = static_cast<uint16_t>(at);
    }
    nes.setBanks(saved);
    return found;
}

uint16_t peekWord(const Nes& nes, uint16_t at) { return static_cast<uint16_t>(nes.peek(at) | nes.peek(static_cast<uint16_t>(at + 1)) << 8); }

// The banks (of 8 KB) with each tileset's 16x16 tiles (PAGE_A000_ByTileset, but the map's in
// 12): 256 tiles' top left 8x8 patterns, then bottom left, top right, bottom right, at A000.
constexpr int kSmb3LayoutBank[] = {12, 15, 21, 16, 17, 19, 18, 18, 18, 20, 23, 19, 17, 19, 13};

bool isSmb3(Nes& nes) {
    // The plains' tiles where bank 15 starts, and the world map's in bank 12.
    return nes.banks().prg[3] >= 0x2000 * 31 && findInBank8(nes, 15, {0xFC, 0x3B, 0xFF, 0x05, 0x05, 0xE8}) == 0xA000 &&
           findInBank8(nes, 12, {0x02, 0xB4, 0xB4, 0xB4, 0x03, 0x45, 0x47, 0x45, 0x04, 0x45, 0x05, 0x45}) != 0;
}

bool smb3OnMap(const Nes& nes) { return nes.peek(kSmb3Tileset) == 0 && nes.peek(kSmb3PageC000) == 0x0A; }
bool smb3InLevel(const Nes& nes) {
    const int tileset = nes.peek(kSmb3Tileset);
    const uint16_t layout = peekWord(nes, kSmb3Layout);
    return tileset >= 1 && tileset <= 14 && layout >= 0xA000 && layout < 0xC000;
}

// The world's map (bank 12): 16x9 tiles a screen, screen after screen, until FF. The
// address of the world's first.
uint16_t smb3MapLayout(Nes& nes, int world) {
    // W1_Map_Layout's first row; Map_Tile_Layouts is the word table that points to it.
    const uint16_t w1 = findInBank8(nes, 12, {0x02, 0xB4, 0xB4, 0xB4, 0x03, 0x45, 0x47, 0x45, 0x04, 0x45, 0x05, 0x45});
    if (!w1) return 0;
    const uint16_t table = findInBank8(nes, 12, {w1 & 0xFF, w1 >> 8});
    if (!table) return 0;
    const nes::Mapper::Banks saved = nes.banks();
    mapBank8(nes, 12);
    const uint16_t at = peekWord(nes, static_cast<uint16_t>(table + world * 2));
    nes.setBanks(saved);
    return at;
}

// The level's name: its world, and its number as the map shows it ("Mundo 1-3"), found
// from where the world's tables (bank 12: Map_ByRowType, Map_ByScrCol, Map_ObjSets, each a
// word per world, 18 bytes apart) put its objects (their pointer stays at 0065 while it is
// played; the layout's moves on) on the map; else what it is (a fortress, an airship...).
std::string smb3Name(Nes& nes) {
    const int world = std::min(nes.peek(kSmb3World), uint8_t{8});
    const std::string worldName = world == 8 ? "Mundo 9" : "Mundo " + std::to_string(world + 1);
    if (smb3OnMap(nes)) return worldName + ": mapa";
    if (!smb3InLevel(nes)) return {};
    uint16_t objects = peekWord(nes, kSmb3Objects);
    const uint16_t original = peekWord(nes, kSmb3ObjectsOrig);
    std::string part;
    if (original >= 0x8000 && original != objects) objects = original, part = " (zona secreta)";

    // W1_ByRowType's first bytes; Map_ByRowType points to it.
    const uint16_t w1Rows = findInBank8(nes, 12, {0x21, 0x23, 0x23, 0x21, 0x23, 0x44, 0x43, 0x43, 0x44, 0x47});
    const uint16_t byRowType = w1Rows ? findInBank8(nes, 12, {w1Rows & 0xFF, w1Rows >> 8}) : 0;
    const uint16_t mapLayout = smb3MapLayout(nes, world);
    std::string name;
    if (byRowType && mapLayout) {
        const nes::Mapper::Banks saved = nes.banks();
        mapBank8(nes, 12);
        const uint16_t initIndex = peekWord(nes, static_cast<uint16_t>(byRowType - 18 + world * 2));
        const uint16_t rows = peekWord(nes, static_cast<uint16_t>(byRowType + world * 2));
        const uint16_t cols = peekWord(nes, static_cast<uint16_t>(byRowType + 18 + world * 2));
        const uint16_t objectSets = peekWord(nes, static_cast<uint16_t>(byRowType + 36 + world * 2));
        const int count = cols > rows ? cols - rows : 0;
        for (int i = 0; i < count && i < 64 && name.empty(); ++i) {
            if (peekWord(nes, static_cast<uint16_t>(objectSets + i * 2)) != objects) continue;
            int screen = 0;
            for (int s = 0; s < 4; ++s)
                if (nes.peek(static_cast<uint16_t>(initIndex + s)) <= i) screen = s;
            const int row = (nes.peek(static_cast<uint16_t>(rows + i)) >> 4) - 2, col = nes.peek(static_cast<uint16_t>(cols + i)) & 0x0F;
            if (row < 0 || row >= kSmb3MapRows) continue;
            const int tile = nes.peek(static_cast<uint16_t>(mapLayout + screen * 144 + row * 16 + col));
            // The panels with a level's number: 03 is 1, ... 0C is 10.
            if (tile >= 0x03 && tile <= 0x0C) name = worldName + "-" + std::to_string(tile - 2);
        }
        nes.setBanks(saved);
    }
    if (name.empty()) {
        static const char* const kinds[] = {"",       "llanura", "fortaleza", "colinas", "cielo",    "tuberías", "agua", "casa de Toad",
                                            "tuberías", "desierto", "barco volador", "gigantes", "hielo", "nubes", "subterráneo"};
        name = worldName + ": " + kinds[nes.peek(kSmb3Tileset)] + " " + std::to_string(objects & 0x1FFF);
    }
    return name + part;
}

// An 8x8 background tile with the CHR banks the game maps for the picture above the status
// bar (PatTable_BankSel, 0719: 2 KB at 0000 and at 0800, in 1 KB units), not the status
// bar's, which may be mapped now.
void smb3Tile(const Nes& nes, uint8_t tile, int palette, std::vector<uint32_t>& out, int width, int x, int y) {
    const uint32_t bank = nes.peek(static_cast<uint16_t>(kSmb3PatternBanks + (tile >> 7)));
    const uint32_t base = bank * 0x400 + (tile & 0x7F) * 16;
    const nes::Ppu& ppu = nes.ppu();
    for (int ty = 0; ty < 8; ++ty) {
        const uint8_t lo = nes.chrByte(base + static_cast<uint32_t>(ty)), hi = nes.chrByte(base + static_cast<uint32_t>(ty) + 8);
        for (int tx = 0; tx < 8; ++tx) {
            const int v = ((lo >> (7 - tx)) & 1) | ((hi >> (7 - tx)) & 1) << 1;
            if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = ppu.colour(ppu.memory(static_cast<uint16_t>(0x3F00 + palette * 4 + v)));
        }
    }
}

bool readSmb3(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Nes& nes = static_cast<Nes&>(c);
    const std::string name = smb3Name(nes);
    if (name.empty()) return false;
    const bool map = smb3OnMap(nes);
    const bool vertical = !map && nes.peek(kSmb3Vertical) != 0;
    const int tileset = nes.peek(kSmb3Tileset);
    int screens = nes.peek(kSmb3Width) + 1;
    if (map) {
        // As many as the world's map has.
        const uint16_t layout = smb3MapLayout(nes, std::min(nes.peek(kSmb3World), uint8_t{8}));
        const nes::Mapper::Banks saved = nes.banks();
        mapBank8(nes, 12);
        screens = 0;
        while (screens < 4 && layout && nes.peek(static_cast<uint16_t>(layout + screens * 144)) != 0xFF) ++screens;
        nes.setBanks(saved);
    }
    screens = std::max(1, std::min(screens, vertical ? 16 : 15));
    const int rows = map ? kSmb3MapRows : vertical ? kSmb3VerticalRows : kSmb3LevelRows;
    const int stride = vertical ? 16 * kSmb3VerticalRows : 16 * kSmb3LevelRows;  // a screen's tiles in Tile_Mem
    const int width = vertical ? 256 : screens * 256, height = vertical ? screens * rows * 16 : rows * 16;

    // The tileset's 16x16 tiles.
    uint8_t parts[4][256];
    const nes::Mapper::Banks saved = nes.banks();
    mapBank8(nes, kSmb3LayoutBank[tileset]);
    for (int p = 0; p < 4; ++p)
        for (int t = 0; t < 256; ++t) parts[p][t] = nes.peek(static_cast<uint16_t>(0xA000 + p * 256 + t));
    nes.setBanks(saved);

    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int s = 0; s < screens; ++s)
        for (int row = 0; row < rows; ++row)
            for (int col = 0; col < 16; ++col) {
                const int at = s * stride + (row + (map ? kSmb3MapFirstRow : 0)) * 16 + col;
                const uint8_t tile = nes.peek(static_cast<uint16_t>(kSmb3TileMem + at));
                const int x = (vertical ? 0 : s * 256) + col * 16, y = (vertical ? s * rows * 16 : 0) + row * 16;
                // A tile's palette: its top two bits.
                const int palette = tile >> 6;
                smb3Tile(nes, parts[0][tile], palette, pixels, width, x, y);
                smb3Tile(nes, parts[1][tile], palette, pixels, width, x, y + 8);
                smb3Tile(nes, parts[2][tile], palette, pixels, width, x + 8, y);
                smb3Tile(nes, parts[3][tile], palette, pixels, width, x + 8, y + 8);
            }
    scenes.push_back(gameScene(std::move(pixels), width, height, nesBackdrop(nes), name));
    return true;
}

bool smb3Camera(Console& c, LevelCamera& camera) {
    Nes& nes = static_cast<Nes&>(c);
    camera.level = smb3Name(nes);
    if (camera.level.empty()) return false;
    camera.width = 256;
    if (smb3OnMap(nes)) {
        camera.x = nes.peek(kSmb3ScreenX) * 256 + nes.peek(kSmb3ScrollX);
        camera.y = 0;
        camera.height = kSmb3MapRows * 16;
        return true;
    }
    // Above the status bar: 192 lines of the level.
    camera.height = 192;
    if (nes.peek(kSmb3Vertical)) {
        camera.x = 0;
        camera.y = nes.peek(kSmb3ScreenY) * kSmb3VerticalRows * 16 + nes.peek(kSmb3LevelScrollY);
    } else {
        camera.x = nes.peek(kSmb3ScreenX) * 256 + nes.peek(kSmb3ScrollX);
        camera.y = nes.peek(kSmb3LevelScrollY);
    }
    return true;
}

}  // namespace

const LevelGame kZelda = {
    "The Legend of Zelda",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isZelda(*nes);
    },
    zeldaName,
    readZelda,
    zeldaCamera,
};

const LevelGame kMetroid = {
    "Metroid",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMetroid(*nes);
    },
    metroidName,
    readMetroid,
    metroidCamera,
};
const LevelGame kMegaMan2 = {
    "Mega Man 2",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMegaMan2(*nes);
    },
    megaManName,
    readMegaMan2,
    megaManCamera,
};

const LevelGame kSuperMarioBros3 = {
    "Super Mario Bros. 3",
    [](Console& c) {
        Nes* nes = dynamic_cast<Nes*>(&c);
        return nes && isSmb3(*nes);
    },
    [](Console& c) { return smb3Name(static_cast<Nes&>(c)); },
    readSmb3,
    smb3Camera,
};

}  // namespace plumnin
