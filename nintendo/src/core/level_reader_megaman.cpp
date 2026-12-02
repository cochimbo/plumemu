// Level readers for Mega Man 3 to 6 (NES), which keep their stages alike (level_reader.h).
// The whole stage being played is read from the PRG ROM, as the game lays it out:
//
//   A screen is 8x8 blocks of 32x32 (64 bytes, a row after another), a block four 16x16
//   tiles (4 bytes: top left, top right, bottom left, bottom right), a 16x16 tile four 8x8
//   patterns (four tables of 256 bytes, one per corner, in the same order) and its palette
//   (a table of 256 bytes, the low 2 bits). The stage is a list of screens (a byte each, the
//   screen's number) cut into sections: a byte per section, its screens after the first in
//   the low 5 bits (laid to the right), and how it is reached from the one before in the
//   top two (40: down, 80: up, else to the right). The patterns and the colours are the
//   PPU's at that moment.
//
//   Mega Man 3: the stage (0022) is the 8 KB bank with its list and sections (A00, A40),
//   and a table in the fixed bank (C8B9) the bank with its screens (F00), blocks (1700),
//   tiles (1B00) and palettes (1F00): Wily's castle 2, 3 and 5 share theirs.
//
//   Mega Man 6 lays its stages otherwise (further below): the screens one after another in
//   a strip, and the objects that move the screen up, down or to another screen say where
//   each goes.
#include <algorithm>
#include <string>

#include "level_reader_games.h"
#include "nes/nes.h"

