// Level reader for Castlevania: Aria of Sorrow and Castlevania: Harmony of Dissonance (Game
// Boy Advance, the American cartridges), read from the cartridge (level_reader.h). Both keep
// the castle the same way:
//
//   The castle is a list of sectors (where kAreas points), each a list of rooms. A room (36
//   bytes): its layers (up to 3: how far back it is, its BG control and a pointer to the
//   layer: its width and height in screens of 8x8 blocks of 32x32, its tileset and its
//   blocks, a word each: the block's number, bit 14 flips it across, bit 15 upside down), the
//   graphics it loads into VRAM (pages of LZ77-compressed or plain tiles, in chunks of 2 KB),
//   its palettes and where it is on the castle's map (in screens). A tileset (LZ77, its
//   first 4 bytes left out) gives each block's 16 tile map entries (one byte each, a tile of
//   256 colours, in the tilesets of 256 colours); block 0 is empty.
//
//   The whole castle is drawn, every room where the map puts it, on black: the layers as
//   large as the room (the far backgrounds, smaller, that scroll slower, are left out). Aria
//   of Sorrow's castle and the Chaotic Realm are one map; Harmony of Dissonance has two
//   castles, A and B, drawn as the one being played (its rooms one screen tall without
//   their last row of blocks, which the game never shows). A castle larger than 48 million pixels
//   is drawn at half size.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

struct CastlevaniaGba {
    const char* code;
    bool harmony;     // Harmony of Dissonance (its own room, layer, graphics and palette lists)
    uint32_t areas;   // a pointer to the list of sectors
    uint32_t room;    // RAM: a pointer to the room being played
    uint32_t camera;  // RAM: the camera (the front layer's X and Y, a halfword each)
};

const CastlevaniaGba kAriaOfSorrow = {"A2CE", false, 0x08001990, 0x02000088, 0x03002C6C};
const CastlevaniaGba kHarmonyOfDissonance = {"ACHE", true, 0x08001EC8, 0x02000068, 0x03002B2C};

class Rom {
public:
    explicit Rom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    // LZ77 (BIOS type 0x10), without the first 4 bytes of what it gives (a header of the game's).
    std::vector<uint8_t> lz77(uint32_t at) const {
        std::vector<uint8_t> out;
        if (u8(at) != 0x10) return out;
        const size_t size = std::min<size_t>(u32(at) >> 8, 0x20000);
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
        if (out.size() < 4) return {};
        out.erase(out.begin(), out.begin() + 4);
        return out;
    }

private:
    const std::vector<uint8_t>& rom_;
};

const CastlevaniaGba* gameOf(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    if (!g) return nullptr;
    const std::vector<uint8_t>& rom = g->rom();
    if (rom.size() < 0x800000) return nullptr;
    for (const CastlevaniaGba* m : {&kAriaOfSorrow, &kHarmonyOfDissonance})
        if (std::equal(rom.begin() + 0xAC, rom.begin() + 0xB0, m->code)) {
            // The tables where they should be: the first sector's first room.
            const Rom r(rom);
            const uint32_t sectors = r.u32(m->areas);
            if (r.valid(sectors) && r.valid(r.u32(sectors)) && r.valid(r.u32(r.u32(sectors)))) return m;
        }
    return nullptr;
}

struct Layer {
    int z = 0, width = 0, height = 0, pixelWidth = 0, pixelHeight = 0;  // in screens; pixels (Aria only)
    uint16_t control = 0;
    int tilesetType = 0;
    uint32_t tileset = 0, blocks = 0;
};

struct Room {
    uint32_t address = 0;
    int mapX = 0, mapY = 0, width = 1, height = 1;  // in screens
    bool castleB = false;
    uint32_t gfx = 0, palettes = 0;
    std::vector<Layer> layers;
};

