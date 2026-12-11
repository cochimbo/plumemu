#include "level_reader.h"

#include <array>
#include <cstring>
#include <iterator>

#include "megadrive.h"

namespace plumsg {

namespace {

using plum::LevelMap;

// What a level is drawn from: the VDP's tiles and palette at this moment.
struct Art {
    const std::array<uint8_t, 0x10000>& vram;
    std::array<uint32_t, 64> colors;
    // Interlace mode 2 (Sonic 2's two-player mode): tiles are 8x16, and a 16x16 block is
    // its top two names.
    bool tall = false;

    explicit Art(MegaDrive& md) : vram(md.vdp().vram()), tall((md.vdp().reg(12) & 6) == 6) {
        const std::array<uint16_t, 64>& cram = md.vdp().cram();
        for (size_t i = 0; i < 64; ++i) {
            // As the VDP shows them (VdpMd::cacheColors): 3 bits a channel, levels 0..14 of 15.
            const uint16_t c = cram[i];
            auto to8 = [](int level) { return static_cast<uint32_t>(level * 2 * 255 / 14); };
            colors[i] = 0xFF000000u | to8((c >> 1) & 7) << 16 | to8((c >> 5) & 7) << 8 | to8((c >> 9) & 7);
        }
    }

    // One 8x8 tile as the VDP's name table names it (tile number, flips, palette line), at
    // (x, y) of `out`, flipped once more if asked. Index 0 is left as it was (transparent).
    void tile(uint16_t name, bool flipX, bool flipY, std::vector<uint32_t>& out, int width, int x, int y) const {
        const int rows = tall ? 16 : 8;
        const uint32_t pattern = static_cast<uint32_t>(name & 0x7FF) << (tall ? 6 : 5);
        const bool fx = ((name & 0x0800) != 0) != flipX, fy = ((name & 0x1000) != 0) != flipY;
        const int line = (name >> 13) & 3;
        for (int ty = 0; ty < rows; ++ty)
            for (int tx = 0; tx < 8; ++tx) {
                const int sx = fx ? 7 - tx : tx, sy = fy ? rows - 1 - ty : ty;
                const uint8_t byte = vram[(pattern + static_cast<uint32_t>(sy * 4 + sx / 2)) & 0xFFFF];
                const int index = (sx & 1) ? (byte & 15) : (byte >> 4);
                if (index) out[static_cast<size_t>(y + ty) * width + x + tx] = colors[static_cast<size_t>(line * 16 + index)];
            }
    }

