// Level reader for Illusion of Gaia (Super Nintendo, the American cartridge), read from the
// cartridge (level_reader.h), as GaiaLabs (Azarem's disassembly) describes it:
//
//   Each map has a list of commands at kMeta (a word: the map's number, then commands until
//   a 0): 3 loads graphics (from, to and where in VRAM, in pages of 512 bytes, then a
//   pointer and whether they are the sprites'), 4 a palette (in colours), 5 a block set (256
//   blocks of 16x16, 4 tile map entries each; then the layers it goes to, 1 the map's and 2
//   the effects'), 6 a layer's map (its width and height in screens of 16x16 blocks, a byte
//   each, then one byte per block, screen after screen), 20 a label and 21 a jump to a label
//   (in this map's list or another's). The other commands (music, sprites, conditions) are
//   skipped. Graphics, block sets and maps are packed with Quintet's LZ (a dictionary of 256
//   bytes, MSB first: a 1 and a byte, or a 0, a position in the dictionary and a length - 2
//   in 4 bits); palettes are plain.
//
//   The map you are in is drawn whole: its layer, and below it the effects' layer (cut to the
//   map's size) when the two scroll together (7E:068A/068C and 7E:068E/0690, their X and Y,
//   equal); otherwise it is a background that scrolls on its own and is left out. The map's
//   number is 7E:0644; the camera is the map layer's X and Y (the picture starts a line
//   below). The menus,
//   the world map, the title and the ending (maps F7 to FF) have no map.
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "level_reader_games.h"
#include "snes/snes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

constexpr uint32_t kMeta = 0xCD8000;
constexpr uint32_t kMetaSize = 12287;
constexpr int kLastMap = 0xF6;

uint16_t wramWord(const Snes& s, uint32_t at) { return static_cast<uint16_t>(s.wramByte(at) | s.wramByte(at + 1) << 8); }

bool isGaia(Console& c) {
    Snes* s = dynamic_cast<Snes*>(&c);
    if (!s) return false;
    std::string t = s->title();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t != "ILLUSION OF GAIA USA") return false;
    // The first map's commands: map 0, the PPU's mode 0, graphics from page 0 to 0x20.
    const uint8_t sig[] = {0x00, 0x00, 0x02, 0x00, 0x03, 0x00, 0x20, 0x00};
    for (uint32_t i = 0; i < sizeof sig; ++i)
        if (s->peek(kMeta + i) != sig[i]) return false;
    return true;
}

struct Command {
    uint8_t op = 0;
    std::vector<uint8_t> args;
};

// Every map's commands, by the map's number, and where each label is (map, command).
struct Meta {
    std::map<int, std::vector<Command>> maps;
    std::map<int, std::pair<int, size_t>> labels;
};

int argSize(uint8_t op) {
    switch (op) {
        case 2: case 20: case 21: return 1;
        case 3: return 7;
        case 4: return 6;
        case 5: return 7;
        case 6: return 4;
        case 14: return 3;
        case 16: return 6;
        case 17: return 5;
        case 19: return 2;
        case 23: return 4;
        default: return -1;
    }
}

Meta readMeta(Snes& s) {
    Meta m;
    for (uint32_t at = kMeta; at + 2 < kMeta + kMetaSize;) {
        const int id = s.peek(at) | s.peek(at + 1) << 8;
        at += 2;
        std::vector<Command>& list = m.maps[id];
        for (;;) {
            Command c;
            c.op = s.peek(at++);
            if (c.op == 0) break;
            const int n = argSize(c.op);
            if (n < 0) return m;  // not a command: the list ends here
            for (int i = 0; i < n; ++i) c.args.push_back(s.peek(at++));
            if (c.op == 20) m.labels[c.args[0]] = {id, list.size() + 1};
            list.push_back(std::move(c));
        }
    }
    return m;
}

// A map's commands in the order they run, jumps followed.
std::vector<const Command*> commands(const Meta& m, int id) {
    std::vector<const Command*> out;
    auto f = m.maps.find(id);
    if (f == m.maps.end()) return out;
    const std::vector<Command>* list = &f->second;
    size_t k = 0;
    for (int jumps = 0; k < list->size() && jumps < 64;) {
        const Command& c = (*list)[k++];
        if (c.op == 21) {
            auto l = m.labels.find(c.args[0]);
            if (l == m.labels.end()) break;
            list = &m.maps.at(l->second.first);
            k = l->second.second;
            ++jumps;
            continue;
        }
        out.push_back(&c);
    }
    return out;
}

