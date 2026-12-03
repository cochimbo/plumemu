// Level reader for Metroid Fusion and Metroid: Zero Mission (Game Boy Advance, the
// American cartridges), read from the cartridge (level_reader.h). Both games share an
// engine:
//
//   Each area (a sector, Brinstar...) is a list of rooms, 60 bytes each (the table of the
//   areas' lists at kAreas): the room's tileset, how each background is stored, pointers to
//   their data, and where the room sits on the area's map (mapX and mapY, in screens of
//   15x10 16x16 blocks; a room's data starts 2 blocks up and left of its first screen). The
//   backgrounds the room scrolls with (BG1, and BG2 and BG0 when stored the same way) are a
//   width and a height in blocks and the blocks packed in two passes, low bytes then high
//   ones (runs of a byte, or of bytes as they are). A tileset (20 bytes, at kTilesets):
//   its 4bpp patterns (LZ77, put at 06005800), its palette, and its blocks (4 tile map
//   entries each, tiles counted from 06004000). The patterns every tileset shares (doors,
//   blocks you shoot) are at 06004800, and their palettes are the first rows; Zero Mission
//   keeps the blocks of those in a table of their own, after the tileset's.
//
//   The whole area being played is drawn, every room where its map coordinates put it,
//   on black (the far background, BG3, is left out).
#include <algorithm>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

struct MetroidGba {
    const char* code;
    bool fusion;
    uint32_t tilesets, areas, commonPalette, commonPatterns, commonBlocks;
    int areaCount;
    uint32_t area, room, cameraX, cameraY;  // RAM: gCurrentArea, gCurrentRoom, gBg1XPosition, gBg1YPosition
    const char* const* names;
};

const char* const kZeroMissionAreas[] = {"Brinstar", "Kraid", "Norfair", "Ridley", "Tourian", "Crateria", "Chozodia"};
const char* const kFusionAreas[] = {"Cubierta principal", "Sector 1 (SRX)", "Sector 2 (TRO)", "Sector 3 (PYR)",
                                    "Sector 4 (AQA)",     "Sector 5 (ARC)", "Sector 6 (NOC)"};

const MetroidGba kZeroMission = {"BMXE", false, 0x0833DFDC, 0x0875FAC4, 0x085DFE20, 0x085D940C, 0x083655A0, 7,
                                 0x03000054, 0x03000055, 0x030013B8, 0x030013BA, kZeroMissionAreas};
const MetroidGba kFusion = {"AMTE", true, 0x083BF888, 0x0879B8BC, 0x0840805C, 0x083F28C8, 0, 7,
                            0x0300002C, 0x0300002D, 0x03001228, 0x0300122A, kFusionAreas};

class Rom {
public:
    explicit Rom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    std::vector<uint8_t> lz77(uint32_t at) const {
        std::vector<uint8_t> out;
        if (u8(at) != 0x10) return out;
        const size_t size = std::min<size_t>(u32(at) >> 8, 0x10000);
        out.reserve(size);
        at += 4;
        while (out.size() < size && valid(at)) {
            const uint8_t flags = u8(at++);
            for (int b = 0; b < 8 && out.size() < size; ++b) {
                if (flags & (0x80 >> b)) {
                    const int x = u8(at) << 8 | u8(at + 1);
                    at += 2;
                    const size_t back = static_cast<size_t>(x & 0xFFF) + 1;
                    for (int n = (x >> 12) + 3; n > 0 && out.size() < size; --n) out.push_back(back <= out.size() ? out[out.size() - back] : 0);
                } else {
                    out.push_back(u8(at++));
                }
            }
        }
        return out;
    }
    // A background: its width and height in blocks, then the blocks in two passes (the low
    // bytes, then the high ones), each a 1- or 2-byte run header (top bit: one byte
    // repeated, 0 for nothing written) until a 0.
    bool background(uint32_t at, int& width, int& height, std::vector<uint16_t>& blocks) const {
        width = u8(at), height = u8(at + 1);
        at += 2;
        if (width == 0 || height == 0) return false;
        const size_t count = static_cast<size_t>(width) * height;
        blocks.assign(count, 0);
        for (int pass = 0; pass < 2; ++pass) {
            const int shift = pass * 8;
            size_t d = 0;
            const bool wide = u8(at++) != 1;
            auto next = [&]() -> int {
                int v = u8(at++);
                if (wide) v = v << 8 | u8(at++);
                return v;
            };
            const int runBit = wide ? 0x8000 : 0x80;
            for (int v = next(); v && valid(at); v = next()) {
                if (v & runBit) {
                    const int n = v & (runBit - 1);
                    const uint8_t b = u8(at++);
                    if (b)
                        for (int i = 0; i < n && d + static_cast<size_t>(i) < count; ++i) blocks[d + static_cast<size_t>(i)] |= static_cast<uint16_t>(b << shift);
                    d += static_cast<size_t>(n);
                } else {
                    for (int i = 0; i < v; ++i, ++d) {
                        const uint8_t b = u8(at++);
                        if (d < count) blocks[d] |= static_cast<uint16_t>(b << shift);
                    }
                }
            }
        }
        return true;
    }

private:
    const std::vector<uint8_t>& rom_;
};

