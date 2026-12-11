// Level readers for WonderSwan games (level_reader.h).
//
//   Final Fantasy (Square's WonderSwan Color cartridge, 4 MB). A map is a grid of 16x16
//   blocks: two words before its row table (width and height in blocks), the table (a word
//   a row, from the table's start) and the rows, each packed in runs: a byte under 0x80 is
//   that many and one bytes as they are, else (byte & 0x7F) + 1 times the byte after it. A
//   block is 4 tile words (as the screens take them: left, right, then the row under) in each
//   of two tables, the back screen's and, 0x1000 on in the world (0x800 elsewhere), the front
//   one's. The world (255 blocks a side) takes two more bits for each block from a table of
//   its own (four blocks a byte, the low bits first, along its rows), that make the block's
//   number go past 255. The game keeps it all at 0C00: the map's table (offset and bank, at
//   0C00 and 0C02), the blocks' bank (0C10) and their back table (0C18); 0C1E is 0 in the
//   world. The map is at 0602 and the player, in blocks, at 0604 (x) and 0605 (y), drawn
//   104 pixels from the screen's left and 64 from its top. The tiles are the ones loaded for the
//   map, with its palettes.
#include "level_reader.h"

#include <algorithm>
#include <cstdio>

#include "wonderswan.h"

namespace plumws {

namespace {

using plum::LevelMap;

constexpr uint32_t kRomSize = 0x400000;
constexpr uint16_t kMapTable = 0x0C00, kMapBank = 0x0C02, kBlockBank = 0x0C10, kBlocks = 0x0C18, kInside = 0x0C1E;
constexpr uint16_t kMap = 0x0602, kPlayerX = 0x0604, kPlayerY = 0x0605;
constexpr uint32_t kWorldBits = 0x276746;  // the world's high bits (the game has it at 0x3756F0)
constexpr int kBlock = 16, kPlayerLeft = 104, kPlayerTop = 64;  // where the player is drawn on the screen
constexpr int kMaxSide = 256;

bool isFinalFantasy(WonderSwan& ws) {
    const std::vector<uint8_t>& rom = ws.rom();
    if (rom.size() != kRomSize || !ws.color()) return false;
    // The world's table (255x255, its first rows), where the game finds its high bits, and
    // the block drawn on the front screen 0x1000 or 0x800 on.
    static const uint8_t world[] = {0xFF, 0x00, 0xFF, 0x00, 0xFE, 0x01, 0x07, 0x02};
    static const uint8_t bits[] = {0x46, 0x67, 0xE7, 0x00};
    static const uint8_t front[] = {0x36, 0x80, 0x3E, 0x1E, 0x0C, 0x00, 0x75, 0x06, 0x81, 0xC6, 0x00, 0x10};
    return std::equal(std::begin(world), std::end(world), rom.begin() + 0x270000) &&
           std::equal(std::begin(bits), std::end(bits), rom.begin() + 0x3756F0) &&
           std::equal(std::begin(front), std::end(front), rom.begin() + 0x3F878D);
}

struct FfMap {
    bool ok = false, world = false;
    int map = 0;
    uint32_t table = 0, blocks = 0, front = 0;
    int width = 0, height = 0;
};

void ffRow(const std::vector<uint8_t>& rom, const FfMap& m, int y, std::vector<int>& row);
bool onScreen(WonderSwan& ws, const FfMap& m);

uint8_t romByte(const std::vector<uint8_t>& rom, uint32_t at) { return at < rom.size() ? rom[at] : 0; }
uint16_t romWord(const std::vector<uint8_t>& rom, uint32_t at) {
    return static_cast<uint16_t>(romByte(rom, at) | romByte(rom, at + 1) << 8);
}
uint16_t ramWord(WonderSwan& ws, uint16_t at) { return static_cast<uint16_t>(ws.ram()[at] | ws.ram()[at + 1] << 8); }

FfMap ffMap(WonderSwan& ws) {
    FfMap m;
    const std::vector<uint8_t>& rom = ws.rom();
    m.table = static_cast<uint32_t>(ws.ram()[kMapBank] & 0x3F) << 16 | ramWord(ws, kMapTable);
    if (m.table < 4) return m;
    m.width = romWord(rom, m.table - 4);
    m.height = romWord(rom, m.table - 2);
    if (m.width <= 0 || m.height <= 0 || m.width > kMaxSide || m.height > kMaxSide) return m;
    m.world = ws.ram()[kInside] == 0;
    m.blocks = static_cast<uint32_t>(ws.ram()[kBlockBank] & 0x3F) << 16 | ramWord(ws, kBlocks);
    m.front = m.blocks + (m.world ? 0x1000u : 0x800u);
    m.map = ws.ram()[kMap];
    // The world is the one the table is the world's.
    if (m.world != (m.table == 0x270004)) return m;
    // The screens' maps where the game draws them, in 4 bits a pixel (else a menu or a fight).
    const Display& d = ws.display();
    if (!d.fourBits() || d.state().port[Display::MapBase] != 0x54) return m;
    m.ok = onScreen(ws, m);
    return m;
}

// Whether the back screen shows the map round the player (not a menu over it): most of
// the blocks on it as the map has them, the player maybe up to a step from where 0604 says.
bool onScreen(WonderSwan& ws, const FfMap& m) {
    const std::vector<uint8_t>& rom = ws.rom();
    const uint8_t* p = ws.display().state().port;
    const int px = ws.ram()[kPlayerX], py = ws.ram()[kPlayerY];
    std::vector<int> rows[7];
    for (int r = 0; r < 7; ++r) ffRow(rom, m, ((py - 3 + r) % m.height + m.height) % m.height, rows[r]);
    // In 8 pixels: the screen scrolls by 1 to 16 between two steps.
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            int same = 0, cells = 0;
            for (int r = 1; r < 6; ++r)
                for (int c = -5; c <= 5; ++c) {
                    const int bx = ((px + c) % m.width + m.width) % m.width;
                    const uint32_t block = static_cast<uint32_t>(rows[r][static_cast<size_t>(bx)]) * 8;
                    const int sx = c * kBlock + kPlayerLeft + dx * 8 + p[Display::Scr1X];
                    const int sy = (r - 3) * kBlock + kPlayerTop + dy * 8 + p[Display::Scr1Y];
                    const uint16_t at = static_cast<uint16_t>(0x2000 + (((sy & 0xFF) >> 3) * 32 + ((sx & 0xFF) >> 3)) * 2);
                    ++cells;
                    if (ramWord(ws, at) == romWord(rom, m.blocks + block)) ++same;
                }
            if (same * 5 >= cells * 3) return true;
        }
    return false;
}

std::string ffName(const FfMap& m) {
    if (!m.ok) return {};
    if (m.world) return "Mundo";
    char name[16];
    std::snprintf(name, sizeof name, "Mapa %02d", m.map);
    return name;
}

// A row of the map, its blocks' numbers.
void ffRow(const std::vector<uint8_t>& rom, const FfMap& m, int y, std::vector<int>& row) {
    row.assign(static_cast<size_t>(m.width), 0);
    uint32_t at = m.table + romWord(rom, m.table + static_cast<uint32_t>(y) * 2);
    for (int x = 0; x < m.width && at < rom.size();) {
        const uint8_t c = rom[at++];
        if (c < 0x80) {
            for (int n = 0; n <= c && x < m.width; ++n) row[static_cast<size_t>(x++)] = romByte(rom, at++);
            if (x >= m.width) break;
        } else {
            const uint8_t v = romByte(rom, at++);
            for (int n = 0; n <= (c & 0x7F) && x < m.width; ++n) row[static_cast<size_t>(x++)] = v;
        }
    }
    if (!m.world) return;
    for (int x = 0; x < m.width; ++x) {
        const uint32_t n = static_cast<uint32_t>(y * m.width + x);
        row[static_cast<size_t>(x)] |= ((romByte(rom, kWorldBits + n / 4) >> ((n % 4) * 2)) & 3) << 8;
    }
}

// A tile's pixel (its colour index), as the screens draw 4 bits a pixel.
int tilePixel(const uint8_t* ram, const Display& d, int tile, int row, int col) {
    const uint32_t at = 0x4000u + static_cast<uint32_t>(tile) * 32 + static_cast<uint32_t>(row) * 4;
    if (d.packed()) {
        const uint8_t b = ram[(at + static_cast<uint32_t>(col >> 1)) & 0xFFFF];
        return (col & 1) ? (b & 0x0F) : (b >> 4);
    }
    int c = 0;
    for (int plane = 0; plane < 4; ++plane) c |= ((ram[(at + static_cast<uint32_t>(plane)) & 0xFFFF] >> (7 - col)) & 1) << plane;
    return c;
}

bool readFinalFantasy(WonderSwan& ws, std::vector<LevelMap::Scene>& scenes) {
    const FfMap m = ffMap(ws);
    if (!m.ok) return false;
    const std::vector<uint8_t>& rom = ws.rom();
    const Display& d = ws.display();
    const uint8_t back = d.state().port[Display::BackColor];
    const uint32_t backdrop = d.paletteColor(back >> 4, back & 0x0F);
    const int width = m.width * kBlock, height = m.height * kBlock;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, backdrop);
    std::vector<int> row;
    for (int by = 0; by < m.height; ++by) {
        ffRow(rom, m, by, row);
        for (int bx = 0; bx < m.width; ++bx) {
            const uint32_t block = static_cast<uint32_t>(row[static_cast<size_t>(bx)]) * 8;
            for (const uint32_t screen : {m.blocks, m.front})
                for (int q = 0; q < 4; ++q) {
                    const uint16_t e = romWord(rom, screen + block + static_cast<uint32_t>(q) * 2);
                    const int tile = (e & 0x1FF) | (e & 0x2000 ? 0x200 : 0), pal = (e >> 9) & 0x0F;
                    const int x0 = bx * kBlock + (q & 1) * 8, y0 = by * kBlock + (q >> 1) * 8;
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const int c = tilePixel(ws.ram(), d, tile, (e & 0x8000) ? 7 - y : y, (e & 0x4000) ? 7 - x : x);
                            if (c == 0) continue;  // the back screen, or the backdrop, shows through
                            pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = d.paletteColor(pal, c);
                        }
                }
        }
    }
    LevelMap::Scene scene = LevelMap::sceneOf(std::move(pixels), width, height, backdrop);
    scene.name = ffName(m);
    scene.fromGame = true;
    scenes.push_back(std::move(scene));
    return true;
}

bool finalFantasyCamera(WonderSwan& ws, LevelCamera& camera) {
    const FfMap m = ffMap(ws);
    if (!m.ok) return false;
    camera.level = ffName(m);
    camera.x = ws.ram()[kPlayerX] * kBlock - kPlayerLeft;
    camera.y = ws.ram()[kPlayerY] * kBlock - kPlayerTop;
    camera.width = 224;
    camera.height = 144;
    return true;
}

}  // namespace

std::string levelReaderFor(WonderSwan& ws) { return isFinalFantasy(ws) ? "Final Fantasy" : std::string(); }

bool readLevel(WonderSwan& ws, std::vector<plum::LevelMap::Scene>& scenes) {
    scenes.clear();
    return isFinalFantasy(ws) && readFinalFantasy(ws, scenes);
}

bool readCamera(WonderSwan& ws, LevelCamera& camera) { return isFinalFantasy(ws) && finalFantasyCamera(ws, camera); }

}  // namespace plumws