    // A 16x16 block: four tile names (top left, top right, bottom left, bottom right), all
    // of it flipped as the chunk says.
    void block(const uint8_t* names, bool flipX, bool flipY, std::vector<uint32_t>& out, int width, int x, int y) const {
        for (int i = 0; i < (tall ? 2 : 4); ++i) {
            const uint16_t name = static_cast<uint16_t>(names[i * 2] << 8 | names[i * 2 + 1]);
            int cx = i & 1, cy = i >> 1;
            if (flipX) cx ^= 1;
            if (flipY) cy ^= 1;
            tile(name, flipX, flipY, out, width, x + cx * 8, y + cy * 8);
        }
    }
};

// The serial number in the cartridge's header (0x180, "GM 00001009-00"); with `at`, the
// header of a cartridge locked on to Sonic & Knuckles (its ROM follows S&K's 2 MB).
std::string serial(const MegaDrive& md, size_t at = 0) {
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    if (rom.size() < at + 0x200) return {};
    return std::string(reinterpret_cast<const char*>(&rom[at + 0x180]), 14);
}
constexpr size_t kLockedOn = 0x200000;

bool isSonic1(const MegaDrive& md) {
    return !md.isMasterSystem() && !md.is32x() && serial(md).find("00001009") != std::string::npos;
}
// Sonic 2, and Knuckles in Sonic 2 (Sonic & Knuckles with Sonic 2 locked on: Sonic 2's
// code and memory, with Sonic & Knuckles' header).
bool isSonic2(const MegaDrive& md) {
    if (md.isMasterSystem() || md.is32x()) return false;
    const std::string s = serial(md);
    return s.find("00001051") != std::string::npos ||
           (s.find("MK-1563") != std::string::npos && serial(md, kLockedOn).find("00001051") != std::string::npos);
}
// Sonic 3, Sonic & Knuckles, and the two locked on (Sonic & Knuckles' header); not with
// Sonic 2 locked on (that is Sonic 2) nor Sonic 1 (Blue Sphere, no levels).
bool isSonic3(const MegaDrive& md) {
    if (md.isMasterSystem() || md.is32x()) return false;
    const std::string s = serial(md);
    if (s.find("MK-1079") != std::string::npos) return true;
    if (s.find("MK-1563") == std::string::npos) return false;
    const std::string locked = serial(md, kLockedOn);
    return locked.find("00001051") == std::string::npos && locked.find("00001009") == std::string::npos;
}

// In a level: game mode 0x0C, or 0x08 for the demos the title screen plays (bit 7 is set
// while it is still loading). The same in the three games.
bool inLevel(const std::array<uint8_t, 0x10000>& ram) { return ram[0xF600] == 0x0C || ram[0xF600] == 0x08; }

// A layout of 128x128 chunks (8x8 blocks of 16x16 each, a word per block: its number in the
// low 10 bits, bit 10 flips it across, bit 11 upside down), as Sonic 2 and 3 have them: the
// chunks at 0xFF0000 and the blocks at 0xFF9000. `chunkAt` gives a place's chunk.
template <class ChunkAt>
LevelMap::Scene drawChunks128(const Art& art, const std::array<uint8_t, 0x10000>& ram, int rows, int columns, size_t blockTable,
                              uint32_t backdrop, ChunkAt chunkAt) {
    constexpr int kChunk = 128;
    const int width = columns * kChunk, height = rows * kChunk;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) {
            const int chunk = chunkAt(r, c);
            if (!chunk) continue;
            const uint8_t* entries = &ram[static_cast<size_t>(chunk) * 0x80];
            for (int by = 0; by < 8; ++by)
                for (int bx = 0; bx < 8; ++bx) {
                    const uint16_t e = static_cast<uint16_t>(entries[(by * 8 + bx) * 2] << 8 | entries[(by * 8 + bx) * 2 + 1]);
                    const size_t block = e & 0x3FF;
                    if (block * 8 + 8 > blockTable) continue;
                    art.block(&ram[0x9000 + block * 8], (e & 0x0400) != 0, (e & 0x0800) != 0, pixels, width, c * kChunk + bx * 16,
                              r * kChunk + by * 16);
                }
        }
    return LevelMap::sceneOf(std::move(pixels), width, height, backdrop);
}

// ---- Sonic the Hedgehog.

constexpr const char* kSonic1Zones[] = {"Green Hill Zone", "Labyrinth Zone", "Marble Zone",
                                        "Star Light Zone", "Spring Yard Zone", "Scrap Brain Zone"};

bool readSonic1(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    const std::array<uint8_t, 0x10000>& ram = md.workRam();
    // In a level (game mode 0x0C, or 0x08 for the demos the title screen plays; with bit 7
    // while it is still loading), of a zone with a layout.
    const int zone = ram[0xFE10], act = ram[0xFE11], mode = ram[0xF600];
    if ((mode != 0x0C && mode != 0x08) || zone > 5 || act > 3) return false;
    const Art art(md);
    constexpr int kRows = 8, kColumns = 64, kChunk = 256;
    for (int plane = 0; plane < 2; ++plane) {
        // The layout: per row, the foreground's 64 chunks and then the background's.
        auto chunkAt = [&](int row, int column) { return ram[0xA400 + row * 0x80 + plane * 0x40 + column]; };
        int rows = 0, columns = 0;
        for (int r = 0; r < kRows; ++r)
            for (int c = 0; c < kColumns; ++c)
                if (chunkAt(r, c) & 0x7F) rows = std::max(rows, r + 1), columns = std::max(columns, c + 1);
        if (rows == 0) continue;
        const int width = columns * kChunk, height = rows * kChunk;
        std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                // Chunk numbers start at 1 (0 is empty); bit 7 marks a loop's, drawn as its
                // own number shows it.
                const int chunk = chunkAt(r, c) & 0x7F;
                if (!chunk) continue;
                const uint8_t* entries = &ram[static_cast<size_t>(chunk - 1) * 0x200];
                for (int by = 0; by < 16; ++by)
                    for (int bx = 0; bx < 16; ++bx) {
                        const uint16_t e = static_cast<uint16_t>(entries[(by * 16 + bx) * 2] << 8 | entries[(by * 16 + bx) * 2 + 1]);
                        const int block = e & 0x3FF;
                        if (block * 8 + 8 > 0x1C00) continue;  // past the 16x16 blocks (the scroll table follows)
                        art.block(&ram[0xB000 + static_cast<size_t>(block) * 8], (e & 0x0800) != 0, (e & 0x1000) != 0, pixels,
                                  width, c * kChunk + bx * 16, r * kChunk + by * 16);
                    }
            }
        LevelMap::Scene s = LevelMap::sceneOf(std::move(pixels), width, height, art.colors[static_cast<size_t>(md.vdp().reg(7) & 63)]);
        s.name = levelName(md);
        s.fromGame = true;
        s.background = plane == 1;
        scenes.push_back(std::move(s));
    }
    return !scenes.empty();
}

