// Level readers for Super Nintendo games (level_reader.h): the level as the game keeps it
// decompressed in work RAM, its 16x16 blocks drawn with the tiles in VRAM and the colours in
// CGRAM at this moment.
//
//   Super Metroid: the whole area being played (Crateria, Brinstar...), read from the
//   cartridge: every room the doors lead to from the Landing Site (its header in bank 8F:
//   area, place on the area's map in screens of 16x16 blocks, size, doors), drawn where the
//   area's map puts it, in the state the room starts in. A room's level data (compressed;
//   the block words of the front layer, a byte each for what the blocks do, and the back
//   layer's words when the room has its own) is drawn with its tileset (from 8F:E6A2, 9
//   bytes each: the blocks' four tile map words, the 4bpp tiles and the palette, all
//   compressed), over the blocks and tiles every tileset shares (B9:A09D and B9:8000). A
//   block word: its number in the low 10 bits, bit 10 flips it across, bit 11 upside down.
//   An area larger than 48 million pixels is drawn at half size. The far backgrounds from the
//   library (what's behind a room without its own back layer) are left out. On other
//   cartridges than the American one, and in Ceres (but not its rooms drawn in mode 7), only
//   the room being played, as the game has it in work RAM: its blocks
//   at 7F:0002, its size in blocks at 7E:07A5 and 07A7, the blocks' tiles at 7E:A000.
//
//   Yoshi's Island: the room being played, up to 16x8 screens of 16x16 tiles of 16x16
//   pixels. Which screen of the 16x8 is where in 7F:8000 (a byte each at 70:0CAA, bit 7
//   for none), each one's tiles there (a word each, row by row: its page in the high byte),
//   and each tile's four tile map words in the ROM (from 18:B3F2, where the page's word at
//   18:B2A4 says, 8 bytes a tile).
//
//   Super Mario World: the level being played. Its Map16 tiles' numbers at 7E:C800 (low
//   byte) and 7F:C800 (high byte), a screen at a time (16 wide and 27 tall in a level that
//   scrolls sideways; 16x16 in one that goes up, two screens a row); each Map16 tile's four
//   tiles (top left, bottom left, top right, bottom right) where the pointers at 7E:0FBE
//   say, in bank 0D. On the overworld, the map as it is in VRAM: its two backgrounds' 64x64
//   tile maps, the paths and levels over the land (the main map, or all the submaps).
//
//   Super Castlevania IV: the block being played. Up to 16x8 screens of 8x8 blocks of 32x32
//   at 7E:8000 (a word each, row by row, 80 bytes a screen and 800 a row of screens: the
//   block's number in the low byte, bit 15 flips it across, bit 14 upside down), each block's
//   4x4 tile map words at 7E:6000 (32 bytes a block), and the part of them the camera goes
//   over at 7E:00A0 (left, right, top and bottom of the camera). Its name, as the marquee at
//   the top of the screen has it (BLOCK 1-1).
//
//   Donkey Kong Country: the level being played, read from the ROM. A column of 16 blocks of
//   32x32 after another (a word each: the block's number, bit 14 flips it across, bit 15
//   upside down) from where 7E:00D3 points (its bank at 00D5), each block's 4x4 tile map words
//   in the same bank from 7E:1B11 (32 bytes a block, row by row), as wide as the camera goes
//   (7E:1B25, its right). The level's number at 7E:003E, its name in the table the map uses
//   (bank B8).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

#include "level_reader_games.h"
#include "snes/snes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// The VRAM's tiles and the CGRAM's colours as they are now, drawn 8x8 at a time.
struct SnesArt {
    const Snes& snes;
    uint16_t charBase;  // words
    int bpp;            // 2 or 4
    SnesArt(const Snes& s, int bg, int bitsPerPixel) : snes(s), charBase(s.ppu().charBaseMid(bg)), bpp(bitsPerPixel) {}

    // A tile map word (tile in bits 0-9, palette 10-12, flips 14 and 15) at (x, y),
    // flipped once more if asked. Colour 0 is left as it was (transparent).
    void tile(uint16_t word, bool flipX, bool flipY, std::vector<uint32_t>& out, int width, int x, int y) const {
        const snes::Ppu& ppu = snes.ppu();
        const int number = word & 0x3FF, palette = (word >> 10) & 7;
        const bool fx = ((word & 0x4000) != 0) != flipX, fy = ((word & 0x8000) != 0) != flipY;
        const uint16_t base = static_cast<uint16_t>(charBase + number * (bpp * 4));
        for (int ty = 0; ty < 8; ++ty) {
            const int sy = fy ? 7 - ty : ty;
            const uint16_t p01 = ppu.vramWord(static_cast<uint16_t>(base + sy));
            const uint16_t p23 = bpp == 4 ? ppu.vramWord(static_cast<uint16_t>(base + 8 + sy)) : 0;
            for (int tx = 0; tx < 8; ++tx) {
                const int bit = 7 - (fx ? 7 - tx : tx);
                const int v = ((p01 >> bit) & 1) | ((p01 >> (bit + 8)) & 1) << 1 | ((p23 >> bit) & 1) << 2 | ((p23 >> (bit + 8)) & 1) << 3;
                if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = ppu.argb(ppu.cgramColor(palette * (1 << bpp) + v));
            }
        }
    }
    uint32_t backdrop() const { return snes.ppu().argb(snes.ppu().cgramColor(0)); }
};

uint16_t wramWord(const Snes& s, uint32_t at) { return static_cast<uint16_t>(s.wramByte(at) | s.wramByte(at + 1) << 8); }

bool titleIs(Console& c, const char* title) {
    const Snes* s = dynamic_cast<const Snes*>(&c);
    if (!s) return false;
    std::string t = s->title();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t == title;
}

// ---- Super Metroid.

constexpr const char* kMetroidAreas[] = {"Crateria", "Brinstar", "Norfair", "Wrecked Ship", "Maridia", "Tourian", "Ceres", "Debug"};

// In a room: the game state at 7E:0998 is 7 (the room starting) to 0x12 (playing, paused...).
// 8 is playing; the rest in that range keep the room as it is.
bool metroidPlaying(const Snes& s) {
    const int state = wramWord(s, 0x0998);
    return state >= 0x07 && state <= 0x12 && state != 0x0A && state != 0x0B;
}

struct MetroidRoom {
    int area = 0, mapX = 0, mapY = 0, width = 0, height = 0;  // width and height in blocks
    uint16_t header = 0;
};

bool metroidRoom(Snes& s, MetroidRoom& r) {
    // Not the rooms drawn in mode 7 (Ceres' that turn): their tiles are kept otherwise.
    if (!metroidPlaying(s) || s.ppu().modeMid() == 7) return false;
    r.header = wramWord(s, 0x079B);
    r.area = s.wramByte(0x079F);
    r.width = wramWord(s, 0x07A5);
    r.height = wramWord(s, 0x07A7);
    if (r.area > 7 || r.width <= 0 || r.height <= 0 || r.width > 16 * 16 || r.height > 16 * 16 || r.width * r.height > 0x3200) return false;
    r.mapX = s.peek(0x8F0000u | static_cast<uint16_t>(r.header + 2));
    r.mapY = s.peek(0x8F0000u | static_cast<uint16_t>(r.header + 3));
    return true;
}

std::string metroidRoomName(Snes& s, const MetroidRoom& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s, sala %02X (%d,%d)", kMetroidAreas[r.area], s.peek(0x8F0000u | r.header), r.mapX, r.mapY);
    return buf;
}

