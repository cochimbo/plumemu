// Level reader for Wario Land 4 (Game Boy Advance, the cartridge sold in America and Europe,
// AWAE), read from the cartridge (level_reader.h). The format is the one the community's
// level editor (WL4Editor) documents:
//
//   A level is a list of rooms, 0x2C bytes each (the table of the levels' lists at
//   0878F280, by the level's number; how many, in the level's header, the table at 08639068,
//   12 bytes a level). A room says its tileset and, for each of its four layers, how it is
//   stored (0x10: 16x16 tiles, a width and a height in tiles then the tiles run-length
//   packed in two passes, low bytes then high ones; 0x20: a GBA tile map, 32 or 64 entries
//   wide) and where. Layer 0 is in front of the playfield, layer 1 is the playfield and
//   layer 2 behind it, unless the room's effect byte says another order; layer 3 is the far
//   background. A tileset (36 bytes, at 083F2298): its foreground patterns (from tile 0x41),
//   its background ones (up to tile 0x5FF), its 16 palettes and its 16x16 tiles (four tile
//   map entries each). Tiles 0 to 0x3F are the tileset's animated ones (water, lava): the
//   first picture of each, from the table of animations at 083F7828.
//
//   The game copies the header of the room being played to 03000074 and the level's number
//   is at 03000023; the camera, in pixels, is at 030000AC and 030000AE. The whole room is
//   drawn (its three front layers) but the two tiles around it the camera never reaches,
//   and its far background, repeated over the room's size, as a scene of its own.
#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// The cartridge's tables.
constexpr uint32_t kTilesets = 0x083F2298, kLevelHeaders = 0x08639068, kLevelIndex = 0x086391C4, kLevelNames = 0x0863A3AC,
                   kRoomTables = 0x0878F280, kAnimatedIds = 0x083F8098, kAnimations = 0x083F7828;
// Work RAM: the level's number, the room being played (a copy of its header) and the camera.
constexpr uint32_t kLevelId = 0x03000023, kRoomHeader = 0x03000074, kCameraX = 0x030000AC;
constexpr int kRoomHeaderSize = 0x2C, kPassages = 6, kStages = 6;
// The tiles around a room that the camera never shows (WL4Editor's camera boxes start there too).
constexpr int kEdge = 2;

class Rom {
public:
    explicit Rom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    // `count` 16-bit entries packed in two passes (the low bytes, then the high ones), each a
    // 1 (bytes) or 2 (16-bit headers) then run headers until a 0: top bit set, a byte
    // repeated; else that many bytes as they are.
    std::vector<uint16_t> layer(uint32_t at, size_t count) const {
        std::vector<uint16_t> out(count, 0);
        for (int pass = 0; pass < 2; ++pass) {
            const int shift = pass * 8;
            const bool wide = u8(at++) != 1;
            size_t d = 0;
            auto next = [&]() -> int {
                int v = u8(at++);
                if (wide) v = v << 8 | u8(at++);
                return v;
            };
            const int runBit = wide ? 0x8000 : 0x80;
            for (int v = next(); v && valid(at); v = next()) {
                const int n = v & (runBit - 1);
                const bool run = v & runBit;
                const uint8_t repeated = run ? u8(at++) : 0;
                for (int i = 0; i < n; ++i, ++d) {
                    const uint8_t b = run ? repeated : u8(at++);
                    if (d < count) out[d] |= static_cast<uint16_t>(b << shift);
                }
            }
        }
        return out;
    }

private:
    const std::vector<uint8_t>& rom_;
};

bool isWarioLand4(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    if (!g) return false;
    const std::vector<uint8_t>& rom = g->rom();
    if (rom.size() < 0x800000 || !std::equal(rom.begin() + 0xAC, rom.begin() + 0xB0, "AWAE")) return false;
    // The tables where they should be: the first level's rooms, and the first tileset's
    // 16x16 tiles.
    const Rom r(rom);
    return r.valid(r.u32(kRoomTables)) && r.valid(r.u32(kTilesets + 0x14));
}

uint8_t byte(GameBoyAdvance& g, uint32_t at) { return static_cast<uint8_t>(g.peek32(at & ~3u) >> ((at & 3) * 8)); }

uint32_t gbaColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