const MetroidGba* gameOf(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    if (!g) return nullptr;
    const std::vector<uint8_t>& rom = g->rom();
    if (rom.size() < 0x800000) return nullptr;
    for (const MetroidGba* m : {&kZeroMission, &kFusion})
        if (std::equal(rom.begin() + 0xAC, rom.begin() + 0xB0, m->code)) {
            // The tables where they should be: the first area's first room has a tileset.
            const Rom r(rom);
            const uint32_t first = r.u32(m->areas);
            if (r.valid(first) && r.valid(r.u32(first + 12)) && r.u8(r.u32(m->tilesets)) == 0x10) return m;
        }
    return nullptr;
}

struct Room {
    int tileset = 0, mapX = 0, mapY = 0;
    uint8_t props[4] = {};
    uint32_t data[3] = {};  // BG0, BG1, BG2
};

std::vector<Room> areaRooms(const Rom& r, const MetroidGba& m, int area) {
    std::vector<Room> rooms;
    const uint32_t base = r.u32(m.areas + static_cast<uint32_t>(area) * 4);
    // Up to the next area's list (the lists follow each other), or what stops looking like rooms.
    uint32_t end = base + 60 * 128;
    for (int i = 0; i < 16; ++i) {
        const uint32_t o = r.u32(m.areas + static_cast<uint32_t>(i) * 4);
        if (r.valid(o) && o > base) end = std::min(end, o);
    }
    for (uint32_t e = base; e + 60 <= end; e += 60) {
        Room room;
        room.tileset = r.u8(e);
        for (int k = 0; k < 4; ++k) room.props[k] = r.u8(e + 1 + static_cast<uint32_t>(k));
        for (int k = 0; k < 3; ++k) room.data[k] = r.u32(e + 8 + static_cast<uint32_t>(k) * 4);
        room.mapX = r.u8(e + 53), room.mapY = r.u8(e + 54);
        if (room.tileset >= 0x70 || !r.valid(room.data[1])) break;
        rooms.push_back(room);
    }
    return rooms;
}

uint32_t gbaColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

struct Place {
    int area = -1, room = -1;
    std::vector<Room> rooms;
    int left = 0, top = 0, width = 0, height = 0;  // in blocks
};