// ---- Sonic the Hedgehog 2: the layout at 0xFF8000, 16 rows of 128 chunks, each row the
// foreground's and then the background's; the zone at 0xFFFE10 (its own numbers).

const char* sonic2Zone(int zone) {
    switch (zone) {
        case 0x00: return "Emerald Hill Zone";
        case 0x04: case 0x05: return "Metropolis Zone";
        case 0x06: return "Wing Fortress Zone";
        case 0x07: return "Hill Top Zone";
        case 0x08: return "Hidden Palace Zone";
        case 0x0A: return "Oil Ocean Zone";
        case 0x0B: return "Mystic Cave Zone";
        case 0x0C: return "Casino Night Zone";
        case 0x0D: return "Chemical Plant Zone";
        case 0x0E: return "Death Egg Zone";
        case 0x0F: return "Aquatic Ruin Zone";
        case 0x10: return "Sky Chase Zone";
        default: return nullptr;
    }
}

bool readSonic2(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    const std::array<uint8_t, 0x10000>& ram = md.workRam();
    const int zone = ram[0xFE10], act = ram[0xFE11];
    const char* name = sonic2Zone(zone);
    if (!inLevel(ram) || !name || act > 2) return false;
    const Art art(md);
    for (int plane = 0; plane < 2; ++plane) {
        auto chunkAt = [&](int row, int column) { return ram[0x8000 + row * 0x100 + plane * 0x80 + column]; };
        int rows = 0, columns = 0;
        for (int r = 0; r < 16; ++r)
            for (int c = 0; c < 128; ++c)
                if (chunkAt(r, c)) rows = std::max(rows, r + 1), columns = std::max(columns, c + 1);
        if (rows == 0) continue;
        LevelMap::Scene s = drawChunks128(art, ram, rows, columns, 0x1800, art.colors[static_cast<size_t>(md.vdp().reg(7) & 63)], chunkAt);
        // Metropolis's third act is a zone of its own number.
        s.name = levelName(md);
        s.fromGame = true;
        s.background = plane == 1;
        scenes.push_back(std::move(s));
    }
    return !scenes.empty();
}

// ---- Sonic 3 and Sonic & Knuckles: at 0xFF8000 the layout's header (the foreground's
// and the background's width in chunks, then their heights), then a word per row of each,
// in turn, pointing to the row's chunks (0x8xxx: in work RAM).

constexpr const char* kSonic3Zones[] = {"Angel Island Zone", "Hydrocity Zone",   "Marble Garden Zone", "Carnival Night Zone",
                                        "Flying Battery Zone", "IceCap Zone",    "Launch Base Zone",   "Mushroom Hill Zone",
                                        "Sandopolis Zone",   "Lava Reef Zone",   "Sky Sanctuary Zone", "Death Egg Zone",
                                        "The Doomsday Zone"};

