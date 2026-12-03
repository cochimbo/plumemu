// The Vectrex's bus, its analog side (the beam), its picture, sound and controllers.
#include "vectrex.h"

#include <algorithm>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumvec {

namespace {
// The picture's light: each line's dots get its brightness times this, a dot standing still
// more the longer the beam stays; what the screen holds keeps this much (of 256) a frame.
constexpr int32_t kLineGain = 6;
constexpr int32_t kKeep = 64;
// The faint light of the overlay's art (of 255), as the room's light shows it.
constexpr int32_t kAmbient = 28;
}  // namespace

const Vectrex::StateFormat Vectrex::kStateFormat{0x53585650 /* "PVXS" */, 1, 1u << 20, 1};

Vectrex::Vectrex() : frame_(std::make_unique<plum::VideoFrame>()) {
    plum::VideoFrame& f = *frame_;
    f.width = kWidth;
    f.height = kHeight;
    f.aspectLines = kHeight;
    f.screenAspect = static_cast<float>(kWidth) / kHeight;
    f.oneBackground = true;
    render();
}

bool Vectrex::setBios(std::vector<uint8_t> bios, std::string* error) {
    if (bios.size() != kBiosSize && bios.size() != kBiosSize / 2) {
        if (error) *error = plum::tr("la BIOS de la Vectrex tiene que ser de 8 KB (o de 4 KB, sin Mine Storm)");
        return false;
    }
    // A dump of the executive alone (4 KB, without Mine Storm) is seen twice, as a 4 KB chip
    // in the 8 KB socket would be.
    halfBios_ = bios.size() == kBiosSize / 2;
    if (halfBios_) {
        const std::vector<uint8_t> half = bios;
        bios.insert(bios.end(), half.begin(), half.end());
    }
    bios_ = std::move(bios);
    if (loaded()) powerCycle();
    return true;
}

bool Vectrex::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.empty() || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de Vectrex");
        return false;
    }
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    rom_ = std::move(data);
    powerCycle();
    return true;
}

bool Vectrex::callsMineStorm() const {
    // A JSR or JMP (extended) into 0xE000-0xEFFF: Fortress of Narzod's way of using Mine
    // Storm's routines and tables.
    for (size_t i = 0; i + 2 < rom_.size(); ++i)
        if ((rom_[i] == 0xBD || rom_[i] == 0x7E) && (rom_[i + 1] & 0xF0) == 0xE0) return true;
    return false;
}

std::string Vectrex::title() const {
    // "g GCE 1982", 0x80, the music's address, then each line of the title: its height,
    // width, y and x, its text and 0x80; a 0 ends them.
    size_t i = 0;
    while (i < rom_.size() && i < 32 && rom_[i] != 0x80) ++i;
    if (i >= rom_.size() || rom_[i] != 0x80) return {};
    i += 3;
    std::string title;
    for (int line = 0; line < 4 && i + 4 < rom_.size() && rom_[i] != 0; ++line) {
        i += 4;
        std::string text;
        while (i < rom_.size() && rom_[i] != 0x80 && text.size() < 40) {
            const uint8_t c = rom_[i++];
            if (c >= 0x20 && c < 0x7F) text += static_cast<char>(c);
        }
        ++i;
        while (!text.empty() && text.back() == ' ') text.pop_back();
        while (!text.empty() && text.front() == ' ') text.erase(text.begin());
        if (text.empty()) continue;
        if (!title.empty()) title += ' ';
        title += text;
    }
    return title;
}