// The areas drawn whole: all but Ceres and the debug one, on the cartridge the tables were
// checked on (the American and Japanese one: the Landing Site's header at 8F:91F8 and the
// first tileset at 8F:E6A2 where they are there). Elsewhere, the room being played.
bool metroidWholeArea(Snes& s, const MetroidRoom& r) {
    const bool known = s.peek(0x8F91F9) == 0 && s.peek(0x8F91FA) == 23 && s.peek(0x8F91FC) == 9 && s.peek(0x8FE6A2) == 0xF6 &&
                       s.peek(0x8FE6A3) == 0xB6 && s.peek(0x8FE6A4) == 0xC1;
    return known && r.area < 6;
}

std::string metroidName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    MetroidRoom r;
    if (!metroidRoom(s, r)) return {};
    return metroidWholeArea(s, r) ? kMetroidAreas[r.area] : metroidRoomName(s, r);
}

// The cartridge, read through the bus (LoROM: banks 80-FF, 8000-FFFF).
struct MetroidRom {
    Snes& s;
    uint8_t u8(uint32_t at) const { return s.peek(at); }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u24(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u8(at + 2) << 16); }
    // The next address, over to the next bank at its end.
    static uint32_t next(uint32_t at) { return (at & 0xFFFF) == 0xFFFF ? ((at & 0xFF0000) + 0x18000) : at + 1; }
    // The game's compression: a command in the top 3 bits and a length (+1) in the low 5, or
    // (top 3 bits all set) a command in the next 3 and a 10-bit length. 0 bytes as they are, 1
    // a byte repeated, 2 two bytes in turn, 3 a byte counting up, 4 and 5 bytes already out
    // (from where a word says; 5 inverted), 6 and 7 the same from a byte back. FF ends.
    std::vector<uint8_t> decompress(uint32_t at) const {
        std::vector<uint8_t> out;
        auto get = [&]() {
            const uint8_t v = u8(at);
            at = next(at);
            return v;
        };
        for (;;) {
            const uint8_t b = get();
            if (b == 0xFF || out.size() > 0x10000) break;
            int cmd, n;
            if ((b & 0xE0) == 0xE0) {
                cmd = (b >> 2) & 7;
                n = ((b & 3) << 8 | get()) + 1;
            } else {
                cmd = b >> 5;
                n = (b & 0x1F) + 1;
            }
            if (cmd == 0) {
                for (int i = 0; i < n; ++i) out.push_back(get());
            } else if (cmd == 1) {
                const uint8_t v = get();
                out.insert(out.end(), static_cast<size_t>(n), v);
            } else if (cmd == 2) {
                const uint8_t a = get(), b2 = get();
                for (int i = 0; i < n; ++i) out.push_back(i & 1 ? b2 : a);
            } else if (cmd == 3) {
                const uint8_t v = get();
                for (int i = 0; i < n; ++i) out.push_back(static_cast<uint8_t>(v + i));
            } else {
                size_t from;
                if (cmd < 6) {
                    const uint8_t lo = get();
                    from = static_cast<size_t>(lo | get() << 8);
                } else {
                    const size_t back = get();
                    if (back > out.size()) break;
                    from = out.size() - back;
                }
                const uint8_t x = (cmd & 1) ? 0xFF : 0;
                for (int i = 0; i < n; ++i) out.push_back(from + static_cast<size_t>(i) < out.size() ? out[from + static_cast<size_t>(i)] ^ x : 0);
            }
        }
        return out;
    }
};

struct MetroidAreaRoom {
    uint16_t header = 0;
    int mapX = 0, mapY = 0, width = 0, height = 0;  // in screens
    uint32_t level = 0;
    int tileset = 0;
    uint16_t layer2Scroll = 0;
};

// Every room of an area, found going through the doors from the Landing Site, in the
// state each starts in (the one after the list of conditions, E5E6).
std::vector<MetroidAreaRoom> metroidAreaRooms(Snes& s, int area) {
    const MetroidRom r{s};
    std::vector<MetroidAreaRoom> rooms;
    std::vector<uint16_t> todo = {0x91F8};
    std::vector<bool> seen(0x10000, false);
    while (!todo.empty()) {
        const uint16_t header = todo.back();
        todo.pop_back();
        if (seen[header]) continue;
        seen[header] = true;
        const uint32_t h = 0x8F0000u | header;
        uint32_t p = h + 11;
        bool found = false;
        for (int guard = 0; guard < 16; ++guard) {
            const uint16_t cond = r.u16(p);
            if (cond == 0xE5E6) {
                found = true;
                p += 2;
                break;
            }
            p += cond == 0xE612 || cond == 0xE629 ? 5 : cond == 0xE5EB ? 6 : 4;
        }
        if (!found) continue;
        if (r.u8(h + 1) == area) {
            MetroidAreaRoom m;
            m.header = header;
            m.mapX = r.u8(h + 2), m.mapY = r.u8(h + 3), m.width = r.u8(h + 4), m.height = r.u8(h + 5);
            m.level = r.u24(p);
            m.tileset = r.u8(p + 3);
            m.layer2Scroll = r.u16(p + 12);
            if (m.width > 0 && m.height > 0 && m.width <= 16 && m.height <= 16) rooms.push_back(m);
        }
        // The doors (pointers into bank 83; the list ends at a word below 8000).
        for (uint32_t d = 0x8F0000u | r.u16(h + 9);; d += 2) {
            const uint16_t door = r.u16(d);
            if (door < 0x8000) break;
            const uint16_t to = r.u16(0x830000u | door);
            if (to >= 0x91F8 && !seen[to]) todo.push_back(to);
        }
    }
    return rooms;
}

constexpr int64_t kMetroidMaxPixels = 48ll << 20;

struct MetroidBounds {
    int left = 0, top = 0, right = 0, bottom = 0, shift = 0;
};

MetroidBounds metroidBounds(const std::vector<MetroidAreaRoom>& rooms) {
    MetroidBounds b;
    if (rooms.empty()) return b;
    b.left = b.top = 1 << 30;
    b.right = b.bottom = -(1 << 30);
    for (const MetroidAreaRoom& m : rooms) {
        b.left = std::min(b.left, m.mapX), b.top = std::min(b.top, m.mapY);
        b.right = std::max(b.right, m.mapX + m.width), b.bottom = std::max(b.bottom, m.mapY + m.height);
    }
    b.shift = static_cast<int64_t>(b.right - b.left) * (b.bottom - b.top) * 256 * 256 > kMetroidMaxPixels ? 1 : 0;
    return b;
}

// A tileset as the game puts it in VRAM and at 7E:A000: the shared tiles at 0x280 (under
// the tileset's own, which can be large enough to cover them), the shared blocks first and
// the tileset's from block 0x100 (or all 0x400 of them, in Ceres).
struct MetroidTileset {
    std::vector<uint8_t> tiles;  // 0x400 tiles of 8x8 colour numbers
    std::vector<uint8_t> table;  // 0x400 blocks of four tile map words
    uint32_t palette[128] = {};
};