namespace plumnin {

namespace {

using plum::LevelMap;

constexpr int kScreenHeight = 240;

// One 8x8 background tile as the PPU has it now, with palette `palette` (0-3), at (x, y).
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

// Where a stage's data is in the PRG ROM.
struct Stage {
    std::string name;
    uint32_t list = 0, sections = 0;                      // the screens' numbers, the sections
    uint32_t links = 0;                                   // the ways to other paths (0: none)
    uint32_t screens = 0, blocks = 0, tiles = 0, palettes = 0;
    int countMask = 0x1F, maxSections = 32, maxScreens = 64;
    bool linkScreenFirst = false;  // a way's target: its screen, then its section (Mega Man 5)
    bool loosePaths = false;       // paths after a 00 no way leads to: on the right of the last
};

struct Screen {
    int number, x, y;  // its place in the list; where it is, in screens
};

bool placed(const std::vector<Screen>& out, int number) {
    for (const Screen& s : out)
        if (s.number == number) return true;
    return false;
}

// The sections from `section` on, its first screen `number` at (x, y), until one that leads
// nowhere or one already laid.
void walk(const Nes& nes, const Stage& st, int section, int number, int x, int y, std::vector<Screen>& out) {
    for (int s = section; s < st.maxSections && number < st.maxScreens; ++s) {
        const uint8_t b = nes.prgRom(st.sections + static_cast<uint32_t>(s));
        if (s > section) {
            if (b == 0x00 || b == 0xFF) break;
            if ((b & 0xC0) == 0x40) ++y;
            else if ((b & 0xC0) == 0x80) --y;
            else ++x;
        }
        for (int i = 0; i <= (b & st.countMask) && number < st.maxScreens; ++i) {
            if (i) ++x;
            if (placed(out, number)) return;
            out.push_back({number++, x, y});
        }
    }
}

std::vector<Screen> layout(const Nes& nes, const Stage& st) {
    std::vector<Screen> out;
    walk(nes, st, 0, 0, 0, 0, out);
    // Other paths (Mega Man 4 on): 4 bytes each, until FF: the screen where it starts, which
    // way (40: down, 80: up, else to the right), the section it goes to and its first screen
    // (in Mega Man 5, the screen and then the section).
    for (bool more = st.links != 0; more;) {
        more = false;
        for (int l = 0; l < 8; ++l) {
            const uint32_t at = st.links + static_cast<uint32_t>(l) * 4;
            const int from = nes.prgRom(at), way = nes.prgRom(at + 1);
            int section = nes.prgRom(at + 2), first = nes.prgRom(at + 3);
            if (st.linkScreenFirst) std::swap(section, first);
            if (from == 0xFF) break;
            if (placed(out, first) || section >= st.maxSections) continue;
            for (const Screen& s : out)
                if (s.number == from) {
                    const int x = s.x + ((way & 0xC0) ? 0 : 1), y = s.y + ((way & 0xC0) == 0x40 ? 1 : (way & 0xC0) == 0x80 ? -1 : 0);
                    walk(nes, st, section, first, x, y, out);
                    more = true;
                    break;
                }
        }
        // A path no way leads to: on the right of the screen before it.
        if (!more && st.loosePaths) {
            int number = 0;
            for (int sec = 0; sec + 1 < st.maxSections && !more; ++sec) {
                const uint8_t b = nes.prgRom(st.sections + static_cast<uint32_t>(sec));
                if (b == 0xFF) break;
                if (b != 0x00) {
                    number += (b & st.countMask) + 1;
                    continue;
                }
                const uint8_t next = nes.prgRom(st.sections + static_cast<uint32_t>(sec + 1));
                if (next == 0x00 || next == 0xFF || number >= st.maxScreens || placed(out, number)) continue;
                for (const Screen& s : out)
                    if (s.number == number - 1) {
                        walk(nes, st, sec + 1, number, s.x + 1, s.y, out);
                        more = true;
                        break;
                    }
            }
        }
    }
    return out;
}

void bounds(const std::vector<Screen>& screens, int& left, int& top, int& right, int& bottom) {
    left = top = right = bottom = 0;
    for (const Screen& s : screens)
        left = std::min(left, s.x), top = std::min(top, s.y), right = std::max(right, s.x + 1), bottom = std::max(bottom, s.y + 1);
}

bool readStage(const Nes& nes, const Stage& st, std::vector<LevelMap::Scene>& scenes) {
    const std::vector<Screen> screens = layout(nes, st);
    if (screens.empty()) return false;
    int left, top, right, bottom;
    bounds(screens, left, top, right, bottom);
    const int width = (right - left) * 256, height = (bottom - top) * kScreenHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (const Screen& s : screens) {
        const int x0 = (s.x - left) * 256, y0 = (s.y - top) * kScreenHeight;
        const uint8_t screen = nes.prgRom(st.list + static_cast<uint32_t>(s.number));
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 8; ++col) {
                const uint8_t block = nes.prgRom(st.screens + screen * 64u + static_cast<uint32_t>(row * 8 + col));
                for (int q = 0; q < 4; ++q) {
                    const uint8_t tile = nes.prgRom(st.blocks + block * 4u + static_cast<uint32_t>(q));
                    const int palette = nes.prgRom(st.palettes + tile) & 3;
                    for (int t = 0; t < 4; ++t) {
                        const int px = col * 32 + (q & 1) * 16 + (t & 1) * 8, py = row * 32 + (q >> 1) * 16 + (t >> 1) * 8;
                        if (py >= kScreenHeight) continue;
                        bgTile(nes, nes.prgRom(st.tiles + static_cast<uint32_t>(t) * 0x100 + tile), palette, pixels, width, x0 + px, y0 + py);
                    }
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, nes.ppu().colour(nes.ppu().memory(0x3F00)), st.name));
    return true;
}

// Where the screen being shown is, in the stage's picture: the screen's place in the list
// and the scroll.
bool stageCamera(const Nes& nes, const Stage& st, int number, int scrollX, int scrollY, LevelCamera& camera) {
    const std::vector<Screen> screens = layout(nes, st);
    int left, top, right, bottom;
    bounds(screens, left, top, right, bottom);
    for (const Screen& s : screens)
        if (s.number == number) {
            camera.level = st.name;
            camera.x = (s.x - left) * 256 + scrollX;
            camera.y = (s.y - top) * kScreenHeight + scrollY;
            camera.width = 256;
            camera.height = kScreenHeight;
            return true;
        }
    return false;
}

// ---- Mega Man 3.

constexpr uint16_t kMm3Stage = 0x0022;

bool isMegaMan3(const Nes& nes) {
    // The fixed bank's code that reads the sections (lda $AA40,y; and #$C0; cmp $10).
    static const uint8_t code[] = {0xB9, 0x40, 0xAA, 0x29, 0xC0, 0xC5, 0x10};
    if (nes.prgRomSize() != 0x40000) return false;
    for (size_t i = 0; i < sizeof code; ++i)
        if (nes.prgRom(0x3E37D + static_cast<uint32_t>(i)) != code[i]) return false;
    return true;
}

bool mm3Stage(const Nes& nes, Stage& st) {
    const int stage = nes.peek(kMm3Stage);
    if (stage >= 18) return false;
    static const char* const names[] = {"Needle Man", "Magnet Man", "Gemini Man", "Hard Man", "Top Man", "Snake Man", "Spark Man", "Shadow Man"};
    if (stage < 8) st.name = std::string("Fase de ") + names[stage];
    else if (stage < 12) st.name = std::string("Fase de Doc Robot (") + names[(0x7620 >> ((stage - 8) * 4)) & 0xF] + ")";
    else st.name = "Castillo de Wily " + std::to_string(stage - 11);
    const uint32_t data = static_cast<uint32_t>(stage) * 0x2000u, gfx = nes.prgRom(0x3C8B9 + static_cast<uint32_t>(stage)) * 0x2000u;
    st.list = data + 0xA00, st.sections = data + 0xA40;
    st.screens = gfx + 0xF00, st.blocks = gfx + 0x1700, st.tiles = gfx + 0x1B00, st.palettes = gfx + 0x1F00;
    st.maxScreens = 64;
    return true;
}

std::string mm3Name(Console& c) {
    Stage st;
    return mm3Stage(static_cast<Nes&>(c), st) ? st.name : std::string();
}

bool readMm3(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    return mm3Stage(nes, st) && readStage(nes, st, scenes);
}

bool mm3Camera(Console& c, LevelCamera& camera) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    if (!mm3Stage(nes, st)) return false;
    return stageCamera(nes, st, nes.peek(0x00F9), nes.peek(0x00FC), nes.peek(0x00FA), camera);
}

// ---- Mega Man 4.

constexpr uint16_t kMm4Stage = 0x0022;

bool isMegaMan4(const Nes& nes) {
    if (nes.prgRomSize() != 0x80000) return false;
    // Bright Man's first section, and his list's first screens.
    const uint32_t bright = 0x40000;
    return nes.prgRom(bright + 0x1530) == 0x23 && nes.prgRom(bright + 0x1531) == 0x22 && nes.prgRom(bright + 0x1501) == 0x01 &&
           nes.prgRom(bright + 0x1510) == 0x14;
}

bool mm4Stage(const Nes& nes, Stage& st) {
    const int stage = nes.peek(kMm4Stage);
    if (stage >= 16) return false;
    static const char* const names[] = {"Bright Man", "Toad Man", "Drill Man", "Pharaoh Man", "Ring Man", "Dust Man", "Dive Man", "Skull Man"};
    if (stage < 8) st.name = std::string("Fase de ") + names[stage];
    else if (stage < 12) st.name = "Castillo de Cossack " + std::to_string(stage - 7);
    else st.name = "Castillo de Wily " + std::to_string(stage - 11);
    const uint32_t base = 0x40000 + static_cast<uint32_t>(stage) * 0x2000u;
    st.tiles = base, st.palettes = base + 0x400, st.blocks = base + 0x500, st.screens = base + 0x900;
    st.list = base + 0x1500, st.sections = base + 0x1530, st.links = base + 0x1540;
    st.countMask = 0x0F, st.maxSections = 16, st.maxScreens = 48;
    return true;
}

std::string mm4Name(Console& c) {
    Stage st;
    return mm4Stage(static_cast<Nes&>(c), st) ? st.name : std::string();
}

bool readMm4(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    return mm4Stage(nes, st) && readStage(nes, st, scenes);
}

bool mm4Camera(Console& c, LevelCamera& camera) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    if (!mm4Stage(nes, st)) return false;
    return stageCamera(nes, st, nes.peek(0x00F9), nes.peek(0x00FC), nes.peek(0x00FA), camera);
}

