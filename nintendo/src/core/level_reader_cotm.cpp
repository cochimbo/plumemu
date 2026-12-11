// Level reader for Castlevania: Circle of the Moon (Game Boy Advance, the American cartridge),
// read from the cartridge (level_reader.h):
//
//   The castle is 15 areas (a list of pointers at kAreas), each an array of rooms of 0x60
//   bytes: three lots of graphics (where in the cartridge, where in VRAM, how many bytes;
//   LZ77-compressed when they start with 0x10), a palette (the same three words) and two
//   layers (16 bytes each: the layer's number, a word whose second and third bytes are its
//   width and height in screens of 8x8 blocks of 32x32, a pointer to its blocks, a halfword
//   each, and their size). A layer's number picks a description in kLayers (0x40 bytes each,
//   from +0x2C: its BG control in the upper halfword, then its block set: 16 tile map
//   entries per block, block 0 empty). Where each room is on the castle's map (in screens) is
//   a pair of bytes in a list per area, at kPositions; the last area's list ends with 0, 0.
//
//   The whole castle is drawn, every room where the map puts it, on black: the room's first
//   layer and those as large as it (the far backgrounds, of other sizes, are left out). The
//   castle is drawn at half or a quarter of its size when it would be larger than 48 million
//   pixels. The room being played is kArea/kRoom; the camera, the BG's X and Y at kCamera,
//   whose BG control (kCamera - 10) is the room's while a room is on screen.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

constexpr uint32_t kAreas = 0x0866F840;
constexpr uint32_t kPositions = 0x0866EB08;
constexpr uint32_t kLayers = 0x080E7338;
constexpr int kAreaCount = 15;
constexpr uint32_t kArea = 0x02026040, kRoom = 0x02026041, kCamera = 0x03000852;

class Rom {
public:
    explicit Rom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    // LZ77 (BIOS type 0x10).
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

private:
    const std::vector<uint8_t>& rom_;
};

bool isCircleOfTheMoon(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    if (!g) return false;
    const std::vector<uint8_t>& rom = g->rom();
    if (rom.size() < 0x800000 || !std::equal(rom.begin() + 0xA0, rom.begin() + 0xB0, "DRACULA AGB1AAME")) return false;
    const Rom r(rom);
    return r.valid(r.u32(kAreas)) && r.valid(r.u32(kPositions)) && r.u8(r.u32(kPositions)) == 16;
}

struct Layer {
    uint16_t control = 0;
    int width = 0, height = 0;  // in screens
    uint32_t blocks = 0, blockSet = 0, size = 0;
};

struct Room {
    uint32_t address = 0;
    int mapX = 0, mapY = 0, width = 0, height = 0;  // in screens
    std::vector<Layer> layers;
};

std::vector<std::vector<Room>> castle(const Rom& r) {
    std::vector<std::vector<Room>> areas(kAreaCount);
    for (int a = 0; a < kAreaCount; ++a) {
        const uint32_t list = r.u32(kAreas + static_cast<uint32_t>(a) * 4);
        const uint32_t pos = r.u32(kPositions + static_cast<uint32_t>(a) * 4);
        int count = 0;
        if (a + 1 < kAreaCount) {
            count = static_cast<int>(r.u32(kPositions + static_cast<uint32_t>(a + 1) * 4) - pos) / 2;
        } else {
            while (count < 64 && r.u16(pos + static_cast<uint32_t>(count) * 2) != 0) ++count;
        }
        if (!r.valid(list) || !r.valid(pos) || count < 0 || count > 64) continue;
        for (int k = 0; k < count; ++k) {
            Room room;
            room.address = list + static_cast<uint32_t>(k) * 0x60;
            room.mapX = r.u8(pos + static_cast<uint32_t>(k) * 2), room.mapY = r.u8(pos + static_cast<uint32_t>(k) * 2 + 1);
            for (uint32_t i = 0; i < 2; ++i) {
                const uint32_t e = room.address + 0x30 + i * 0x10;
                Layer l;
                l.width = r.u8(e + 5), l.height = r.u8(e + 6), l.blocks = r.u32(e + 8), l.size = r.u32(e + 12);
                const uint32_t d = kLayers + r.u32(e) * 0x40 + 0x2C;
                l.control = r.u16(d + 2), l.blockSet = r.u32(d + 4);
                if (!r.valid(l.blocks) || !r.valid(l.blockSet) || l.width < 1 || l.height < 1 || l.width > 16 || l.height > 16) continue;
                if (room.layers.empty()) room.width = l.width, room.height = l.height;
                room.layers.push_back(l);
            }
            if (room.layers.empty()) continue;
            areas[static_cast<size_t>(a)].push_back(room);
        }
    }
    return areas;
}

uint32_t gbaColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

