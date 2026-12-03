// Level reader for Pokémon Gold, Silver and Crystal (Game Boy Color, the American
// cartridges), read from the ROM as the game keeps its maps (level_reader.h):
//
//   MapGroupPointers (bank 25) has, per map group, where its maps' headers are (9 bytes
//   each: the attributes' bank, the tileset, the environment, the attributes' address...).
//   The attributes: the border block, the height and width in blocks, the blocks' bank and
//   address, the scripts', the events', a byte of connections (8 north, 4 south, 2 west,
//   1 east) and then 12 bytes for each, in that order: the map's group and number, two
//   addresses, two sizes, and how it lines up (y and x, in steps of 8 pixels, negated).
//   A block is 4x4 tiles. A tileset (15 bytes each) is its patterns (packed with the
//   game's LZ: the first 0x60 tiles, and in Crystal 0x60 more for the second bank, used as
//   0x80-0xDF), its blocks, and a palette map: a nibble per tile, its palette and bank.
//   The Johto tilesets' roofs (9 tiles from tile 0A) and their two colours change with the
//   map group (MapGroupRoofs, Roofs, RoofPals).
//
//   Outside, every map joined to the one being played (Johto, or Kanto), each where its
//   connection puts it; inside, the map being played. The colours are the screen's now
//   (the time of day's), with each town's roof.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gb/gb.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

struct Gsc {
    bool crystal;
    size_t groups, tilesets, palMapBank, roofPals, groupRoofs, roofs;
    uint16_t map, x, y, timeOfDay;  // wMapGroup (wMapNumber after it), wXCoord, wYCoord, wTimeOfDayPal
};

constexpr size_t fa(size_t bank, size_t address) { return bank * 0x4000 + (address & 0x3FFF); }

constexpr Gsc kGoldSilver = {false, fa(0x25, 0x40ED), fa(0x05, 0x56BE), 0x02, fa(0x02, 0x79AE), fa(0x07, 0x4021), fa(0x07, 0x403C),
                             0xDA00, 0xDA03, 0xDA02, 0xD568};
constexpr Gsc kCrystal = {true, fa(0x25, 0x4000), fa(0x13, 0x5596), 0x13, fa(0x02, 0x7569), fa(0x07, 0x4021), fa(0x07, 0x403C),
                          0xDCB5, 0xDCB8, 0xDCB7, 0xD841};
constexpr int kKantoTileset = 3;

size_t romWord(const GameBoy& gb, size_t at) { return gb.romAt(at) | static_cast<size_t>(gb.romAt(at + 1)) << 8; }

struct GscMap {
    int group = 0, number = 0, tileset = 0, environment = 0, width = 0, height = 0, connections = 0;
    size_t attributes = 0, blocks = 0;
    bool valid() const { return width > 0; }
};

GscMap gscMap(const GameBoy& gb, const Gsc& p, int group, int number) {
    GscMap m;
    if (group < 1 || group > 26 || number < 1 || number > 100) return m;
    const size_t header = fa(0x25, romWord(gb, p.groups + static_cast<size_t>(group - 1) * 2)) + static_cast<size_t>(number - 1) * 9;
    m.attributes = fa(gb.romAt(header), romWord(gb, header + 3));
    m.tileset = gb.romAt(header + 1);
    m.environment = gb.romAt(header + 2);
    m.height = gb.romAt(m.attributes + 1);
    m.width = gb.romAt(m.attributes + 2);
    m.blocks = fa(gb.romAt(m.attributes + 3), romWord(gb, m.attributes + 4));
    m.connections = gb.romAt(m.attributes + 11);
    if (m.tileset == 0 || m.tileset > 0x25 || m.width == 0 || m.height == 0 || m.width > 64 || m.height > 64 ||
        m.blocks + static_cast<size_t>(m.width) * m.height > gb.romSize())
        return {};
    m.group = group, m.number = number;
    return m;
}

const Gsc* gscOf(const GameBoy& gb) {
    if (gb.romSize() != 0x200000) return nullptr;
    char title[12] = {};
    for (int i = 0; i < 11; ++i) title[i] = static_cast<char>(gb.romAt(0x134 + static_cast<size_t>(i)));
    const std::string t(title);
    const Gsc* p = t.rfind("PM_CRYSTAL", 0) == 0 ? &kCrystal : (t == "POKEMON_GLD" || t == "POKEMON_SLV") ? &kGoldSilver : nullptr;
    if (!p) return nullptr;
    // The European cartridges keep their tables elsewhere: New Bark Town (24.4), 10x9 blocks.
    const GscMap newBark = gscMap(gb, *p, 24, 4);
    return newBark.width == 10 && newBark.height == 9 ? p : nullptr;
}