bool readSonic3(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    const std::array<uint8_t, 0x10000>& ram = md.workRam();
    const int zone = ram[0xFE10], act = ram[0xFE11];
    if (!inLevel(ram) || zone >= static_cast<int>(std::size(kSonic3Zones)) || act > 1) return false;
    auto word = [&](size_t a) { return static_cast<int>(ram[a & 0xFFFF] << 8 | ram[(a + 1) & 0xFFFF]); };
    const Art art(md);
    for (int plane = 0; plane < 2; ++plane) {
        const int columns = word(0x8000 + plane * 2), rows = word(0x8004 + plane * 2);
        if (columns <= 0 || rows <= 0 || columns > 0x100 || rows > 0x40) continue;
        auto chunkAt = [&](int row, int column) {
            const int at = word(0x8008 + static_cast<size_t>(row) * 4 + plane * 2);
            return (at & 0xF000) == 0x8000 ? ram[static_cast<size_t>(at + column) & 0xFFFF] : 0;
        };
        LevelMap::Scene s = drawChunks128(art, ram, rows, columns, 0x1800, art.colors[static_cast<size_t>(md.vdp().reg(7) & 63)], chunkAt);
        s.name = levelName(md);
        s.fromGame = true;
        s.background = plane == 1;
        scenes.push_back(std::move(s));
    }
    return !scenes.empty();
}


// ---- Sonic the Hedgehog for the Master System: the level's layout of 32x32 blocks at
// C000 (a byte each, FloorWidth blocks a row: 256, 128, 64, 32 or 16, 4 KB in all), each
// block 4x4 tiles (16 bytes of tile numbers, row by row) from the level's block mappings
// in the ROM (the level header's word at 19, from 0x10000). The level headers: a table of
// offsets at 0x15580, a header 37 bytes. The level's number at D23E, its width and height
// in blocks at D238 and D23A, the camera at D25A and D25D.

constexpr size_t kSmsSonicHeaders = 0x15580;
constexpr int kSmsSonicLevels = 36;

bool isSonicSms(const MegaDrive& md) {
    if (!md.isMasterSystem() || md.isGameGear()) return false;
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    static const uint8_t table[] = {0x4A, 0x00, 0x6F, 0x00, 0x94, 0x00, 0xDE, 0x00, 0x03, 0x01};
    return rom.size() == 0x40000 && std::memcmp(&rom[kSmsSonicHeaders], table, sizeof table) == 0;
}

struct SmsSonicLevel {
    int number = -1, width = 0, height = 0;  // in blocks
    size_t blocks = 0;                       // the block mappings in the ROM
};

// The level being played, if any: its header's width and height are what the game has.
SmsSonicLevel smsSonicLevel(const MegaDrive& md) {
    SmsSonicLevel level;
    const MasterSystem& sms = *md.masterSystem();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    const int number = sms.read(0xD23E);
    if (number >= kSmsSonicLevels) return level;
    const size_t offset = rom[kSmsSonicHeaders + number * 2] | rom[kSmsSonicHeaders + number * 2 + 1] << 8;
    if (!offset) return level;
    const uint8_t* h = &rom[kSmsSonicHeaders + offset];
    const int width = h[1] | h[2] << 8, height = h[3] | h[4] << 8;
    if (width * height != 0x1000 || sms.read(0xD238) != (width & 0xFF) || sms.read(0xD239) != (width >> 8) ||
        sms.read(0xD23A) != (height & 0xFF))
        return level;
    level.number = number;
    level.width = width;
    level.height = height;
    level.blocks = 0x10000 + static_cast<size_t>(h[19] | h[20] << 8);
    return level;
}

std::string smsSonicName(int number) {
    static const char* const zones[] = {"Green Hill Zone", "Bridge Zone", "Jungle Zone", "Labyrinth Zone", "Scrap Brain Zone", "Sky Base Zone"};
    if (number < 18) return std::string(zones[number / 3]) + " " + std::to_string(number % 3 + 1);
    if (number == 18) return "Green Hill Zone (final)";
    if (number >= 20 && number <= 25) return "Scrap Brain Zone 2";
    if (number == 26 || number == 27) return "Sky Base Zone 3";
    if (number >= 28 && number < kSmsSonicLevels) return "Fase especial " + std::to_string(number - 27);
    return {};
}