MetroidTileset metroidTileset(Snes& s, int number) {
    const MetroidRom r{s};
    MetroidTileset t;
    const uint32_t e = 0x8FE6A2u + static_cast<uint32_t>(number) * 9;
    std::vector<uint8_t> vram(0x8000, 0);
    const std::vector<uint8_t> shared = r.decompress(0xB98000);
    std::copy_n(shared.begin(), std::min<size_t>(shared.size(), 0x3000), vram.begin() + 0x5000);
    const std::vector<uint8_t> own = r.decompress(r.u24(e + 3));
    std::copy_n(own.begin(), std::min<size_t>(own.size(), vram.size()), vram.begin());
    t.table.assign(0x2000, 0);
    const std::vector<uint8_t> sharedBlocks = r.decompress(0xB9A09D);
    std::copy_n(sharedBlocks.begin(), std::min<size_t>(sharedBlocks.size(), 0x800), t.table.begin());
    const std::vector<uint8_t> blocks = r.decompress(r.u24(e));
    if (blocks.size() >= 0x2000)
        std::copy_n(blocks.begin(), 0x2000, t.table.begin());
    else
        std::copy_n(blocks.begin(), std::min<size_t>(blocks.size(), 0x1800), t.table.begin() + 0x800);
    t.tiles.assign(0x400 * 64, 0);
    for (int n = 0; n < 0x400; ++n)
        for (int y = 0; y < 8; ++y) {
            const size_t b = static_cast<size_t>(n) * 32;
            const uint8_t p0 = vram[b + y * 2], p1 = vram[b + y * 2 + 1], p2 = vram[b + 16 + y * 2], p3 = vram[b + 16 + y * 2 + 1];
            for (int x = 0; x < 8; ++x) {
                const int bit = 7 - x;
                t.tiles[static_cast<size_t>(n * 64 + y * 8 + x)] =
                    static_cast<uint8_t>((p0 >> bit & 1) | (p1 >> bit & 1) << 1 | (p2 >> bit & 1) << 2 | (p3 >> bit & 1) << 3);
            }
        }
    const std::vector<uint8_t> pal = r.decompress(r.u24(e + 6));
    for (int i = 0; i < 128 && static_cast<size_t>(i * 2 + 1) < pal.size(); ++i) {
        const int v = pal[static_cast<size_t>(i * 2)] | pal[static_cast<size_t>(i * 2 + 1)] << 8;
        t.palette[i] = 0xFF000000u | static_cast<uint32_t>((v & 31) * 255 / 31) << 16 | static_cast<uint32_t>((v >> 5 & 31) * 255 / 31) << 8 |
                       static_cast<uint32_t>((v >> 10 & 31) * 255 / 31);
    }
    return t;
}

// A block (16x16) of a tileset, over what the pixels hold (colour 0 shows through).
void metroidBlock(const MetroidTileset& t, uint16_t b, uint32_t* block) {
    const int number = b & 0x3FF;
    const bool fx = b & 0x0400, fy = b & 0x0800;
    for (int q = 0; q < 4; ++q) {
        const uint16_t word = static_cast<uint16_t>(t.table[static_cast<size_t>(number * 8 + q * 2)] | t.table[static_cast<size_t>(number * 8 + q * 2 + 1)] << 8);
        int cx = q & 1, cy = q >> 1;
        if (fx) cx ^= 1;
        if (fy) cy ^= 1;
        const bool hf = ((word & 0x4000) != 0) != fx, vf = ((word & 0x8000) != 0) != fy;
        const uint8_t* tile = &t.tiles[static_cast<size_t>(word & 0x3FF) * 64];
        const uint32_t* pal = &t.palette[((word >> 10) & 7) * 16];
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const int v = tile[(vf ? 7 - y : y) * 8 + (hf ? 7 - x : x)];
                if (v) block[(cy * 8 + y) * 16 + cx * 8 + x] = pal[v];
            }
    }
}

bool readMetroidArea(Snes& s, const MetroidRoom& current, std::vector<LevelMap::Scene>& scenes) {
    const std::vector<MetroidAreaRoom> rooms = metroidAreaRooms(s, current.area);
    if (rooms.empty()) return false;
    const MetroidBounds b = metroidBounds(rooms);
    const int size = 16 >> b.shift;
    const int width = (b.right - b.left) * 16 * size, height = (b.bottom - b.top) * 16 * size;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    std::map<int, MetroidTileset> tilesets;
    const MetroidRom r{s};
    uint32_t block[256];
    for (const MetroidAreaRoom& m : rooms) {
        auto f = tilesets.find(m.tileset);
        if (f == tilesets.end()) f = tilesets.emplace(m.tileset, metroidTileset(s, m.tileset)).first;
        const MetroidTileset& t = f->second;
        const std::vector<uint8_t> level = r.decompress(m.level);
        const int w = m.width * 16, h = m.height * 16;
        const size_t front = static_cast<size_t>(w * h) * 2;
        if (level.size() < 2 + front) continue;
        // The back layer, when the room has its own (bit 0 of its scroll clear: otherwise a
        // picture from the library goes behind).
        const size_t back = 2 + front + front / 2;
        const bool hasBack = !(m.layer2Scroll & 1) && level.size() >= back + front;
        auto word = [&](size_t at) { return static_cast<uint16_t>(level[at] | level[at + 1] << 8); };
        for (int by = 0; by < h; ++by)
            for (int bx = 0; bx < w; ++bx) {
                std::fill(std::begin(block), std::end(block), 0xFF000000u);
                const size_t i = static_cast<size_t>(by * w + bx) * 2;
                if (hasBack) metroidBlock(t, word(back + i), block);
                metroidBlock(t, word(2 + i), block);
                const int x0 = ((m.mapX - b.left) * 16 + bx) * size, y0 = ((m.mapY - b.top) * 16 + by) * size;
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = block[(y << b.shift) * 16 + (x << b.shift)];
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000u, kMetroidAreas[current.area]));
    return true;
}

bool readSuperMetroid(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    MetroidRoom r;
    if (!metroidRoom(s, r)) return false;
    if (metroidWholeArea(s, r)) return readMetroidArea(s, r, scenes);
    const std::string name = metroidRoomName(s, r);
    const SnesArt art(s, 0, 4);
    const int width = r.width * 16, height = r.height * 16;
    // The front layer (the room's blocks) and, where the room has its own, the back one
    // (7F:9602: its blocks, laid the same way; rooms with a picture behind have none).
    for (int layer = 0; layer < 2; ++layer) {
        const uint32_t blocks = layer == 0 ? 0x10002 : 0x19602;
        if (layer == 1) {
            // Layer 2 from the room's own data only when its scroll byte says so (bit 0
            // clear) and it has blocks.
            bool any = false;
            for (int i = 0; i < r.width * r.height && !any; ++i) any = wramWord(s, blocks + i * 2) != 0;
            if (!any || (s.wramByte(0x091B) & 1)) continue;
        }
        std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
        for (int by = 0; by < r.height; ++by)
            for (int bx = 0; bx < r.width; ++bx) {
                const uint16_t b = wramWord(s, blocks + static_cast<uint32_t>(by * r.width + bx) * 2);
                const int number = b & 0x3FF;
                const bool fx = b & 0x0400, fy = b & 0x0800;
                for (int t = 0; t < 4; ++t) {
                    // Top left, top right, bottom left, bottom right.
                    const uint16_t word = wramWord(s, 0x0A000 + static_cast<uint32_t>(number * 8 + t * 2));
                    int cx = t & 1, cy = t >> 1;
                    if (fx) cx ^= 1;
                    if (fy) cy ^= 1;
                    art.tile(word, fx, fy, pixels, width, bx * 16 + cx * 8, by * 16 + cy * 8);
                }
            }
        scenes.push_back(gameScene(std::move(pixels), width, height, art.backdrop(), name, layer == 1));
    }
    return true;
}

bool superMetroidCamera(Console& c, LevelCamera& camera) {
    Snes& s = static_cast<Snes&>(c);
    MetroidRoom r;
    if (!metroidRoom(s, r)) return false;
    int x = wramWord(s, 0x0911), y = wramWord(s, 0x0915), shift = 0;
    if (metroidWholeArea(s, r)) {
        const MetroidBounds b = metroidBounds(metroidAreaRooms(s, r.area));
        x += (r.mapX - b.left) * 256;
        y += (r.mapY - b.top) * 256;
        shift = b.shift;
        camera.level = kMetroidAreas[r.area];
    } else {
        camera.level = metroidRoomName(s, r);
    }
    camera.x = x >> shift;
    camera.y = y >> shift;
    camera.width = 256 >> shift;
    camera.height = 224 >> shift;
    return true;
}