void Vectrex::setOverlay(const std::vector<uint32_t>& pixels, int width, int height) {
    overlay_.clear();
    if (width <= 0 || height <= 0 || pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) return;
    overlay_.assign(static_cast<size_t>(kWidth) * kHeight, 0);
    // Each dot of the screen: the mean of the overlay's dots it covers.
    for (int y = 0; y < kHeight; ++y) {
        const int sy0 = y * height / kHeight, sy1 = std::max(sy0 + 1, (y + 1) * height / kHeight);
        for (int x = 0; x < kWidth; ++x) {
            const int sx0 = x * width / kWidth, sx1 = std::max(sx0 + 1, (x + 1) * width / kWidth);
            uint64_t sum[4] = {};
            int n = 0;
            for (int sy = sy0; sy < sy1; ++sy)
                for (int sx = sx0; sx < sx1; ++sx, ++n) {
                    const uint32_t p = pixels[static_cast<size_t>(sy) * static_cast<size_t>(width) + static_cast<size_t>(sx)];
                    for (int c = 0; c < 4; ++c) sum[c] += (p >> (c * 8)) & 0xFF;
                }
            uint32_t p = 0;
            for (int c = 0; c < 4; ++c) p |= static_cast<uint32_t>(sum[c] / static_cast<uint64_t>(n)) << (c * 8);
            overlay_[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)] = p;
        }
    }
}

void Vectrex::reset() {
    via_.reset();
    psg_.reset();
    xsh_ = rsh_ = ysh_ = 0x80;
    zsh_ = dacSound_ = 0;
    curX_ = kBeamWidth / 2;
    curY_ = kBeamHeight / 2;
    vectoring_ = false;
    vx0_ = vy0_ = vx1_ = vy1_ = vdx_ = vdy_ = vz_ = vcycles_ = 0;
    psgAddress_ = 0;
    cycles_ = 0;
    if (!bios_.empty()) cpu_.reset();
    forgetLoadedThumbnail();
}

void Vectrex::powerCycle() {
    // Cleared, the RAM does not hold the BIOS's mark of a warm start: it shows its title.
    std::memset(ram_, 0, sizeof ram_);
    std::fill(glow_.begin(), glow_.end(), 0);
    reset();
}

uint8_t Vectrex::buttons() const { return buttons_; }

uint8_t Vectrex::read(uint16_t a) {
    if (a < 0x8000) return a < rom_.size() ? rom_[a] : 0xFF;
    if (a >= 0xE000) return bios_.empty() ? 0xFF : bios_[a - 0xE000u];
    if (a < 0xC000) return 0xFF;
    // A11 picks the RAM, A12 the VIA (from 0xD800 both answer).
    uint8_t v = 0xFF;
    if (a & 0x800) v &= ram_[a & 0x3FF];
    if (a & 0x1000) {
        const uint8_t orb = via_.orb();
        const uint8_t jsh = jch_[(orb >> 1) & 3];
        const uint8_t compare = jsh > xsh_ ? 0x20 : 0x00;  // the stick above the DAC
        const uint8_t psg = psgAddress_ == 14 ? buttons() : psg_.reg(psgAddress_);
        v &= via_.read(a & 15, compare, (orb & 0x18) == 0x08, psg);
    }
    return v;
}

void Vectrex::write(uint16_t a, uint8_t v) {
    if (a < 0xC000 || a >= 0xE000) return;  // the cartridge and the BIOS
    if (a & 0x800) ram_[a & 0x3FF] = v;
    if (a & 0x1000) {
        const int reg = a & 15;
        via_.write(reg, v);
        if (reg == 0 || reg == 1 || reg == 15) {
            analogUpdate();
            psgUpdate();
        }
    }
}

void Vectrex::analogUpdate() {
    const uint8_t orb = via_.orb();
    xsh_ = via_.ora() ^ 0x80;
    if (orb & 1) return;  // the multiplexer is off
    switch ((orb >> 1) & 3) {
    case 0: ysh_ = xsh_; break;
    case 1: rsh_ = xsh_; break;
    case 2: zsh_ = xsh_ > 0x80 ? xsh_ - 0x80 : 0; break;
    default: dacSound_ = xsh_ - 0x80; break;
    }
}

void Vectrex::psgUpdate() {
    const uint8_t orb = via_.orb(), ora = via_.ora();
    switch (orb & 0x18) {
    case 0x10:  // BDIR: write
        if (psgAddress_ != 14) {
            psg_.select(psgAddress_);
            psg_.write(ora);
        }
        break;
    case 0x18:  // BDIR and BC1: latch the address
        if ((ora & 0xF0) == 0) psgAddress_ = ora & 0x0F;
        break;
    default: break;
    }
}

