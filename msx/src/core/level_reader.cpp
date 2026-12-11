// Level readers for MSX games (level_reader.h).
//
//   Vampire Killer (Konami's MSX2 cartridge). Each stage is a row of rooms of 32x24 tiles
//   (8x8 pixels), drawn in 4x4-tile blocks: 8x6 of them a room, a byte each in the room's
//   record (48 bytes). The game finds them at 0x0FB0 (the cartridge's banks 0B, 0C and 0D at
//   6000, 8000 and A000): the stage's first room in the table at 6000 (a byte a stage), the
//   room's record by the words from 6013, its blocks (16 tile numbers each, row by row) by
//   the stage's word in the table at 7EBB; the prologue's room (C41A not 0) is at 614B with
//   its blocks at A041. The stage being played is at C5D8 and its room at C5D7. The screen is
//   a bitmap (Graphic 4) the game draws its tiles on from the sheet at the top of page 1, 32
//   tiles a row, with the 16 colours of the palette; the top two rows of tiles are under the
//   status bar.
#include "level_reader.h"

#include <algorithm>
#include <cstdio>

#include "msx.h"

namespace plummsx {

namespace {

using plum::LevelMap;

constexpr int kStages = 18;
constexpr uint32_t kBanks = 0x16000;  // banks 0B-0D, as the game sees them from 6000
constexpr uint16_t kFirstRooms = 0x6000, kRooms = 0x6013, kBlockTables = 0x7EBB;
constexpr uint16_t kPrologueRoom = 0x614B, kPrologueBlocks = 0xA041;
constexpr uint16_t kPrologue = 0xC41A, kStage = 0xC5D8, kRoom = 0xC5D7;
constexpr int kRoomWidth = 256, kRoomHeight = 192, kHidden = 16;  // two rows under the status bar
constexpr uint32_t kSheet = 0x8000;                                // page 1 of the VRAM

uint8_t cart(const Msx& msx, uint16_t address) {
    const uint32_t at = kBanks + (address - 0x6000u);
    return address >= 0x6000 && address < 0xC000 && at < msx.rom().size() ? msx.rom()[at] : 0;
}
uint16_t cartWord(const Msx& msx, uint16_t address) {
    return static_cast<uint16_t>(cart(msx, address) | cart(msx, static_cast<uint16_t>(address + 1)) << 8);
}

bool isVampireKiller(const Msx& msx) {
    const std::vector<uint8_t>& rom = msx.rom();
    // 0x0FCD (the room's record found), and the first stages' first rooms.
    static const uint8_t finds[] = {0x3A, 0x1A, 0xC4, 0x21, 0x4B, 0x61, 0xA7, 0x20, 0x1A};
    static const uint8_t first[] = {0, 3, 11, 17, 23};
    return rom.size() == 0x20000 && std::equal(std::begin(finds), std::end(finds), rom.begin() + 0x0FCD) &&
           std::equal(std::begin(first), std::end(first), rom.begin() + kBanks);
}

struct VkStage {
    int stage = -1;  // -1: none; kStages: the prologue
    int rooms = 0, room = 0;
};

VkStage vkStage(Msx& msx) {
    VkStage s;
    if (!msx.vdp().vram()) return s;
    // The bitmap mode the game draws in (Graphic 4: M4 and M3).
    if ((msx.vdp().reg(0) & 0x0E) != 0x06 || (msx.vdp().reg(1) & 0x18) != 0) return s;
    if (msx.ramByte(kPrologue)) {
        s.stage = kStages, s.rooms = 1;
        return s;
    }
    const int stage = msx.ramByte(kStage), room = msx.ramByte(kRoom);
    if (stage >= kStages) return s;
    const int first = cart(msx, static_cast<uint16_t>(kFirstRooms + stage));
    const int rooms = cart(msx, static_cast<uint16_t>(kFirstRooms + stage + 1)) - first;
    if (rooms <= 0 || room >= rooms) return s;
    s.stage = stage, s.rooms = rooms, s.room = room;
    return s;
}

std::string vkName(const VkStage& s) {
    if (s.stage < 0) return {};
    if (s.stage == kStages) return "Prólogo";
    char name[16];
    std::snprintf(name, sizeof name, "Fase %02d", s.stage);
    return name;
}

bool readVampireKiller(Msx& msx, std::vector<LevelMap::Scene>& scenes) {
    const VkStage s = vkStage(msx);
    if (s.stage < 0) return false;
    const uint8_t* vram = msx.vdp().vram();
    const bool prologue = s.stage == kStages;
    const uint16_t blocks = prologue ? kPrologueBlocks : cartWord(msx, static_cast<uint16_t>(kBlockTables + s.stage * 2));
    const int first = prologue ? 0 : cart(msx, static_cast<uint16_t>(kFirstRooms + s.stage));
    uint32_t colours[16];
    for (int i = 0; i < 16; ++i) colours[i] = msx.vdp().color(i) | 0xFF000000u;
    const int width = s.rooms * kRoomWidth;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * kRoomHeight, 0);
    for (int r = 0; r < s.rooms; ++r) {
        const uint16_t record = prologue ? kPrologueRoom : cartWord(msx, static_cast<uint16_t>(kRooms + (first + r) * 2));
        for (int b = 0; b < 48; ++b) {
            const uint16_t block = static_cast<uint16_t>(blocks + cart(msx, static_cast<uint16_t>(record + b)) * 16);
            for (int t = 0; t < 16; ++t) {
                const int tile = cart(msx, static_cast<uint16_t>(block + t));
                const int x0 = r * kRoomWidth + (b % 8) * 32 + (t % 4) * 8, y0 = (b / 8) * 32 + (t / 4) * 8;
                const uint32_t sheet = kSheet + static_cast<uint32_t>((tile / 32) * 8 * 128 + (tile % 32) * 4);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const uint8_t two = vram[sheet + static_cast<uint32_t>(y * 128 + x / 2)];
                        const int v = (x & 1) ? two & 15 : two >> 4;
                        pixels[static_cast<size_t>(y0 + y) * width + x0 + x] = colours[v];
                    }
            }
        }
    }
    LevelMap::Scene scene = LevelMap::sceneOf(std::move(pixels), width, kRoomHeight, colours[0]);
    scene.name = vkName(s);
    scene.fromGame = true;
    scenes.push_back(std::move(scene));
    return true;
}

bool vampireKillerCamera(Msx& msx, LevelCamera& camera) {
    const VkStage s = vkStage(msx);
    if (s.stage < 0) return false;
    camera.level = vkName(s);
    camera.x = s.room * kRoomWidth;
    camera.y = kHidden;
    camera.width = kRoomWidth;
    camera.height = kRoomHeight - kHidden;
    return true;
}

}  // namespace

std::string levelReaderFor(Msx& msx) { return isVampireKiller(msx) ? "Vampire Killer" : std::string(); }

bool readLevel(Msx& msx, std::vector<plum::LevelMap::Scene>& scenes) {
    scenes.clear();
    return isVampireKiller(msx) && readVampireKiller(msx, scenes);
}

bool readCamera(Msx& msx, LevelCamera& camera) { return isVampireKiller(msx) && vampireKillerCamera(msx, camera); }

}  // namespace plummsx