// ---- Super Mario World.

// In a level: game mode 0x14 (0x13 while it fades in, 0x07 the title screen's demo).
bool smwInLevel(const Snes& s) { return s.wramByte(0x0100) == 0x14; }
// On the overworld: game mode 0x0E. Its two backgrounds' tile maps are 64x64 in VRAM, whole:
// the main map, or (on a submap) all the submaps side by side.
bool smwOnMap(const Snes& s) { return s.wramByte(0x0100) == 0x0E && s.ppu().mapSize(0) == 3 && s.ppu().mapSize(1) == 3; }

// The level's name as the overworld shows it, put together from the game's own pieces as
// it does (bank 04): LevelNames has a word per level (7E:13BF), whose high byte picks the
// first piece (DATA_049C91), its high nibble the second (DATA_049CCF) and its low one the
// third (DATA_049CED), each an offset into LevelNameStrings (a string ends at its byte
// with bit 7 set). Its letters are the overworld font's tiles.
std::string smwLevelTitle(Snes& s, int translevel) {
    auto byte = [&](uint16_t a) { return s.peek(0x040000u | a); };
    auto word = [&](uint16_t a) { return static_cast<uint16_t>(byte(a) | byte(static_cast<uint16_t>(a + 1)) << 8); };
    constexpr uint16_t kStrings = 0x9AC5;
    std::string out;
    auto piece = [&](uint16_t offset) {
        for (int n = 0; n < 32; ++n) {
            const uint8_t raw = byte(static_cast<uint16_t>(kStrings + offset + n)), c = raw & 0x7F;
            if (c < 26) out += static_cast<char>(out.empty() || out.back() == ' ' || out.back() == '-' ? 'A' + c : 'a' + c);
            else if (c == 0x1F) out += ' ';
            else if (c == 0x5D) out += '\'';
            else if (c == 0x5A) out += '#';
            else if (c == 0x1C) out += '-';
            else if (c >= 0x64 && c <= 0x6C) out += static_cast<char>('1' + c - 0x64);
            else if (c == 0x32) out += " Illusi";  // the big letters of Forest of Illusion
            else if (c == 0x38) out += "Yellow";   // and of the Yellow Switch Palace
            if (raw & 0x80) break;
        }
    };
    const uint16_t w = word(static_cast<uint16_t>(0xA0FC + translevel * 2));
    const uint16_t first = word(static_cast<uint16_t>(0x9C91 + (w >> 8 & 0x7F) * 2));
    if (!(byte(static_cast<uint16_t>(kStrings + first)) & 0x80)) piece(first);
    const uint16_t second = word(static_cast<uint16_t>(0x9CCF + (w >> 4 & 0x0F) * 2));
    if (byte(static_cast<uint16_t>(kStrings + second)) != 0x9F) piece(second);
    piece(word(static_cast<uint16_t>(0x9CED + (w & 0x0F) * 2)));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // "Ludwig's", "Morton's": the letter after an apostrophe stays small.
    for (size_t i = 1; i + 1 < out.size(); ++i)
        if (out[i] == '\'' && out[i + 1] >= 'A' && out[i + 1] <= 'Z') out[i + 1] = static_cast<char>(out[i + 1] - 'A' + 'a');
    return out;
}

std::string smwName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    // The submap the player is on (7E:1F11, 0 the main map).
    if (smwOnMap(s)) return s.wramByte(0x1F11) == 0 ? "Mapa del mundo" : "Mapa del mundo: submapas";
    if (!smwInLevel(s)) return {};
    const int translevel = s.wramByte(0x13BF);
    std::string title = translevel > 0 && translevel < 0x5D ? smwLevelTitle(s, translevel) : std::string();
    if (title.empty()) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "Nivel %02X", translevel);
        title = buf;
    }
    return title;
}

// The overworld as it is in VRAM: the paths and levels (BG1) over the land (BG2).
bool readSmwMap(Snes& s, std::vector<LevelMap::Scene>& scenes, const std::string& name) {
    const snes::Ppu& ppu = s.ppu();
    constexpr int kSide = 512;
    std::vector<uint32_t> pixels(static_cast<size_t>(kSide) * kSide, 0);
    for (int bg = 1; bg >= 0; --bg) {
        const SnesArt art(s, bg, 4);
        const uint16_t base = ppu.mapBase(bg);
        for (int ty = 0; ty < 64; ++ty)
            for (int tx = 0; tx < 64; ++tx) {
                // Four 32x32 maps: top left, top right, bottom left, bottom right.
                const int quarter = (tx >> 5) + (ty >> 5) * 2;
                const uint16_t word = ppu.vramWord(static_cast<uint16_t>(base + quarter * 0x400 + (ty & 31) * 32 + (tx & 31)));
                art.tile(word, false, false, pixels, kSide, tx * 8, ty * 8);
            }
    }
    const SnesArt art(s, 0, 4);
    scenes.push_back(gameScene(std::move(pixels), kSide, kSide, art.backdrop(), name));
    return true;
}

bool readSuperMarioWorld(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    if (smwOnMap(s)) return readSmwMap(s, scenes, smwName(c));
    if (!smwInLevel(s)) return false;
    const bool vertical = s.wramByte(0x5B) & 1;
    const int screens = std::clamp<int>(s.wramByte(0x5D), 1, 0x20);
    // In blocks: a sideways level is `screens` screens of 16x27 in a row; one that goes up,
    // screens of 16x16, two to a row, `screens` rows... (0x5F: its screens down).
    int columns, rows;
    if (vertical) columns = 32, rows = std::clamp<int>(s.wramByte(0x5F), 1, 0x0E) * 16;
    else columns = screens * 16, rows = 27;
    auto at = [&](int x, int y) -> uint32_t {
        if (vertical) return static_cast<uint32_t>(((y >> 4) * 2 + (x >> 4)) * 0x100 + (y & 15) * 16 + (x & 15));
        return static_cast<uint32_t>((x >> 4) * 0x1B0 + y * 16 + (x & 15));
    };
    const SnesArt art(s, 0, 4);
    const int width = columns * 16, height = rows * 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            const uint32_t i = at(x, y);
            if (i >= 0x3800) continue;
            const int tile = s.wramByte(0x0C800 + i) | s.wramByte(0x1C800 + i) << 8;
            if (tile >= 0x200) continue;  // past the level's own pages
            const uint16_t ptr = wramWord(s, 0x0FBE + static_cast<uint32_t>(tile) * 2);
            for (int t = 0; t < 4; ++t) {
                // Top left, bottom left, top right, bottom right.
                const uint32_t a = 0x0D0000u | static_cast<uint16_t>(ptr + t * 2);
                const uint16_t word = static_cast<uint16_t>(s.peek(a) | s.peek(a + 1) << 8);
                art.tile(word, false, false, pixels, width, x * 16 + (t >> 1) * 8, y * 16 + (t & 1) * 8);
            }
        }
    scenes.push_back(gameScene(std::move(pixels), width, height, art.backdrop(), smwName(c)));
    return true;
}

bool superMarioWorldCamera(Console& c, LevelCamera& camera) {
    const Snes& s = static_cast<const Snes&>(c);
    camera.level = smwName(c);
    if (camera.level.empty()) return false;
    camera.x = wramWord(s, 0x1A);
    camera.y = wramWord(s, 0x1C);
    if (smwOnMap(s)) {
        // A submap is seen from a little above and left of its corner.
        camera.x = static_cast<int16_t>(camera.x);
        camera.y = static_cast<int16_t>(camera.y);
    }
    camera.width = 256;
    camera.height = 224;
    return true;
}


