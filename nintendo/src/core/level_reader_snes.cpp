// Level readers for Super Nintendo games (level_reader.h): the level as the game keeps it
// decompressed in work RAM, its 16x16 blocks drawn with the tiles in VRAM and the colours in
// CGRAM at this moment.
//
//   Super Metroid: the room being played. Its blocks at 7F:0002 (a word each, row by row:
//   the block's number in the low 10 bits, bit 10 flips it across, bit 11 upside down), its
//   width and height in blocks at 7E:07A5 and 07A7, and the blocks' four tiles each (SNES
//   tile map words) at 7E:A000. The room's header in bank 8F (7E:079B points to it) says
//   its area and where it is on the area's map.
//
//   Super Mario World: the level being played. Its Map16 tiles' numbers at 7E:C800 (low
//   byte) and 7F:C800 (high byte), a screen at a time (16 wide and 27 tall in a level that
//   scrolls sideways; 16x16 in one that goes up, two screens a row); each Map16 tile's four
//   tiles (top left, bottom left, top right, bottom right) where the pointers at 7E:0FBE
//   say, in bank 0D.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "level_reader_games.h"
#include "snes/snes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

// The VRAM's tiles and the CGRAM's colours as they are now, drawn 8x8 at a time.
struct SnesArt {
    const Snes& snes;
    uint16_t charBase;  // words
    int bpp;            // 2 or 4
    SnesArt(const Snes& s, int bg, int bitsPerPixel) : snes(s), charBase(s.ppu().charBaseMid(bg)), bpp(bitsPerPixel) {}

    // A tile map word (tile in bits 0-9, palette 10-12, flips 14 and 15) at (x, y),
    // flipped once more if asked. Colour 0 is left as it was (transparent).
    void tile(uint16_t word, bool flipX, bool flipY, std::vector<uint32_t>& out, int width, int x, int y) const {
        const snes::Ppu& ppu = snes.ppu();
        const int number = word & 0x3FF, palette = (word >> 10) & 7;
        const bool fx = ((word & 0x4000) != 0) != flipX, fy = ((word & 0x8000) != 0) != flipY;
        const uint16_t base = static_cast<uint16_t>(charBase + number * (bpp * 4));
        for (int ty = 0; ty < 8; ++ty) {
            const int sy = fy ? 7 - ty : ty;
            const uint16_t p01 = ppu.vramWord(static_cast<uint16_t>(base + sy));
            const uint16_t p23 = bpp == 4 ? ppu.vramWord(static_cast<uint16_t>(base + 8 + sy)) : 0;
            for (int tx = 0; tx < 8; ++tx) {
                const int bit = 7 - (fx ? 7 - tx : tx);
                const int v = ((p01 >> bit) & 1) | ((p01 >> (bit + 8)) & 1) << 1 | ((p23 >> bit) & 1) << 2 | ((p23 >> (bit + 8)) & 1) << 3;
                if (v) out[static_cast<size_t>(y + ty) * width + x + tx] = ppu.argb(ppu.cgramColor(palette * (1 << bpp) + v));
            }
        }
    }
    uint32_t backdrop() const { return snes.ppu().argb(snes.ppu().cgramColor(0)); }
};

uint16_t wramWord(const Snes& s, uint32_t at) { return static_cast<uint16_t>(s.wramByte(at) | s.wramByte(at + 1) << 8); }

bool titleIs(Console& c, const char* title) {
    const Snes* s = dynamic_cast<const Snes*>(&c);
    if (!s) return false;
    std::string t = s->title();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t == title;
}

// ---- Super Metroid.

constexpr const char* kMetroidAreas[] = {"Crateria", "Brinstar", "Norfair", "Wrecked Ship", "Maridia", "Tourian", "Ceres", "Debug"};

// In a room: the game state at 7E:0998 is 7 (the room starting) to 0x12 (playing, paused...).
// 8 is playing; the rest in that range keep the room as it is.
bool metroidPlaying(const Snes& s) {
    const int state = wramWord(s, 0x0998);
    return state >= 0x07 && state <= 0x12 && state != 0x0A && state != 0x0B;
}

struct MetroidRoom {
    int area = 0, mapX = 0, mapY = 0, width = 0, height = 0;  // width and height in blocks
    uint16_t header = 0;
};

bool metroidRoom(Snes& s, MetroidRoom& r) {
    // Not the rooms drawn in mode 7 (Ceres' that turn): their tiles are kept otherwise.
    if (!metroidPlaying(s) || s.ppu().modeMid() == 7) return false;
    r.header = wramWord(s, 0x079B);
    r.area = s.wramByte(0x079F);
    r.width = wramWord(s, 0x07A5);
    r.height = wramWord(s, 0x07A7);
    if (r.area > 7 || r.width <= 0 || r.height <= 0 || r.width > 16 * 16 || r.height > 16 * 16 || r.width * r.height > 0x3200) return false;
    r.mapX = s.peek(0x8F0000u | static_cast<uint16_t>(r.header + 2));
    r.mapY = s.peek(0x8F0000u | static_cast<uint16_t>(r.header + 3));
    return true;
}

std::string metroidName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    MetroidRoom r;
    if (!metroidRoom(s, r)) return {};
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s, sala %02X (%d,%d)", kMetroidAreas[r.area], s.peek(0x8F0000u | r.header), r.mapX, r.mapY);
    return buf;
}

bool readSuperMetroid(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    MetroidRoom r;
    if (!metroidRoom(s, r)) return false;
    const std::string name = metroidName(c);
    const SnesArt art(s, 0, 4);
    const int width = r.width * 16, height = r.height * 16;
    // The front layer (the room's blocks) and, where the room has its own, the back one
    // (7F:9602: its blocks, laid the same way; rooms with a picture behind have none).
    for (int layer = 0; layer < 2; ++layer) {
        const uint32_t blocks = layer == 0 ? 0x10002 : 0x19602;
        if (layer == 1) {
            // Layer 2 from the room's own data only when its scroll byte says so (bit 0
            // clear) and it has blocks.
            bool any = false;
            for (int i = 0; i < r.width * r.height && !any; ++i) any = wramWord(s, blocks + i * 2) != 0;
            if (!any || (s.wramByte(0x091B) & 1)) continue;
        }
        std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
        for (int by = 0; by < r.height; ++by)
            for (int bx = 0; bx < r.width; ++bx) {
                const uint16_t b = wramWord(s, blocks + static_cast<uint32_t>(by * r.width + bx) * 2);
                const int number = b & 0x3FF;
                const bool fx = b & 0x0400, fy = b & 0x0800;
                for (int t = 0; t < 4; ++t) {
                    // Top left, top right, bottom left, bottom right.
                    const uint16_t word = wramWord(s, 0x0A000 + static_cast<uint32_t>(number * 8 + t * 2));
                    int cx = t & 1, cy = t >> 1;
                    if (fx) cx ^= 1;
                    if (fy) cy ^= 1;
                    art.tile(word, fx, fy, pixels, width, bx * 16 + cx * 8, by * 16 + cy * 8);
                }
            }
        scenes.push_back(gameScene(std::move(pixels), width, height, art.backdrop(), name, layer == 1));
    }
    return true;
}

bool superMetroidCamera(Console& c, LevelCamera& camera) {
    Snes& s = static_cast<Snes&>(c);
    camera.level = metroidName(c);
    if (camera.level.empty()) return false;
    camera.x = wramWord(s, 0x0911);
    camera.y = wramWord(s, 0x0915);
    camera.width = 256;
    camera.height = 224;
    return true;
}

// ---- Super Mario World.

// In a level: game mode 0x14 (0x13 while it fades in, 0x07 the title screen's demo).
bool smwInLevel(const Snes& s) { return s.wramByte(0x0100) == 0x14; }

// The level's name as the overworld shows it, put together from the game's own pieces as
// it does (bank 04): LevelNames has a word per level (7E:13BF), whose high byte picks the
// first piece (DATA_049C91), its high nibble the second (DATA_049CCF) and its low one the
// third (DATA_049CED), each an offset into LevelNameStrings (a string ends at its byte
// with bit 7 set). Its letters are the overworld font's tiles.
std::string smwLevelTitle(Snes& s, int translevel) {
    auto byte = [&](uint16_t a) { return s.peek(0x040000u | a); };
    auto word = [&](uint16_t a) { return static_cast<uint16_t>(byte(a) | byte(static_cast<uint16_t>(a + 1)) << 8); };
    constexpr uint16_t kStrings = 0x9AC5;
    std::string out;
    auto piece = [&](uint16_t offset) {
        for (int n = 0; n < 32; ++n) {
            const uint8_t raw = byte(static_cast<uint16_t>(kStrings + offset + n)), c = raw & 0x7F;
            if (c < 26) out += static_cast<char>(out.empty() || out.back() == ' ' || out.back() == '-' ? 'A' + c : 'a' + c);
            else if (c == 0x1F) out += ' ';
            else if (c == 0x5D) out += '\'';
            else if (c == 0x5A) out += '#';
            else if (c == 0x1C) out += '-';
            else if (c >= 0x64 && c <= 0x6C) out += static_cast<char>('1' + c - 0x64);
            else if (c == 0x32) out += " Illusi";  // the big letters of Forest of Illusion
            else if (c == 0x38) out += "Yellow";   // and of the Yellow Switch Palace
            if (raw & 0x80) break;
        }
    };
    const uint16_t w = word(static_cast<uint16_t>(0xA0FC + translevel * 2));
    const uint16_t first = word(static_cast<uint16_t>(0x9C91 + (w >> 8 & 0x7F) * 2));
    if (!(byte(static_cast<uint16_t>(kStrings + first)) & 0x80)) piece(first);
    const uint16_t second = word(static_cast<uint16_t>(0x9CCF + (w >> 4 & 0x0F) * 2));
    if (byte(static_cast<uint16_t>(kStrings + second)) != 0x9F) piece(second);
    piece(word(static_cast<uint16_t>(0x9CED + (w & 0x0F) * 2)));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // "Ludwig's", "Morton's": the letter after an apostrophe stays small.
    for (size_t i = 1; i + 1 < out.size(); ++i)
        if (out[i] == '\'' && out[i + 1] >= 'A' && out[i + 1] <= 'Z') out[i + 1] = static_cast<char>(out[i + 1] - 'A' + 'a');
    return out;
}