// ---- Mega Man 5.

constexpr uint16_t kMm5Stage = 0x0027;

bool isMegaMan5(const Nes& nes) {
    if (nes.prgRomSize() != 0x40000) return false;
    // The table of the stages' banks of screens, and Gravity Man's first section.
    static const uint8_t banks[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 8, 12, 13, 14, 14};
    for (size_t i = 0; i < sizeof banks; ++i)
        if (nes.prgRom(0x3D4C2 + static_cast<uint32_t>(i)) != banks[i]) return false;
    return nes.prgRom(0x950) == 0x21 && nes.prgRom(0x951) == 0x61;
}

bool mm5Stage(const Nes& nes, Stage& st) {
    const int stage = nes.peek(kMm5Stage);
    if (stage >= 16) return false;
    static const char* const names[] = {"Gravity Man", "Wave Man", "Stone Man", "Gyro Man", "Star Man", "Charge Man", "Napalm Man", "Crystal Man"};
    if (stage < 8) st.name = std::string("Fase de ") + names[stage];
    else if (stage < 12) st.name = "Castillo de Proto Man " + std::to_string(stage - 7);
    else st.name = "Castillo de Wily " + std::to_string(stage - 11);
    const uint32_t base = static_cast<uint32_t>(stage) * 0x2000u, gfx = nes.prgRom(0x3D4C2 + static_cast<uint32_t>(stage)) * 0x2000u;
    st.list = base + 0x900, st.sections = base + 0x950, st.links = base + 0x9E0;
    st.tiles = gfx + 0xD00, st.palettes = gfx + 0x1100, st.blocks = gfx + 0x1200, st.screens = gfx + 0x1600;
    st.countMask = 0x1F, st.maxSections = 24, st.maxScreens = 80;
    st.linkScreenFirst = st.loosePaths = true;
    return true;
}