// ---- Yoshi's Island.

// The SNES address of a byte of a LoROM ROM, from where it is in the file.
uint32_t loRom(uint32_t at) { return (at >> 15) << 16 | 0x8000u | (at & 0x7FFF); }
uint32_t loRomOffset(uint32_t address) { return (address >> 16 & 0x7F) << 15 | (address & 0x7FFF); }

constexpr uint32_t kYiScreens = 0x700CAA;    // a byte per screen of the 16x8, its slot in 7F:8000 (bit 7: none)
constexpr uint32_t kYiMap16Pages = 0x18B2A4;  // a word per page of tiles: where it starts after kYiMap16
constexpr uint32_t kYiMap16 = 0x18B3F2;

bool yiInLevel(const Snes& s) {
    const int mode = s.wramByte(0x0118), irq = s.wramByte(0x011C);
    return (mode == 0x0E || mode == 0x0F) && (irq == 0x02 || irq == 0x04);
}

struct YiBounds {
    int left = 16, top = 8, right = 0, bottom = 0;  // in screens
};

YiBounds yiBounds(Snes& s) {
    YiBounds b;
    for (int n = 0; n < 0x80; ++n)
        if (!(s.peek(kYiScreens + static_cast<uint32_t>(n)) & 0x80)) {
            const int x = n & 15, y = n >> 4;
            b.left = std::min(b.left, x), b.top = std::min(b.top, y), b.right = std::max(b.right, x + 1), b.bottom = std::max(b.bottom, y + 1);
        }
    return b;
}

std::string yiName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    if (!yiInLevel(s) || yiBounds(s).right == 0) return {};
    // The world (7E:0218, two a world) and the level chosen on its map (7E:1112: 0 to 7,
    // then the extra and the bonus levels).
    const int world = s.wramByte(0x0218) / 2 + 1, slot = s.wramByte(0x1112);
    char buf[48];
    if (slot < 8) std::snprintf(buf, sizeof buf, "Mundo %d-%d", world, slot + 1);
    else if (slot == 8) std::snprintf(buf, sizeof buf, "Mundo %d-Extra", world);
    else std::snprintf(buf, sizeof buf, "Mundo %d, nivel %d", world, slot + 1);
    return buf;
}

bool readYoshisIsland(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    if (!yiInLevel(s)) return false;
    const YiBounds b = yiBounds(s);
    if (b.right == 0) return false;
    const SnesArt art(s, 0, 4);
    const int width = (b.right - b.left) * 256, height = (b.bottom - b.top) * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    const uint32_t map16 = loRomOffset(kYiMap16);
    for (int sy = b.top; sy < b.bottom; ++sy)
        for (int sx = b.left; sx < b.right; ++sx) {
            const uint8_t id = s.peek(kYiScreens + static_cast<uint32_t>(sy * 16 + sx));
            if (id & 0x80) continue;
            for (int r = 0; r < 16; ++r)
                for (int col = 0; col < 16; ++col) {
                    const uint16_t tile = wramWord(s, 0x18000u + id * 0x200u + static_cast<uint32_t>(r * 32 + col * 2));
                    const uint32_t pageAt = kYiMap16Pages + (tile >> 8) * 2u;
                    const uint16_t page = static_cast<uint16_t>(s.peek(pageAt) | s.peek(pageAt + 1) << 8);
                    const uint32_t at = map16 + page + (tile & 0xFF) * 8u;
                    for (int t = 0; t < 4; ++t) {
                        // Top left, top right, bottom left, bottom right.
                        const uint32_t a = loRom(at + static_cast<uint32_t>(t * 2));
                        const uint16_t word = static_cast<uint16_t>(s.peek(a) | s.peek(loRom(at + static_cast<uint32_t>(t * 2 + 1))) << 8);
                        art.tile(word, false, false, pixels, width, (sx - b.left) * 256 + col * 16 + (t & 1) * 8,
                                 (sy - b.top) * 256 + r * 16 + (t >> 1) * 8);
                    }
                }
        }
    scenes.push_back(gameScene(std::move(pixels), width, height, art.backdrop(), yiName(c)));
    return true;
}

bool yoshisIslandCamera(Console& c, LevelCamera& camera) {
    Snes& s = static_cast<Snes&>(c);
    camera.level = yiName(c);
    if (camera.level.empty()) return false;
    const YiBounds b = yiBounds(s);
    camera.x = wramWord(s, 0x39) - b.left * 256;
    camera.y = wramWord(s, 0x3B) - b.top * 256;
    camera.width = 256;
    camera.height = 224;
    return true;
}

// ---- The Legend of Zelda: A Link to the Past.
//
// The overworld being played (the Light World or the Dark World), all of it: 8x8 areas of
// 512x512, each 16x16 blocks of 32x32 packed in the ROM (two streams, the blocks' low and
// high bytes, at the addresses of the tables at 02:F94D and 02:FB2D, 3 bytes an area; the
// game's LZ2: a command and a length in a byte, 7 for a longer one in two, then the bytes
// to copy, a byte or two to fill with, a byte counted up, or where to copy from in what is
// already unpacked, big end first; FF ends). A block of 32x32 is four of 16x16 (the corners'
// tables at 03:8000, 03:B400, 04:8000, 04:B400: 6 bytes for four blocks, their low bytes and
// then two of nibbles), and one of 16x16 four tile map words (0F:8000, 8 bytes each). Drawn
// with the tiles and colours in VRAM and CGRAM now: those of the area being played.
// Indoors, the room being played.

uint8_t alttpRom(Snes& s, uint32_t offset) { return s.peek(loRom(offset)); }

std::vector<uint8_t> alttpUnpack(Snes& s, uint32_t at) {
    std::vector<uint8_t> out;
    for (int guard = 0; guard < 4096 && out.size() < 0x1000; ++guard) {
        const uint8_t b = alttpRom(s, at++);
        if (b == 0xFF) break;
        int cmd = b >> 5, length = (b & 0x1F) + 1;
        if (cmd == 7) cmd = (b >> 2) & 7, length = (((b & 3) << 8) | alttpRom(s, at++)) + 1;
        if (cmd == 0) {
            for (int i = 0; i < length; ++i) out.push_back(alttpRom(s, at++));
        } else if (cmd == 1) {
            const uint8_t v = alttpRom(s, at++);
            out.insert(out.end(), static_cast<size_t>(length), v);
        } else if (cmd == 2) {
            const uint8_t a = alttpRom(s, at), b2 = alttpRom(s, at + 1);
            at += 2;
            for (int i = 0; i < length; ++i) out.push_back(i & 1 ? b2 : a);
        } else if (cmd == 3) {
            const uint8_t v = alttpRom(s, at++);
            for (int i = 0; i < length; ++i) out.push_back(static_cast<uint8_t>(v + i));
        } else if (cmd == 4) {
            const size_t from = static_cast<size_t>(alttpRom(s, at) << 8 | alttpRom(s, at + 1));
            at += 2;
            for (int i = 0; i < length; ++i) out.push_back(from + static_cast<size_t>(i) < out.size() ? out[from + static_cast<size_t>(i)] : 0);
        } else {
            break;
        }
    }
    return out;
}

uint32_t alttpLong(Snes& s, uint32_t at) {
    return loRomOffset(static_cast<uint32_t>(alttpRom(s, at) | alttpRom(s, at + 1) << 8 | alttpRom(s, at + 2) << 16));
}