bool readSonicSms(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    const SmsSonicLevel level = smsSonicLevel(md);
    if (level.number < 0) return false;
    const MasterSystem& sms = *md.masterSystem();
    const VdpSms& vdp = sms.vdp();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    std::array<uint32_t, 16> colors{};
    for (size_t i = 0; i < 16; ++i) {
        // 2 bits a channel (VdpSms::cacheColors).
        const uint8_t c = vdp.cram()[i];
        colors[i] = 0xFF000000u | (c & 3) * 85u << 16 | (c >> 2 & 3) * 85u << 8 | (c >> 4 & 3) * 85u;
    }
    const int width = level.width * 32, height = level.height * 32;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int by = 0; by < level.height; ++by)
        for (int bx = 0; bx < level.width; ++bx) {
            const size_t block = level.blocks + static_cast<size_t>(sms.read(static_cast<uint16_t>(0xC000 + by * level.width + bx))) * 16;
            if (block + 16 > rom.size()) continue;
            for (int t = 0; t < 16; ++t) {
                const uint8_t* pattern = &vdp.vram()[static_cast<size_t>(rom[block + t]) * 32];
                const int x0 = bx * 32 + (t & 3) * 8, y0 = by * 32 + (t >> 2) * 8;
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const int bit = 7 - x;
                        const int index = (pattern[y * 4] >> bit & 1) | (pattern[y * 4 + 1] >> bit & 1) << 1 |
                                          (pattern[y * 4 + 2] >> bit & 1) << 2 | (pattern[y * 4 + 3] >> bit & 1) << 3;
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = colors[static_cast<size_t>(index)];
                    }
            }
        }
    LevelMap::Scene s = LevelMap::sceneOf(std::move(pixels), width, height, colors[0]);
    s.name = smsSonicName(level.number);
    s.fromGame = true;
    scenes.push_back(std::move(s));
    return true;
}


// ---- Sonic the Hedgehog 2 and Sonic Chaos (Master System) and Sonic Triple Trouble (Game
// Gear), which keep their levels alike: the layout of 32x32 blocks at C000 (a byte each, the
// level's width a row, 4 KB in all), each block 4x4 tiles of nametable words (bits 0-8 the
// tile, 9 flipped across, 10 upside down, 11 the second palette), its address in a table
// of words; the table and the layout's packed bytes are in banks mapped at 8000. The level's
// header (per zone a word to three acts' headers, a word each) starts with those banks and
// addresses as the game keeps them in its memory: the table's bank, the layout's bank, the
// table's address, the layout's (and then the header's width in blocks).

struct AspectSonic {
    const char* title;
    uint8_t product[3];            // the cartridge's header, at 7FFC
    size_t zones;                  // the table of zones
    int zoneCount;
    uint16_t level;                // where the banks and addresses are in its memory
    uint16_t cameraX, cameraY;
    const char* const* names;
    int names_;
};

const char* const kSms2Zones[] = {"Under Ground Zone", "Sky High Zone", "Aqua Lake Zone", "Green Hills Zone", "Gimmick Mt. Zone", "Scrambled Egg Zone", "Crystal Egg Zone"};
const char* const kChaosZones[] = {"Turquoise Hill Zone", "Gigalopolis Zone", "Sleeping Egg Zone", "Mecha Green Hill Zone", "Aqua Planet Zone", "Electric Egg Zone"};
const char* const kTripleZones[] = {"Great Turquoise Zone", "Sunset Park Zone", "Meta Junglira Zone", "Robotnik Winter Zone", "Tidal Plant Zone", "Atomic Destroyer Zone"};

const AspectSonic kAspectSonics[] = {
    {"Sonic the Hedgehog 2 (Master System)", {0x15, 0x90, 0x00}, 0x55E5, 10, 0xD162, 0xD284, 0xD286, kSms2Zones, 7},
    {"Sonic Chaos", {0x21, 0x90, 0x00}, 0x5082, 14, 0xD162, 0xD284, 0xD286, kChaosZones, 6},
    {"Sonic Triple Trouble", {0x30, 0x25, 0x00}, 0x434F, 10, 0xD188, 0xD3A6, 0xD3B4, kTripleZones, 6},
};

const AspectSonic* aspectSonic(const MegaDrive& md) {
    if (!md.isMasterSystem()) return nullptr;
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    if (rom.size() < 0x80000) return nullptr;
    for (const AspectSonic& g : kAspectSonics)
        if (std::memcmp(&rom[0x7FFC], g.product, 3) == 0 && (g.level == 0xD188) == md.isGameGear()) return &g;
    return nullptr;
}

struct AspectLevel {
    std::string name;
    int width = 0, height = 0;   // in blocks
    size_t table = 0;            // the blocks' addresses in the ROM
    int tableBank = 0;
};

