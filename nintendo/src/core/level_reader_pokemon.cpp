// Level reader for Pokémon Red, Blue and Yellow (Game Boy), read from the ROM as the game
// keeps its maps (level_reader.h):
//
//   A map's header (a table of its address and one of its bank, by the map's number): its
//   tileset, its height and width in blocks, its blocks' address, and after three more words
//   the connections to the maps around it (a byte of flags: 8 north, 4 south, 2 west, 1
//   east; then 11 bytes each, in that order: the map, two addresses, two sizes, and how it lines up, the y and x
//   alignment). A block is 4x4 tiles (16 bytes), from the tileset's blocks; a tileset (12
//   bytes each: its bank, the blocks' address, the tiles' address...) has its tiles' 2bpp
//   patterns in the same bank.
//
//   Outside (the towns and the routes) the whole of Kanto is drawn: every map joined to the
//   one being played, each where its connection puts it. Inside, the map being played. The
//   colours are the screen's now.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gb/gb.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

struct Pokemon {
    size_t headers, banks, tilesets;     // the maps' headers' addresses and banks, the tilesets
    uint16_t map, x, y;                  // wCurMap, wXCoord, wYCoord
};

constexpr Pokemon kRedBlue = {0x01AE, 0xC23D, 0xC7BE, 0xD35E, 0xD362, 0xD361};
constexpr Pokemon kYellow = {0xFC1F2, 0xFC3E4, 0xC558, 0xD35D, 0xD361, 0xD360};
constexpr int kOutsideMaps = 0x25;  // towns and routes

const Pokemon* pokemonOf(const GameBoy& gb) {
    if (gb.romSize() != 0x100000) return nullptr;
    // The title (0134) and Pallet Town's header where the tables say.
    char title[11] = {};
    for (int i = 0; i < 10; ++i) title[i] = static_cast<char>(gb.romAt(0x134 + static_cast<size_t>(i)));
    const std::string t(title);
    const Pokemon* p = t == "POKEMON YE" ? &kYellow : (t == "POKEMON RE" || t == "POKEMON BL") ? &kRedBlue : nullptr;
    if (!p) return nullptr;
    const size_t pallet = static_cast<size_t>(gb.romAt(p->banks)) * 0x4000 + ((gb.romAt(p->headers) | gb.romAt(p->headers + 1) << 8) & 0x3FFF);
    return gb.romAt(pallet) == 0 && gb.romAt(pallet + 1) == 9 && gb.romAt(pallet + 2) == 10 ? p : nullptr;
}

struct PkMap {
    int number = -1, tileset = 0, width = 0, height = 0;
    size_t blocks = 0, header = 0;
};

size_t romWord(const GameBoy& gb, size_t at) { return gb.romAt(at) | static_cast<size_t>(gb.romAt(at + 1)) << 8; }

PkMap pkMap(const GameBoy& gb, const Pokemon& p, int number) {
    PkMap m;
    if (number < 0 || number >= 0xF8) return m;
    const int bank = gb.romAt(p.banks + static_cast<size_t>(number));
    const size_t ptr = romWord(gb, p.headers + static_cast<size_t>(number) * 2);
    if (bank == 0 || ptr < 0x4000 || ptr >= 0x8000) return m;
    m.header = static_cast<size_t>(bank) * 0x4000 + (ptr & 0x3FFF);
    m.tileset = gb.romAt(m.header);
    m.height = gb.romAt(m.header + 1);
    m.width = gb.romAt(m.header + 2);
    if (m.tileset > 0x18 || m.width == 0 || m.height == 0 || m.width > 64 || m.height > 64) return {};
    const size_t blocks = romWord(gb, m.header + 3);
    m.blocks = static_cast<size_t>(bank) * 0x4000 + (blocks & 0x3FFF);
    m.number = number;
    return m;
}

std::string pkName(int number) {
    static const char* const towns[] = {"Pueblo Paleta", "Ciudad Verde", "Ciudad Plateada", "Ciudad Celeste", "Pueblo Lavanda", "Ciudad Carmín",
                                        "Ciudad Azulona", "Ciudad Fucsia", "Isla Canela", "Meseta Añil", "Ciudad Azafrán"};
    if (number < 11) return towns[number];
    if (number >= 0x0C && number < kOutsideMaps) return "Ruta " + std::to_string(number - 0x0B);
    return "Interior (mapa " + std::to_string(number) + ")";
}

