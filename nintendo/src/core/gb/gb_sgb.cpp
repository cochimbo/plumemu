#include "gb_sgb.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace plumnin::gb {

namespace {

// The commands (the packet's first byte, shifted right by 3).
enum : uint8_t {
    PAL01 = 0x00, PAL23 = 0x01, PAL03 = 0x02, PAL12 = 0x03, ATTR_BLK = 0x04, ATTR_LIN = 0x05, ATTR_DIV = 0x06,
    ATTR_CHR = 0x07, PAL_SET = 0x0A, PAL_TRN = 0x0B, MLT_REQ = 0x11, CHR_TRN = 0x13, PCT_TRN = 0x14, ATTR_TRN = 0x15,
    ATTR_SET = 0x16, MASK_EN = 0x17,
};

// What a TRN command is waiting to read from the screen.
enum Dest : uint8_t { LowTiles, HighTiles, BorderData, Palettes, Attributes };

constexpr int kPacketBits = 16 * 8;

uint16_t word(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

}  // namespace

void Sgb::reset(bool sgb2, const uint8_t* header) {
    sgb2_ = sgb2;
    std::memset(command_, 0, sizeof command_);
    writeIndex_ = 0;
    readyForWrite_ = readyForStop_ = false;
    players_ = 1;
    current_ = 0;
    mask_ = 0;
    countdown_ = dest_ = 0;
    std::memset(ram_, 0, sizeof ram_);
    std::memset(attr_, 0, sizeof attr_);
    std::memset(files_, 0, sizeof files_);
    std::memset(tiles_, 0, sizeof tiles_);
    std::memset(map_, 0, sizeof map_);
    std::memset(borderPal_, 0, sizeof borderPal_);
    customBorder_ = false;
    haveFrozen_ = false;
    lastSel_ = 3;
    // The palette the Super Game Boy gives the game (all four the same until it sends its own).
    const int index = sgbDefaultFor(header);
    for (int p = 0; p < 4; ++p)
        for (int c = 0; c < 4; ++c) palettes_[p * 4 + c] = sgbBuiltInWord(index, c);
    refresh();
}

void Sgb::setForced(bool on, const Shades& shades) {
    forced_ = on;
    forcedShades_ = shades;
    refresh();
}

void Sgb::refresh() {
    for (int i = 0; i < 16; ++i) colours_[i] = forced_ ? forcedShades_[static_cast<size_t>(i & 3)] : rgb15(palettes_[i]);
}

void Sgb::palettesFrom(int first, int second) {
    if (forced_) return;
    // Colour 0 is shared by the four palettes.
    for (int p = 0; p < 4; ++p) palettes_[p * 4] = word(&command_[1]);
    for (int i = 0; i < 3; ++i) {
        palettes_[first * 4 + i + 1] = word(&command_[3 + i * 2]);
        palettes_[second * 4 + i + 1] = word(&command_[9 + i * 2]);
    }
    refresh();
}

void Sgb::loadFile(int index) {
    if (index > 0x2C) return;
    uint8_t* out = attr_;
    for (int i = 0; i < 90; ++i) {
        uint8_t byte = files_[index * 90 + i];
        for (int j = 0; j < 4; ++j) {
            *out++ = static_cast<uint8_t>(byte >> 6);
            byte = static_cast<uint8_t>(byte << 2);
        }
    }
}

void Sgb::command() {
    const uint8_t id = command_[0] >> 3;
    // The header the game sends first (0xF1, 0xF3...): this reads the cartridge's own.
    if ((command_[0] & 0xF1) == 0xF1) return;
    if ((command_[0] & 7) == 0) return;
    switch (id) {
        case PAL01: palettesFrom(0, 1); break;
        case PAL23: palettesFrom(2, 3); break;
        case PAL03: palettesFrom(0, 3); break;
        case PAL12: palettesFrom(1, 2); break;
        case ATTR_BLK: {
            const int count = command_[1];
            if (count > 0x12) return;
            for (int i = 0; i < count; ++i) {
                const uint8_t* d = &command_[2 + i * 6];
                if (2 + i * 6 + 6 > static_cast<int>(sizeof command_)) break;
                bool inside = d[0] & 1, middle = d[0] & 2, outside = d[0] & 4;
                const int insidePal = d[1] & 3;
                int middlePal = (d[1] >> 2) & 3;
                const int outsidePal = (d[1] >> 4) & 3;
                if (inside && !middle && !outside) {
                    middle = true;
                    middlePal = insidePal;
                } else if (outside && !middle && !inside) {
                    middle = true;
                    middlePal = outsidePal;
                }
                const int left = d[2] & 0x1F, top = d[3] & 0x1F, right = d[4] & 0x1F, bottom = d[5] & 0x1F;
                for (int y = 0; y < 18; ++y)
                    for (int x = 0; x < 20; ++x) {
                        uint8_t& cell = attr_[x + 20 * y];
                        if (x < left || x > right || y < top || y > bottom) {
                            if (outside) cell = static_cast<uint8_t>(outsidePal);
                        } else if (x > left && x < right && y > top && y < bottom) {
                            if (inside) cell = static_cast<uint8_t>(insidePal);
                        } else if (middle) {
                            cell = static_cast<uint8_t>(middlePal);
                        }
                    }
            }
            break;
        }
        case ATTR_CHR: {
            int x = command_[1], y = command_[2];
            const int count = word(&command_[3]), direction = command_[5];
            if (x >= 20 || y >= 18) break;
            for (int i = 0; i < count && 6 + i / 4 < static_cast<int>(sizeof command_); ++i) {
                attr_[x + 20 * y] = (command_[6 + i / 4] >> (((~i) & 3) << 1)) & 3;
                if (direction) {
                    if (++y == 18) {
                        y = 0;
                        if (++x == 20) break;
                    }
                } else if (++x == 20) {
                    x = 0;
                    if (++y == 18) break;
                }
            }
            break;
        }
        case ATTR_LIN: {
            const int count = command_[1];
            for (int i = 0; i < count && 2 + i < static_cast<int>(sizeof command_); ++i) {
                const uint8_t d = command_[2 + i];
                const bool horizontal = d & 0x80;
                const uint8_t palette = (d >> 5) & 3;
                const int line = d & 0x1F;
                if (horizontal) {
                    if (line > 17) continue;
                    for (int x = 0; x < 20; ++x) attr_[x + 20 * line] = palette;
                } else {
                    if (line > 19) continue;
                    for (int y = 0; y < 18; ++y) attr_[line + 20 * y] = palette;
                }
            }
            break;
        }
        case ATTR_DIV: {
            const uint8_t high = command_[1] & 3, low = (command_[1] >> 2) & 3, middle = (command_[1] >> 4) & 3;
            const bool horizontal = command_[1] & 0x40;
            const int line = command_[2] & 0x1F;
            for (int y = 0; y < 18; ++y)
                for (int x = 0; x < 20; ++x) {
                    const int v = horizontal ? y : x;
                    attr_[x + 20 * y] = v < line ? low : v == line ? middle : high;
                }
            break;
        }
        case PAL_SET: {
            if (!forced_) {
                for (int p = 0; p < 4; ++p) {
                    const int n = command_[1 + p * 2] + (command_[2 + p * 2] & 1) * 0x100;
                    // The four palettes' shared colour 0 is the first one's.
                    for (int c = 0; c < 4; ++c) palettes_[p * 4 + c] = ram_[n * 4 + c];
                }
                for (int p = 1; p < 4; ++p) palettes_[p * 4] = palettes_[0];
                refresh();
            }
            if (command_[9] & 0x80) loadFile(command_[9] & 0x3F);
            if (command_[9] & 0x40) mask_ = 0;
            break;
        }
        case PAL_TRN: countdown_ = 3; dest_ = Palettes; break;
        case CHR_TRN: countdown_ = 3; dest_ = (command_[1] & 1) ? HighTiles : LowTiles; break;
        case PCT_TRN: countdown_ = 3; dest_ = BorderData; break;
        case ATTR_TRN: countdown_ = 3; dest_ = Attributes; break;
        case ATTR_SET:
            loadFile(command_[1] & 0x3F);
            if (command_[1] & 0x40) mask_ = 0;
            break;
        case MASK_EN: mask_ = command_[1] & 3; break;
        case MLT_REQ:
            players_ = static_cast<uint8_t>((command_[1] & 3) + 1);
            if (players_ == 3) ++current_;  // the glitch of the real thing
            current_ &= static_cast<uint8_t>(players_ - 1);
            break;
        default: break;  // sounds, the SNES's own memory (DATA_SND, JUMP...): nothing to do here
    }
}

void Sgb::write(uint8_t value) {
    const int length = command_[0] & 7 ? command_[0] & 7 : 1;
    int size = length * kPacketBits;
    if ((command_[0] & 0xF1) == 0xF1) size = kPacketBits;
    const uint8_t old = lastSel_;
    const uint8_t sel = (value >> 4) & 3;
    lastSel_ = sel;

    // The second pad (and the next ones) is read after P15 goes high.
    if ((value & 0x20) != 0 && (old & 2) == 0 && (players_ & 1) == 0) current_ = (current_ + 1) & (players_ - 1);

    switch (sel) {
        case 3:
            if (old == 0) {
                readyForWrite_ = true;
            } else if (old == 1 || old == 2) {
                if (!readyForWrite_) break;
                if (readyForStop_) {
                    // The stop bit ends the packet; a command is done when its packets are all in.
                    if (writeIndex_ == size) {
                        command();
                        writeIndex_ = 0;
                        std::memset(command_, 0, sizeof command_);
                    }
                    readyForWrite_ = readyForStop_ = false;
                } else if (writeIndex_ < sizeof command_ * 8) {
                    if (old == 1) command_[writeIndex_ / 8] |= static_cast<uint8_t>(1 << (writeIndex_ & 7));
                    ++writeIndex_;
                    if ((writeIndex_ & (kPacketBits - 1)) == 0) readyForStop_ = true;
                }
            }
            break;
        case 0:
            // A reset pulse: a new packet.
            readyForWrite_ = false;
            if ((writeIndex_ & (kPacketBits - 1)) != 0 || writeIndex_ == 0 || readyForStop_) {
                writeIndex_ = 0;
                std::memset(command_, 0, sizeof command_);
                readyForStop_ = false;
            }
            break;
        default: break;  // the bit's value: counted when the lines go high again
    }
}

void Sgb::endFrame(const uint8_t* shades) {
    if (!countdown_ || --countdown_ != 0) return;
    // The game drew data as tiles on its screen: 256 tiles of 16 bytes, 4096 bytes.
    uint8_t data[4096];
    for (int tile = 0; tile < 256; ++tile) {
        const int tx = (tile % 20) * 8, ty = (tile / 20) * 8;
        for (int y = 0; y < 8; ++y) {
            uint8_t lo = 0, hi = 0;
            for (int x = 0; x < 8; ++x) {
                const int shade = shades[(tx + x) + (ty + y) * 160] & 3;
                if (shade & 1) lo = static_cast<uint8_t>(lo | 0x80 >> x);
                if (shade & 2) hi = static_cast<uint8_t>(hi | 0x80 >> x);
            }
            data[tile * 16 + y * 2] = lo;
            data[tile * 16 + y * 2 + 1] = hi;
        }
    }
    switch (dest_) {
        case LowTiles: std::memcpy(pendingTiles_, data, 4096); break;
        case HighTiles: std::memcpy(pendingTiles_ + 4096, data, 4096); break;
        case Palettes:
            for (int i = 0; i < 512 * 4; ++i) ram_[i] = word(&data[i * 2]);
            break;
        case Attributes: std::memcpy(files_, data, sizeof files_); break;
        case BorderData:
            for (int i = 0; i < 32 * 32; ++i) pendingMap_[i] = word(&data[i * 2]);
            for (int i = 0; i < 64; ++i) pendingPal_[i] = word(&data[2048 + i * 2]);
            // The tiles went first (CHR_TRN) and the map last: the border is complete.
            std::memcpy(tiles_, pendingTiles_, sizeof tiles_);
            std::memcpy(map_, pendingMap_, sizeof map_);
            std::memcpy(borderPal_, pendingPal_, sizeof borderPal_);
            customBorder_ = true;
            break;
        default: break;
    }
}

void Sgb::compose(plum::VideoFrame& f) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    constexpr int stride = plum::VideoFrame::kMaxWidth;
    uint32_t* out = f.rgba.data();

