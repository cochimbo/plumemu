// Level reader for The Legend of Zelda: The Minish Cap (Game Boy Advance), read from work
// RAM as the game keeps the room being played (level_reader.h):
//
//   The room's two layers (the ground under Link, and what stands over him: tree tops,
//   roofs), each its 16x16 tiles' numbers at 0200B654 (over) and 02025EB4 (under), a
//   halfword each, 64 a row, and each tile's four tile map entries (top left, top right,
//   bottom left, bottom right) 7000 bytes after them. Numbers from 4000 up are the room's
//   special tiles (a pot, a door), left out. The room's area and number, where it starts in
//   the world, the camera and its size in pixels at 03000BF0 (gRoomControls). The tiles'
//   patterns and colours are the VRAM's and the palette's at that moment: the ground's BG2,
//   the layer over it BG1.
#include <algorithm>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

constexpr uint32_t kRoomControls = 0x03000BF0;
constexpr uint32_t kLayerTop = 0x0200B654, kLayerBottom = 0x02025EB4, kMetatiles = 0x7000;
constexpr int kRowTiles = 64;

uint16_t half(GameBoyAdvance& g, uint32_t at) {
    const uint32_t w = g.peek32(at & ~3u);
    return static_cast<uint16_t>((at & 2) ? w >> 16 : w & 0xFFFF);
}

uint8_t byte(GameBoyAdvance& g, uint32_t at) { return static_cast<uint8_t>(g.peek32(at & ~3u) >> ((at & 3) * 8)); }

bool isMinishCap(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    return g && g->title().rfind("GBAZELDA MC", 0) == 0;
}

struct McRoom {
    int area, room, width, height, originX, originY, scrollX, scrollY;
};

bool mcRoom(GameBoyAdvance& g, McRoom& r) {
    r.area = byte(g, kRoomControls + 4);
    r.room = byte(g, kRoomControls + 5);
    r.originX = half(g, kRoomControls + 6);
    r.originY = half(g, kRoomControls + 8);
    r.scrollX = static_cast<int16_t>(half(g, kRoomControls + 0x0A));
    r.scrollY = static_cast<int16_t>(half(g, kRoomControls + 0x0C));
    r.width = half(g, kRoomControls + 0x1E);
    r.height = half(g, kRoomControls + 0x20);
    return r.width >= 16 && r.height >= 16 && r.width <= kRowTiles * 16 && r.height <= kRowTiles * 16 && (r.width & 15) == 0 &&
           (r.height & 15) == 0;
}

std::string mcName(Console& c) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    McRoom r;
    if (!mcRoom(g, r)) return {};
    return "Zona " + std::to_string(r.area) + ", sala " + std::to_string(r.room);
}

// A background's tiles (4 bits a pixel) and the palette, read once.
struct GbaArt {
    std::vector<uint8_t> vram;
    std::vector<uint16_t> palette;
    explicit GbaArt(GameBoyAdvance& g) : vram(0x10000), palette(256) {
        for (uint32_t i = 0; i < 0x10000; i += 4) {
            const uint32_t w = g.peek32(0x06000000u + i);
            for (int k = 0; k < 4; ++k) vram[i + static_cast<uint32_t>(k)] = static_cast<uint8_t>(w >> (k * 8));
        }
        for (uint32_t i = 0; i < 256; i += 2) {
            const uint32_t w = g.peek32(0x05000000u + i * 2);
            palette[i] = static_cast<uint16_t>(w & 0xFFFF), palette[i + 1] = static_cast<uint16_t>(w >> 16);
        }
    }
    static uint32_t argb(uint16_t c) {
        auto ch = [](int v) { return static_cast<uint32_t>(v << 3 | v >> 2); };
        return 0xFF000000u | ch(c & 31) << 16 | ch(c >> 5 & 31) << 8 | ch(c >> 10 & 31);
    }
    // A tile map entry (tile in bits 0-9, flips 10 and 11, palette 12-15) at (x, y).
    void tile(uint32_t charBase, uint16_t entry, std::vector<uint32_t>& out, int width, int x, int y) const {
        const uint32_t at = charBase + (entry & 0x3FFu) * 32;
        const bool fx = entry & 0x400, fy = entry & 0x800;
        const int bank = entry >> 12;
        for (int ty = 0; ty < 8; ++ty)
            for (int tx = 0; tx < 8; ++tx) {
                const int sx = fx ? 7 - tx : tx, sy = fy ? 7 - ty : ty;
                const uint32_t b = at + static_cast<uint32_t>(sy * 4 + sx / 2);
                if (b >= vram.size()) return;
                const int v = (sx & 1) ? vram[b] >> 4 : vram[b] & 15;
                if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = argb(palette[static_cast<size_t>(bank * 16 + v)]);
            }
    }
};

uint32_t charBase(GameBoyAdvance& g, int bg) { return ((half(g, 0x04000008u + static_cast<uint32_t>(bg) * 2) >> 2) & 3) * 0x4000u; }

bool readMinishCap(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    McRoom r;
    if (!mcRoom(g, r)) return false;
    const GbaArt art(g);
    const int columns = r.width / 16, rows = r.height / 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(r.width) * r.height, 0);
    // The ground, then what stands over it.
    const struct {
        uint32_t layer;
        int bg;
    } layers[] = {{kLayerBottom, 2}, {kLayerTop, 1}};
    for (const auto& l : layers) {
        const uint32_t chars = charBase(g, l.bg);
        for (int my = 0; my < rows; ++my)
            for (int mx = 0; mx < columns; ++mx) {
                const uint16_t number = half(g, l.layer + static_cast<uint32_t>(my * kRowTiles + mx) * 2);
                if (number >= 0x4000) continue;
                for (int t = 0; t < 4; ++t) {
                    const uint16_t entry = half(g, l.layer + kMetatiles + number * 8u + static_cast<uint32_t>(t) * 2);
                    art.tile(chars, entry, pixels, r.width, mx * 16 + (t & 1) * 8, my * 16 + (t >> 1) * 8);
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), r.width, r.height, GbaArt::argb(art.palette[0]), mcName(c)));
    return true;
}

bool minishCapCamera(Console& c, LevelCamera& camera) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    McRoom r;
    if (!mcRoom(g, r)) return false;
    camera.level = mcName(c);
    camera.x = r.scrollX - r.originX;
    camera.y = r.scrollY - r.originY;
    camera.width = 240;
    camera.height = 160;
    return true;
}

}  // namespace

const LevelGame kMinishCap = {
    "The Legend of Zelda: The Minish Cap",
    isMinishCap,
    mcName,
    readMinishCap,
    minishCapCamera,
};

}  // namespace plumnin