bool place(GameBoyAdvance& g, const MetroidGba& m, Place& p) {
    p.area = static_cast<int>(g.peek32(m.area & ~3u) >> ((m.area & 3) * 8) & 0xFF);
    p.room = static_cast<int>(g.peek32(m.room & ~3u) >> ((m.room & 3) * 8) & 0xFF);
    if (p.area >= m.areaCount) return false;
    const Rom r(g.rom());
    p.rooms = areaRooms(r, m, p.area);
    if (p.room >= static_cast<int>(p.rooms.size())) return false;
    int right = 0, bottom = 0;
    bool first = true;
    for (const Room& room : p.rooms) {
        const int w = r.u8(room.data[1]), h = r.u8(room.data[1] + 1);
        const int x = room.mapX * 15 - 2, y = room.mapY * 10 - 2;
        if (first) p.left = x, p.top = y, right = x + w, bottom = y + h, first = false;
        p.left = std::min(p.left, x), p.top = std::min(p.top, y), right = std::max(right, x + w), bottom = std::max(bottom, y + h);
    }
    p.width = right - p.left, p.height = bottom - p.top;
    return p.width > 0 && p.height > 0 && static_cast<int64_t>(p.width) * p.height <= 4096 * 1024;
}

std::string metroidName(Console& c) {
    const MetroidGba* m = gameOf(c);
    if (!m) return {};
    Place p;
    if (!place(static_cast<GameBoyAdvance&>(c), *m, p)) return {};
    return m->names[p.area];
}

