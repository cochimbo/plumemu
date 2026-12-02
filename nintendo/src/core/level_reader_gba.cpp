// Level reader for The Legend of Zelda: The Minish Cap (Game Boy Advance, the American
// cartridge), read from the cartridge itself, so that each place comes out whole the first
// time it is entered, the rooms not yet walked into too (level_reader.h):
//
//   The game is made of areas (Hyrule Field, a dungeon, a set of houses), and each area of
//   rooms. A room's header (the table at 0811E214, one pointer an area, 10 bytes a room up
//   to FFFF): where it is and its size in pixels, and which of the area's tile sets it uses.
//   The overworld's areas share one plane, so Hyrule is put together room by room where its
//   headers say; the rooms of any other area, where they say in the area.
//
//   What a room needs is a list of what to copy where (12 bytes each: an offset from the
//   map data at 08324AE4, where to, and how much, LZ77 packed when the top bit is set; the
//   list goes on while the offset's top bit is set; a destination of 0 loads a group of
//   palettes instead, its number in the offset's low half: the groups' table at 080FF850,
//   4 bytes a palette, its number in the palettes at 085A2E80, the first bank and how many,
//   and whether another follows). A room loads its area's tile set (the table at 0810246C:
//   the 8x8 patterns into VRAM and the palettes), the area's 16x16 tiles (the table at
//   0810309C: four tile map entries each, one set for the ground and one for the layer
//   over it), and its own (the table at 08107988): the two layers' tiles, 16x16 numbers a
//   row as wide as the room, and sometimes patterns and palettes of its own. Numbers from
//   4000 up are the room's special tiles (a pot, a door), left out. Some rooms (the Minish
//   houses) have no tiles but a tile map of 256 colours, 32 entries a row.
//
//   The ground draws with the patterns from 06000000, the layer over it from 06004000. The
//   colours the room does not load (the first two banks and the last) are the game's now.
#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <vector>

#include "gba/gba.h"
#include "level_reader_games.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// Work RAM: the room being played, the colours before any fade, and where the game copies
// a room's layers, their tiles and the Minish houses' tile map.
constexpr uint32_t kRoomControls = 0x03000BF0, kPaletteBuffer = 0x020176A0;
constexpr uint32_t kTopMap = 0x0200B654, kTopTiles = 0x02012654, kBottomMap = 0x02025EB4, kBottomTiles = 0x0202CEB4,
                   kBottomMapping = 0x02019EE0;
// The cartridge's tables.
constexpr uint32_t kRoomHeaders = 0x0811E214, kTileSets = 0x0810246C, kRoomMaps = 0x08107988, kAreaTiles = 0x0810309C,
                   kMapData = 0x08324AE4, kPaletteGroups = 0x080FF850, kPalettes = 0x085A2E80;
constexpr int kAreas = 0x90, kMaxRooms = 64;

// The overworld's areas, all on one plane: the Minish Woods, Hyrule Town, Hyrule Field,
// Castor Wilds, the Wind Ruins, Mount Crenel, the castle's garden, the Royal Valley, Veil
// Falls, Lake Hylia and the top of Veil Falls. (The Cloud Tops' rooms lie over each other,
// and the town in festival is the town again: each is a place of its own.)
constexpr int kWorldAreas[] = {0x00, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x09, 0x0A, 0x0B, 0x1A};