// The level being played and its room: the room's header in the cartridge.
struct Place {
    int level = -1, room = -1;
    uint32_t header = 0;
    std::string name;
};

// The level's name, as the game writes it (its letters: digits, capitals, small letters,
// then . and &; FF a space).
std::string levelName(const Rom& r, int level) {
    for (int p = 0; p < kPassages; ++p)
        for (int s = 0; s < kStages; ++s) {
            const uint32_t entry = kLevelIndex + static_cast<uint32_t>(p * 24 + s * 4);
            if (r.u8(kLevelHeaders + r.u32(entry) * 12) != level) continue;
            const uint32_t at = r.u32(kLevelNames + static_cast<uint32_t>(p * 24 + s * 4));
            static const char kLetters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.&";
            std::string name;
            for (uint32_t i = 0; i < 26; ++i) {
                const uint8_t ch = r.u8(at + i);
                name += ch < 64 ? kLetters[ch] : ' ';
            }
            const size_t first = name.find_first_not_of(' '), last = name.find_last_not_of(' ');
            // A stage the game leaves empty is named all zeros.
            if (first != std::string::npos && name.find_first_not_of("0 ") != std::string::npos) return name.substr(first, last - first + 1);
        }
    return "Nivel " + std::to_string(level);
}

// The room's size in tiles: its playfield's.
bool roomSize(const Rom& r, uint32_t header, int& w, int& h) {
    if ((r.u8(header + 2) & 0x30) != 0x10) return false;
    const uint32_t at = r.u32(header + 12);
    w = r.u8(at), h = r.u8(at + 1);
    return w > 0 && h > 0;
}

bool place(GameBoyAdvance& g, Place& p) {
    const Rom r(g.rom());
    p.level = byte(g, kLevelId);
    // The level's header (its number first, then how many rooms it has).
    int rooms = 0;
    for (uint32_t h = 0; h < 0x40; ++h)
        if (r.u8(kLevelHeaders + h * 12) == p.level) {
            rooms = r.u8(kLevelHeaders + h * 12 + 1);
            break;
        }
    const uint32_t table = r.u32(kRoomTables + static_cast<uint32_t>(p.level) * 4);
    if (!rooms || !r.valid(table)) return false;
    uint8_t now[kRoomHeaderSize];
    for (uint32_t i = 0; i < kRoomHeaderSize; ++i) now[i] = byte(g, kRoomHeader + i);
    for (int room = 0; room < rooms && room < 64; ++room) {
        const uint32_t h = table + static_cast<uint32_t>(room) * kRoomHeaderSize;
        bool same = true;
        for (uint32_t i = 0; i < kRoomHeaderSize && same; ++i) same = r.u8(h + i) == now[i];
        if (!same) continue;
        // Only a room with a playfield of 16x16 tiles (not the shop's).
        int w = 0, hh = 0;
        if (!roomSize(r, h, w, hh) || w <= 2 * kEdge || hh <= 2 * kEdge) return false;
        p.room = room;
        p.header = h;
        p.name = levelName(r, p.level) + ", sala " + std::to_string(room + 1);
        return true;
    }
    return false;
}

// A tileset as the game puts it in VRAM: its 0x600 patterns and 16 palettes, and its 16x16
// tiles.
struct Tileset {
    std::vector<uint8_t> patterns = std::vector<uint8_t>(0x600 * 32, 0);
    std::array<uint32_t, 256> palette{};
    uint32_t tiles = 0;
};

Tileset tileset(const Rom& r, int id) {
    Tileset t;
    const uint32_t ts = kTilesets + static_cast<uint32_t>(id) * 36;
    for (uint32_t i = 0; i < 256; ++i) t.palette[i] = gbaColour(r.u16(r.u32(ts + 8) + i * 2));
    auto copy = [&](uint32_t from, size_t tile, size_t bytes) {
        for (size_t i = 0; i < bytes && tile * 32 + i < t.patterns.size(); ++i) t.patterns[tile * 32 + i] = r.u8(from + static_cast<uint32_t>(i));
    };
    // The animated tiles, four for each of the 16 animations (the first picture; an
    // animation numbered 0 is drawn as the 1st, as the game leaves it).
    for (uint32_t k = 0; k < 16; ++k) {
        uint16_t anim = r.u16(kAnimatedIds + static_cast<uint32_t>(id) * 32 + k * 2);
        if (!anim) anim = 1;
        if (anim >= 0x10E) continue;
        copy(r.u32(kAnimations + anim * 8u + 4), k * 4, 4 * 32);
    }
    const uint32_t fgLength = std::min<uint32_t>(r.u32(ts + 4), 0x5BF * 32), bgLength = std::min<uint32_t>(r.u32(ts + 16), 0x5BF * 32);
    copy(r.u32(ts), 0x41, fgLength);
    copy(r.u32(ts + 12), 0x600 - 1 - bgLength / 32, bgLength);
    t.tiles = r.u32(ts + 0x14);
    return t;
}