void Vectrex::endVector() {
    if (lines_.size() < 20000) lines_.push_back({vx0_, vy0_, vx1_, vy1_, vz_, vcycles_});
}

void Vectrex::beamStep() {
    const bool blankOff = via_.beam();
    int32_t dx, dy;
    if (via_.zero()) {
        // /ZERO pulls the beam to the middle at once.
        dx = kBeamWidth / 2 - curX_;
        dy = kBeamHeight / 2 - curY_;
    } else if (via_.ramp()) {
        dx = xsh_ - rsh_;
        dy = rsh_ - ysh_;
    } else {
        dx = dy = 0;
    }
    const bool inside = curX_ >= 0 && curX_ < kBeamWidth && curY_ >= 0 && curY_ < kBeamHeight;
    if (!vectoring_) {
        if (blankOff && inside) {
            vectoring_ = true;
            vx0_ = vx1_ = curX_;
            vy0_ = vy1_ = curY_;
            vdx_ = dx, vdy_ = dy, vz_ = zsh_, vcycles_ = 0;
        }
    } else if (!blankOff) {
        vectoring_ = false;
        endVector();
    } else if (dx != vdx_ || dy != vdy_ || zsh_ != vz_) {
        // The beam turns or changes its brightness: a new line from here.
        endVector();
        if (inside) {
            vx0_ = vx1_ = curX_;
            vy0_ = vy1_ = curY_;
            vdx_ = dx, vdy_ = dy, vz_ = zsh_, vcycles_ = 0;
        } else {
            vectoring_ = false;
        }
    }
    curX_ += dx;
    curY_ += dy;
    if (vectoring_) {
        ++vcycles_;
        if (curX_ >= 0 && curX_ < kBeamWidth && curY_ >= 0 && curY_ < kBeamHeight) {
            vx1_ = curX_;
            vy1_ = curY_;
        }
    }
}

void Vectrex::setPads(const plum::PadState& one, const plum::PadState& two) {
    const plum::PadState* p[2] = {&one, &two};
    uint8_t b = 0xFF;
    for (int i = 0; i < 2; ++i) {
        jch_[i * 2] = p[i]->left ? 0x00 : p[i]->right ? 0xFF : 0x80;
        jch_[i * 2 + 1] = p[i]->up ? 0xFF : p[i]->down ? 0x00 : 0x80;
        const bool button[4] = {p[i]->y, p[i]->x, p[i]->b, p[i]->a};
        for (int k = 0; k < 4; ++k)
            if (button[k]) b &= static_cast<uint8_t>(~(1 << (i * 4 + k)));
    }
    buttons_ = b;
}

void Vectrex::runFrame() {
    lines_.clear();
    if (loaded() && !bios_.empty()) {
        while (cycles_ < kFrameCycles) {
            cpu_.setIrq(via_.irq());
            const int c = cpu_.step();
            for (int i = 0; i < c; ++i) {
                via_.tick();
                beamStep();
            }
            psg_.run(2 * c);  // its clock is the 6809's; the AY counts in twice that
            cycles_ += c;
            // Sound: the AY and the DAC through the multiplexer, averaged into samples.
            sum_ += static_cast<int64_t>(psg_.output() + dacSound_ * 64) * c;
            sumCycles_ += c;
            phase_ += c * sampleRate_;
            while (phase_ >= kClockHz) {
                phase_ -= kClockHz;
                const int32_t in = sumCycles_ ? static_cast<int32_t>(sum_ / sumCycles_) : dcIn_;
                dcOut_ = in - dcIn_ + dcOut_ * 4070 / 4096;
                dcIn_ = in;
                const int16_t s = static_cast<int16_t>(std::clamp(dcOut_, -32768, 32767));
                samples_.push_back(s);
                samples_.push_back(s);
                sum_ = 0;
                sumCycles_ = 0;
            }
        }
        cycles_ -= kFrameCycles;
        if (vectoring_) {  // a line across the frame's end goes on in the next one
            endVector();
            vx0_ = vx1_;
            vy0_ = vy1_;
            vcycles_ = 0;
        }
        for (const plum::CheatPatch& c : cheats_) {
            if (c.address < 0xC800 || c.address >= 0xD000) continue;
            uint8_t& b = ram_[c.address & 0x3FF];
            if (c.compare < 0 || b == c.compare) b = static_cast<uint8_t>(c.value);
        }
    }
    shown_.swap(lines_);
    if (drawing_) render();
    frame_->frameNumber = frames_;
    ++frames_;
}