const char* const kAreaNames[kAreas] = {
    "Bosque Minish", "Aldea Minish", "Ciudadela de Hyrule", "Campo de Hyrule", "Pantano de Castor", "Ruinas del Viento",
    "Monte Crenel", "Jardín del castillo", "Cumbre de las Nubes", "Valle Real", "Cascadas Velo", "Lago Hylia",
    "Cueva del bosque del lago", "Tallos gigantes", nullptr, "Galerías de Hyrule", "Mina de Melari", "Caminos Minish",
    "Caminos Minish del Crenel", "Galerías", "Galería del Crenel", "Ciudadela en fiestas", "Galería de las Cascadas Velo",
    "Galería del Pantano de Castor", "Afueras de la Fortaleza del Viento", "Galerías del Lago Hylia",
    "Cima de las Cascadas Velo", nullptr, nullptr, nullptr, nullptr, nullptr,
    // 0x20
    "Casas Minish", "Casas 1", "Casas 2", "Casas 3", "Árboles por dentro", "Dojos", "Cuevas del Crenel", "Grietas Minish",
    "Casas 4", "Grandes Hadas", "Cuevas del Pantano de Castor", "Darknut del Pantano de Castor", "Armos por dentro",
    "Agujeros Minish de la Ciudadela", "Vigas Minish", "Cueva Goron", "Torre de la Tribu del Viento",
    "Tejado de la Torre de la Tribu del Viento", "Cuevas", "Cuevas de las Cascadas Velo", "Tumbas del Valle Real",
    "Cuevas Minish", "Agujeros Minish del jardín", "Zona 37", "Escena de Ezlo", nullptr, nullptr, nullptr, nullptr, nullptr,
    nullptr, nullptr,
    // 0x40
    "Zona 40", "Subsuelo de la Ciudadela", "Fuentes del jardín", "Sótano del castillo", "Simulación de Simón", "Zona 45",
    nullptr, "Zona 47", "Santuario del Bosque", "Santuario del Bosque: jefe", "Santuario del Bosque: entrada", nullptr,
    nullptr, "Zona 4D", nullptr, nullptr,
    // 0x50
    "Cueva de las Llamas", "Cueva de las Llamas: jefe", nullptr, nullptr, nullptr, nullptr, nullptr, "Zona 57",
    "Fortaleza del Viento", "Fortaleza del Viento: cima", "Mazaal por dentro", nullptr, nullptr, nullptr, nullptr,
    "Zona 5F",
    // 0x60
    "Templo de las Gotas", nullptr, "Cuevas Minish de la Ciudadela", nullptr, nullptr, nullptr, nullptr, "Zona 67",
    "Cripta Real", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "Zona 6F",
    // 0x70
    "Palacio de los Vientos", "Palacio de los Vientos: jefe", nullptr, nullptr, nullptr, nullptr, nullptr, "Zona 77",
    "Santuario", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "Zona 7F",
    // 0x80
    "Castillo de Hyrule", "Entrada del Santuario", nullptr, nullptr, nullptr, nullptr, nullptr, "Zona 87",
    "Castillo Oscuro de Hyrule", "Afueras del Castillo Oscuro", "Brazos de Vaati", "Vaati 3", "Vaati 2",
    "Puente del Castillo Oscuro", nullptr, "Zona 8F",
};

uint16_t half(GameBoyAdvance& g, uint32_t at) {
    const uint32_t w = g.peek32(at & ~3u);
    return static_cast<uint16_t>((at & 2) ? w >> 16 : w & 0xFFFF);
}

uint8_t byte(GameBoyAdvance& g, uint32_t at) { return static_cast<uint8_t>(g.peek32(at & ~3u) >> ((at & 3) * 8)); }

bool isMinishCap(Console& c) {
    GameBoyAdvance* g = dynamic_cast<GameBoyAdvance*>(&c);
    if (!g || g->title().rfind("GBAZELDA MC", 0) != 0) return false;
    // The tables' addresses are the American cartridge's (its code, BZME).
    const std::vector<uint8_t>& rom = g->rom();
    return rom.size() >= 0x1000000 && std::equal(rom.begin() + 0xAC, rom.begin() + 0xB0, "BZME");
}