uint32_t pointer(const std::vector<uint8_t>& a, size_t i) { return static_cast<uint32_t>(a[i] | a[i + 1] << 8 | a[i + 2] << 16); }

// Quintet's LZ, from a pointer in the cartridge.
std::vector<uint8_t> unpack(Snes& s, uint32_t at) {
    const size_t size = s.peek(at) | s.peek(at + 1) << 8;
    std::vector<uint8_t> out;
    out.reserve(size);
    uint8_t dict[256];
    std::fill(std::begin(dict), std::end(dict), uint8_t{0x20});
    uint8_t put = 0xEF;
    uint64_t bit = static_cast<uint64_t>(at + 2) * 8;
    const uint64_t limit = bit + 0x10000 * 8;
    auto bits = [&](int n) {
        int v = 0;
        for (int i = 0; i < n; ++i, ++bit) v = v << 1 | ((s.peek(static_cast<uint32_t>(bit >> 3)) >> (7 - (bit & 7))) & 1);
        return v;
    };
    while (out.size() < size && bit < limit) {
        if (bits(1)) {
            const uint8_t b = static_cast<uint8_t>(bits(8));
            out.push_back(b);
            dict[put++] = b;
        } else {
            uint8_t from = static_cast<uint8_t>(bits(8));
            for (int n = bits(4) + 2; n > 0 && out.size() < size; --n) {
                const uint8_t b = dict[from++];
                out.push_back(b);
                dict[put++] = b;
            }
        }
    }
    return out;
}

struct Layer {
    int width = 0, height = 0;  // in screens
    std::vector<uint8_t> blocks;
};

struct Room {
    std::vector<uint8_t> vram = std::vector<uint8_t>(0x10000, 0);
    uint16_t cgram[256] = {};
    std::vector<uint8_t> blockSet[2] = {std::vector<uint8_t>(0x800, 0), std::vector<uint8_t>(0x800, 0)};
    Layer layer[2];
};

bool loadRoom(Snes& s, const Meta& m, int id, Room& room) {
    std::map<uint32_t, std::vector<uint8_t>> unpacked;
    auto data = [&](uint32_t at) -> const std::vector<uint8_t>& {
        auto f = unpacked.find(at);
        if (f == unpacked.end()) f = unpacked.emplace(at, unpack(s, at)).first;
        return f->second;
    };
    for (const Command* c : commands(m, id)) {
        const std::vector<uint8_t>& a = c->args;
        if (c->op == 3) {
            const size_t from = static_cast<size_t>(a[0]) << 9, to = static_cast<size_t>(a[1]) << 9;
            const size_t dest = (static_cast<size_t>(a[2]) << 9) + (a[6] ? 0x8000 : 0x4000);
            const std::vector<uint8_t>& d = data(pointer(a, 3));
            for (size_t i = from; i < to && i < d.size() && dest + i - from < room.vram.size(); ++i) room.vram[dest + i - from] = d[i];
        } else if (c->op == 4) {
            const uint32_t at = pointer(a, 3);
            for (int i = a[0]; i < a[1] && a[2] + i - a[0] < 256; ++i)
                room.cgram[a[2] + i - a[0]] = static_cast<uint16_t>(s.peek(at + static_cast<uint32_t>(i) * 2) | s.peek(at + static_cast<uint32_t>(i) * 2 + 1) << 8);
        } else if (c->op == 5) {
            const size_t from = static_cast<size_t>(a[0]) << 2, to = static_cast<size_t>(a[1]) << 6, dest = static_cast<size_t>(a[2]) << 2;
            const std::vector<uint8_t>& d = data(pointer(a, 4));
            for (int l = 0; l < 2; ++l)
                if (a[3] & (1 << l))
                    for (size_t i = from; i < to && i < d.size() && dest + i - from < 0x800; ++i) room.blockSet[l][dest + i - from] = d[i];
        } else if (c->op == 6) {
            const uint32_t at = pointer(a, 1);
            Layer& l = room.layer[(a[0] & 1) ? 0 : 1];
            l.width = s.peek(at), l.height = s.peek(at + 1);
            l.blocks = unpack(s, at + 2);
        }
    }
    const Layer& main = room.layer[0];
    return main.width > 0 && main.height > 0 && main.width * main.height <= 64 && !main.blocks.empty();
}