// The level being played: the act whose header has the banks and addresses the game has now.
AspectLevel aspectLevel(const MegaDrive& md, const AspectSonic& g) {
    AspectLevel level;
    const MasterSystem& sms = *md.masterSystem();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    uint8_t now[6];
    for (int i = 0; i < 6; ++i) now[i] = sms.read(static_cast<uint16_t>(g.level + i));
    // In the header: the table's bank, its address, the layout's bank, its address.
    const uint8_t want[6] = {now[0], now[2], now[3], now[1], now[4], now[5]};
    auto word = [&](size_t at) { return static_cast<size_t>(rom[at] | rom[at + 1] << 8); };
    for (int z = 0; z < g.zoneCount && level.name.empty(); ++z)
        for (int a = 0; a < 3; ++a) {
            const size_t header = word(word(g.zones + static_cast<size_t>(z) * 2) + static_cast<size_t>(a) * 2);
            if (header + 8 > rom.size() || std::memcmp(&rom[header], want, 6) != 0) continue;
            level.width = static_cast<int>(word(header + 6));
            if (level.width <= 0 || level.width > 0x1000) return {};
            level.height = 0x1000 / level.width;
            level.tableBank = now[0];
            level.table = static_cast<size_t>(now[0]) * 0x4000 + (static_cast<size_t>(now[2] | now[3] << 8) & 0x3FFF);
            level.name = z < g.names_ ? std::string(g.names[z]) + " " + std::to_string(a + 1) : "Fase especial " + std::to_string(z - g.names_ + 1);
            break;
        }
    return level;
}

bool readAspectSonic(MegaDrive& md, const AspectSonic& g, std::vector<LevelMap::Scene>& scenes) {
    const AspectLevel level = aspectLevel(md, g);
    if (level.name.empty()) return false;
    const MasterSystem& sms = *md.masterSystem();
    const VdpSms& vdp = sms.vdp();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    const size_t bank = static_cast<size_t>(level.tableBank) * 0x4000;
    const int width = level.width * 32, height = level.height * 32;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int by = 0; by < level.height; ++by)
        for (int bx = 0; bx < level.width; ++bx) {
            const size_t entry = level.table + static_cast<size_t>(sms.read(static_cast<uint16_t>(0xC000 + by * level.width + bx))) * 2;
            if (entry + 2 > rom.size()) continue;
            const size_t block = bank + ((rom[entry] | rom[entry + 1] << 8) & 0x3FFF);
            if (block + 32 > rom.size()) continue;
            for (int t = 0; t < 16; ++t) {
                const int w = rom[block + static_cast<size_t>(t) * 2] | rom[block + static_cast<size_t>(t) * 2 + 1] << 8;
                const uint8_t* pattern = &vdp.vram()[static_cast<size_t>(w & 0x1FF) * 32];
                const int palette = (w >> 11 & 1) * 16;
                const int x0 = bx * 32 + (t & 3) * 8, y0 = by * 32 + (t >> 2) * 8;
                for (int y = 0; y < 8; ++y) {
                    const int row = (w & 0x400) ? 7 - y : y;
                    for (int x = 0; x < 8; ++x) {
                        const int bit = (w & 0x200) ? x : 7 - x;
                        const int index = (pattern[row * 4] >> bit & 1) | (pattern[row * 4 + 1] >> bit & 1) << 1 |
                                          (pattern[row * 4 + 2] >> bit & 1) << 2 | (pattern[row * 4 + 3] >> bit & 1) << 3;
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = vdp.color(palette + index);
                    }
                }
            }
        }
    LevelMap::Scene s = LevelMap::sceneOf(std::move(pixels), width, height, vdp.color(16));
    s.name = level.name;
    s.fromGame = true;
    scenes.push_back(std::move(s));
    return true;
}

// ---- Wonder Boy III: The Dragon's Trap (Master System). Each room is up to six screens
// side by side, each 16x11 blocks of 16x16 pixels. The room's record (bank 4, from 10000, 18
// bytes each: six bytes of addresses, two more, a word to its objects, its screens' numbers,
// FF after the last, and two more bytes) is copied to CF5E when Wonder Boy walks in; the game
// unpacks its screens into the block map at CB00 (0x60 blocks a row, 11 rows). A block is 2x2
// nametable words, the left column then the right, in the table at 18000 (bank 6, at 8000)
// that every room shares; the room loads its own patterns and colours into the VDP. The
// camera's left edge, in pixels, is at D00F.