void Vectrex::plot(int x, int y, int32_t energy) {
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight || energy <= 0) return;
    glow_[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)] += energy;
}

void Vectrex::render() {
    for (int32_t& g : glow_) g = g * kKeep / 256;
    // Each line into the glow, in dots of 1/256 with its light shared between the two dots
    // across it.
    for (const Line& l : shown_) {
        const int64_t x0 = static_cast<int64_t>(l.x0) * kWidth * 256 / kBeamWidth;
        const int64_t y0 = static_cast<int64_t>(l.y0) * kHeight * 256 / kBeamHeight;
        const int64_t x1 = static_cast<int64_t>(l.x1) * kWidth * 256 / kBeamWidth;
        const int64_t y1 = static_cast<int64_t>(l.y1) * kHeight * 256 / kBeamHeight;
        const int64_t dx = x1 - x0, dy = y1 - y0;
        const int64_t adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        const int32_t energy = l.z * kLineGain;
        const int64_t n = std::max(adx, ady) >> 8;
        if (n == 0) {  // a dot: brighter the longer the beam stays
            const int32_t e = energy * std::clamp(l.cycles, 1, 24) / 4;
            plot(static_cast<int>((x0 + 128) >> 8), static_cast<int>((y0 + 128) >> 8), e);
            continue;
        }
        for (int64_t i = 0; i <= n; ++i) {
            const int64_t px = x0 + dx * i / n, py = y0 + dy * i / n;
            if (adx >= ady) {
                const int64_t t = py - 128;
                const int32_t f = static_cast<int32_t>(t & 255);
                const int x = static_cast<int>((px + 128) >> 8), y = static_cast<int>(t >> 8);
                plot(x, y, energy * (256 - f) / 256);
                plot(x, y + 1, energy * f / 256);
            } else {
                const int64_t t = px - 128;
                const int32_t f = static_cast<int32_t>(t & 255);
                const int x = static_cast<int>(t >> 8), y = static_cast<int>((py + 128) >> 8);
                plot(x, y, energy * (256 - f) / 256);
                plot(x + 1, y, energy * f / 256);
            }
        }
    }
    // The halo: the glow spread over 5 x 5 dots.
    constexpr int kR = 2;
    std::vector<int32_t> column(static_cast<size_t>(kHeight));
    for (int y = 0; y < kHeight; ++y) {
        const int32_t* row = &glow_[static_cast<size_t>(y) * kWidth];
        int32_t* out = &blur_[static_cast<size_t>(y) * kWidth];
        int32_t sum = 0;
        for (int x = -kR; x <= kR; ++x) sum += x >= 0 && x < kWidth ? row[x] : 0;
        for (int x = 0; x < kWidth; ++x) {
            out[x] = sum;
            if (x - kR >= 0) sum -= row[x - kR];
            if (x + kR + 1 < kWidth) sum += row[x + kR + 1];
        }
    }
    for (int x = 0; x < kWidth; ++x) {
        for (int y = 0; y < kHeight; ++y) column[static_cast<size_t>(y)] = blur_[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)];
        int32_t sum = 0;
        for (int y = -kR; y <= kR; ++y) sum += y >= 0 && y < kHeight ? column[static_cast<size_t>(y)] : 0;
        for (int y = 0; y < kHeight; ++y) {
            blur_[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)] = sum / 25;
            if (y - kR >= 0) sum -= column[static_cast<size_t>(y - kR)];
            if (y + kR + 1 < kHeight) sum += column[static_cast<size_t>(y + kR + 1)];
        }
    }
    plum::VideoFrame& f = *frame_;
    const bool overlay = showOverlay_ && !overlay_.empty();
    for (int y = 0; y < kHeight; ++y) {
        f.backdrop[static_cast<size_t>(y)] = 0xFF000000u;
        f.lines[static_cast<size_t>(y)] = {0, 0, true};
        for (int x = 0; x < kWidth; ++x) {
            const size_t at = static_cast<size_t>(y) * kWidth + static_cast<size_t>(x);
            const int32_t v = glow_[at] + blur_[at] * 4;
            const int32_t light = v <= 0 ? 0 : std::min<int32_t>(255, 255 * v / (v + 96));
            // The phosphor's white, a little blue.
            int32_t rgb[3] = {light * 226 / 255, light * 236 / 255, light};
            if (overlay) {
                const uint32_t o = overlay_[at];
                const int32_t alpha = static_cast<int32_t>(o >> 24);
                for (int c = 0; c < 3; ++c) {
                    const int32_t oc = static_cast<int32_t>((o >> ((2 - c) * 8)) & 0xFF);
                    const int32_t tint = (oc * alpha + 255 * (255 - alpha)) / 255;
                    rgb[c] = std::min<int32_t>(255, rgb[c] * tint / 255 + oc * alpha / 255 * kAmbient / 255);
                }
            }
            const uint32_t c = 0xFF000000u | static_cast<uint32_t>(rgb[0]) << 16 | static_cast<uint32_t>(rgb[1]) << 8 |
                               static_cast<uint32_t>(rgb[2]);
            const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
            const plum::Pixel p{static_cast<uint8_t>(light ? 1 : 0), plum::Layer::Back, false, plum::Shade::Normal, 0};
            f.rgba[i] = c;
            f.info[i] = p;
            f.planeB[i] = light ? c : 0;
            f.planeBInfo[i] = light ? p : plum::Pixel{};
            f.planeA[i] = 0;
            f.planeAInfo[i] = plum::Pixel{};
            f.sprites[i] = 0;
            f.spriteInfo[i] = plum::Pixel{};
        }
    }
}