// Puts a tile map entry's 8x8 pattern at x, y: blended over what is there with eva and evb
// (in 16ths), or as it is when eva is 16 and evb 0.
void drawTile(const Tileset& t, uint16_t e, int x0, int y0, std::vector<uint32_t>& pixels, int width, int height, int eva = 16, int evb = 0,
              int firstTile = 0) {
    const int tile = (e & 0x3FF) + firstTile, hf = (e >> 10) & 1, vf = (e >> 11) & 1, pl = e >> 12;
    const size_t at = static_cast<size_t>(tile) * 32;
    if (at + 32 > t.patterns.size()) return;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const int sx = hf ? 7 - x : x, sy = vf ? 7 - y : y;
            const int v = (t.patterns[at + static_cast<size_t>(sy * 4 + sx / 2)] >> ((sx & 1) * 4)) & 15;
            const int px = x0 + x, py = y0 + y;
            if (!v || px < 0 || py < 0 || px >= width || py >= height) continue;
            uint32_t& out = pixels[static_cast<size_t>(py) * width + px];
            const uint32_t c = t.palette[static_cast<size_t>(pl * 16 + v)];
            if (eva == 16 && evb == 0) {
                out = c;
                continue;
            }
            const uint32_t under = out ? out : 0xFF000000u;
            uint32_t mixed = 0xFF000000u;
            for (int s = 0; s < 24; s += 8) {
                const int a = static_cast<int>((c >> s) & 0xFF), b = static_cast<int>((under >> s) & 0xFF);
                mixed |= static_cast<uint32_t>(std::min(255, (a * eva + b * evb) / 16)) << s;
            }
            out = mixed;
        }
}

// The layer stored as 16x16 tiles: its width and height in tiles, and the tiles.
bool tileLayer(const Rom& r, uint32_t at, int& w, int& h, std::vector<uint16_t>& tiles) {
    w = r.u8(at), h = r.u8(at + 1);
    if (!w || !h || !r.valid(at)) return false;
    tiles = r.layer(at + 2, static_cast<size_t>(w) * h);
    return true;
}

std::string wario4Name(Console& c) {
    if (!isWarioLand4(c)) return {};
    Place p;
    return place(static_cast<GameBoyAdvance&>(c), p) ? p.name : std::string();
}