constexpr size_t kWb3Rooms = 0x10000, kWb3RoomSize = 18, kWb3Blocks = 0x18000;
constexpr uint16_t kWb3Record = 0xCF5E, kWb3Map = 0xCB00, kWb3CameraX = 0xD00F;
constexpr int kWb3MapStride = 0x60, kWb3Rows = 11;

bool isWonderBoy3(const MegaDrive& md) {
    if (!md.isMasterSystem() || md.isGameGear()) return false;
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    // Product 7026 in the header, and the first room's record where it should be.
    static const uint8_t first[6] = {0x9C, 0x8C, 0xB0, 0xA1, 0x91, 0xAD};
    return rom.size() == 0x40000 && rom[0x7FFC] == 0x26 && rom[0x7FFD] == 0x70 &&
           std::memcmp(&rom[kWb3Rooms], first, sizeof first) == 0;
}

struct Wb3Room {
    int number = -1;  // the record's, counted from 10000
    int screens = 0;
};

// The room being played: the record whose first six bytes are those at CF5E (they are
// different in each), as long as the records look like records.
Wb3Room wb3Room(const MegaDrive& md) {
    Wb3Room room;
    const MasterSystem& sms = *md.masterSystem();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    uint8_t now[6];
    for (int i = 0; i < 6; ++i) now[i] = sms.read(static_cast<uint16_t>(kWb3Record + i));
    for (size_t at = kWb3Rooms, n = 0; at + kWb3RoomSize <= 0x14000; at += kWb3RoomSize, ++n) {
        const uint8_t* r = &rom[at];
        if (r[1] < 0x80 || r[1] >= 0xC0 || r[3] < 0x80 || r[3] >= 0xC0 || r[5] < 0x80 || r[5] >= 0xC0) break;
        if (std::memcmp(r, now, 6) != 0) continue;
        while (room.screens < 6 && r[10 + room.screens] != 0xFF) ++room.screens;
        if (room.screens == 0) return {};
        room.number = static_cast<int>(n);
        return room;
    }
    return {};
}

std::string wb3Name(const Wb3Room& room) { return room.number < 0 ? std::string() : "Sala " + std::to_string(room.number + 1); }

bool readWonderBoy3(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    const Wb3Room room = wb3Room(md);
    if (room.number < 0) return false;
    const MasterSystem& sms = *md.masterSystem();
    const VdpSms& vdp = sms.vdp();
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    const int columns = room.screens * 16, width = columns * 16, height = kWb3Rows * 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int by = 0; by < kWb3Rows; ++by)
        for (int bx = 0; bx < columns; ++bx) {
            const size_t block = kWb3Blocks + static_cast<size_t>(sms.read(static_cast<uint16_t>(kWb3Map + by * kWb3MapStride + bx))) * 8;
            for (int t = 0; t < 4; ++t) {
                const int w = rom[block + static_cast<size_t>(t) * 2] | rom[block + static_cast<size_t>(t) * 2 + 1] << 8;
                const uint8_t* pattern = &vdp.vram()[static_cast<size_t>(w & 0x1FF) * 32];
                const int palette = (w >> 11 & 1) * 16;
                const int x0 = bx * 16 + (t >> 1) * 8, y0 = by * 16 + (t & 1) * 8;
                for (int y = 0; y < 8; ++y) {
                    const int row = (w & 0x400) ? 7 - y : y;
                    for (int x = 0; x < 8; ++x) {
                        const int bit = (w & 0x200) ? x : 7 - x;
                        const int index = (pattern[row * 4] >> bit & 1) | (pattern[row * 4 + 1] >> bit & 1) << 1 |
                                          (pattern[row * 4 + 2] >> bit & 1) << 2 | (pattern[row * 4 + 3] >> bit & 1) << 3;
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = vdp.color(palette + index);
                    }
                }
            }
        }
    LevelMap::Scene s = LevelMap::sceneOf(std::move(pixels), width, height, vdp.color(16));
    s.name = wb3Name(room);
    s.fromGame = true;
    scenes.push_back(std::move(s));
    return true;
}
}  // namespace

