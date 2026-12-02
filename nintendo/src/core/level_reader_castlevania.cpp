// Level reader for Castlevania (NES), read from the ROM as the game keeps its stages
// (level_reader.h). Everything is in the 16 KB bank 4 (at 8000):
//
//   A stage (0028) has up to two parts, each a strip 6 blocks of 32x32 high (a column of 6
//   bytes after another, 8 columns a screen): a table in the fixed bank (FB23, a word per
//   stage) points to the parts' addresses (a word each), another (FBB0, a byte per stage)
//   says how many screens each has (the high nibble the first's, the low one the second's,
//   less one; 0 for a stage of one part). A block is its palettes (a byte, as the
//   nametable's attributes) and 4x4 tiles, row by row, 17 bytes from the stage's table (F9FA,
//   a word per stage). The patterns and colours are the PPU's at that moment.
//
//   The parts are drawn one under the other, the first on top.
#include <algorithm>
#include <string>

#include "level_reader_games.h"
#include "nes/nes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

constexpr uint32_t kBank = 0x10000;  // bank 4, at 8000
constexpr uint32_t kFixed = 0x1C000; // the last bank, at C000
constexpr uint16_t kStage = 0x0028, kPart = 0x0046, kScrollBlock = 0x0036, kScrollFine = 0x002E;
constexpr int kStages = 19, kRows = 6;

void bgTile(const Nes& nes, uint8_t tile, int palette, std::vector<uint32_t>& out, int width, int x, int y) {
    const nes::Ppu& ppu = nes.ppu();
    const uint16_t patterns = (ppu.control() & 0x10) ? 0x1000 : 0x0000;
    for (int ty = 0; ty < 8; ++ty) {
        const uint16_t row = static_cast<uint16_t>(patterns + tile * 16 + ty);
        const uint8_t lo = ppu.memory(row), hi = ppu.memory(static_cast<uint16_t>(row + 8));
        for (int tx = 0; tx < 8; ++tx) {
            const int v = ((lo >> (7 - tx)) & 1) | ((hi >> (7 - tx)) & 1) << 1;
            if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = ppu.colour(ppu.memory(static_cast<uint16_t>(0x3F00 + palette * 4 + v)));
        }
    }
}

uint32_t word(const Nes& nes, uint32_t at) { return nes.prgRom(at) | static_cast<uint32_t>(nes.prgRom(at + 1)) << 8; }
uint32_t inBank(uint32_t cpu) { return kBank + (cpu - 0x8000); }

bool isCastlevania(const Nes& nes) {
    if (nes.prgRomSize() != 0x20000) return false;
    // The code that reads the parts' table (lda $28, asl, tax, lda $FB23,x).
    static const uint8_t code[] = {0xA5, 0x28, 0x0A, 0xAA, 0xBD, 0x23, 0xFB, 0x85, 0x00, 0xBD, 0x24, 0xFB};
    for (size_t i = 0; i < sizeof code; ++i)
        if (nes.prgRom(0x1CFF9 + static_cast<uint32_t>(i)) != code[i]) return false;
    return true;
}

struct Part {
    uint32_t layout;  // in the ROM
    int columns;
};

std::vector<Part> cvParts(const Nes& nes, int stage) {
    std::vector<Part> parts;
    const uint32_t list = word(nes, kFixed + 0x3B23 + static_cast<uint32_t>(stage) * 2);
    const int screens = nes.prgRom(kFixed + 0x3BB0 + static_cast<uint32_t>(stage));
    for (int p = 0; p < 2; ++p) {
        const int n = p == 0 ? screens >> 4 : screens & 15;
        if (p == 1 && n == 0) break;
        const uint32_t at = word(nes, inBank(list) + static_cast<uint32_t>(p) * 2);
        if (at < 0x7F00 || at >= 0xC000) break;
        parts.push_back({inBank(at), (n + 1) * 8});
    }
    return parts;
}

int cvStage(const Nes& nes) {
    const int stage = nes.peek(kStage);
    return stage < kStages && nes.peek(kPart) < 2 ? stage : -1;
}

std::string cvName(Console& c) {
    const int stage = cvStage(static_cast<Nes&>(c));
    if (stage < 0) return {};
    return stage == 0 ? std::string("Entrada al castillo") : "Fase " + std::to_string(stage);
}

bool readCastlevania(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const Nes& nes = static_cast<Nes&>(c);
    const int stage = cvStage(nes);
    if (stage < 0) return false;
    const std::vector<Part> parts = cvParts(nes, stage);
    if (parts.empty()) return false;
    int width = 0;
    for (const Part& p : parts) width = std::max(width, p.columns * 32);
    const int height = static_cast<int>(parts.size()) * kRows * 32;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    const uint32_t blocks = inBank(word(nes, kFixed + 0x39FA + static_cast<uint32_t>(stage) * 2));
    for (size_t p = 0; p < parts.size(); ++p)
        for (int col = 0; col < parts[p].columns; ++col)
            for (int row = 0; row < kRows; ++row) {
                const uint32_t block = blocks + nes.prgRom(parts[p].layout + static_cast<uint32_t>(col * kRows + row)) * 17u;
                const uint8_t attr = nes.prgRom(block);
                for (int t = 0; t < 16; ++t) {
                    const int tx = t & 3, ty = t >> 2;
                    const int palette = (attr >> ((ty >> 1) * 4 + (tx >> 1) * 2)) & 3;
                    bgTile(nes, nes.prgRom(block + 1 + static_cast<uint32_t>(t)), palette, pixels, width, col * 32 + tx * 8,
                           (static_cast<int>(p) * kRows + row) * 32 + ty * 8);
                }
            }
    scenes.push_back(gameScene(std::move(pixels), width, height, nes.ppu().colour(nes.ppu().memory(0x3F00)), cvName(c)));
    return true;
}

bool cvCamera(Console& c, LevelCamera& camera) {
    const Nes& nes = static_cast<Nes&>(c);
    const int stage = cvStage(nes);
    if (stage < 0) return false;
    camera.level = cvName(c);
    camera.x = nes.peek(kScrollBlock) * 32 + nes.peek(kScrollFine) % 32;
    camera.y = nes.peek(kPart) * kRows * 32;
    camera.width = 256;
    camera.height = kRows * 32;
    return true;
}

}  // namespace

const LevelGame kCastlevania = {
    "Castlevania",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isCastlevania(*nes);
    },
    cvName,
    readCastlevania,
    cvCamera,
};

}  // namespace plumnin