bool readWario4(Console& c, std::vector<LevelMap::Scene>& scenes) {
    if (!isWarioLand4(c)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    Place p;
    if (!place(g, p)) return false;
    const Rom r(g.rom());
    int roomW = 0, roomH = 0;
    if (!roomSize(r, p.header, roomW, roomH)) return false;
    // The two tiles around the room the camera never shows are left out.
    if (roomW <= 2 * kEdge || roomH <= 2 * kEdge) return false;
    const int width = (roomW - 2 * kEdge) * 16, height = (roomH - 2 * kEdge) * 16;
    const Tileset t = tileset(r, r.u8(p.header));
    const uint8_t effect = r.u8(p.header + 0x1A);
    // Each layer's priority (0 the front one), as WL4Editor reads the effect byte: layers 0, 1
    // and 2 have 0, 1, 2; or 1, 0, 2; or 2, 0, 1. They are drawn from the back one.
    int priority[3] = {0, 1, 2};
    if ((effect & 3) == 1 || (effect & 3) == 2) priority[0] = 1, priority[1] = 0;
    else if ((effect & 3) == 3) priority[0] = 2, priority[1] = 0, priority[2] = 1;
    int order[3];
    for (int layer = 0; layer < 3; ++layer) order[priority[layer]] = layer;
    // Layer 0 laid translucent (effect 8 and up): its weight and what is under it's.
    static const int kBlend[11][2] = {{7, 16}, {10, 16}, {13, 16}, {16, 16}, {16, 0}, {13, 3}, {10, 6}, {7, 9}, {5, 11}, {3, 13}, {0, 16}};
    int eva = 16, evb = 0;
    if (effect > 7 && (effect - 8) / 4 < 11) eva = kBlend[(effect - 8) / 4][0], evb = kBlend[(effect - 8) / 4][1];
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int i = 2; i >= 0; --i) {
        const int layer = order[i];
        const uint8_t mapping = r.u8(p.header + 1 + static_cast<uint32_t>(layer)) & 0x30;
        const uint32_t at = r.u32(p.header + 8 + static_cast<uint32_t>(layer) * 4);
        const int a = layer == 0 ? eva : 16, b = layer == 0 ? evb : 0;
        if (mapping == 0x10) {
            int w = 0, h = 0;
            std::vector<uint16_t> tiles;
            if (!tileLayer(r, at, w, h, tiles)) continue;
            for (int ty = 0; ty < h; ++ty)
                for (int tx = 0; tx < w; ++tx) {
                    const uint32_t tile = tiles[static_cast<size_t>(ty * w + tx)];
                    if (tile >= 0x300) continue;
                    for (int q = 0; q < 4; ++q)
                        drawTile(t, r.u16(t.tiles + tile * 8 + static_cast<uint32_t>(q) * 2), (tx - kEdge) * 16 + (q & 1) * 8, (ty - kEdge) * 16 + (q >> 1) * 8, pixels,
                                 width, height, a, b);
                }
        } else if (mapping == 0x20 && layer == 0) {
            // A GBA tile map over the room's first screens (a fog, a glow): left out.
            continue;
        }
    }
    // Where no layer has anything the far background shows: black in the playfield's scene.
    const uint32_t backdrop = 0xFF000000;
    scenes.push_back(gameScene(std::move(pixels), width, height, backdrop, p.name));
    // The far background: a GBA tile map 32 or 64 entries wide and high, repeated.
    if ((r.u8(p.header + 4) & 0x30) == 0x20 && r.u8(p.header + 0x19) != 3) {
        const uint32_t at = r.u32(p.header + 20);
        const uint8_t size = r.u8(at);
        const int w = (1 + (size & 1)) * 32, h = (1 + ((size >> 1) & 1)) * 32;
        const std::vector<uint16_t> map = r.layer(at + 1, static_cast<size_t>(w) * h);
        // A map two screens wide is stored as two 32x32 halves, the left one first.
        auto entry = [&](int x, int y) -> uint16_t {
            if (size == 1) return map[static_cast<size_t>((x >= 32 ? 1024 : 0) + y * 32 + (x & 31))];
            return map[static_cast<size_t>(y * w + x)];
        };
        std::vector<uint32_t> back(static_cast<size_t>(width) * height, 0);
        for (int y = 0; y < height; y += 8)
            for (int x = 0; x < width; x += 8) {
                // Its entries count the patterns from tile 0x200.
                drawTile(t, entry((x / 8) % w, (y / 8) % h), x, y, back, width, height, 16, 0, 0x200);
            }
        for (uint32_t& px : back)
            if (!px) px = t.palette[0];
        scenes.push_back(gameScene(std::move(back), width, height, backdrop, p.name, true));
    }
    return true;
}

bool wario4Camera(Console& c, LevelCamera& camera) {
    if (!isWarioLand4(c)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    Place p;
    if (!place(g, p)) return false;
    const uint32_t xy = g.peek32(kCameraX);
    camera.level = p.name;
    camera.x = static_cast<int>(xy & 0xFFFF) - kEdge * 16;
    camera.y = static_cast<int>(xy >> 16) - kEdge * 16;
    camera.width = 240;
    camera.height = 160;
    return true;
}

}  // namespace

const LevelGame kWarioLand4 = {
    "Wario Land 4",
    isWarioLand4,
    wario4Name,
    readWario4,
    wario4Camera,
};

}  // namespace plumnin