// The cartridge, by its addresses.
class McRom {
public:
    explicit McRom(const std::vector<uint8_t>& rom) : rom_(rom) {}
    bool valid(uint32_t at) const { return at >= 0x08000000 && at - 0x08000000 < rom_.size(); }
    uint8_t u8(uint32_t at) const { return valid(at) ? rom_[at - 0x08000000] : 0; }
    uint16_t u16(uint32_t at) const { return static_cast<uint16_t>(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(uint32_t at) const { return static_cast<uint32_t>(u16(at) | u16(at + 2) << 16); }
    // The BIOS's LZ77: 10, the size in 3 bytes, then a flag byte for eight pieces, each a
    // byte or (flag set) 3 to 18 bytes copied from 1 to 4096 back.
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

struct McRoomHeader {
    int area = 0, room = 0, x = 0, y = 0, width = 0, height = 0, tileSet = 0;
};

std::vector<McRoomHeader> mcRooms(const McRom& rom, int area) {
    std::vector<McRoomHeader> rooms;
    if (area < 0 || area >= kAreas) return rooms;
    uint32_t at = rom.u32(kRoomHeaders + static_cast<uint32_t>(area) * 4);
    if (!rom.valid(at)) return rooms;
    for (int i = 0; i < kMaxRooms && rom.u16(at) != 0xFFFF; ++i, at += 10) {
        McRoomHeader h;
        h.area = area, h.room = i;
        h.x = rom.u16(at), h.y = rom.u16(at + 2), h.width = rom.u16(at + 4), h.height = rom.u16(at + 6), h.tileSet = rom.u16(at + 8);
        if (h.tileSet != 0xFFFF && h.width >= 16 && h.height >= 16 && h.width <= 1024 && h.height <= 1024) rooms.push_back(h);
    }
    return rooms;
}

bool inWorld(int area, int room) {
    // Two rooms of the overworld's areas lie apart from it.
    if ((area == 0x02 && room == 1) || (area == 0x09 && room == 1)) return false;
    return std::find(std::begin(kWorldAreas), std::end(kWorldAreas), area) != std::end(kWorldAreas);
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
    return r.area < kAreas && r.width >= 16 && r.height >= 16 && r.width <= 1024 && r.height <= 1024;
}

// The place the room being played belongs to: its name, and its rooms, the one being played
// first (where rooms lie over each other, the first one stays).
struct McPlace {
    std::string name;
    std::vector<McRoomHeader> rooms;
    int left = 0, top = 0, width = 0, height = 0;
};

bool overlaps(const McRoomHeader& a, const McRoomHeader& b) {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

bool mcPlace(GameBoyAdvance& g, McPlace& place) {
    McRoom r;
    if (!mcRoom(g, r)) return false;
    const McRom rom(g.rom());
    const bool world = inWorld(r.area, r.room);
    std::vector<McRoomHeader> all;
    if (world) {
        for (int area : kWorldAreas)
            for (const McRoomHeader& h : mcRooms(rom, area))
                if (inWorld(h.area, h.room)) all.push_back(h);
        place.name = "Hyrule";
    } else {
        for (const McRoomHeader& h : mcRooms(rom, r.area))
            if (!inWorld(h.area, h.room)) all.push_back(h);
        const char* name = kAreaNames[r.area];
        place.name = name ? name : "Zona " + std::to_string(r.area);
    }
    place.rooms.clear();
    for (const McRoomHeader& h : all)
        if (h.area == r.area && h.room == r.room) place.rooms.push_back(h);
    if (place.rooms.empty()) return false;
    for (const McRoomHeader& h : all) {
        const bool clash = std::any_of(place.rooms.begin(), place.rooms.end(), [&](const McRoomHeader& p) { return overlaps(p, h); });
        if (!clash) place.rooms.push_back(h);
    }
    int right = 0, bottom = 0;
    place.left = place.top = 1 << 30;
    for (const McRoomHeader& h : place.rooms) {
        place.left = std::min(place.left, h.x), place.top = std::min(place.top, h.y);
        right = std::max(right, h.x + h.width), bottom = std::max(bottom, h.y + h.height);
    }
    place.width = right - place.left, place.height = bottom - place.top;
    return place.width > 0 && place.height > 0 && static_cast<int64_t>(place.width) * place.height <= 32 << 20;
}

std::string mcName(Console& c) {
    McPlace place;
    return mcPlace(static_cast<GameBoyAdvance&>(c), place) ? place.name : std::string();
}

// What a room loads: the patterns, the colours, and its tiles and layers in work RAM.
class McLoader {
public:
    McLoader(const McRom& rom, const std::array<uint16_t, 256>& colours) : rom_(rom), colours_(colours) {}

    struct Loaded {
        std::vector<uint8_t> vram = std::vector<uint8_t>(0x10000, 0);
        std::array<uint16_t, 256> palette{};
        std::map<uint32_t, const std::vector<uint8_t>*> ram;
        const std::vector<uint8_t>* at(uint32_t address) const {
            const auto it = ram.find(address);
            return it == ram.end() ? nullptr : it->second;
        }
    };

    Loaded room(const McRoomHeader& h) {
        Loaded out;
        out.palette = colours_;
        const uint32_t area = static_cast<uint32_t>(h.area);
        load(rom_.u32(rom_.u32(kTileSets + area * 4) + static_cast<uint32_t>(h.tileSet) * 4), out);
        load(rom_.u32(kAreaTiles + area * 4), out);
        load(rom_.u32(rom_.u32(kRoomMaps + area * 4) + static_cast<uint32_t>(h.room) * 4), out);
        return out;
    }

private:
    void load(uint32_t at, Loaded& out) {
        if (!rom_.valid(at)) return;
        for (int guard = 0; guard < 16; ++guard, at += 12) {
            const uint32_t src = rom_.u32(at), dest = rom_.u32(at + 4), size = rom_.u32(at + 8);
            if (dest == 0) {
                palettes(src & 0xFFFF, out);
            } else {
                const std::vector<uint8_t>& data = chunk(src & 0x7FFFFFFF, size);
                if (dest >> 24 == 6) {
                    const size_t to = dest - 0x06000000;
                    if (to < out.vram.size()) std::copy_n(data.begin(), std::min(data.size(), out.vram.size() - to), out.vram.begin() + static_cast<long>(to));
                } else {
                    out.ram[dest] = &data;
                }
            }
            if (!(src & 0x80000000)) break;
        }
    }
    void palettes(uint32_t group, Loaded& out) {
        uint32_t p = rom_.u32(kPaletteGroups + group * 4);
        for (int guard = 0; guard < 16 && rom_.valid(p); ++guard, p += 4) {
            const uint32_t id = rom_.u16(p), bank = rom_.u8(p + 2), flags = rom_.u8(p + 3);
            const uint32_t count = (flags & 15) ? flags & 15 : 16;
            for (uint32_t i = 0; i < count * 16 && bank * 16 + i < 256; ++i) out.palette[bank * 16 + i] = rom_.u16(kPalettes + id * 32 + i * 2);
            if (!(flags & 0x80)) break;
        }
    }
    const std::vector<uint8_t>& chunk(uint32_t offset, uint32_t size) {
        auto it = chunks_.find(offset);
        if (it != chunks_.end()) return it->second;
        std::vector<uint8_t> data;
        if (size & 0x80000000) {
            data = rom_.lz77(kMapData + offset);
        } else {
            for (uint32_t i = 0; i < std::min<uint32_t>(size, 0x10000); ++i) data.push_back(rom_.u8(kMapData + offset + i));
        }
        return chunks_.emplace(offset, std::move(data)).first->second;
    }

    const McRom& rom_;
    std::array<uint16_t, 256> colours_;
    std::map<uint32_t, std::vector<uint8_t>> chunks_;
};

uint32_t argb(uint16_t c) {
    auto ch = [](int v) { return static_cast<uint32_t>(v << 3 | v >> 2); };
    return 0xFF000000u | ch(c & 31) << 16 | ch(c >> 5 & 31) << 8 | ch(c >> 10 & 31);
}

// Where a room goes in the picture of its place.
struct McCanvas {
    std::vector<uint32_t>& pixels;
    int width, height;
    int x0, y0, roomWidth, roomHeight;  // the room's corner, and its size
    void put(int x, int y, uint32_t colour) {
        if (x < 0 || y < 0 || x >= roomWidth || y >= roomHeight) return;
        x += x0, y += y0;
        if (x < width && y < height) pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = colour;
    }
};

uint16_t entryAt(const std::vector<uint8_t>& data, size_t index) {
    return index * 2 + 1 < data.size() ? static_cast<uint16_t>(data[index * 2] | data[index * 2 + 1] << 8) : 0;
}

// A tile map entry (tile in bits 0-9, flips 10 and 11, palette 12-15), 16 or 256 colours.
void drawTile(const McLoader::Loaded& art, uint32_t charBase, uint16_t entry, bool wide, McCanvas& canvas, int x, int y) {
    const uint32_t at = charBase + (entry & 0x3FFu) * (wide ? 64 : 32);
    const bool fx = entry & 0x400, fy = entry & 0x800;
    const int bank = entry >> 12;
    for (int ty = 0; ty < 8; ++ty)
        for (int tx = 0; tx < 8; ++tx) {
            const int sx = fx ? 7 - tx : tx, sy = fy ? 7 - ty : ty;
            int v;
            if (wide) {
                const uint32_t b = at + static_cast<uint32_t>(sy * 8 + sx);
                if (b >= art.vram.size()) return;
                v = art.vram[b];
            } else {
                const uint32_t b = at + static_cast<uint32_t>(sy * 4 + sx / 2);
                if (b >= art.vram.size()) return;
                v = (sx & 1) ? art.vram[b] >> 4 : art.vram[b] & 15;
                if (v) v += bank * 16;
            }
            if (v) canvas.put(x + tx, y + ty, argb(art.palette[static_cast<size_t>(v)]));
        }
}

void drawRoom(const McLoader::Loaded& art, const McRoomHeader& h, McCanvas& canvas) {
    const std::vector<uint8_t>* bottom = art.at(kBottomMap);
    if (bottom && entryAt(*bottom, 0) == 0xFFFF) {
        // No tiles: a tile map of 256 colours, as the screen has it.
        if (const std::vector<uint8_t>* map = art.at(kBottomMapping))
            for (int ty = 0; ty < std::min(h.height / 8, 32); ++ty)
                for (int tx = 0; tx < std::min(h.width / 8, 32); ++tx)
                    drawTile(art, 0, entryAt(*map, static_cast<size_t>(ty * 32 + tx)), true, canvas, tx * 8, ty * 8);
        return;
    }
    const int columns = h.width / 16, rows = h.height / 16;
    const struct {
        uint32_t map, tiles, chars;
    } layers[] = {{kBottomMap, kBottomTiles, 0}, {kTopMap, kTopTiles, 0x4000}};
    for (const auto& l : layers) {
        const std::vector<uint8_t>* map = art.at(l.map);
        const std::vector<uint8_t>* tiles = art.at(l.tiles);
        if (!map || !tiles) continue;
        for (int my = 0; my < rows; ++my)
            for (int mx = 0; mx < columns; ++mx) {
                const uint16_t number = entryAt(*map, static_cast<size_t>(my * columns + mx));
                if (number >= 0x4000) continue;
                for (int t = 0; t < 4; ++t)
                    drawTile(art, l.chars, entryAt(*tiles, static_cast<size_t>(number) * 4 + static_cast<size_t>(t)), false, canvas,
                             mx * 16 + (t & 1) * 8, my * 16 + (t >> 1) * 8);
            }
    }
}

bool readMinishCap(Console& c, std::vector<LevelMap::Scene>& scenes) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    McPlace place;
    if (!mcPlace(g, place)) return false;
    std::array<uint16_t, 256> colours{};
    for (uint32_t i = 0; i < 256; ++i) colours[i] = half(g, kPaletteBuffer + i * 2);
    const McRom rom(g.rom());
    McLoader loader(rom, colours);
    std::vector<uint32_t> pixels(static_cast<size_t>(place.width) * static_cast<size_t>(place.height), 0);
    for (const McRoomHeader& h : place.rooms) {
        const McLoader::Loaded art = loader.room(h);
        McCanvas canvas{pixels, place.width, place.height, h.x - place.left, h.y - place.top, h.width, h.height};
        drawRoom(art, h, canvas);
    }
    scenes.push_back(gameScene(std::move(pixels), place.width, place.height, argb(colours[0]), place.name));
    return true;
}

bool minishCapCamera(Console& c, LevelCamera& camera) {
    GameBoyAdvance& g = static_cast<GameBoyAdvance&>(c);
    McRoom r;
    McPlace place;
    if (!mcRoom(g, r) || !mcPlace(g, place)) return false;
    camera.level = place.name;
    camera.x = r.scrollX - place.left;
    camera.y = r.scrollY - place.top;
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