bool alttpOverworld(const Snes& s) { return s.wramByte(0x10) == 0x09 && s.wramByte(0x1B) == 0 && s.wramByte(0x8A) < 0x80; }
// Indoors (a dungeon or a house): the room's 512x512 as the game lays it in 7E:2000 (BG2) and
// 7E:4000 (BG1), 64x64 tile map words each.
bool alttpIndoors(const Snes& s) { return s.wramByte(0x10) == 0x07 && s.wramByte(0x1B) != 0; }

std::string alttpName(Console& c) {
    const Snes& s = static_cast<Snes&>(c);
    if (alttpIndoors(s)) return "Interior, sala " + std::to_string(wramWord(s, 0xA0));
    if (!alttpOverworld(s)) return {};
    return s.wramByte(0x8A) & 0x40 ? "Mundo Oscuro" : "Mundo de la Luz";
}

bool readAlttpRoom(Snes& s, std::vector<LevelMap::Scene>& scenes, const std::string& name) {
    const SnesArt art(s, 1, 4);
    constexpr int kSize = 512;
    std::vector<uint32_t> pixels(static_cast<size_t>(kSize) * kSize, 0);
    for (uint32_t layer : {0x2000u, 0x4000u})
        for (int i = 0; i < 64 * 64; ++i)
            art.tile(wramWord(s, layer + static_cast<uint32_t>(i) * 2), false, false, pixels, kSize, (i & 63) * 8, (i >> 6) * 8);
    scenes.push_back(gameScene(std::move(pixels), kSize, kSize, art.backdrop(), name));
    return true;
}

bool readAlttp(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    if (alttpIndoors(s)) return readAlttpRoom(s, scenes, alttpName(c));
    if (!alttpOverworld(s)) return false;
    const int world = s.wramByte(0x8A) & 0x40;
    const SnesArt art(s, 1, 4);
    constexpr int kSize = 8 * 512;
    std::vector<uint32_t> pixels(static_cast<size_t>(kSize) * kSize, 0);
    static const uint32_t corners[] = {0x18000, 0x1B400, 0x20000, 0x23400};
    for (int area = 0; area < 64; ++area) {
        const std::vector<uint8_t> high = alttpUnpack(s, alttpLong(s, 0x1794D + static_cast<uint32_t>(world + area) * 3));
        const std::vector<uint8_t> low = alttpUnpack(s, alttpLong(s, 0x17B2D + static_cast<uint32_t>(world + area) * 3));
        if (high.size() < 256 || low.size() < 256) continue;
        for (int i = 0; i < 256; ++i) {
            const int block32 = low[static_cast<size_t>(i)] | high[static_cast<size_t>(i)] << 8;
            for (int k = 0; k < 4; ++k) {
                const uint32_t at = corners[k] + static_cast<uint32_t>(block32 >> 2) * 6;
                const int j = block32 & 3;
                const int nibble = (alttpRom(s, at + 4 + static_cast<uint32_t>(j >> 1)) >> ((j & 1) ? 0 : 4)) & 15;
                const int block16 = alttpRom(s, at + static_cast<uint32_t>(j)) | nibble << 8;
                const int x0 = (area & 7) * 512 + (i & 15) * 32 + (k & 1) * 16, y0 = (area >> 3) * 512 + (i >> 4) * 32 + (k >> 1) * 16;
                for (int t = 0; t < 4; ++t) {
                    const uint32_t w = 0x78000 + static_cast<uint32_t>(block16) * 8 + static_cast<uint32_t>(t) * 2;
                    const uint16_t word = static_cast<uint16_t>(alttpRom(s, w) | alttpRom(s, w + 1) << 8);
                    art.tile(word, false, false, pixels, kSize, x0 + (t & 1) * 8, y0 + (t >> 1) * 8);
                }
            }
        }
    }
    scenes.push_back(gameScene(std::move(pixels), kSize, kSize, art.backdrop(), alttpName(c)));
    return true;
}

bool alttpCamera(Console& c, LevelCamera& camera) {
    const Snes& s = static_cast<Snes&>(c);
    camera.level = alttpName(c);
    if (camera.level.empty()) return false;
    // The scroll of the main background (BG2), in the world's pixels (indoors, in the room's).
    const int mask = alttpIndoors(s) ? 0x1FF : 0xFFF;
    camera.x = wramWord(s, 0xE2) & mask;
    camera.y = wramWord(s, 0xE8) & mask;
    camera.width = 256;
    camera.height = 224;
    return true;
}

// ---- Super Castlevania IV.

constexpr uint32_t kSc4Layout = 0x8000, kSc4Blocks = 0x6000;

// The block's two numbers, from the marquee's BLOCK x-y (BG3's tile map); 0 when not there.
bool sc4Block(const Snes& s, int& major, int& minor) {
    const snes::Ppu& ppu = s.ppu();
    const uint16_t row = static_cast<uint16_t>(ppu.mapBase(2) + 32);
    static const uint16_t block[] = {0x0C, 0x16, 0x19, 0x0D, 0x15};
    for (int i = 0; i < 5; ++i)
        if ((ppu.vramWord(static_cast<uint16_t>(row + 21 + i)) & 0x3FF) != block[i]) return false;
    major = (ppu.vramWord(static_cast<uint16_t>(row + 28)) & 0x3FF) - 1;
    minor = (ppu.vramWord(static_cast<uint16_t>(row + 30)) & 0x3FF) - 1;
    return major >= 0 && major <= 9 && minor >= 0 && minor <= 9;
}

std::string sc4Name(Console& c) {
    int major, minor;
    if (!sc4Block(static_cast<Snes&>(c), major, minor)) return {};
    return "Bloque " + std::to_string(major) + "-" + std::to_string(minor);
}

struct Sc4Bounds {
    int left, top, width, height;
};

bool sc4Bounds(const Snes& s, Sc4Bounds& b) {
    const int left = wramWord(s, 0xA0), right = wramWord(s, 0xA2), top = wramWord(s, 0xA4), bottom = wramWord(s, 0xA6);
    if (left > right || top > bottom || right + 256 > 16 * 256 || bottom + 224 > 8 * 256) return false;
    b = {left, top, right - left + 256, bottom - top + 224};
    return true;
}

bool readSuperCastlevania4(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    Sc4Bounds b;
    const std::string name = sc4Name(c);
    if (name.empty() || !sc4Bounds(s, b)) return false;
    const SnesArt art(s, 0, 4);
    // Whole blocks, then the part the camera sees cut out.
    const int bx0 = b.left / 32, by0 = b.top / 32, bx1 = (b.left + b.width + 31) / 32, by1 = (b.top + b.height + 31) / 32;
    const int full = (bx1 - bx0) * 32, fullH = (by1 - by0) * 32;
    std::vector<uint32_t> all(static_cast<size_t>(full) * fullH, 0);
    for (int by = by0; by < by1; ++by)
        for (int bx = bx0; bx < bx1; ++bx) {
            const uint32_t at = kSc4Layout + static_cast<uint32_t>((by >> 3) * 0x800 + (bx >> 3) * 0x80 + (by & 7) * 16 + (bx & 7) * 2);
            const uint16_t entry = wramWord(s, at);
            const bool flipX = entry & 0x8000, flipY = entry & 0x4000;
            for (int t = 0; t < 16; ++t) {
                const int tx = t & 3, ty = t >> 2;
                const uint16_t word = wramWord(s, kSc4Blocks + (entry & 0xFFu) * 32u + static_cast<uint32_t>(t) * 2);
                art.tile(word, flipX, flipY, all, full, (bx - bx0) * 32 + (flipX ? 3 - tx : tx) * 8, (by - by0) * 32 + (flipY ? 3 - ty : ty) * 8);
            }
        }
    std::vector<uint32_t> pixels(static_cast<size_t>(b.width) * b.height, 0);
    const int dx = b.left - bx0 * 32, dy = b.top - by0 * 32;
    for (int y = 0; y < b.height; ++y)
        std::copy_n(all.begin() + static_cast<long>((y + dy) * full + dx), b.width, pixels.begin() + static_cast<long>(y) * b.width);
    scenes.push_back(gameScene(std::move(pixels), b.width, b.height, art.backdrop(), name));
    return true;
}