std::string mm5Name(Console& c) {
    Stage st;
    return mm5Stage(static_cast<Nes&>(c), st) ? st.name : std::string();
}

bool readMm5(Console& c, std::vector<LevelMap::Scene>& scenes) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    return mm5Stage(nes, st) && readStage(nes, st, scenes);
}

bool mm5Camera(Console& c, LevelCamera& camera) {
    Stage st;
    const Nes& nes = static_cast<Nes&>(c);
    if (!mm5Stage(nes, st)) return false;
    return stageCamera(nes, st, nes.peek(0x00F9), nes.peek(0x00FC), nes.peek(0x00FA), camera);
}

// ---- Mega Man 6.
//
// The stage (0051) is a strip of up to 32 screens of 8x8 blocks, a row of the strip every
// 100 bytes (the screens' rows one after another), at the address that two tables in the
// fixed bank give (DF31, DF41) in the 8 KB bank that a third one gives (DF21); the blocks,
// patterns and palettes, as in Mega Man 3, in the bank of another (DF51), at the pages of two
// more (DF71 the blocks, DF61 the patterns, the palettes 4 pages after them).
//
// The screens follow one another to the right, but for those an object of the stage's
// (bank 3A: a list per stage of their screens, x, y and kinds) of kind 80 joins otherwise:
// its y is a script (bank 39, at 82EB and 836B) with the ways out of its screen, each its
// kind (1: down to the next screen, 2: up to the next, 3: down to the one before, 4: up to
// the one before, 5: right, 6: left) and maybe another screen (80 set) to count from.

constexpr uint16_t kMm6Stage = 0x0051;
constexpr uint32_t kMm6Fixed = 0x7C000, kMm6Objects = 0x74000, kMm6Scripts = 0x72000;

bool isMegaMan6(const Nes& nes) {
    if (nes.prgRomSize() != 0x80000) return false;
    // The code that takes the stage's strip (lda $DF31,y; sta $52; lda $DF41,y; sta $53).
    static const uint8_t code[] = {0xB9, 0x31, 0xDF, 0x85, 0x52, 0xB9, 0x41, 0xDF, 0x85, 0x53};
    for (size_t i = 0; i < sizeof code; ++i)
        if (nes.prgRom(0x7DC01 + static_cast<uint32_t>(i)) != code[i]) return false;
    return true;
}

uint8_t mm6Fixed(const Nes& nes, uint16_t cpu) { return nes.prgRom(kMm6Fixed + (cpu - 0xC000u)); }

std::string mm6StageName(int stage) {
    static const char* const names[] = {"Blizzard Man", "Wind Man", "Plant Man", "Flame Man", "Yamato Man", "Knight Man", "Tomahawk Man", "Centaur Man"};
    if (stage < 8) return std::string("Fase de ") + names[stage];
    if (stage < 12) return "Fortaleza de Mr. X " + std::to_string(stage - 7);
    return "Castillo de Wily " + std::to_string(stage - 11);
}

int mm6Stage(const Nes& nes) {
    const int stage = nes.peek(kMm6Stage);
    return stage < 16 ? stage : -1;
}