uint32_t Vectrex::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t Vectrex::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // rcheevos's map: the 1 KB of RAM (0xC800) from 0.
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string Vectrex::stateError(StateError e) const {
    switch (e) {
    case StateError::NotAState: return plum::tr("el archivo no es un estado de Vectrex");
    case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
    case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
    default: return plum::tr("el estado está dañado");
    }
}

void Vectrex::saveStateHeader(plum::StateWriter& w) {
    uint8_t zero = 0;
    w(zero);
}

void Vectrex::saveBlocks(StateBlocks& blocks) {
    blocks.add("VXCP", [&](plum::StateWriter& w) { cpu_.state(w); });
    blocks.add("VXVI", [&](plum::StateWriter& w) { via_.state(w); });
    blocks.add("VXAY", [&](plum::StateWriter& w) { psg_.state(w); });
    blocks.add("VXMM", [&](plum::StateWriter& w) {
        w(ram_);
        analogState(w);
    });
}

bool Vectrex::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("VXCP")) cpu_.state(r);
    else if (id == fourcc("VXVI")) via_.state(r);
    else if (id == fourcc("VXAY")) psg_.state(r);
    else if (id == fourcc("VXMM")) {
        r(ram_);
        analogState(r);
    }
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 4) return false;
        uint32_t n = 0;
        for (char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            n = n << 4 | static_cast<uint32_t>(d);
        }
        *v = n;
        return true;
    };
    uint32_t address = 0, value = 0;
    if (colon == std::string::npos || !hex(code.substr(0, colon), &address) || !hex(code.substr(colon + 1), &value) ||
        value > 0xFF) {
        if (error) *error = plum::tr("un código de Vectrex es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (address < 0xC800 || address >= 0xCC00) {
        if (error) *error = plum::tr("la dirección no es de la RAM (C800-CBFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumvec
