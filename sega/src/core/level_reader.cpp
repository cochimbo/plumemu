#include "level_reader.h"

#include <array>
#include <cstring>

#include "megadrive.h"

namespace plumsg {

namespace {

using plum::LevelMap;

// What a level is drawn from: the VDP's tiles and palette at this moment.
struct Art {
    const std::array<uint8_t, 0x10000>& vram;
    std::array<uint32_t, 64> colors;

    explicit Art(MegaDrive& md) : vram(md.vdp().vram()) {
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
        const uint32_t pattern = static_cast<uint32_t>(name & 0x7FF) << 5;
        const bool fx = ((name & 0x0800) != 0) != flipX, fy = ((name & 0x1000) != 0) != flipY;
        const int line = (name >> 13) & 3;
        for (int ty = 0; ty < 8; ++ty)
            for (int tx = 0; tx < 8; ++tx) {
                const int sx = fx ? 7 - tx : tx, sy = fy ? 7 - ty : ty;
                const uint8_t byte = vram[(pattern + static_cast<uint32_t>(sy * 4 + sx / 2)) & 0xFFFF];
                const int index = (sx & 1) ? (byte & 15) : (byte >> 4);
                if (index) out[static_cast<size_t>(y + ty) * width + x + tx] = colors[static_cast<size_t>(line * 16 + index)];
            }
    }

    // A 16x16 block: four tile names (top left, top right, bottom left, bottom right), all
    // of it flipped as the chunk says.
    void block(const uint8_t* names, bool flipX, bool flipY, std::vector<uint32_t>& out, int width, int x, int y) const {
        for (int i = 0; i < 4; ++i) {
            const uint16_t name = static_cast<uint16_t>(names[i * 2] << 8 | names[i * 2 + 1]);
            int cx = i & 1, cy = i >> 1;
            if (flipX) cx ^= 1;
            if (flipY) cy ^= 1;
            tile(name, flipX, flipY, out, width, x + cx * 8, y + cy * 8);
        }
    }
};

// The serial number in the cartridge's header (0x180, "GM 00001009-00").
std::string serial(const MegaDrive& md) {
    const std::vector<uint8_t>& rom = md.cartridge().rom();
    if (rom.size() < 0x200) return {};
    return std::string(reinterpret_cast<const char*>(&rom[0x180]), 14);
}

bool isSonic1(const MegaDrive& md) {
    return !md.isMasterSystem() && !md.is32x() && serial(md).find("00001009") != std::string::npos;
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
        s.name = std::string(kSonic1Zones[zone]) + " " + std::to_string(act + 1);
        s.fromGame = true;
        s.background = plane == 1;
        scenes.push_back(std::move(s));
    }
    return !scenes.empty();
}

}  // namespace

std::string levelReaderFor(const MegaDrive& md) {
    if (isSonic1(md)) return "Sonic the Hedgehog";
    return {};
}

bool readLevel(MegaDrive& md, std::vector<LevelMap::Scene>& scenes) {
    scenes.clear();
    if (isSonic1(md)) return readSonic1(md, scenes);
    return false;
}

}  // namespace plumsg
