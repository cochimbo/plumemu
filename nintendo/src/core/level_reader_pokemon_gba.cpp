// Level reader for Pokémon Ruby, Sapphire, Emerald, FireRed and LeafGreen (Game Boy
// Advance), read from the ROM as the game keeps its maps (level_reader.h):
//
//   gMapGroups: a pointer per map group to its maps' headers' pointers. A header (its
//   layout, events, scripts and connections first) and a layout: width and height in
//   16x16 metatiles, the border, the map (a halfword each, the metatile in its low 10 bits)
//   and the two tilesets. A tileset: whether its patterns are packed (the BIOS's LZ77),
//   whether it is the second one, its 4bpp patterns, 16 palettes of 16 colours and its
//   metatiles (8 tile map entries each: 4 for the layer below, 4 for the one above). The
//   first tileset has the first 512 patterns, metatiles and 6 palettes (640, 640 and 7 in
//   FireRed and LeafGreen), the second one the rest. A header's connections: how many, and
//   12 bytes each: its side (1 south, 2 north, 3 west, 4 east), how far along that side the
//   other map starts, in metatiles, and that map's group and number.
//
//   gMapGroups is found in the cartridge by what it points to, so every version and
//   language works. Outside (a map with connections), every map joined to it is drawn,
//   each where its connection puts it; inside, the map being played. The map being played
//   is in the save block's location (the American cartridges' RAM).
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