Room readRoom(const Rom& r, const CastlevaniaGba& m, uint32_t at) {
    Room room;
    room.address = at;
    const uint32_t layers = r.u32(at + 8);
    room.gfx = r.u32(at + 12);
    room.palettes = r.u32(at + (m.harmony ? 20 : 16));
    if (m.harmony) {
        const uint32_t extra = r.u32(at + 32);
        room.mapX = static_cast<int>(extra >> 16 & 0x7F), room.mapY = static_cast<int>(extra >> 23 & 0x7F);
        room.castleB = (extra >> 30) & 1;
    } else {
        const uint32_t extra = r.u32(at + 36 - 4);
        room.mapX = static_cast<int>(extra >> 16 & 0x7F), room.mapY = static_cast<int>(extra >> 23 & 0x7F);
    }
    for (int i = 0; i < 3; ++i) {
        Layer l;
        uint32_t meta;
        if (m.harmony) {
            const uint32_t e = layers + static_cast<uint32_t>(i) * 8;
            l.z = r.u8(e), l.control = r.u16(e + 2), meta = r.u32(e + 4);
        } else {
            const uint32_t e = layers + static_cast<uint32_t>(i) * 12;
            l.z = r.u8(e), l.control = r.u16(e + 2), l.pixelWidth = r.u16(e + 4), l.pixelHeight = r.u16(e + 6), meta = r.u32(e + 8);
        }
        if (!r.valid(layers) || !r.valid(meta)) continue;
        l.width = r.u8(meta), l.height = r.u8(meta + 1), l.tilesetType = r.u16(meta + 2);
        l.tileset = r.u32(meta + 4), l.blocks = r.u32(meta + 12);
        if (l.width < 1 || l.height < 1 || l.width > 15 || l.height > 15 || !r.valid(l.blocks)) continue;
        room.layers.push_back(l);
    }
    for (const Layer& l : room.layers) room.width = std::max(room.width, l.width), room.height = std::max(room.height, l.height);
    return room;
}

// Every room of the castle being played: all the sectors' (in Harmony of Dissonance, those
// of castle A or of castle B).
std::vector<Room> castleRooms(const Rom& r, const CastlevaniaGba& m, bool castleB) {
    std::vector<uint32_t> sectors;
    const uint32_t list = r.u32(m.areas);
    for (uint32_t i = 0; i < 64; ++i) {
        const uint32_t s = r.u32(list + i * 4);
        if (!r.valid(s)) break;
        sectors.push_back(s);
    }
    std::vector<Room> rooms;
    for (size_t k = 0; k < sectors.size(); ++k) {
        const uint32_t next = k + 1 < sectors.size() ? sectors[k + 1] : 0;
        for (uint32_t at = sectors[k], j = 0; j < 256; ++j, at += 4) {
            if (at == next || at == list) break;
            const uint32_t p = r.u32(at);
            if (!r.valid(p)) break;
            Room room = readRoom(r, m, p);
            if (m.harmony && room.castleB != castleB) continue;
            rooms.push_back(std::move(room));
        }
    }
    return rooms;
}

uint32_t gbaColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

struct Place {
    const CastlevaniaGba* game = nullptr;
    std::vector<Room> rooms;
    int current = -1;
    bool castleB = false;
    int left = 0, top = 0, right = 0, bottom = 0, shift = 0;  // in screens
};

constexpr int64_t kMaxPixels = 48ll << 20;

bool place(Console& c, Place& p) {
    p.game = gameOf(c);
    if (!p.game) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const Rom r(g.rom());
    const uint32_t now = g.peek32(p.game->room);
    if (!r.valid(now)) return false;
    p.castleB = p.game->harmony && readRoom(r, *p.game, now).castleB;
    p.rooms = castleRooms(r, *p.game, p.castleB);
    p.current = -1;
    for (size_t i = 0; i < p.rooms.size(); ++i)
        if (p.rooms[i].address == now) p.current = static_cast<int>(i);
    if (p.current < 0) return false;
    p.left = p.top = 1 << 20;
    p.right = p.bottom = -(1 << 20);
    for (const Room& room : p.rooms) {
        p.left = std::min(p.left, room.mapX), p.top = std::min(p.top, room.mapY);
        p.right = std::max(p.right, room.mapX + room.width), p.bottom = std::max(p.bottom, room.mapY + room.height);
    }
    p.shift = static_cast<int64_t>(p.right - p.left) * (p.bottom - p.top) * 256 * 256 > kMaxPixels ? 1 : 0;
    return p.right > p.left && p.bottom > p.top;
}

std::string castleName(const Place& p) {
    if (!p.game->harmony) return "Castillo de Drácula";
    return p.castleB ? "Castillo B" : "Castillo A";
}

std::string castlevaniaName(Console& c) {
    Place p;
    return place(c, p) ? castleName(p) : std::string();
}

// A room's VRAM (64 KB of tiles) and its 16 palettes, as the room loads them.
struct Art {
    std::vector<uint8_t> vram = std::vector<uint8_t>(0x10000, 0);
    uint32_t pal[256] = {};
};