bool readMetroid(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const MetroidGba* m = gameOf(c);
    if (!m) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    Place p;
    if (!place(g, *m, p)) return false;
    const Rom r(g.rom());
    const int width = p.width * 16, height = p.height * 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    // VRAM from 06004000: the shared patterns at 4800, the tileset's at 5800.
    std::vector<uint8_t> common(0x1000);
    for (uint32_t i = 0; i < 0x1000; ++i) common[i] = r.u8(m->commonPatterns + i);
    int loaded = -1;
    std::vector<uint8_t> vram;
    uint32_t pal[16][16] = {};
    std::vector<uint16_t> blockTiles;
    // Every room on black first (rooms overlap by their edges, and some lie on others).
    for (const Room& room : p.rooms) {
        const int w = r.u8(room.data[1]), h = r.u8(room.data[1] + 1);
        const int ox = (room.mapX * 15 - 2 - p.left) * 16, oy = (room.mapY * 10 - 2 - p.top) * 16;
        for (int y = 0; y < h * 16 && oy + y < height; ++y)
            for (int x = 0; x < w * 16 && ox + x < width; ++x) pixels[static_cast<size_t>(oy + y) * width + ox + x] = 0xFF000000;
    }
    // Each room's edge (the 2 blocks a room keeps around its screens, which lie on its
    // neighbours') first, then the insides, so that no edge covers a neighbour's inside.
    for (int pass = 0; pass < 2; ++pass)
    for (const Room& room : p.rooms) {
        if (room.tileset != loaded) {
            loaded = room.tileset;
            const uint32_t ts = m->tilesets + static_cast<uint32_t>(room.tileset) * 20;
            vram.assign(0xC000, 0);
            std::copy(common.begin(), common.end(), vram.begin() + 0x800);
            const std::vector<uint8_t> patterns = r.lz77(r.u32(ts));
            std::copy(patterns.begin(), patterns.begin() + static_cast<long>(std::min<size_t>(patterns.size(), vram.size() - 0x1800)), vram.begin() + 0x1800);
            const uint32_t palette = r.u32(ts + 4), tilemap = r.u32(ts + 12);
            for (int i = 0; i < 256; ++i) pal[i / 16][i % 16] = 0;
            if (m->fusion) {
                for (int i = 0; i < 14 * 16; ++i) pal[2 + i / 16][i % 16] = gbaColour(r.u16(palette + static_cast<uint32_t>(i) * 2));
                for (int i = 0; i < 3 * 16; ++i) pal[i / 16][i % 16] = gbaColour(r.u16(m->commonPalette + static_cast<uint32_t>(i) * 2));
                blockTiles.resize(0x400 * 4);
                for (size_t i = 0; i < blockTiles.size(); ++i) blockTiles[i] = r.u16(tilemap + 2 + static_cast<uint32_t>(i) * 2);
            } else {
                for (int i = 0; i < 13 * 16; ++i) pal[3 + i / 16][i % 16] = gbaColour(r.u16(palette + 32 + static_cast<uint32_t>(i) * 2));
                for (int i = 1; i < 3 * 16; ++i) pal[i / 16][i % 16] = gbaColour(r.u16(m->commonPalette + static_cast<uint32_t>(i) * 2));
                blockTiles.resize(0x1000 + 0x340);
                for (size_t i = 0; i < 0x1000; ++i) blockTiles[i] = r.u16(tilemap + 2 + static_cast<uint32_t>(i) * 2);
                for (size_t i = 0; i < 0x340; ++i) blockTiles[0x1000 + i] = r.u16(m->commonBlocks + static_cast<uint32_t>(i) * 2);
            }
        }
        const int ox = (room.mapX * 15 - 2 - p.left) * 16, oy = (room.mapY * 10 - 2 - p.top) * 16;
        // Its backgrounds from the back one: BG2, BG1, BG0.
        for (int k : {2, 1, 0}) {
            // BG2 and BG0 only when they are plain layers of blocks: not stored another way
            // (LZ77), and not BG0 laid translucent over the room (a haze, water, darkness).
            if (k == 2 && !(room.props[k] & 0x10)) continue;
            if (k == 0 && room.props[k] != 0x10) continue;
            int w = 0, h = 0;
            std::vector<uint16_t> blocks;
            if (!r.background(room.data[k], w, h, blocks)) continue;
            for (int by = 0; by < h; ++by)
                for (int bx = 0; bx < w; ++bx) {
                    const bool edge = bx < 2 || by < 2 || bx >= w - 2 || by >= h - 2;
                    if (edge != (pass == 0)) continue;
                    const size_t b = blocks[static_cast<size_t>(by * w + bx)];
                    if (b == 0 || b * 4 + 3 >= blockTiles.size()) continue;
                    for (int q = 0; q < 4; ++q) {
                        const uint16_t e = blockTiles[b * 4 + static_cast<size_t>(q)];
                        const int tile = e & 0x3FF, hf = (e >> 10) & 1, vf = (e >> 11) & 1, pl = e >> 12;
                        const size_t at = static_cast<size_t>(tile) * 32;
                        if (at + 32 > vram.size()) continue;
                        const int tx = ox + bx * 16 + (q & 1) * 8, ty = oy + by * 16 + (q >> 1) * 8;
                        for (int y = 0; y < 8; ++y)
                            for (int x = 0; x < 8; ++x) {
                                const int sx = hf ? 7 - x : x, sy = vf ? 7 - y : y;
                                const int v = (vram[at + static_cast<size_t>(sy * 4 + sx / 2)] >> ((sx & 1) * 4)) & 15;
                                if (!v || tx + x >= width || ty + y >= height) continue;
                                pixels[static_cast<size_t>(ty + y) * width + tx + x] = pal[pl][v];
                            }
                    }
                }
        }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000, m->names[p.area]));
    return true;
}

bool metroidCamera(Console& c, LevelCamera& camera) {
    const MetroidGba* m = gameOf(c);
    if (!m) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    Place p;
    if (!place(g, *m, p)) return false;
    const Room& room = p.rooms[static_cast<size_t>(p.room)];
    const uint32_t xy = g.peek32(m->cameraX);  // X and Y, a quarter of a pixel each
    camera.level = m->names[p.area];
    camera.x = (room.mapX * 15 - 2 - p.left) * 16 + static_cast<int>(xy & 0xFFFF) / 4;
    camera.y = (room.mapY * 10 - 2 - p.top) * 16 + static_cast<int>(xy >> 16) / 4;
    camera.width = 240;
    camera.height = 160;
    return true;
}

}  // namespace

const LevelGame kMetroidGba = {
    "Metroid Fusion y Metroid: Zero Mission",
    [](Console& c) { return gameOf(c) != nullptr; },
    metroidName,
    readMetroid,
    metroidCamera,
};

}  // namespace plumnin