// The main background's camera (7E:1280 across, 7E:1298 down).
bool superCastlevania4Camera(Console& c, LevelCamera& camera) {
    const Snes& s = static_cast<Snes&>(c);
    Sc4Bounds b;
    camera.level = sc4Name(c);
    if (camera.level.empty() || !sc4Bounds(s, b)) return false;
    camera.x = wramWord(s, 0x1280) - b.left;
    camera.y = wramWord(s, 0x1298) - b.top;
    camera.width = 256;
    camera.height = 224;
    return true;
}

// ---- Donkey Kong Country.

struct DkcLevel {
    uint32_t columns;  // where the first column is, on the bus
    uint32_t blocks;   // where block 0 is
    int width;         // pixels
};

bool dkcLevel(const Snes& s, DkcLevel& l) {
    const int bank = s.wramByte(0xD5);
    const int right = wramWord(s, 0x1B25);
    if (bank < 0xC0 || right <= 0 || right > 0x8000) return false;
    l.columns = static_cast<uint32_t>(bank) << 16 | wramWord(s, 0xD3);
    l.blocks = static_cast<uint32_t>(bank) << 16 | wramWord(s, 0x1B11);
    l.width = right + 256;
    return true;
}

std::string dkcName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    DkcLevel l;
    if (!dkcLevel(s, l)) return {};
    auto word = [&](uint32_t at) { return static_cast<uint32_t>(s.peek(at) | s.peek(at + 1) << 8); };
    const int level = s.wramByte(0x3E);
    const uint32_t table = 0xB80000u | word(0xB8A29C);
    const uint32_t index = s.peek(0xB8A19C + static_cast<uint32_t>(level));
    const uint32_t at = 0xB80000u | word(table + index * 2);
    std::string name;
    for (uint32_t i = 0; i < 40; ++i) {
        const uint8_t ch = s.peek(at + i);
        if ((ch & 0x7F) < 0x20) break;
        name += static_cast<char>(ch & 0x7F);
        if (ch & 0x80) break;
    }
    return name.empty() ? "Nivel " + std::to_string(level) : name;
}

bool readDonkeyKongCountry(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    DkcLevel l;
    if (!dkcLevel(s, l)) return false;
    const SnesArt art(s, 0, 4);
    constexpr int kHeight = 16 * 32;
    const int columns = l.width / 32;
    const int width = columns * 32;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * kHeight, 0);
    for (int col = 0; col < columns; ++col)
        for (int row = 0; row < 16; ++row) {
            const uint32_t at = l.columns + static_cast<uint32_t>(col * 32 + row * 2);
            const uint16_t entry = static_cast<uint16_t>(s.peek(at) | s.peek(at + 1) << 8);
            const bool flipX = entry & 0x4000, flipY = entry & 0x8000;
            const uint32_t block = l.blocks + static_cast<uint32_t>((entry * 32) & 0xFFFF);
            for (int t = 0; t < 16; ++t) {
                const int tx = t & 3, ty = t >> 2;
                const uint32_t w = (block & 0xFF0000) | ((block + static_cast<uint32_t>(t) * 2) & 0xFFFF);
                const uint16_t word = static_cast<uint16_t>(s.peek(w) | s.peek((w & 0xFF0000) | ((w + 1) & 0xFFFF)) << 8);
                art.tile(word, flipX, flipY, pixels, width, col * 32 + (flipX ? 3 - tx : tx) * 8, row * 32 + (flipY ? 3 - ty : ty) * 8);
            }
        }
    scenes.push_back(gameScene(std::move(pixels), width, kHeight, art.backdrop(), dkcName(c)));
    return true;
}

// The level's camera (7E:088B across, 7E:0895 down).
bool donkeyKongCountryCamera(Console& c, LevelCamera& camera) {
    Snes& s = static_cast<Snes&>(c);
    DkcLevel l;
    if (!dkcLevel(s, l)) return false;
    camera.level = dkcName(c);
    camera.x = wramWord(s, 0x088B);
    camera.y = wramWord(s, 0x0895);
    camera.width = 256;
    camera.height = 224;
    return true;
}

// ---- Mega Man X (the American cartridge). The level's layout of 256x256 scenes is at
// 7E:E800 (a byte each, the level's width a row), unpacked by the game; each scene's 16x16
// maps at 7E:2000 + scene * 0x200 (a word each, 16 a row), and the background's at 7E:EC00
// and 7E:A600 the same way. A map is four tile map words (the top left, top right, bottom
// left, bottom right) in the level's table of maps; the level's width and height in scenes
// are the first two bytes of its packed layout (MegaED X's reading of the cartridge). The
// level is drawn with BG1's tiles, the background with BG2's.
//
// Mega Man X2 and X3 keep the layout at 7E:E800 too, but 32 scenes a row whatever the
// level's width, and the scenes' maps from 7E:2800 (X2) and 7E:2A00 (X3) on, as the
// tables MegaED X gives for them say (X3's maps table at 86:8B00, where its level loader
// reads it). Their backgrounds' tables are not known: only the level is read. Their camera
// is at 7E:00B5 (X3 keeps it 256 pixels past the left edge, and puts it to 0 in the menus).

struct MegaManX {
    const char* title;
    uint32_t level;                       // its number in RAM
    uint32_t state;                       // 2 while playing (0: not known)
    uint32_t layouts, maps, backLayouts;  // the tables, a long per level (backLayouts 0: not known)
    uint32_t scenes;                      // the scenes' maps in RAM
    int stride;                           // scenes a row of the layout in RAM (0: the level's width)
    uint32_t camera;                      // its left edge, then its top (X3: 256 past its left edge)
    int cameraOffset;
    const char* const* names;
    int levels;
};

const char* const kMmxLevels[] = {"Autopista central", "Launch Octopus", "Sting Chameleon", "Armored Armadillo", "Flame Mammoth",
                                  "Storm Eagle", "Spark Mandrill", "Boomer Kuwanger", "Chill Penguin", "Fortaleza de Sigma 1",
                                  "Fortaleza de Sigma 2", "Fortaleza de Sigma 3", "Fortaleza de Sigma 4"};

const char* const kMmx2Levels[] = {"Fase inicial", "Morph Moth", "Wire Sponge", "Bubble Crab", "Flame Stag",
                                   "Magna Centipede", "Crystal Snail", "Overdrive Ostrich", "Wheel Gator", "Fase de Sigma 1",
                                   "Fase de Sigma 2", "Fase de Sigma 3", "Fase de Sigma 4"};

const char* const kMmx3Levels[] = {"Fase inicial", "Blast Hornet", "Blizzard Buffalo", "Gravity Beetle", "Toxic Seahorse",
                                   "Volt Catfish", "Crush Crawfish", "Tunnel Rhino", "Neon Tiger", "Fase de Vile",
                                   "Fortaleza de Doppler 1", "Fortaleza de Doppler 2", "Fortaleza de Doppler 3",
                                   "Fortaleza de Doppler 4", "Fortaleza de Doppler 2 (b)"};