class Loader {
public:
    explicit Loader(const Rom& r) : r_(r) {}

    const std::vector<uint8_t>& unpacked(uint32_t at) {
        auto f = cache_.find(at);
        if (f == cache_.end()) f = cache_.emplace(at, r_.lz77(at)).first;
        return f->second;
    }

    // A page of graphics: its chunks first..first+count go to VRAM from chunk load (2 KB each).
    void page(Art& art, uint32_t wrapper, int load, int first, int count) {
        if (!r_.valid(wrapper)) return;
        const bool packed = r_.u8(wrapper) == 1;
        std::vector<uint8_t> plain;
        const std::vector<uint8_t>* data = &plain;
        if (packed) {
            data = &unpacked(r_.u32(wrapper + 4));
        } else {
            const size_t size = static_cast<size_t>(r_.u8(wrapper + 3)) * 512;
            plain.resize(size);
            for (size_t i = 0; i < size; ++i) plain[i] = r_.u8(wrapper + 4 + static_cast<uint32_t>(i));
        }
        for (int k = 0; k < count; ++k) {
            const size_t from = static_cast<size_t>(first + k) * 0x800, to = static_cast<size_t>(load + k) * 0x800;
            if (to + 0x800 > art.vram.size()) break;
            for (size_t i = 0; i < 0x800 && from + i < data->size(); ++i) art.vram[to + i] = (*data)[from + i];
        }
    }

    Art art(const CastlevaniaGba& m, const Room& room) {
        Art art;
        if (m.harmony) {
            // Four pointers: 16-colour pages at chunks 0, 4 and 8, a 256-colour one at 16.
            for (int i = 0; i < 4; ++i) {
                const uint32_t w = r_.u32(room.gfx + static_cast<uint32_t>(i) * 4);
                if (r_.valid(w)) page(art, w, i == 3 ? 0x10 : i * 4, 0, 4);
            }
        } else {
            for (uint32_t e = room.gfx, i = 0; i < 16; ++i, e += 8) {
                const uint32_t w = r_.u32(e);
                if (!r_.valid(w)) break;
                page(art, w, r_.u8(e + 4), r_.u8(e + 5), r_.u8(e + 6));
            }
        }
        // Palettes: a list (4 bytes, the third the number of rows) and where they go.
        for (uint32_t e = room.palettes, i = 0; i < 16; ++i, e += 8) {
            int load, index, count;
            uint32_t list;
            if (m.harmony) {
                list = r_.u32(e + 4);
                if (!r_.valid(list)) break;
                if (r_.u16(e) != 0) continue;  // the sprites' palettes
                load = 0, index = 0, count = std::min<int>(13, r_.u8(list + 2));
            } else {
                list = r_.u32(e);
                if (!r_.valid(list)) break;
                load = r_.u8(e + 4), index = r_.u8(e + 5), count = r_.u8(e + 6);
            }
            for (int k = 0; k < count && load + k < 16; ++k)
                for (int j = 0; j < 16; ++j)
                    art.pal[(load + k) * 16 + j] = gbaColour(r_.u16(list + 4 + static_cast<uint32_t>(((index + k) * 16 + j) * 2)));
        }
        return art;
    }

private:
    const Rom& r_;
    std::map<uint32_t, std::vector<uint8_t>> cache_;
};