    // The game's screen, under the mask.
    if (mask_ == 1 && haveFrozen_) {
        for (int y = 0; y < 144; ++y)
            std::memcpy(&out[(kGameY + y) * stride + kGameX], &frozen_[y * 160], 160 * sizeof(uint32_t));
    } else if (mask_ == 2 || mask_ == 3) {
        const uint32_t c = mask_ == 2 ? 0xFF000000u : colours_[0];
        for (int y = 0; y < 144; ++y)
            std::fill_n(&out[(kGameY + y) * stride + kGameX], 160, c);
    } else {
        for (int y = 0; y < 144; ++y)
            std::memcpy(&frozen_[y * 160], &out[(kGameY + y) * stride + kGameX], 160 * sizeof(uint32_t));
        haveFrozen_ = true;
    }

    auto put = [&](int x, int y, uint32_t c) {
        const size_t i = static_cast<size_t>(y) * stride + static_cast<size_t>(x);
        f.rgba[i] = f.planeB[i] = c;
        f.info[i] = f.planeBInfo[i] = Pixel{1, Layer::Back, false, Shade::Normal, 0};
    };
    auto inGame = [](int x, int y) { return x >= kGameX && x < kGameX + 160 && y >= kGameY && y < kGameY + 144; };

    if (!customBorder_) {
        // The Super Game Boy's own border is Nintendo's artwork: a plain frame stands in for it.
        const uint32_t base = sgb2_ ? 0xFF2C3C4C : 0xFF3A3450;
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x) {
                if (inGame(x, y)) continue;
                const int dx = std::min(std::abs(x - (kGameX - 1)), std::abs(x - (kGameX + 160))),
                          dy = std::min(std::abs(y - (kGameY - 1)), std::abs(y - (kGameY + 144)));
                const int edge = std::min(x, std::min(y, std::min(kWidth - 1 - x, kHeight - 1 - y)));
                uint32_t c = base;
                if (edge < 2) c = 0xFF14101C;
                else if (edge < 4) c = 0xFF70688C;
                else if (std::min(dx, dy) < 2 && x >= kGameX - 2 && x < kGameX + 162 && y >= kGameY - 2 && y < kGameY + 146)
                    c = 0xFF14101C;
                else if ((x / 8 + y / 8) % 2 == 0) c = 0xFF000000u | ((base & 0xFEFEFE) + 0x080808);
                put(x, y, c);
            }
        return;
    }

    uint32_t border[64];
    for (int i = 0; i < 64; ++i) border[i] = rgb15(borderPal_[i]);
    for (int ty = 0; ty < 28; ++ty)
        for (int tx = 0; tx < 32; ++tx) {
            const uint16_t tile = map_[tx + ty * 32];
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) {
                    const int px = tx * 8 + x, py = ty * 8 + y;
                    if (inGame(px, py)) continue;
                    if (tile & 0x300) {  // not a tile of the border
                        put(px, py, colours_[0]);
                        continue;
                    }
                    const int fx = (tile & 0x4000) ? 0 : 7, fy = (tile & 0x8000) ? 7 : 0;
                    const int base = (tile & 0xFF) * 32 + (y ^ fy) * 2;
                    const uint8_t bit = static_cast<uint8_t>(1 << (x ^ fx));
                    const int colour = ((tiles_[base] & bit) ? 1 : 0) | ((tiles_[base + 1] & bit) ? 2 : 0) |
                                       ((tiles_[base + 16] & bit) ? 4 : 0) | ((tiles_[base + 17] & bit) ? 8 : 0);
                    put(px, py, colour == 0 ? colours_[0] : border[colour + ((tile >> 10) & 3) * 16]);
                }
        }
}

}  // namespace plumnin::gb
