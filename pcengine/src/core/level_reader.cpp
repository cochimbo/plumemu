// Level readers for PC Engine games (level_reader.h).
//
//   Neutopia II (the American card). The game keeps each map (0 the overworld, 1 the
//   houses and caves, 2 and 3 the labyrinths) as 16x16 screens of 16x12 blocks (16x16
//   pixels each). Its header (bank 40, 6 bytes a map) points to three tables: each
//   screen's entry in the list of packed screens, something per screen, and each screen's
//   part of the world. A part (its header: 9 bytes) says where its packing tree is (the
//   left children at +0, their "is a node" bits at +100, the right ones at +120 and +220;
//   the list of packed screens at +240, low bytes then high), where its blocks are (the
//   count, then six tables of that many: the four tiles' low bytes, then the top two's
//   and the bottom two's attributes, a nibble each), its tiles and its colours.
//
//   A screen is packed in groups of eight blocks: a byte says which of them are new (from
//   the left, a bit each), and each new one is read from the tree, MSB first; the others
//   repeat the one before (0 at the start of the group). The game unpacks it at 1D72
//   (its routine at 01:CF07).
//
//   The parts' tiles are loaded with the game's own routines (02:9C6C finds the screen's
//   part, 02:9D5D loads its tiles to the half of VRAM not in use, at 1000 or 2000, and
//   02:9D86 its colours to the palette buffer at 0A8A) with interrupts off, and then the
//   savestate taken before is put back. A block's tile is the half's (+100 or +200), its
//   palette its nibble plus the half's (+0 or +6), as 25AA has them.
//
//   Maps 1 to 3 fill the grid's unused screens with packed screen 0 of part 0 (an empty
//   room): those are left black.
#include "level_reader.h"

#include <algorithm>
#include <cstdio>

#include "pc_engine.h"

namespace plumpce {

namespace {

using plum::LevelMap;

constexpr int kScreenWidth = 256, kScreenHeight = 192, kBlocksAcross = 16, kBlocksDown = 12;
// RAM (offsets from 0x2000 as the game sees it).
constexpr uint16_t kMap = 0x1E87, kPart = 0x1E88, kScreen = 0x1E89, kMapTables = 0x1E8A;
constexpr uint16_t kTileBase = 0x05AA, kPalettes = 0x0A8A, kBlockBank = 0x1E92, kBlockCount = 0x1E93, kBlocks = 0x1E94;
constexpr uint16_t kBankOffset = 0x37;
// Routines (bank: logical address) and where the game maps them.
constexpr uint16_t kFindPart = 0x9C6C, kLoadTiles = 0x9D5D, kLoadColours = 0x9D86;
constexpr uint16_t kTrap = 0x3FF0;  // in the RAM's page: no code runs there

// A byte of the card at a physical bank and offset.
uint8_t cardByte(PcEngine& pce, int bank, int offset) {
    return pce.busRead(static_cast<uint32_t>(bank) << 13 | static_cast<uint32_t>(offset & 0x1FFF));
}

bool matches(PcEngine& pce, int bank, int offset, std::initializer_list<uint8_t> bytes) {
    int i = 0;
    for (const uint8_t b : bytes)
        if (cardByte(pce, bank, offset + i++) != b) return false;
    return true;
}

bool isNeutopia2(PcEngine& pce) {
    if (pce.cdMode() || pce.rom().size() != 0xC0000) return false;
    // 01:CF07 (the screen's unpacking) and 02:9C6C (the part's lookup).
    return matches(pce, 0x01, 0x0F07, {0x43, 0x10, 0x48, 0x43, 0x20, 0x48, 0x20, 0x1A, 0xCF, 0x20, 0x7D, 0xCF}) &&
           matches(pce, 0x02, 0x1C6C, {0xDA, 0x5A, 0xA9, 0x00, 0x85, 0x68, 0xA9, 0x00, 0x85, 0x69, 0x20, 0xBB, 0xF5});
}

// The game's 16-bit pointers into banks 40 and on.
struct Neutopia {
    PcEngine& pce;
    uint8_t ram(uint16_t at) const { return pce.ram()[at & 0x1FFF]; }
    uint8_t byte(uint32_t v) const {
        return cardByte(pce, 0x40 + ram(kBankOffset) + static_cast<int>((v >> 13) & 7), static_cast<int>(v & 0x1FFF));
    }
    uint16_t word(uint32_t v) const { return static_cast<uint16_t>(byte(v) | byte(v + 1) << 8); }
    // The map's three tables: screens to packed screens, (unused here), screens to parts.
    uint16_t table(int map, int k) const { return word(static_cast<uint32_t>(map * 6 + k * 2)); }
    int partOf(int map, int screen) const { return byte(table(map, 2) + static_cast<uint32_t>(screen)); }
    int packedOf(int map, int screen) const { return byte(table(map, 0) + static_cast<uint32_t>(screen)); }
    // A screen no room uses (maps 1 to 3 only).
    bool unused(int map, int screen) const { return map != 0 && packedOf(map, screen) == 0 && partOf(map, screen) == 0; }
    uint16_t partHeader(int map, int part) const {
        const uint32_t at = table(map, 2) + 0x100u + static_cast<uint32_t>(part) * 2;
        return static_cast<uint16_t>(byte(at) | byte(at + 1) << 8);
    }
};

// The screen's 192 blocks, unpacked as the game does it (01:CF7D).
std::vector<uint8_t> unpackScreen(const Neutopia& n, int map, int screen) {
    const uint16_t header = n.partHeader(map, n.partOf(map, screen));
    const uint32_t tree = n.word(header), list = tree + 0x240;
    const int packed = n.packedOf(map, screen);
    uint32_t at = static_cast<uint32_t>(n.byte(list + static_cast<uint32_t>(packed)) | n.byte(list + 0x100u + static_cast<uint32_t>(packed)) << 8);
    int shift = 0x80, current = 0;
    auto bit = [&]() {
        shift <<= 1;
        if (shift & 0x100) shift = 1, current = n.byte(at++);
        current <<= 1;
        const int b = (current >> 8) & 1;
        current &= 0xFF;
        return b;
    };
    auto value = [&]() {
        int node = 0;
        for (int depth = 0; depth < 256; ++depth) {
            const bool right = bit();
            const uint32_t children = tree + (right ? 0x120u : 0u), nodes = tree + (right ? 0x220u : 0x100u);
            const int child = n.byte(children + static_cast<uint32_t>(node));
            const bool inner = n.byte(nodes + static_cast<uint32_t>(node >> 3)) & (0x80 >> (node & 7));
            node = child;
            if (!inner) break;
        }
        return node;
    };
    std::vector<uint8_t> blocks;
    blocks.reserve(kBlocksAcross * kBlocksDown);
    while (blocks.size() < static_cast<size_t>(kBlocksAcross * kBlocksDown)) {
        const int fresh = value();
        int last = 0;
        for (int i = 0; i < 8; ++i) {
            if (fresh & (0x80 >> i)) last = value();
            blocks.push_back(static_cast<uint8_t>(last));
        }
    }
    return blocks;
}

// Calls the routine at `routine` (with the game's banks: 02 and 03 at 8000, 01 at C000)
// with interrupts off until it returns.
bool callRoutine(PcEngine& pce, uint16_t routine) {
    HuC6280& cpu = pce.cpu();
    HuC6280::State& s = cpu.state();
    s.mpr[0] = 0xFF, s.mpr[1] = 0xF8, s.mpr[4] = 0x02, s.mpr[5] = 0x03, s.mpr[6] = 0x01, s.mpr[7] = 0x00;
    const uint16_t back = kTrap - 1;  // RTS adds one
    cpu.write(static_cast<uint16_t>(0x2100 + s.s), static_cast<uint8_t>(back >> 8));
    s.s = static_cast<uint8_t>(s.s - 1);
    cpu.write(static_cast<uint16_t>(0x2100 + s.s), static_cast<uint8_t>(back & 0xFF));
    s.s = static_cast<uint8_t>(s.s - 1);
    s.pc = routine;
    s.p = static_cast<uint8_t>((s.p | HuC6280::I) & ~HuC6280::T);
    for (int i = 0; i < 4000000; ++i) {
        if (cpu.state().pc == kTrap) return true;
        cpu.step();
    }
    return false;
}

uint32_t colour(int c) {
    auto expand = [](int v) { return static_cast<uint32_t>((v * 255 + 3) / 7); };
    return 0xFF000000u | expand((c >> 3) & 7) << 16 | expand((c >> 6) & 7) << 8 | expand(c & 7);
}

std::string neutopiaName(PcEngine& pce) {
    if (!isNeutopia2(pce)) return {};
    const Neutopia n{pce};
    // In a map: its tables where the map's header has them.
    const int map = n.ram(kMap);
    if (map > 3) return {};
    if ((n.ram(kMapTables) | n.ram(kMapTables + 1) << 8) != n.table(map, 0)) return {};
    if (n.ram(kPart) != n.partOf(map, n.ram(kScreen)) || n.unused(map, n.ram(kScreen))) return {};
    static const char* const kNames[] = {"Neutopia", "Casas y cuevas", "Laberintos 1", "Laberintos 2"};
    return kNames[map];
}

bool readNeutopia(PcEngine& pce, std::vector<LevelMap::Scene>& scenes) {
    const std::string name = neutopiaName(pce);
    if (name.empty()) return false;
    const Neutopia n{pce};
    const int map = n.ram(kMap);
    std::vector<std::vector<uint8_t>> screens(256);
    std::vector<bool> drawn(256, false);
    for (int s = 0; s < 256; ++s) {
        if (n.unused(map, s)) drawn[static_cast<size_t>(s)] = true;
        else screens[static_cast<size_t>(s)] = unpackScreen(n, map, s);
    }

    const int width = 16 * kScreenWidth, height = 16 * kScreenHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    std::vector<uint8_t> state;
    if (!pce.saveState(state, true)) return false;
    bool ok = true;
    uint32_t backdrop = 0xFF000000u;
    for (int first = 0; first < 256 && ok; ++first) {
        if (drawn[static_cast<size_t>(first)]) continue;
        const int part = n.partOf(map, first);
        // The part's tiles and colours, loaded by the game as walking into this screen.
        pce.ram()[kScreen] = static_cast<uint8_t>(first);
        ok = callRoutine(pce, kFindPart) && callRoutine(pce, kLoadTiles) && callRoutine(pce, kLoadColours);
        if (!ok) break;
        const int base = n.ram(kTileBase);
        const int count = n.ram(kBlockCount);
        const int blockBank = n.ram(kBlockBank) + n.ram(kBankOffset);
        const int blocks = (n.ram(kBlocks) | n.ram(kBlocks + 1) << 8) - 0x4000;
        auto blockByte = [&](int table, int block) {
            const int at = blocks + table * count + block;
            return cardByte(pce, blockBank + (at >> 13), at & 0x1FFF);
        };
        uint32_t colours[256];
        for (int i = 0; i < 256; ++i) colours[i] = colour(n.ram(static_cast<uint16_t>(kPalettes + i * 2)) | n.ram(static_cast<uint16_t>(kPalettes + i * 2 + 1)) << 8);
        if (first == 0 && map == 0) backdrop = colours[0];
        const uint16_t* vram = pce.vdc().state().vram;
        for (int s = first; s < 256; ++s) {
            if (drawn[static_cast<size_t>(s)] || n.partOf(map, s) != part) continue;
            drawn[static_cast<size_t>(s)] = true;
            const std::vector<uint8_t>& screen = screens[static_cast<size_t>(s)];
            for (int i = 0; i < kBlocksAcross * kBlocksDown; ++i) {
                const int block = screen[static_cast<size_t>(i)];
                for (int q = 0; q < 4; ++q) {
                    const int low = blockByte(q, block);
                    const int attrs = blockByte(4 + (q >> 1), block);
                    const int nibble = (q & 1) ? (attrs << 4) & 0xF0 : attrs & 0xF0;
                    const int entry = low | ((nibble + base) & 0xFF) << 8;
                    const int tile = entry & 0x7FF, palette = entry >> 12;
                    const uint16_t* t = &vram[tile * 16];
                    const int x0 = (s & 15) * kScreenWidth + (i % kBlocksAcross) * 16 + (q & 1) * 8;
                    const int y0 = (s >> 4) * kScreenHeight + (i / kBlocksAcross) * 16 + (q >> 1) * 8;
                    for (int y = 0; y < 8; ++y) {
                        const uint16_t a = t[y], b = t[y + 8];
                        for (int x = 0; x < 8; ++x) {
                            const int bitAt = 7 - x;
                            const int v = ((a >> bitAt) & 1) | ((a >> (8 + bitAt)) & 1) << 1 | ((b >> bitAt) & 1) << 2 |
                                          ((b >> (8 + bitAt)) & 1) << 3;
                            pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = colours[palette * 16 + v];
                        }
                    }
                }
            }
        }
    }
    std::string error;
    const bool restored = pce.loadState(state, &error);
    if (!ok || !restored) return false;
    LevelMap::Scene scene = LevelMap::sceneOf(std::move(pixels), width, height, backdrop);
    scene.name = name;
    scene.fromGame = true;
    scenes.push_back(std::move(scene));
    return true;
}

bool neutopiaCamera(PcEngine& pce, LevelCamera& camera) {
    camera.level = neutopiaName(pce);
    if (camera.level.empty()) return false;
    const int screen = pce.ram()[kScreen];
    camera.x = (screen & 15) * kScreenWidth;
    camera.y = (screen >> 4) * kScreenHeight;
    camera.width = kScreenWidth;
    camera.height = kScreenHeight;
    return true;
}

// ---- Dragon's Curse (the American card), the PC Engine's Wonder Boy III: The Dragon's
// Trap, with the Master System's rooms (sega/src/core/level_reader.cpp). Each room is up to
// six screens side by side, each 16x11 blocks of 16x16 pixels. Its record (from 104B8, 18
// bytes each, 178 of them: six bytes of addresses, four more, its screens' numbers, FF after
// the last, and two more) is copied to 3426 when the hero walks in, and the game unpacks its
// screens into the block map at 2FC8 (0x60 blocks a row, 11 rows). A block's four tiles are
// in the table at 180B5 that every room shares (bank 0C; 04:82EC finds it): their low bytes
// (the top left's 256, then the top right's, the bottom left's and the bottom right's), then
// a byte each with the palette in its high nibble and the tiles' ninth bits (top left in bit
// 3, then top right, bottom left, bottom right). The room's tiles are at 100 on, so 100 is
// added to each. The camera's left edge, in pixels, is at 3456.

constexpr uint32_t kDcRooms = 0x104B8, kDcBlocks = 0x180B5;
constexpr int kDcRoomSize = 18, kDcRoomCount = 178, kDcRows = 11, kDcStride = 0x60;
constexpr uint16_t kDcRecord = 0x1426, kDcMap = 0x0FC8, kDcCameraX = 0x1456;

bool isDragonsCurse(PcEngine& pce) {
    if (pce.cdMode() || pce.rom().size() != 0x40000) return false;
    const std::vector<uint8_t>& rom = pce.rom();
    // The first room's record, and 04:82EC (the blocks' table found).
    static const uint8_t first[6] = {0x48, 0x11, 0x58, 0x26, 0x2E, 0x34};
    static const uint8_t finds[11] = {0x43, 0x04, 0x48, 0xA9, 0x44, 0x85, 0x6B, 0xA9, 0x84, 0x85, 0x6C};
    return std::equal(first, first + 6, rom.begin() + kDcRooms) && std::equal(finds, finds + 11, rom.begin() + 0x82EC);
}

struct DcRoom {
    int number = -1;
    int screens = 0;
};

// The room being played: the record whose first six bytes are those at 3426.
DcRoom dcRoom(PcEngine& pce) {
    const std::vector<uint8_t>& rom = pce.rom();
    const uint8_t* now = &pce.ram()[kDcRecord];
    for (int n = 0; n < kDcRoomCount; ++n) {
        const uint8_t* r = &rom[kDcRooms + static_cast<uint32_t>(n * kDcRoomSize)];
        if (!std::equal(r, r + 6, now)) continue;
        DcRoom room;
        while (room.screens < 6 && r[10 + room.screens] != 0xFF) ++room.screens;
        if (room.screens == 0) return {};
        room.number = n;
        return room;
    }
    return {};
}

std::string dcName(const DcRoom& room) { return room.number < 0 ? std::string() : "Sala " + std::to_string(room.number + 1); }

bool readDragonsCurse(PcEngine& pce, std::vector<LevelMap::Scene>& scenes) {
    const DcRoom room = dcRoom(pce);
    if (room.number < 0) return false;
    const std::vector<uint8_t>& rom = pce.rom();
    const uint16_t* vram = pce.vdc().state().vram;
    const uint16_t* colours = pce.vce().state().colors;
    const int columns = room.screens * 16, width = columns * 16, height = kDcRows * 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0xFF000000u);
    for (int by = 0; by < kDcRows; ++by)
        for (int bx = 0; bx < columns; ++bx) {
            const int block = pce.ram()[kDcMap + by * kDcStride + bx];
            const int attrs = rom[kDcBlocks + 0x400 + static_cast<uint32_t>(block)];
            for (int q = 0; q < 4; ++q) {
                const int tile = 0x100 + (rom[kDcBlocks + static_cast<uint32_t>(q * 0x100 + block)] | ((attrs >> (3 - q)) & 1) << 8);
                const int palette = attrs >> 4;
                const uint16_t* t = &vram[(tile * 16) & 0x7FFF];
                const int x0 = bx * 16 + (q & 1) * 8, y0 = by * 16 + (q >> 1) * 8;
                for (int y = 0; y < 8; ++y) {
                    const uint16_t a = t[y], b = t[y + 8];
                    for (int x = 0; x < 8; ++x) {
                        const int bit = 7 - x;
                        const int v = ((a >> bit) & 1) | ((a >> (8 + bit)) & 1) << 1 | ((b >> bit) & 1) << 2 | ((b >> (8 + bit)) & 1) << 3;
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = colour(colours[v ? palette * 16 + v : 0]);
                    }
                }
            }
        }
    LevelMap::Scene scene = LevelMap::sceneOf(std::move(pixels), width, height, colour(colours[0]));
    scene.name = dcName(room);
    scene.fromGame = true;
    scenes.push_back(std::move(scene));
    return true;
}

bool dragonsCurseCamera(PcEngine& pce, LevelCamera& camera) {
    const DcRoom room = dcRoom(pce);
    if (room.number < 0) return false;
    camera.level = dcName(room);
    camera.x = pce.ram()[kDcCameraX] | pce.ram()[kDcCameraX + 1] << 8;
    camera.y = 0;
    camera.width = kScreenWidth;
    camera.height = kDcRows * 16;
    return true;
}

}  // namespace

std::string levelReaderFor(PcEngine& pce) {
    if (isNeutopia2(pce)) return "Neutopia II";
    if (isDragonsCurse(pce)) return "Dragon's Curse";
    return {};
}

bool readLevel(PcEngine& pce, std::vector<plum::LevelMap::Scene>& scenes) {
    scenes.clear();
    if (isDragonsCurse(pce)) return readDragonsCurse(pce, scenes);
    return isNeutopia2(pce) && readNeutopia(pce, scenes) && !scenes.empty();
}

bool readCamera(PcEngine& pce, LevelCamera& camera) {
    if (isDragonsCurse(pce)) return dragonsCurseCamera(pce, camera);
    return isNeutopia2(pce) && neutopiaCamera(pce, camera);
}

}  // namespace plumpce