// A room drawn at full size (0 where nothing is drawn).
std::vector<uint32_t> drawRoom(const Rom& r, Loader& loader, const CastlevaniaGba& m, const Room& room) {
    const int width = room.width * 256, height = room.height * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    const Art art = loader.art(m, room);
    const Layer* main = nullptr;
    for (const Layer& l : room.layers)
        if (l.width == room.width && l.height == room.height && !main) main = &l;
    std::vector<const Layer*> order;
    for (const Layer& l : room.layers) {
        if (l.width != room.width || l.height != room.height) continue;
        // A layer as large in screens but not in pixels scrolls slower: a far background.
        if (!m.harmony && main && (l.pixelWidth != main->pixelWidth || l.pixelHeight != main->pixelHeight)) continue;
        order.push_back(&l);
    }
    std::stable_sort(order.begin(), order.end(), [](const Layer* a, const Layer* b) { return a->z > b->z; });
    for (const Layer* l : order) {
        const bool wide = (l->tilesetType & 1) || (l->control & 0x80);  // 256 colours
        std::vector<uint8_t> plain;
        const std::vector<uint8_t>* tileset = &plain;
        if (l->tilesetType & 2) {
            tileset = &loader.unpacked(l->tileset);
        } else {
            plain.resize(0x1000);
            for (uint32_t i = 0; i < 0x1000; ++i) plain[i] = r.u8(l->tileset + i);
        }
        const size_t base = static_cast<size_t>((l->control >> 2) & 3) * 0x4000;
        // In Harmony of Dissonance a room one screen tall is seen from its top (160 lines): its
        // last row of blocks, below, holds leftovers the game never shows.
        const int bw = l->width * 8, bh = m.harmony && l->height == 1 ? 7 : l->height * 8;
        const size_t entry = wide ? 16 : 32;
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                const uint16_t b = r.u16(l->blocks + static_cast<uint32_t>(by * bw + bx) * 2);
                const int number = b & 0x3FFF;
                if (number == 0) continue;
                const size_t at = static_cast<size_t>(number - 1) * entry;
                if (at + entry > tileset->size()) continue;
                const bool fx = b & 0x4000, fy = b & 0x8000;
                for (int q = 0; q < 16; ++q) {
                    int tile, pl = 0;
                    bool hf = false, vf = false;
                    if (wide) {
                        tile = (*tileset)[at + static_cast<size_t>(q)];
                    } else {
                        const int e = (*tileset)[at + static_cast<size_t>(q) * 2] | (*tileset)[at + static_cast<size_t>(q) * 2 + 1] << 8;
                        tile = e & 0x3FF, hf = (e >> 10) & 1, vf = (e >> 11) & 1, pl = e >> 12;
                    }
                    int mx = q & 3, my = q >> 2;
                    if (fx) mx = 3 - mx, hf = !hf;
                    if (fy) my = 3 - my, vf = !vf;
                    const int px = bx * 32 + mx * 8, py = by * 32 + my * 8;
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const int sx = hf ? 7 - x : x, sy = vf ? 7 - y : y;
                            int v;
                            if (wide) {
                                const size_t a = base + static_cast<size_t>(tile) * 64 + static_cast<size_t>(sy * 8 + sx);
                                v = a < art.vram.size() ? art.vram[a] : 0;
                            } else {
                                const size_t a = base + static_cast<size_t>(tile) * 32 + static_cast<size_t>(sy * 4 + sx / 2);
                                v = a < art.vram.size() ? (art.vram[a] >> ((sx & 1) * 4)) & 15 : 0;
                                if (v) v += pl * 16;
                            }
                            if (v) pixels[static_cast<size_t>(py + y) * width + px + x] = art.pal[v];
                        }
                }
            }
    }
    return pixels;
}

bool readCastlevania(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Place p;
    if (!place(c, p)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const Rom r(g.rom());
    Loader loader(r);
    const int size = 256 >> p.shift;
    const int width = (p.right - p.left) * size, height = (p.bottom - p.top) * size;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    for (const Room& room : p.rooms) {
        const std::vector<uint32_t> drawn = drawRoom(r, loader, *p.game, room);
        const int rw = room.width * 256, rh = room.height * 256;
        const int ox = (room.mapX - p.left) * size, oy = (room.mapY - p.top) * size;
        for (int y = 0; y < rh >> p.shift; ++y)
            for (int x = 0; x < rw >> p.shift; ++x) {
                const uint32_t v = drawn[static_cast<size_t>(y << p.shift) * rw + (x << p.shift)];
                if (v) pixels[static_cast<size_t>(oy + y) * width + ox + x] = v;
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000u, castleName(p)));
    return true;
}

bool castlevaniaCamera(Console& c, LevelCamera& camera) {
    Place p;
    if (!place(c, p)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const Room& room = p.rooms[static_cast<size_t>(p.current)];
    const uint32_t xy = g.peek32(p.game->camera);
    camera.level = castleName(p);
    camera.x = ((room.mapX - p.left) * 256 + static_cast<int>(xy & 0xFFFF)) >> p.shift;
    camera.y = ((room.mapY - p.top) * 256 + static_cast<int>(xy >> 16)) >> p.shift;
    camera.width = 240 >> p.shift;
    camera.height = 160 >> p.shift;
    return true;
}

}  // namespace

const LevelGame kCastlevaniaGba = {
    "Castlevania: Aria of Sorrow y Harmony of Dissonance",
    [](Console& c) { return gameOf(c) != nullptr; },
    castlevaniaName,
    readCastlevania,
    castlevaniaCamera,
};

}  // namespace plumnin