std::string levelReaderFor(const MegaDrive& md) {
    if (isSonic1(md)) return "Sonic the Hedgehog";
    if (isSonic2(md)) return "Sonic the Hedgehog 2";
    if (isSonic3(md)) return "Sonic 3 / Sonic & Knuckles";
    if (isSonicSms(md)) return "Sonic the Hedgehog (Master System)";
    if (const AspectSonic* g = aspectSonic(md)) return g->title;
    if (isWonderBoy3(md)) return "Wonder Boy III: The Dragon's Trap";
    return {};
}

std::string levelName(const MegaDrive& md) {
    if (isSonicSms(md)) {
        const SmsSonicLevel level = smsSonicLevel(md);
        return level.number < 0 ? std::string() : smsSonicName(level.number);
    }
    if (const AspectSonic* g = aspectSonic(md)) return aspectLevel(md, *g).name;
    if (isWonderBoy3(md)) return wb3Name(wb3Room(md));
    const std::array<uint8_t, 0x10000>& ram = md.workRam();
    const int zone = ram[0xFE10], act = ram[0xFE11];
    if (!inLevel(ram)) return {};
    if (isSonic1(md) && zone <= 5 && act <= 3) return std::string(kSonic1Zones[zone]) + " " + std::to_string(act + 1);
    if (isSonic2(md) && sonic2Zone(zone) && act <= 2)
        // Metropolis's third act is a zone of its own number.
        return std::string(sonic2Zone(zone)) + " " + std::to_string(zone == 0x05 ? 3 : act + 1);
    if (isSonic3(md) && zone < static_cast<int>(std::size(kSonic3Zones)) && act <= 1)
        return std::string(kSonic3Zones[zone]) + " " + std::to_string(act + 1);
    return {};
}

bool readCamera(MegaDrive& md, LevelCamera& camera) {
    camera.level = levelName(md);
    if (camera.level.empty()) return false;
    if (isSonicSms(md)) {
        const MasterSystem& sms = *md.masterSystem();
        camera.x = sms.read(0xD25A) | sms.read(0xD25B) << 8;
        camera.y = sms.read(0xD25D) | sms.read(0xD25E) << 8;
        camera.width = 256;
        camera.height = 192;
        return true;
    }
    if (const AspectSonic* g = aspectSonic(md)) {
        const MasterSystem& sms = *md.masterSystem();
        camera.x = sms.read(g->cameraX) | sms.read(static_cast<uint16_t>(g->cameraX + 1)) << 8;
        camera.y = sms.read(g->cameraY) | sms.read(static_cast<uint16_t>(g->cameraY + 1)) << 8;
        // What the game keeps is 33 and 17 pixels up and left of the screen's corner.
        camera.x += 33, camera.y += 17;
        camera.width = 256;
        camera.height = 192;
        if (md.isGameGear()) {
            // The Game Gear's screen: the middle 160x144 of the 256x192.
            camera.x += 48, camera.y += 24, camera.width = 160, camera.height = 144;
        }
        return true;
    }
    if (isWonderBoy3(md)) {
        const MasterSystem& sms = *md.masterSystem();
        camera.x = sms.read(kWb3CameraX) | sms.read(static_cast<uint16_t>(kWb3CameraX + 1)) << 8;
        // The playfield, under the bar at the top.
        camera.y = 0;
        camera.width = 256;
        camera.height = kWb3Rows * 16;
        return true;
    }
    const std::array<uint8_t, 0x10000>& ram = md.workRam();
    // The screen's top left corner in the level, in pixels (the high word of a long in 2 and 3).
    const size_t at = isSonic1(md) ? 0xF700 : isSonic2(md) ? 0xEE00 : 0xEE78;
    camera.x = ram[at] << 8 | ram[at + 1];
    camera.y = ram[at + 4] << 8 | ram[at + 5];
    camera.width = (md.vdp().reg(12) & 1) ? 320 : 256;
    camera.height = (md.vdp().reg(1) & 8) ? 240 : 224;
    return true;
}

bool readLevel(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    scenes.clear();
    if (isSonic1(md)) return readSonic1(md, scenes);
    if (isSonic2(md)) return readSonic2(md, scenes);
    if (isSonic3(md)) return readSonic3(md, scenes);
    if (isSonicSms(md)) return readSonicSms(md, scenes);
    if (const AspectSonic* g = aspectSonic(md)) return readAspectSonic(md, *g, scenes);
    if (isWonderBoy3(md)) return readWonderBoy3(md, scenes);
    return false;
}

}  // namespace plumsg