// The maps outside joined to `start`, each one's corner in blocks.
std::map<int, std::pair<int, int>> pkWorld(const GameBoy& gb, const Pokemon& p, int start) {
    std::map<int, std::pair<int, int>> at;
    at[start] = {0, 0};
    std::vector<int> todo{start};
    while (!todo.empty()) {
        const int n = todo.back();
        todo.pop_back();
        const PkMap a = pkMap(gb, p, n);
        if (a.number < 0) continue;
        const int flags = gb.romAt(a.header + 9);
        size_t c = a.header + 10;
        for (int bit = 3; bit >= 0; --bit) {
            if (!(flags & (1 << bit))) continue;
            const int other = gb.romAt(c);
            const int yAlign = static_cast<int8_t>(gb.romAt(c + 7)), xAlign = static_cast<int8_t>(gb.romAt(c + 8));
            c += 11;
            const PkMap b = pkMap(gb, p, other);
            if (b.number < 0 || other >= kOutsideMaps || at.count(other)) continue;
            const auto [ax, ay] = at[n];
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

// The maps to draw (each one's corner in blocks) for the map being played.
std::map<int, std::pair<int, int>> pkLayout(const GameBoy& gb, const Pokemon& p, int current) {
    if (current < kOutsideMaps) return pkWorld(gb, p, current);
    return {{current, {0, 0}}};
}

int pkCurrent(GameBoy& gb, const Pokemon& p) {
    const int n = gb.peek(p.map);
    return pkMap(gb, p, n).number;
}

std::string pokemonName(Console& c) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const Pokemon* p = pokemonOf(gb);
    if (!p) return {};
    const int n = pkCurrent(gb, *p);
    if (n < 0) return {};
    return n < kOutsideMaps ? "Kanto" : pkName(n);
}

bool readPokemon(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const Pokemon* p = pokemonOf(gb);
    if (!p) return false;
    const int current = pkCurrent(gb, *p);
    if (current < 0) return false;
    const std::map<int, std::pair<int, int>> layout = pkLayout(gb, *p, current);
    int left = 0, top = 0, right = 0, bottom = 0;
    for (const auto& [n, pos] : layout) {
        const PkMap m = pkMap(gb, *p, n);
        left = std::min(left, pos.first), top = std::min(top, pos.second);
        right = std::max(right, pos.first + m.width), bottom = std::max(bottom, pos.second + m.height);
    }
    const int width = (right - left) * 32, height = (bottom - top) * 32;
    // The colours: the Color's first background palette, else the shades as BGP has them.
    const gb::Ppu& ppu = gb.ppu();
    uint32_t colours[4];
    for (int i = 0; i < 4; ++i) {
        const uint8_t* pal = ppu.bgPalettes();
        colours[i] = ppu.color() ? 0xFF000000u | [&] {
            const int v = pal[i * 2] | pal[i * 2 + 1] << 8;
            auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
            return ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
        }()
                                 : ppu.dmgBgColour(i);
    }
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (const auto& [n, pos] : layout) {
        const PkMap m = pkMap(gb, *p, n);
        const size_t ts = p->tilesets + static_cast<size_t>(m.tileset) * 12;
        const size_t bank = static_cast<size_t>(gb.romAt(ts)) * 0x4000;
        const size_t blocks = bank + (romWord(gb, ts + 1) & 0x3FFF), tiles = bank + (romWord(gb, ts + 3) & 0x3FFF);
        for (int by = 0; by < m.height; ++by)
            for (int bx = 0; bx < m.width; ++bx) {
                const int block = gb.romAt(m.blocks + static_cast<size_t>(by * m.width + bx));
                for (int t = 0; t < 16; ++t) {
                    const int tile = gb.romAt(blocks + static_cast<size_t>(block) * 16 + static_cast<size_t>(t));
                    const int x0 = (pos.first - left + bx) * 32 + (t & 3) * 8, y0 = (pos.second - top + by) * 32 + (t >> 2) * 8;
                    for (int y = 0; y < 8; ++y) {
                        uint8_t lo, hi;
                        if (tile < 0x60) {
                            lo = gb.romAt(tiles + static_cast<size_t>(tile) * 16 + static_cast<size_t>(y) * 2);
                            hi = gb.romAt(tiles + static_cast<size_t>(tile) * 16 + static_cast<size_t>(y) * 2 + 1);
                        } else {
                            // Not the tileset's (text and such): as the screen has it, at 9000 signed.
                            const size_t at = (tile < 0x80 ? 0x1000 + tile * 16 : 0x0800 + (tile - 0x80) * 16) + static_cast<size_t>(y) * 2;
                            lo = ppu.vram[0][at], hi = ppu.vram[0][at + 1];
                        }
                        for (int x = 0; x < 8; ++x) {
                            const int v = ((lo >> (7 - x)) & 1) | ((hi >> (7 - x)) & 1) << 1;
                            pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = colours[v];
                        }
                    }
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, colours[0], pokemonName(c)));
    return true;
}

bool pokemonCamera(Console& c, LevelCamera& camera) {
    GameBoy& gb = static_cast<GameBoy&>(c);
    const Pokemon* p = pokemonOf(gb);
    if (!p) return false;
    const int current = pkCurrent(gb, *p);
    if (current < 0) return false;
    const std::map<int, std::pair<int, int>> layout = pkLayout(gb, *p, current);
    int left = 0, top = 0;
    for (const auto& [n, pos] : layout) left = std::min(left, pos.first), top = std::min(top, pos.second);
    const auto pos = layout.at(current);
    camera.level = pokemonName(c);
    // The player stands 4 steps of 16 pixels from the screen's left and top.
    camera.x = (pos.first - left) * 32 + gb.peek(p->x) * 16 - 64;
    camera.y = (pos.second - top) * 32 + gb.peek(p->y) * 16 - 64;
    camera.width = 160;
    camera.height = 144;
    return true;
}

}  // namespace

const LevelGame kPokemon = {
    "Pokémon Rojo, Azul y Amarillo",
    [](Console& c) {
        const GameBoy* gb = dynamic_cast<const GameBoy*>(&c);
        return gb && pokemonOf(*gb);
    },
    pokemonName,
    readPokemon,
    pokemonCamera,
};

}  // namespace plumnin