class PkRom {
public:
    explicit PkRom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    std::vector<uint8_t> lz77(uint32_t at) const {
        std::vector<uint8_t> out;
        if (u8(at) != 0x10) return out;
        const size_t size = std::min<size_t>(u32(at) >> 8, 0x40000);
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

struct PkGame {
    bool frlg = false;
    uint32_t groups = 0;  // gMapGroups, 0 if not found
    int groupCount = 0;
    std::vector<int> mapCounts;
    int primaryTiles() const { return frlg ? 640 : 512; }
    int primaryPalettes() const { return frlg ? 7 : 6; }
};

uint32_t gbaPeek8(GameBoyAdvance& g, uint32_t at) { return (g.peek32(at & ~3u) >> ((at & 3) * 8)) & 0xFF; }
uint32_t gbaPeek16(GameBoyAdvance& g, uint32_t at) { return (g.peek32(at & ~3u) >> ((at & 2) * 8)) & 0xFFFF; }

bool isTileset(const PkRom& r, uint32_t at, int secondary) {
    return r.valid(at) && r.u8(at) <= 1 && r.u8(at + 1) == secondary && r.valid(r.u32(at + 4)) && r.valid(r.u32(at + 8)) &&
           r.valid(r.u32(at + 12));
}

bool isLayout(const PkRom& r, uint32_t at) {
    if (!r.valid(at) || (at & 3)) return false;
    const uint32_t w = r.u32(at), h = r.u32(at + 4);
    return w >= 1 && w <= 256 && h >= 1 && h <= 256 && r.valid(r.u32(at + 8)) && r.valid(r.u32(at + 12)) && isTileset(r, r.u32(at + 16), 0) &&
           isTileset(r, r.u32(at + 20), 1);
}

bool isHeader(const PkRom& r, uint32_t at) { return r.valid(at) && !(at & 3) && isLayout(r, r.u32(at)); }

// gMapGroups: a run of pointers each to a run of pointers to map headers.
PkGame findGame(const std::vector<uint8_t>& rom, bool frlg) {
    PkGame game;
    game.frlg = frlg;
    const PkRom r(rom);
    for (uint32_t at = 0x08000000; at + 0x100 < 0x08000000 + rom.size(); at += 4) {
        const uint32_t g0 = r.u32(at);
        if (!r.valid(g0) || (g0 & 3) || !isHeader(r, r.u32(g0))) continue;
        int groups = 0;
        while (groups < 64) {
            const uint32_t g = r.u32(at + static_cast<uint32_t>(groups) * 4);
            if (!r.valid(g) || (g & 3) || !isHeader(r, r.u32(g))) break;
            ++groups;
        }
        if (groups < 20) continue;
        game.groups = at;
        game.groupCount = groups;
        // Each group's maps: up to the next group's pointers, or while they are headers.
        for (int i = 0; i < groups; ++i) {
            const uint32_t g = r.u32(at + static_cast<uint32_t>(i) * 4);
            uint32_t end = 0xFFFFFFFF;
            for (int j = 0; j < groups; ++j) {
                const uint32_t o = r.u32(at + static_cast<uint32_t>(j) * 4);
                if (o > g) end = std::min(end, o);
            }
            int n = 0;
            while (n < 256 && g + static_cast<uint32_t>(n) * 4 < end && isHeader(r, r.u32(g + static_cast<uint32_t>(n) * 4))) ++n;
            game.mapCounts.push_back(n);
        }
        break;
    }
    return game;
}

const PkGame* gameOf(GameBoyAdvance& g) {
    const std::vector<uint8_t>& rom = g.rom();
    if (rom.size() < 0x800000) return nullptr;
    const std::string code(rom.begin() + 0xAC, rom.begin() + 0xAF);
    const bool frlg = code == "BPR" || code == "BPG", rse = code == "AXV" || code == "AXP" || code == "BPE";
    if (!frlg && !rse) return nullptr;
    // Found once per cartridge.
    static const std::vector<uint8_t>* cachedRom = nullptr;
    static size_t cachedSize = 0;
    static PkGame cached;
    if (cachedRom != &rom || cachedSize != rom.size() || cached.frlg != frlg) {
        cached = findGame(rom, frlg);
        cachedRom = &rom, cachedSize = rom.size();
    }
    return cached.groups ? &cached : nullptr;
}

struct PkMap {
    int group = -1, number = -1, width = 0, height = 0;
    uint32_t header = 0, map = 0, primary = 0, secondary = 0, connections = 0;
    bool valid() const { return width > 0; }
};

PkMap pkMap(const PkRom& r, const PkGame& game, int group, int number) {
    PkMap m;
    if (group < 0 || group >= game.groupCount || number < 0 || number >= game.mapCounts[static_cast<size_t>(group)]) return m;
    m.header = r.u32(r.u32(game.groups + static_cast<uint32_t>(group) * 4) + static_cast<uint32_t>(number) * 4);
    const uint32_t layout = r.u32(m.header);
    m.width = static_cast<int>(r.u32(layout)), m.height = static_cast<int>(r.u32(layout + 4));
    m.map = r.u32(layout + 12), m.primary = r.u32(layout + 16), m.secondary = r.u32(layout + 20);
    m.connections = r.u32(m.header + 12);
    m.group = group, m.number = number;
    return m;
}

using Key = std::pair<int, int>;

std::map<Key, std::pair<int, int>> pkLayout(const PkRom& r, const PkGame& game, const PkMap& start) {
    std::map<Key, std::pair<int, int>> at;
    at[{start.group, start.number}] = {0, 0};
    std::vector<Key> todo{{start.group, start.number}};
    while (!todo.empty()) {
        const Key k = todo.back();
        todo.pop_back();
        const PkMap a = pkMap(r, game, k.first, k.second);
        if (!a.valid() || !r.valid(a.connections)) continue;
        const uint32_t count = std::min<uint32_t>(r.u32(a.connections), 16), list = r.u32(a.connections + 4);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t e = list + i * 12;
            const int side = r.u8(e), offset = static_cast<int32_t>(r.u32(e + 4));
            const Key other{r.u8(e + 8), r.u8(e + 9)};
            if (side < 1 || side > 4 || at.count(other)) continue;
            const PkMap b = pkMap(r, game, other.first, other.second);
            if (!b.valid()) continue;
            const auto [x, y] = at[k];
            std::pair<int, int> pos;
            if (side == 1) pos = {x + offset, y + a.height};
            else if (side == 2) pos = {x + offset, y - b.height};
            else if (side == 3) pos = {x - b.width, y + offset};
            else pos = {x + a.width, y + offset};
            at[other] = pos;
            todo.push_back(other);
        }
    }
    return at;
}

// The save block: where the player is (x, y) and the map (group, number) 4 bytes on.
uint32_t saveBlock(GameBoyAdvance& g) {
    const std::vector<uint8_t>& rom = g.rom();
    const std::string code(rom.begin() + 0xAC, rom.begin() + 0xAF);
    if (code == "AXV" || code == "AXP") return 0x02025734;
    return g.peek32(code == "BPE" ? 0x03005D8C : 0x03005008);
}

PkMap pkCurrent(GameBoyAdvance& g, const PkGame& game) {
    const uint32_t sb = saveBlock(g);
    if (sb < 0x02000000 || sb >= 0x02040000) return {};
    const PkRom r(g.rom());
    return pkMap(r, game, static_cast<int>(gbaPeek8(g, sb + 4)), static_cast<int>(gbaPeek8(g, sb + 5)));
}

bool isOutside(const PkRom& r, const PkMap& m) { return r.valid(m.connections) && r.u32(m.connections) > 0; }

std::string pkName(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    const PkGame* game = g ? gameOf(*g) : nullptr;
    if (!game) return {};
    const PkMap m = pkCurrent(*g, *game);
    if (!m.valid()) return {};
    const PkRom r(g->rom());
    if (isOutside(r, m)) {
        if (!game->frlg) return "Hoenn";
        // Kanto has Pallet Town (3.0); the Sevii Islands are each on their own.
        return pkLayout(r, *game, m).count({3, 0}) ? "Kanto" : "Islas Sete (mapa " + std::to_string(m.group) + "." + std::to_string(m.number) + ")";
    }
    return "Interior (mapa " + std::to_string(m.group) + "." + std::to_string(m.number) + ")";
}

uint32_t gbaColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

std::vector<uint8_t> tilesetPatterns(const PkRom& r, uint32_t tileset, size_t count) {
    const uint32_t at = r.u32(tileset + 4);
    if (r.u8(tileset)) return r.lz77(at);
    std::vector<uint8_t> out(count * 32);
    for (size_t i = 0; i < out.size(); ++i) out[i] = r.u8(at + static_cast<uint32_t>(i));
    return out;
}

// Pixels a metatile is wide on the picture: 16, or 8 for a world too large (Hoenn's sea).
constexpr int64_t kMaxPixels = 48ll << 20;

bool readPk(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const PkGame* game = gameOf(g);
    if (!game) return false;
    const PkMap current = pkCurrent(g, *game);
    if (!current.valid()) return false;
    const PkRom r(g.rom());
    const auto layout = pkLayout(r, *game, current);
    int left = 0, top = 0, right = 0, bottom = 0;
    for (const auto& [k, pos] : layout) {
        const PkMap m = pkMap(r, *game, k.first, k.second);
        left = std::min(left, pos.first), top = std::min(top, pos.second);
        right = std::max(right, pos.first + m.width), bottom = std::max(bottom, pos.second + m.height);
    }
    const int shift = static_cast<int64_t>(right - left) * (bottom - top) * 256 > kMaxPixels ? 1 : 0;
    const int size = 16 >> shift;
    const int width = (right - left) * size, height = (bottom - top) * size;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    const int nTiles = game->primaryTiles(), nPals = game->primaryPalettes();
    std::map<uint32_t, std::vector<uint8_t>> patterns;
    auto patternsOf = [&](uint32_t ts, size_t count) -> const std::vector<uint8_t>& {
        auto f = patterns.find(ts);
        if (f == patterns.end()) f = patterns.emplace(ts, tilesetPatterns(r, ts, count)).first;
        return f->second;
    };
    uint32_t backdrop = 0xFF000000;
    std::vector<uint32_t> block(256);
    for (const auto& [k, pos] : layout) {
        const PkMap m = pkMap(r, *game, k.first, k.second);
        const std::vector<uint8_t>& p1 = patternsOf(m.primary, static_cast<size_t>(nTiles));
        const std::vector<uint8_t>& p2 = patternsOf(m.secondary, 1024 - static_cast<size_t>(nTiles));
        uint32_t pal[16][16];
        for (int p = 0; p < 16; ++p)
            for (int i = 0; i < 16; ++i)
                pal[p][i] = gbaColour(r.u16(r.u32((p < nPals ? m.primary : m.secondary) + 8) + static_cast<uint32_t>(p * 32 + i * 2)));
        if (k.first == current.group && k.second == current.number) backdrop = pal[0][0];
        const uint32_t meta1 = r.u32(m.primary + 12), meta2 = r.u32(m.secondary + 12);
        auto pixel = [&](int tile, int x, int y) -> int {
            const std::vector<uint8_t>& pats = tile < nTiles ? p1 : p2;
            const size_t at = static_cast<size_t>(tile < nTiles ? tile : tile - nTiles) * 32 + static_cast<size_t>(y) * 4 + static_cast<size_t>(x >> 1);
            return at < pats.size() ? (pats[at] >> ((x & 1) * 4)) & 15 : 0;
        };
        for (int by = 0; by < m.height; ++by)
            for (int bx = 0; bx < m.width; ++bx) {
                const int mt = r.u16(m.map + static_cast<uint32_t>(by * m.width + bx) * 2) & 0x3FF;
                const uint32_t base = mt < nTiles ? meta1 + static_cast<uint32_t>(mt) * 16 : meta2 + static_cast<uint32_t>(mt - nTiles) * 16;
                std::fill(block.begin(), block.end(), pal[0][0]);
                for (int layer = 0; layer < 2; ++layer)
                    for (int q = 0; q < 4; ++q) {
                        const uint16_t e = r.u16(base + static_cast<uint32_t>(layer * 8 + q * 2));
                        const int tile = e & 0x3FF, hf = (e >> 10) & 1, vf = (e >> 11) & 1, p = e >> 12;
                        for (int y = 0; y < 8; ++y)
                            for (int x = 0; x < 8; ++x) {
                                const int v = pixel(tile, hf ? 7 - x : x, vf ? 7 - y : y);
                                if (v) block[static_cast<size_t>(((q >> 1) * 8 + y) * 16 + (q & 1) * 8 + x)] = pal[p][v];
                            }
                    }
                const int x0 = (pos.first - left + bx) * size, y0 = (pos.second - top + by) * size;
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = block[static_cast<size_t>((y << shift) * 16 + (x << shift))];
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, backdrop, pkName(c)));
    return true;
}

bool pkCamera(Console& c, LevelCamera& camera) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    const PkGame* game = gameOf(g);
    if (!game) return false;
    const PkMap current = pkCurrent(g, *game);
    if (!current.valid()) return false;
    const PkRom r(g.rom());
    const auto layout = pkLayout(r, *game, current);
    int left = 0, top = 0, right = 0, bottom = 0;
    for (const auto& [k, pos] : layout) {
        const PkMap m = pkMap(r, *game, k.first, k.second);
        left = std::min(left, pos.first), top = std::min(top, pos.second);
        right = std::max(right, pos.first + m.width), bottom = std::max(bottom, pos.second + m.height);
    }
    const int shift = static_cast<int64_t>(right - left) * (bottom - top) * 256 > kMaxPixels ? 1 : 0;
    const auto pos = layout.at({current.group, current.number});
    const uint32_t sb = saveBlock(g);
    const int px = static_cast<int16_t>(gbaPeek16(g, sb)), py = static_cast<int16_t>(gbaPeek16(g, sb + 2));
    camera.level = pkName(c);
    // The player stands 7 metatiles from the screen's left and 4 from its top.
    camera.x = ((pos.first - left + px) * 16 - 112) >> shift;
    camera.y = ((pos.second - top + py) * 16 - 64) >> shift;
    camera.width = 240 >> shift;
    camera.height = 160 >> shift;
    return true;
}

}  // namespace

const LevelGame kPokemonGba = {
    "Pokémon Rubí, Zafiro, Esmeralda, Rojo Fuego y Verde Hoja",
    [](Console& c) {
        GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
        return g && gameOf(*g);
    },
    pkName,
    readPk,
    pkCamera,
};

}  // namespace plumnin