std::string smwName(Console& c) {
    Snes& s = static_cast<Snes&>(c);
    if (!smwInLevel(s)) return {};
    const int translevel = s.wramByte(0x13BF);
    std::string title = translevel > 0 && translevel < 0x5D ? smwLevelTitle(s, translevel) : std::string();
    if (title.empty()) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "Nivel %02X", translevel);
        title = buf;
    }
    return title;
}

bool readSuperMarioWorld(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Snes& s = static_cast<Snes&>(c);
    if (!smwInLevel(s)) return false;
    const bool vertical = s.wramByte(0x5B) & 1;
    const int screens = std::clamp<int>(s.wramByte(0x5D), 1, 0x20);
    // In blocks: a sideways level is `screens` screens of 16x27 in a row; one that goes up,
    // screens of 16x16, two to a row, `screens` rows... (0x5F: its screens down).
    int columns, rows;
    if (vertical) columns = 32, rows = std::clamp<int>(s.wramByte(0x5F), 1, 0x0E) * 16;
    else columns = screens * 16, rows = 27;
    auto at = [&](int x, int y) -> uint32_t {
        if (vertical) return static_cast<uint32_t>(((y >> 4) * 2 + (x >> 4)) * 0x100 + (y & 15) * 16 + (x & 15));
        return static_cast<uint32_t>((x >> 4) * 0x1B0 + y * 16 + (x & 15));
    };
    const SnesArt art(s, 0, 4);
    const int width = columns * 16, height = rows * 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            const uint32_t i = at(x, y);
            if (i >= 0x3800) continue;
            const int tile = s.wramByte(0x0C800 + i) | s.wramByte(0x1C800 + i) << 8;
            if (tile >= 0x200) continue;  // past the level's own pages
            const uint16_t ptr = wramWord(s, 0x0FBE + static_cast<uint32_t>(tile) * 2);
            for (int t = 0; t < 4; ++t) {
                // Top left, bottom left, top right, bottom right.
                const uint32_t a = 0x0D0000u | static_cast<uint16_t>(ptr + t * 2);
                const uint16_t word = static_cast<uint16_t>(s.peek(a) | s.peek(a + 1) << 8);
                art.tile(word, false, false, pixels, width, x * 16 + (t >> 1) * 8, y * 16 + (t & 1) * 8);
            }
        }
    scenes.push_back(gameScene(std::move(pixels), width, height, art.backdrop(), smwName(c)));
    return true;
}

bool superMarioWorldCamera(Console& c, LevelCamera& camera) {
    const Snes& s = static_cast<const Snes&>(c);
    camera.level = smwName(c);
    if (camera.level.empty()) return false;
    camera.x = wramWord(s, 0x1A);
    camera.y = wramWord(s, 0x1C);
    camera.width = 256;
    camera.height = 224;
    return true;
}

}  // namespace

const LevelGame kSuperMetroid = {
    "Super Metroid",
    [](Console& c) { return titleIs(c, "Super Metroid"); },
    metroidName,
    readSuperMetroid,
    superMetroidCamera,
};

const LevelGame kSuperMarioWorld = {
    "Super Mario World",
    [](Console& c) { return titleIs(c, "SUPER MARIOWORLD"); },
    smwName,
    readSuperMarioWorld,
    superMarioWorldCamera,
};

}  // namespace plumnin