// The game's LZ: a command byte (the kind in its top 3 bits, the length less one in the
// rest; kind 7 makes it 10 bits long), FF at the end.
std::vector<uint8_t> gscDecompress(const GameBoy& gb, size_t at) {
    std::vector<uint8_t> out;
    auto reverse = [](uint8_t b) {
        uint8_t r = 0;
        for (int i = 0; i < 8; ++i) r = static_cast<uint8_t>(r << 1 | ((b >> i) & 1));
        return r;
    };
    while (at < gb.romSize() && out.size() < 0x4000) {
        const uint8_t c = gb.romAt(at++);
        if (c == 0xFF) break;
        int kind = c >> 5, n;
        if (kind == 7) {
            kind = (c >> 2) & 7;
            n = ((c & 3) << 8 | gb.romAt(at++)) + 1;
        } else {
            n = (c & 31) + 1;
        }
        if (kind == 0) {
            for (int i = 0; i < n; ++i) out.push_back(gb.romAt(at++));
        } else if (kind == 1) {
            const uint8_t b = gb.romAt(at++);
            out.insert(out.end(), static_cast<size_t>(n), b);
        } else if (kind == 2) {
            const uint8_t a = gb.romAt(at), b = gb.romAt(at + 1);
            at += 2;
            for (int i = 0; i < n; ++i) out.push_back(i & 1 ? b : a);
        } else if (kind == 3) {
            out.insert(out.end(), static_cast<size_t>(n), 0);
        } else {
            const uint8_t b = gb.romAt(at++);
            long from;
            if (b & 0x80) from = static_cast<long>(out.size()) - (b & 0x7F) - 1;
            else from = b << 8 | gb.romAt(at++);
            for (int i = 0; i < n; ++i) {
                const long s = kind == 6 ? from - i : from + i;
                const uint8_t v = s >= 0 && s < static_cast<long>(out.size()) ? out[static_cast<size_t>(s)] : 0;
                out.push_back(kind == 5 ? reverse(v) : v);
            }
        }
    }
    return out;
}

using Key = std::pair<int, int>;  // group, number

// The maps joined to `start` (only outside ones have connections), each one's corner in blocks.
std::map<Key, std::pair<int, int>> gscLayout(const GameBoy& gb, const Gsc& p, const GscMap& start) {
    std::map<Key, std::pair<int, int>> at;
    at[{start.group, start.number}] = {0, 0};
    std::vector<Key> todo{{start.group, start.number}};
    while (!todo.empty()) {
        const Key k = todo.back();
        todo.pop_back();
        const GscMap a = gscMap(gb, p, k.first, k.second);
        if (!a.valid()) continue;
        size_t c = a.attributes + 12;
        for (int bit = 3; bit >= 0; --bit) {
            if (!(a.connections & (1 << bit))) continue;
            const Key other{gb.romAt(c), gb.romAt(c + 1)};
            const int yAlign = static_cast<int8_t>(gb.romAt(c + 8)), xAlign = static_cast<int8_t>(gb.romAt(c + 9));
            c += 12;
            const GscMap b = gscMap(gb, p, other.first, other.second);
            if (!b.valid() || at.count(other)) continue;
            const auto [ax, ay] = at[k];
            std::pair<int, int> pos;
            if (bit == 3) pos = {ax - xAlign / 2, ay - b.height};
            else if (bit == 2) pos = {ax - xAlign / 2, ay + a.height};
            else if (bit == 1) pos = {ax - b.width, ay - yAlign / 2};
            else pos = {ax + a.width, ay - yAlign / 2};
            at[other] = pos;
            todo.push_back(other);
        }
    }
    return at;
}

GscMap gscCurrent(const GameBoy& gb, const Gsc& p) { return gscMap(gb, p, gb.peek(p.map), gb.peek(static_cast<uint16_t>(p.map + 1))); }

std::string gscName(Console& c) {
    const GameBoy& gb = static_cast<const GameBoy&>(c);
    const Gsc* p = gscOf(gb);
    if (!p) return {};
    const GscMap m = gscCurrent(gb, *p);
    if (!m.valid()) return {};
    if (m.connections) return m.tileset == kKantoTileset ? "Kanto" : "Johto";
    return "Interior (mapa " + std::to_string(m.group) + "." + std::to_string(m.number) + ")";
}