// Each screen's place, in screens; -1 for those not in the stage.
std::vector<std::pair<int, int>> mm6Layout(const Nes& nes, int stage, int& count) {
    const uint32_t list = kMm6Objects + ((nes.prgRom(kMm6Objects + 0xBF + static_cast<uint32_t>(stage)) |
                                          nes.prgRom(kMm6Objects + 0xCF + static_cast<uint32_t>(stage)) << 8) -
                                         0x8000u);
    const uint32_t n = nes.prgRom(kMm6Objects + 0xDF + static_cast<uint32_t>(stage));
    struct Way {
        int from, dx, dy, to;
    };
    std::vector<Way> ways;
    count = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const int screen = nes.prgRom(list + 1 + i);
        if (screen >= 32) continue;
        count = std::max(count, screen + 1);
    }
    for (uint32_t i = 0; i < n; ++i) {
        const int screen = nes.prgRom(list + 1 + i);
        if (screen >= 32 || nes.prgRom(list + 4 + 3 * n + i) != 0x80) continue;
        const uint32_t script = nes.prgRom(list + 3 + 2 * n + i);
        if (script >= 0x80) continue;
        const uint32_t at = kMm6Scripts + ((nes.prgRom(kMm6Scripts + 0x2EB + script) | nes.prgRom(kMm6Scripts + 0x36B + script) << 8) - 0x8000u);
        uint32_t j = ((nes.prgRom(at) & 0x80) ? 3 : 1) + 2;
        for (int k = 0; k < 8; ++k) {
            const int kind = nes.prgRom(at + j);
            if (kind == 0 || kind > 6) break;
            j += 3;
            int base = screen;
            if (nes.prgRom(at + j) & 0x80) base = nes.prgRom(at + j++) & 0x7F;
            static const int dx[] = {0, 0, 0, 0, 0, 1, -1}, dy[] = {0, 1, -1, 1, -1, 0, 0}, step[] = {0, 1, 1, -1, -1, 1, -1};
            const int to = base + step[kind];
            if (to < 0 || to >= count) continue;
            ways.push_back({screen, dx[kind], dy[kind], to});
            ways.push_back({to, -dx[kind], -dy[kind], screen});
        }
    }
    auto joined = [&](int a, int b) {
        for (const Way& w : ways)
            if (w.from == a && w.to == b) return true;
        return false;
    };
    std::vector<std::pair<int, int>> at(static_cast<size_t>(count), {-1000, -1000});
    std::vector<bool> placed(static_cast<size_t>(count), false);
    auto taken = [&](int x, int y) {
        for (int s = 0; s < count; ++s)
            if (placed[s] && at[s].first == x && at[s].second == y) return true;
        return false;
    };
    auto put = [&](int s, int x, int y) {
        if (placed[s] || taken(x, y)) return false;
        at[s] = {x, y}, placed[s] = true;
        return true;
    };
    if (count == 0) return at;
    put(0, 0, 0);
    // The objects' ways first, then a screen after another to the right where none joins them.
    for (bool more = true; more;) {
        more = false;
        for (bool grew = true; grew;) {
            grew = false;
            for (const Way& w : ways)
                if (placed[w.from] && put(w.to, at[w.from].first + w.dx, at[w.from].second + w.dy)) grew = true;
        }
        for (int s = 0; s + 1 < count && !more; ++s) {
            if (joined(s, s + 1)) continue;
            if (placed[s] && put(s + 1, at[s].first + 1, at[s].second)) more = true;
            else if (placed[s + 1] && put(s, at[s + 1].first - 1, at[s + 1].second)) more = true;
        }
    }
    for (int s = 0; s < count; ++s)
        if (!placed[s]) at[s] = {-1000, -1000};
    return at;
}

void mm6Bounds(const std::vector<std::pair<int, int>>& at, int& left, int& top, int& right, int& bottom) {
    left = top = 1000, right = bottom = -1000;
    for (const auto& [x, y] : at)
        if (x > -1000) left = std::min(left, x), top = std::min(top, y), right = std::max(right, x + 1), bottom = std::max(bottom, y + 1);
}

std::string mm6Name(Console& c) {
    const int stage = mm6Stage(static_cast<Nes&>(c));
    return stage < 0 ? std::string() : mm6StageName(stage);
}