uint32_t snesColour(uint16_t v) {
    auto ch = [](int x) { return static_cast<uint32_t>(x << 3 | x >> 2); };
    return 0xFF000000u | ch(v & 31) << 16 | ch((v >> 5) & 31) << 8 | ch((v >> 10) & 31);
}

void drawLayer(const Room& room, int index, size_t charBase, std::vector<uint32_t>& pixels, int width, int height) {
    const Layer& l = room.layer[index];
    const std::vector<uint8_t>& set = room.blockSet[index];
    for (int screen = 0; screen < l.width * l.height; ++screen) {
        const int sx = screen % l.width, sy = screen / l.width;
        if (sx * 256 >= width || sy * 256 >= height) continue;
        for (int i = 0; i < 256; ++i) {
            const size_t at = static_cast<size_t>(screen) << 8 | static_cast<size_t>(i);
            if (at >= l.blocks.size()) return;
            const int block = l.blocks[at];
            for (int q = 0; q < 4; ++q) {
                const int e = set[static_cast<size_t>(block * 8 + q * 2)] | set[static_cast<size_t>(block * 8 + q * 2 + 1)] << 8;
                const size_t tile = charBase + static_cast<size_t>(e & 0x1FF) * 32;
                const int pal = (e >> 10) & 7;
                const bool hf = e & 0x4000, vf = e & 0x8000;
                const int px = sx * 256 + (i & 15) * 16 + (q & 1) * 8, py = sy * 256 + (i >> 4) * 16 + (q >> 1) * 8;
                for (int y = 0; y < 8; ++y) {
                    const size_t row = tile + static_cast<size_t>(vf ? 7 - y : y) * 2;
                    const uint8_t p0 = room.vram[row & 0xFFFF], p1 = room.vram[(row + 1) & 0xFFFF];
                    const uint8_t p2 = room.vram[(row + 16) & 0xFFFF], p3 = room.vram[(row + 17) & 0xFFFF];
                    for (int x = 0; x < 8; ++x) {
                        const int b = 7 - (hf ? 7 - x : x);
                        const int v = (p0 >> b & 1) | (p1 >> b & 1) << 1 | (p2 >> b & 1) << 2 | (p3 >> b & 1) << 3;
                        if (v) pixels[static_cast<size_t>(py + y) * static_cast<size_t>(width) + static_cast<size_t>(px + x)] = snesColour(room.cgram[pal * 16 + v]);
                    }
                }
            }
        }
    }
}

int mapNow(Console& c) {
    if (!isGaia(c)) return -1;
    Snes& s = static_cast<Snes&>(c);
    const int id = wramWord(s, 0x0644);
    return id <= kLastMap ? id : -1;
}

std::string gaiaName(Console& c) {
    const int id = mapNow(c);
    if (id < 0) return {};
    char name[32];
    std::snprintf(name, sizeof name, "Mapa %02X", id);
    return name;
}

bool readGaia(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const int id = mapNow(c);
    if (id < 0) return false;
    Snes& s = static_cast<Snes&>(c);
    const Meta m = readMeta(s);
    Room room;
    if (!loadRoom(s, m, id, room)) return false;
    const Layer& main = room.layer[0];
    const int width = main.width * 256, height = main.height * 256;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height), 0xFF000000u);
    // The effects' layer, when it scrolls with the map's (a far background scrolls on its own).
    if (room.layer[1].width > 0 && wramWord(s, 0x068A) == wramWord(s, 0x068C) && wramWord(s, 0x068E) == wramWord(s, 0x0690))
        drawLayer(room, 1, 0x6000, pixels, width, height);
    drawLayer(room, 0, 0x4000, pixels, width, height);
    scenes.push_back(gameScene(std::move(pixels), width, height, 0xFF000000u, gaiaName(c)));
    return true;
}

bool gaiaCamera(Console& c, LevelCamera& camera) {
    const int id = mapNow(c);
    if (id < 0) return false;
    Snes& s = static_cast<Snes&>(c);
    camera.level = gaiaName(c);
    camera.x = wramWord(s, 0x068A);
    camera.y = wramWord(s, 0x068E) + 1;
    camera.width = 256;
    camera.height = 224;
    return true;
}

}  // namespace

const LevelGame kIllusionOfGaia = {
    "Illusion of Gaia",
    isGaia,
    gaiaName,
    readGaia,
    gaiaCamera,
};

}  // namespace plumnin