uint32_t gbcColour(int v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

bool readGsc(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const Gsc* p = gscOf(gb);
    if (!p) return false;
    const GscMap current = gscCurrent(gb, *p);
    if (!current.valid()) return false;
    const auto layout = gscLayout(gb, *p, current);
    int left = 0, top = 0, right = 0, bottom = 0;
    for (const auto& [k, pos] : layout) {
        const GscMap m = gscMap(gb, *p, k.first, k.second);
        left = std::min(left, pos.first), top = std::min(top, pos.second);
        right = std::max(right, pos.first + m.width), bottom = std::max(bottom, pos.second + m.height);
    }
    const int width = (right - left) * 32, height = (bottom - top) * 32;
    // The screen's colours now (on a Game Boy, the shades as BGP has them).
    const gb::Ppu& ppu = gb.ppu();
    uint32_t colours[8][4];
    for (int pal = 0; pal < 8; ++pal)
        for (int i = 0; i < 4; ++i)
            colours[pal][i] = ppu.color() ? gbcColour(ppu.bgPalettes()[pal * 8 + i * 2] | ppu.bgPalettes()[pal * 8 + i * 2 + 1] << 8)
                                          : ppu.dmgBgColour(i);
    const int timeOfDay = gb.peek(p->timeOfDay) & 3;  // morning, day, night, dark
    std::map<int, std::vector<uint8_t>> patterns;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (const auto& [k, pos] : layout) {
        const GscMap m = gscMap(gb, *p, k.first, k.second);
        const size_t ts = p->tilesets + static_cast<size_t>(m.tileset) * 15;
        auto found = patterns.find(m.tileset);
        if (found == patterns.end()) found = patterns.emplace(m.tileset, gscDecompress(gb, fa(gb.romAt(ts), romWord(gb, ts + 1)))).first;
        std::vector<uint8_t> tiles = found->second;
        tiles.resize(0xC0 * 16, 0);
        const size_t blocks = fa(gb.romAt(ts + 3), romWord(gb, ts + 4)), palMap = fa(p->palMapBank, romWord(gb, ts + 13));
        // The roof of the map's group, on the Johto tilesets.
        uint32_t pal[8][4];
        std::copy(&colours[0][0], &colours[0][0] + 32, &pal[0][0]);
        const int roof = gb.romAt(p->groupRoofs + static_cast<size_t>(m.group));
        if ((m.tileset == 1 || m.tileset == 2) && roof != 0xFF) {
            for (size_t i = 0; i < 9 * 16; ++i) tiles[0x0A * 16 + i] = gb.romAt(p->roofs + static_cast<size_t>(roof) * 9 * 16 + i);
            if (ppu.color() && m.group != current.group) {
                const size_t rp = p->roofPals + static_cast<size_t>(m.group) * 8 + (timeOfDay >= 2 ? 4 : 0);
                pal[6][1] = gbcColour(static_cast<int>(romWord(gb, rp)));
                pal[6][2] = gbcColour(static_cast<int>(romWord(gb, rp + 2)));
            }
        }
        for (int by = 0; by < m.height; ++by)
            for (int bx = 0; bx < m.width; ++bx) {
                const int block = gb.romAt(m.blocks + static_cast<size_t>(by * m.width + bx));
                for (int t = 0; t < 16; ++t) {
                    const int tile = gb.romAt(blocks + static_cast<size_t>(block) * 16 + static_cast<size_t>(t));
                    const int attr = (gb.romAt(palMap + static_cast<size_t>(tile >> 1)) >> (tile & 1 ? 4 : 0)) & 15;
                    const uint32_t* cs = pal[ppu.color() ? attr & 7 : 0];
                    const int x0 = (pos.first - left + bx) * 32 + (t & 3) * 8, y0 = (pos.second - top + by) * 32 + (t >> 2) * 8;
                    for (int y = 0; y < 8; ++y) {
                        uint8_t lo, hi;
                        if (tile < 0x60 || (tile >= 0x80 && tile < 0xE0)) {
                            const size_t at = static_cast<size_t>(tile < 0x80 ? tile : tile - 0x20) * 16 + static_cast<size_t>(y) * 2;
                            lo = tiles[at], hi = tiles[at + 1];
                        } else {
                            // Not the tileset's (text and such): as the screen has it, at 9000 signed.
                            const size_t at = (tile < 0x80 ? 0x1000 + tile * 16 : 0x0800 + (tile - 0x80) * 16) + static_cast<size_t>(y) * 2;
                            lo = ppu.vram[0][at], hi = ppu.vram[0][at + 1];
                        }
                        for (int x = 0; x < 8; ++x) {
                            const int v = ((lo >> (7 - x)) & 1) | ((hi >> (7 - x)) & 1) << 1;
                            pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = cs[v];
                        }
                    }
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, colours[0][0], gscName(c)));
    return true;
}

bool gscCamera(Console& c, LevelCamera& camera) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const Gsc* p = gscOf(gb);
    if (!p) return false;
    const GscMap current = gscCurrent(gb, *p);
    if (!current.valid()) return false;
    const auto layout = gscLayout(gb, *p, current);
    int left = 0, top = 0;
    for (const auto& [k, pos] : layout) left = std::min(left, pos.first), top = std::min(top, pos.second);
    const auto pos = layout.at({current.group, current.number});
    camera.level = gscName(c);
    // The player stands 4 steps of 16 pixels from the screen's left and top.
    camera.x = (pos.first - left) * 32 + gb.peek(p->x) * 16 - 64;
    camera.y = (pos.second - top) * 32 + gb.peek(p->y) * 16 - 64;
    camera.width = 160;
    camera.height = 144;
    return true;
}

}  // namespace

const LevelGame kPokemonGsc = {
    "Pokémon Oro, Plata y Cristal",
    [](Console& c) {
        const GameBoy* gb = dynamic_cast<const GameBoy*>(&c);
        return gb && gscOf(*gb);
    },
    gscName,
    readGsc,
    gscCamera,
};

}  // namespace plumnin