bool readMm6(Console& c, std::vector<LevelMap::Scene>& scenes) {
    const Nes& nes = static_cast<Nes&>(c);
    const int stage = mm6Stage(nes);
    if (stage < 0) return false;
    int count = 0;
    const std::vector<std::pair<int, int>> at = mm6Layout(nes, stage, count);
    if (count == 0) return false;
    int left, top, right, bottom;
    mm6Bounds(at, left, top, right, bottom);
    const uint16_t s = static_cast<uint16_t>(stage);
    const uint32_t strip = mm6Fixed(nes, 0xDF21 + s) * 0x2000u + ((mm6Fixed(nes, 0xDF41 + s) << 8 | mm6Fixed(nes, 0xDF31 + s)) & 0x1FFFu);
    const uint32_t gfx = mm6Fixed(nes, 0xDF51 + s) * 0x2000u;
    const uint32_t tiles = gfx + ((mm6Fixed(nes, 0xDF61 + s) << 8) & 0x1FFFu), palettes = tiles + 0x400;
    const uint32_t blocks = gfx + ((mm6Fixed(nes, 0xDF71 + s) << 8) & 0x1FFFu);
    const int width = (right - left) * 256, height = (bottom - top) * kScreenHeight;
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
    for (int n = 0; n < count; ++n) {
        if (at[n].first == -1000) continue;
        const int x0 = (at[n].first - left) * 256, y0 = (at[n].second - top) * kScreenHeight;
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 8; ++col) {
                const uint8_t block = nes.prgRom(strip + static_cast<uint32_t>(row * 0x100 + n * 8 + col));
                for (int q = 0; q < 4; ++q) {
                    const uint8_t tile = nes.prgRom(blocks + block * 4u + static_cast<uint32_t>(q));
                    const int palette = nes.prgRom(palettes + tile) & 3;
                    for (int t = 0; t < 4; ++t) {
                        const int px = col * 32 + (q & 1) * 16 + (t & 1) * 8, py = row * 32 + (q >> 1) * 16 + (t >> 1) * 8;
                        if (py >= kScreenHeight) continue;
                        bgTile(nes, nes.prgRom(tiles + static_cast<uint32_t>(t) * 0x100 + tile), palette, pixels, width, x0 + px, y0 + py);
                    }
                }
            }
    }
    scenes.push_back(gameScene(std::move(pixels), width, height, nes.ppu().colour(nes.ppu().memory(0x3F00)), mm6StageName(stage)));
    return true;
}

// The screen being shown (0057), how far it is scrolled to the right (0056) and down (0058).
bool mm6Camera(Console& c, LevelCamera& camera) {
    const Nes& nes = static_cast<Nes&>(c);
    const int stage = mm6Stage(nes);
    if (stage < 0) return false;
    int count = 0;
    const std::vector<std::pair<int, int>> at = mm6Layout(nes, stage, count);
    const int screen = nes.peek(0x0057);
    if (screen >= count || at[screen].first == -1000) return false;
    int left, top, right, bottom;
    mm6Bounds(at, left, top, right, bottom);
    const int y = nes.peek(0x0058);
    camera.level = mm6StageName(stage);
    camera.x = (at[screen].first - left) * 256 + nes.peek(0x0056);
    camera.y = (at[screen].second - top) * kScreenHeight + (y < kScreenHeight ? y : 0);
    camera.width = 256;
    camera.height = kScreenHeight;
    return true;
}

}  // namespace

const LevelGame kMegaMan6 = {
    "Mega Man 6",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMegaMan6(*nes);
    },
    mm6Name,
    readMm6,
    mm6Camera,
};

const LevelGame kMegaMan5 = {
    "Mega Man 5",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMegaMan5(*nes);
    },
    mm5Name,
    readMm5,
    mm5Camera,
};

const LevelGame kMegaMan4 = {
    "Mega Man 4",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMegaMan4(*nes);
    },
    mm4Name,
    readMm4,
    mm4Camera,
};

const LevelGame kMegaMan3 = {
    "Mega Man 3",
    [](Console& c) {
        const Nes* nes = dynamic_cast<const Nes*>(&c);
        return nes && isMegaMan3(*nes);
    },
    mm3Name,
    readMm3,
    mm3Camera,
};

}  // namespace plumnin