const MegaManX kMegaManX1 = {"MEGAMAN X", 0x1F7A, 0x1F11, 0x868D24, 0x868E71, 0x868F4F, 0x2000, 0, 0x00B4, 0, kMmxLevels, 13};
const MegaManX kMegaManX2 = {"MEGAMAN X2", 0x1FAD, 0, 0x868888, 0x8689D5, 0, 0x2800, 32, 0x00B5, 0, kMmx2Levels, 13};
const MegaManX kMegaManX3 = {"MEGAMAN X3", 0x1FAE, 0, 0x8689B3, 0x868B00, 0, 0x2A00, 32, 0x00B5, 256, kMmx3Levels, 15};

const MegaManX* megaManX(Console& c) {
    for (const MegaManX* g : {&kMegaManX1, &kMegaManX2, &kMegaManX3})
        if (titleIs(c, g->title)) return g;
    return nullptr;
}

struct MmxLevel {
    int number = -1, width = 0, height = 0, stride = 0, backWidth = 0, backHeight = 0;
    uint32_t maps = 0;
};

uint32_t snesLong(Snes& s, uint32_t at) { return static_cast<uint32_t>(s.peek(at) | s.peek(at + 1) << 8 | s.peek(at + 2) << 16); }

bool mmxLevel(Snes& s, const MegaManX& g, MmxLevel& l) {
    l.number = s.wramByte(g.level);
    // Only while playing (not paused, not between levels).
    if (l.number >= g.levels || (g.state && s.wramByte(g.state) != 2)) return false;
    // X3: the camera is put back to 0 in the menus (pausing too), whose tiles are not the level's.
    if (g.cameraOffset && static_cast<int>(wramWord(s, g.camera)) < g.cameraOffset) return false;
    const uint32_t layout = snesLong(s, g.layouts + static_cast<uint32_t>(l.number) * 3);
    l.width = s.peek(layout), l.height = s.peek(layout + 1);
    l.stride = g.stride ? g.stride : l.width;
    if (g.backLayouts) {
        const uint32_t back = snesLong(s, g.backLayouts + static_cast<uint32_t>(l.number) * 3);
        l.backWidth = s.peek(back), l.backHeight = s.peek(back + 1);
    }
    l.maps = snesLong(s, g.maps + static_cast<uint32_t>(l.number) * 3);
    // The layout in RAM is the one in the cartridge: as wide and high as it says, and only
    // scenes there is room for.
    if (l.width <= 0 || l.height <= 0 || l.width > l.stride || l.stride * l.height > 0x400) return false;
    for (int y = 0; y < l.height; ++y)
        for (int x = 0; x < l.width; ++x)
            if (s.wramByte(0xE800 + static_cast<uint32_t>(y * l.stride + x)) >= (0xA600 - g.scenes) / 0x200) return false;
    return s.ppu().modeMid() == 1;
}

std::string mmxName(Console& c) {
    const MegaManX* g = megaManX(c);
    MmxLevel l;
    if (!g || !mmxLevel(static_cast<Snes&>(c), *g, l)) return {};
    return g->names[l.number];
}

// The scenes of a layout (at `layout` in RAM, `width` by `height`), their maps at `scenes`.
std::vector<uint32_t> mmxPlane(Snes& s, const MmxLevel& l, uint32_t layout, uint32_t scenes, int width, int height, int stride, int bg,
                               uint32_t& backdrop) {
    const SnesArt art(s, bg, 4);
    backdrop = art.backdrop();
    const int w = width * 256, h = height * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h, 0);
    for (int sy = 0; sy < height; ++sy)
        for (int sx = 0; sx < width; ++sx) {
            const uint32_t scene = s.wramByte(layout + static_cast<uint32_t>(sy * stride + sx));
            for (int my = 0; my < 16; ++my)
                for (int mx = 0; mx < 16; ++mx) {
                    const uint32_t map = wramWord(s, scenes + scene * 0x200 + static_cast<uint32_t>(my * 16 + mx) * 2);
                    const uint32_t at = l.maps + (map & 0x3FF) * 8;
                    for (int t = 0; t < 4; ++t) {
                        const uint32_t w2 = (at & 0xFF0000) | ((at + static_cast<uint32_t>(t) * 2) & 0xFFFF);
                        const uint16_t word = static_cast<uint16_t>(s.peek(w2) | s.peek((w2 & 0xFF0000) | ((w2 + 1) & 0xFFFF)) << 8);
                        art.tile(word, false, false, pixels, w, sx * 256 + mx * 16 + (t & 1) * 8, sy * 256 + my * 16 + (t >> 1) * 8);
                    }
                }
        }
    return pixels;
}

bool readMegaManX(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const MegaManX* g = megaManX(c);
    Snes& s = static_cast<Snes&>(c);
    MmxLevel l;
    if (!g || !mmxLevel(s, *g, l)) return false;
    uint32_t backdrop = 0;
    std::vector<uint32_t> front = mmxPlane(s, l, 0xE800, g->scenes, l.width, l.height, l.stride, 0, backdrop);
    scenes.push_back(gameScene(std::move(front), l.width * 256, l.height * 256, backdrop, g->names[l.number]));
    if (l.backWidth > 0 && l.backHeight > 0 && l.backWidth * l.backHeight <= 0x400) {
        uint32_t back = 0;
        std::vector<uint32_t> pixels = mmxPlane(s, l, 0xEC00, 0xA600, l.backWidth, l.backHeight, l.backWidth, 1, back);
        for (uint32_t& p : pixels)
            if (!p) p = back;
        scenes.push_back(gameScene(std::move(pixels), l.backWidth * 256, l.backHeight * 256, back, g->names[l.number], true));
    }
    return true;
}

bool megaManXCamera(Console& c, LevelCamera& camera) {
    const MegaManX* g = megaManX(c);
    Snes& s = static_cast<Snes&>(c);
    MmxLevel l;
    if (!g || !mmxLevel(s, *g, l)) return false;
    camera.level = g->names[l.number];
    camera.x = wramWord(s, g->camera) - g->cameraOffset;
    camera.y = wramWord(s, g->camera + 2);
    camera.width = 256;
    camera.height = 224;
    return true;
}
}  // namespace

const LevelGame kDonkeyKongCountry = {
    "Donkey Kong Country",
    [](Console& c) { return titleIs(c, "DONKEY KONG COUNTRY"); },
    dkcName,
    readDonkeyKongCountry,
    donkeyKongCountryCamera,
};

const LevelGame kMegaManX = {
    "Mega Man X",
    [](Console& c) { return megaManX(c) != nullptr; },
    mmxName,
    readMegaManX,
    megaManXCamera,
};

const LevelGame kSuperCastlevania4 = {
    "Super Castlevania IV",
    [](Console& c) { return titleIs(c, "SUPER CASTLEVANIA 4"); },
    sc4Name,
    readSuperCastlevania4,
    superCastlevania4Camera,
};

const LevelGame kSuperMetroid = {
    "Super Metroid",
    [](Console& c) { return titleIs(c, "Super Metroid"); },
    metroidName,
    readSuperMetroid,
    superMetroidCamera,
};

const LevelGame kSuperMarioWorld = {
    "Super Mario World",
    [](Console& c) { return titleIs(c, "SUPER MARIOWORLD"); },
    smwName,
    readSuperMarioWorld,
    superMarioWorldCamera,
};

const LevelGame kLinkToThePast = {
    "The Legend of Zelda: A Link to the Past",
    [](Console& c) { return titleIs(c, "THE LEGEND OF ZELDA"); },
    alttpName,
    readAlttp,
    alttpCamera,
};

const LevelGame kYoshisIsland = {
    "Super Mario World 2 - Yoshi's Island",
    [](Console& c) { return titleIs(c, "YOSHI'S ISLAND"); },
    yiName,
    readYoshisIsland,
    yoshisIslandCamera,
};

}  // namespace plumnin