// A room drawn at full size (0 where nothing is drawn).
std::vector<uint32_t> drawRoom(const Rom& r, std::map<uint32_t, std::vector<uint8_t>>& unpacked, const Room& room) {
    const int width = room.width * 256, height = room.height * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    std::vector<uint8_t> vram(0x10000, 0);
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t e = room.address + i * 12, from = r.u32(e), to = r.u32(e + 4) - 0x06000000, size = r.u32(e + 8);
        if (!r.valid(from) || to >= vram.size()) continue;
        if (r.u8(from) == 0x10) {
            auto f = unpacked.find(from);
            if (f == unpacked.end()) f = unpacked.emplace(from, r.lz77(from)).first;
            for (size_t k = 0; k < f->second.size() && to + k < vram.size(); ++k) vram[to + k] = f->second[k];
        } else {
            for (uint32_t k = 0; k < size && to + k < vram.size(); ++k) vram[to + k] = r.u8(from + k);
        }
    }
    uint32_t pal[256] = {};
    {
        const uint32_t e = room.address + 0x24, from = r.u32(e), to = r.u32(e + 4) - 0x05000000, size = r.u32(e + 8);
        for (uint32_t k = 0; r.valid(from) && k + 1 < size && (to + k) / 2 < 256; k += 2) pal[(to + k) / 2] = gbaColour(r.u16(from + k));
    }
    std::vector<const Layer*> order;
    for (const Layer& l : room.layers)
        if (l.width == room.width && l.height == room.height) order.push_back(&l);
    std::stable_sort(order.begin(), order.end(), [](const Layer* a, const Layer* b) { return (a->control & 3) > (b->control & 3); });
    for (const Layer* l : order) {
        const size_t base = static_cast<size_t>((l->control >> 2) & 3) * 0x4000;
        const int bw = l->width * 8, count = std::min<int>(static_cast<int>(l->size / 2), bw * l->height * 8);
        for (int i = 0; i < count; ++i) {
            const int number = r.u16(l->blocks + static_cast<uint32_t>(i) * 2);
            if (number == 0) continue;
            const int bx = i % bw, by = i / bw;
            for (int q = 0; q < 16; ++q) {
                const int e = r.u16(l->blockSet + static_cast<uint32_t>(number * 32 + q * 2));
                const int tile = e & 0x3FF, pl = e >> 12;
                const bool hf = (e >> 10) & 1, vf = (e >> 11) & 1;
                const int px = bx * 32 + (q & 3) * 8, py = by * 32 + (q >> 2) * 8;
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const int sx = hf ? 7 - x : x, sy = vf ? 7 - y : y;
                        const size_t a = base + static_cast<size_t>(tile) * 32 + static_cast<size_t>(sy * 4 + sx / 2);
                        const int v = a < vram.size() ? (vram[a] >> ((sx & 1) * 4)) & 15 : 0;
                        if (v && pal[pl * 16 + v]) pixels[static_cast<size_t>(py + y) * width + px + x] = pal[pl * 16 + v];
                    }
            }
        }
    }
    return pixels;
}

constexpr int64_t kMaxPixels = 48ll << 20;

struct Place {
    std::vector<std::vector<Room>> areas;
    const Room* current = nullptr;
    int left = 0, top = 0, right = 0, bottom = 0, shift = 0;  // in screens
};

bool place(Console& c, Place& p) {
    if (!isCircleOfTheMoon(c)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const Rom r(g.rom());
    p.areas = castle(r);
    const uint32_t area = g.peek32(kArea & ~3u) & 0xFF, room = g.peek32(kArea & ~3u) >> 8 & 0xFF;
    if (area >= p.areas.size()) return false;
    const std::vector<Room>& rooms = p.areas[area];
    const uint32_t at = r.u32(kAreas + area * 4) + room * 0x60;
    for (const Room& rm : rooms)
        if (rm.address == at) p.current = &rm;
    // A room on screen: the BG the camera follows has the room's first layer's control.
    if (!p.current || (g.peek32(kCamera - 10) & 0xFFFF) != p.current->layers.front().control) return false;
    p.left = p.top = 1 << 20;
    p.right = p.bottom = -(1 << 20);
    for (const std::vector<Room>& list : p.areas)
        for (const Room& rm : list) {
            p.left = std::min(p.left, rm.mapX), p.top = std::min(p.top, rm.mapY);
            p.right = std::max(p.right, rm.mapX + rm.width), p.bottom = std::max(p.bottom, rm.mapY + rm.height);
        }
    p.shift = 0;
    while (p.shift < 2 && (static_cast<int64_t>(p.right - p.left) * (p.bottom - p.top) * 65536 >> (2 * p.shift)) > kMaxPixels) ++p.shift;
    return p.right > p.left && p.bottom > p.top;
}

const char* const kCastle = "Castillo de Drácula";

std::string cotmName(Console& c) {
    Place p;
    return place(c, p) ? kCastle : std::string();
}

bool readCotm(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Place p;
    if (!place(c, p)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const Rom r(g.rom());
    std::map<uint32_t, std::vector<uint8_t>> unpacked;
    const int size = 256 >> p.shift;
    const int width = (p.right - p.left) * size, height = (p.bottom - p.top) * size;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    for (const std::vector<Room>& list : p.areas)
        for (const Room& room : list) {
            const std::vector<uint32_t> drawn = drawRoom(r, unpacked, room);
            const int rw = room.width * 256, rh = room.height * 256;
            const int ox = (room.mapX - p.left) * size, oy = (room.mapY - p.top) * size;
            for (int y = 0; y < rh >> p.shift; ++y)
                for (int x = 0; x < rw >> p.shift; ++x) {
                    const uint32_t v = drawn[static_cast<size_t>(y << p.shift) * rw + (x << p.shift)];
                    if (v) pixels[static_cast<size_t>(oy + y) * width + ox + x] = v;
                }
        }
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000u, kCastle));
    return true;
}

bool cotmCamera(Console& c, LevelCamera& camera) {
    Place p;
    if (!place(c, p)) return false;
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const uint32_t xy = g.peek32(kCamera - 2) >> 16 | g.peek32(kCamera + 2) << 16;
    camera.level = kCastle;
    camera.x = ((p.current->mapX - p.left) * 256 + static_cast<int16_t>(xy & 0xFFFF)) >> p.shift;
    camera.y = ((p.current->mapY - p.top) * 256 + static_cast<int16_t>(xy >> 16)) >> p.shift;
    camera.width = 240 >> p.shift;
    camera.height = 160 >> p.shift;
    return true;
}

}  // namespace

const LevelGame kCastlevaniaCotm = {
    "Castlevania: Circle of the Moon",
    isCircleOfTheMoon,
    cotmName,
    readCotm,
    cotmCamera,
};

}  // namespace plumnin
