// The 2600's bus, its RIOT, its frames and its sound.
#include "atari2600.h"

#include <algorithm>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumatari {

namespace {

// The TIA's 128 colours (a COLUxx value's top seven bits), on an NTSC set and a PAL one.
constexpr uint32_t kNtsc[128] = {
    0x000000, 0x4a4a4a, 0x6f6f6f, 0x8e8e8e, 0xaaaaaa, 0xc0c0c0, 0xd6d6d6, 0xececec, 0x484800, 0x69690f, 0x86861d,
    0xa2a22a, 0xbbbb35, 0xd2d240, 0xe8e84a, 0xfcfc54, 0x7c2c00, 0x904811, 0xa26221, 0xb47a30, 0xc3903d, 0xd2a44a,
    0xdfb755, 0xecc860, 0x901c00, 0xa33915, 0xb55328, 0xc66c3a, 0xd5824a, 0xe39759, 0xf0aa67, 0xfcbc74, 0x940000,
    0xa71a1a, 0xb83232, 0xc84848, 0xd65c5c, 0xe46f6f, 0xf08080, 0xfc9090, 0x840064, 0x97197a, 0xa8308f, 0xb846a2,
    0xc659b3, 0xd46cc3, 0xe07cd2, 0xec8ce0, 0x500084, 0x68199a, 0x7d30ad, 0x9246c0, 0xa459d0, 0xb56ce0, 0xc57cee,
    0xd48cfc, 0x140090, 0x331aa3, 0x4e32b5, 0x6848c6, 0x7f5cd5, 0x956fe3, 0xa980f0, 0xbc90fc, 0x000094, 0x181aa7,
    0x2d32b8, 0x4248c8, 0x545cd6, 0x656fe4, 0x7580f0, 0x8490fc, 0x001c88, 0x183b9d, 0x2d57b0, 0x4272c2, 0x548ad2,
    0x65a0e1, 0x75b5ef, 0x84c8fc, 0x003064, 0x185080, 0x2d6d98, 0x4288b0, 0x54a0c5, 0x65b7d9, 0x75cceb, 0x84e0fc,
    0x004030, 0x18624e, 0x2d8169, 0x429e82, 0x54b899, 0x65d1ae, 0x75e7c2, 0x84fcd4, 0x004400, 0x1a661a, 0x328432,
    0x48a048, 0x5cba5c, 0x6fd26f, 0x80e880, 0x90fc90, 0x143c00, 0x355f18, 0x527e2d, 0x6e9c42, 0x87b754, 0x9ed065,
    0xb4e775, 0xc8fc84, 0x303800, 0x505916, 0x6d762b, 0x88923e, 0xa0ab4f, 0xb7c25f, 0xccd86e, 0xe0ec7c, 0x482c00,
    0x694d14, 0x866a26, 0xa28638, 0xbb9f47, 0xd2b656, 0xe8cc63, 0xfce070};
constexpr uint32_t kPal[128] = {
    0x000000, 0x2b2b2b, 0x525252, 0x767676, 0x979797, 0xb6b6b6, 0xd2d2d2, 0xececec, 0x000000, 0x2b2b2b, 0x525252,
    0x767676, 0x979797, 0xb6b6b6, 0xd2d2d2, 0xececec, 0x805800, 0x96711a, 0xab8732, 0xbe9c48, 0xcfaf5c, 0xdfc06f,
    0xeed180, 0xfce090, 0x445c00, 0x5e791a, 0x769332, 0x8cac48, 0xa0c25c, 0xb3d76f, 0xc4ea80, 0xd4fc90, 0x703400,
    0x89511a, 0xa06b32, 0xb68448, 0xc99a5c, 0xdcaf6f, 0xecc280, 0xfcd490, 0x006414, 0x1a8035, 0x329852, 0x48b06e,
    0x5cc587, 0x6fd99e, 0x80ebb4, 0x90fcc8, 0x700014, 0x891a35, 0xa03252, 0xb6486e, 0xc95c87, 0xdc6f9e, 0xec80b4,
    0xfc90c8, 0x005c5c, 0x1a7676, 0x328e8e, 0x48a4a4, 0x5cb8b8, 0x6fcbcb, 0x80dcdc, 0x90ecec, 0x70005c, 0x841a74,
    0x963289, 0xa8489e, 0xb75cb0, 0xc66fc1, 0xd380d1, 0xe090e0, 0x003c70, 0x195a89, 0x2f75a0, 0x448eb6, 0x57a5c9,
    0x68badc, 0x79ceec, 0x88e0fc, 0x580070, 0x6e1a89, 0x8332a0, 0x9648b6, 0xa75cc9, 0xb76fdc, 0xc680ec, 0xd490fc,
    0x002070, 0x193f89, 0x2f5aa0, 0x4474b6, 0x578bc9, 0x68a1dc, 0x79b5ec, 0x88c8fc, 0x340080, 0x4a1a96, 0x5f32ab,
    0x7248be, 0x835ccf, 0x936fdf, 0xa280ee, 0xb090fc, 0x000088, 0x1a1a9d, 0x3232b0, 0x4848c2, 0x5c5cd2, 0x6f6fe1,
    0x8080ef, 0x9090fc, 0x000000, 0x2b2b2b, 0x525252, 0x767676, 0x979797, 0xb6b6b6, 0xd2d2d2, 0xececec, 0x000000,
    0x2b2b2b, 0x525252, 0x767676, 0x979797, 0xb6b6b6, 0xd2d2d2, 0xececec};

constexpr int kVisibleLines = 192;  // a game's picture, NTSC (PAL games show 228)
constexpr uint8_t kTimerShifts[4] = {0, 3, 6, 10};

}  // namespace

const Atari2600::StateFormat Atari2600::kStateFormat{0x36324C50 /* "PL26" */, 1, 1u << 20, 0};

Atari2600::Atari2600() : frame_(std::make_unique<plum::VideoFrame>()) {}

bool Atari2600::loadRom(std::vector<uint8_t> data, std::string* error) {
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    if (!cart_.load(std::move(data), error)) return false;
    romCrc_ = crc;
    pal_ = false;
    palVotes_ = 0;
    top_ = pendingTop_ = 34;
    topLocked_ = 0;
    difficulty_[0] = difficulty_[1] = false;
    blackWhite_ = false;
    powerCycle();
    return true;
}

double Atari2600::refreshRate() const {
    const int lines = std::clamp(tia_.lastFrameLines(), 200, Tia::kMaxLines);
    return (pal_ ? kPalClockHz : kNtscClockHz) / (Tia::kLineClocks / 3.0 * lines);
}

void Atari2600::reset() {
    tia_.reset();
    cart_.reset();
    bus_ = 0;
    timer_ = 0;
    timerShift_ = 10;
    timerCount_ = 1 << 10;
    timerFired_ = timerFast_ = false;
    swacnt_ = swbcnt_ = swchaOut_ = swchbOut_ = 0;
    samplePhase_ = 0;
    cpu_.state() = M6502::State{};
    cpu_.reset();
    forgetLoadedThumbnail();
}

void Atari2600::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    reset();
}

void Atari2600::cycle() {
    tia_.tick();
    tia_.tick();
    tia_.tick();
    if (--timerCount_ == 0) {
        if (timer_ == 0) {
            timerFired_ = true;
            timerFast_ = true;
        }
        --timer_;
        timerCount_ = timerFast_ ? 1 : static_cast<uint16_t>(1u << timerShift_);
    }
}

uint8_t Atari2600::read(uint16_t address) {
    // WSYNC holds the processor (its RDY line) on its next read, to the next line.
    while (tia_.waitingForSync()) cycle();
    address &= 0x1FFF;
    // The byte is taken at the cycle's end, after the TIA's and the timer's clocks.
    cycle();
    uint8_t v;
    if (address & 0x1000) v = cart_.read(address);
    else if (!(address & 0x80)) v = tia_.read(address, bus_);
    else if (!(address & 0x200)) v = ram_[address & 0x7F];
    else v = riotRead(address);
    cart_.snoop(address, v, false);
    bus_ = v;
    return v;
}

void Atari2600::write(uint16_t address, uint8_t value) {
    address &= 0x1FFF;
    bus_ = value;
    cycle();
    if (address & 0x1000) cart_.write(address, value);
    else if (!(address & 0x80)) tia_.write(address, value);
    else if (!(address & 0x200)) ram_[address & 0x7F] = value;
    else riotWrite(address, value);
    cart_.snoop(address, value, true);
}

uint8_t Atari2600::swcha() const {
    // The joysticks, active low: the first's right, left, down and up in bits 7-4.
    auto stick = [](const plum::PadState& p) {
        return static_cast<uint8_t>(~(p.right << 3 | p.left << 2 | p.down << 1 | (p.up ? 1 : 0)) & 0x0F);
    };
    const uint8_t in = static_cast<uint8_t>(stick(pads_[0]) << 4 | stick(pads_[1]));
    return static_cast<uint8_t>((in & ~swacnt_) | (swchaOut_ & swacnt_));
}

uint8_t Atari2600::swchb() const {
    const uint8_t in = static_cast<uint8_t>((pads_[0].start ? 0 : 0x01) | (pads_[0].select ? 0 : 0x02) | (blackWhite_ ? 0 : 0x08) |
                                            (difficulty_[0] ? 0x40 : 0) | (difficulty_[1] ? 0x80 : 0));
    return static_cast<uint8_t>((in & ~swbcnt_) | (swchbOut_ & swbcnt_));
}

uint8_t Atari2600::riotRead(uint16_t address) {
    if (address & 0x04) {
        if (address & 0x01) return static_cast<uint8_t>(timerFired_ ? 0x80 : 0);  // TIMINT
        timerFired_ = false;  // INTIM
        return timer_;
    }
    switch (address & 0x03) {
        case 0: return swcha();
        case 1: return swacnt_;
        case 2: return swchb();
        default: return swbcnt_;
    }
}

void Atari2600::riotWrite(uint16_t address, uint8_t value) {
    if (address & 0x04) {
        if (address & 0x10) {  // TIM1T, TIM8T, TIM64T, T1024T
            timer_ = value;
            timerShift_ = kTimerShifts[address & 0x03];
            timerCount_ = 1;  // its first step is on the next cycle, then one every interval
            timerFired_ = timerFast_ = false;
        }
        return;
    }
    switch (address & 0x03) {
        case 0: swchaOut_ = value; break;
        case 1: swacnt_ = value; break;
        case 2: swchbOut_ = value; break;
        default: swbcnt_ = value; break;
    }
}

void Atari2600::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
    tia_.setFire(0, one.a || one.b);
    tia_.setFire(1, two.a || two.b);
    if (one.l && !lastL_) difficulty_[0] = !difficulty_[0];
    if (one.r && !lastR_) difficulty_[1] = !difficulty_[1];
    if (one.x && !lastX_) blackWhite_ = !blackWhite_;
    lastL_ = one.l;
    lastR_ = one.r;
    lastX_ = one.x;
}

void Atari2600::runFrame() {
    if (!loaded()) return;
    // To the next VSYNC (or the TIA's longest frame), a whole instruction at a time.
    int guard = 0;
    while (!tia_.frameDone() && ++guard < 200000) cpu_.step();
    finishFrame();
    mixAudio();
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < kRamSize && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    ++frames_;
}

void Atari2600::finishFrame() {
    const int lines = tia_.lines();
    // NTSC or PAL, by the frames' lengths.
    if (lines > 287) palVotes_ = std::min(palVotes_ + 1, 10);
    else if (lines > 200) palVotes_ = std::max(palVotes_ - 1, -10);
    if (palVotes_ >= 5) pal_ = true;
    if (palVotes_ <= -5) pal_ = false;
    const int height = pal_ ? kPalHeight : kNtscHeight;
    // The picture's top: a margin above the first line VBLANK shows, once it has stayed
    // there a while (a few frames at the start).
    int first = -1;
    for (int y = 0; y < std::min(lines, Tia::kMaxLines); ++y)
        if (!tia_.lineBlanked(y)) {
            first = y;
            break;
        }
    if (first >= 0) {
        const int picture = pal_ ? 228 : kVisibleLines;
        const int candidate = std::clamp(first - (height - picture) / 2, 0, Tia::kMaxLines - height);
        if (candidate != pendingTop_) {
            pendingTop_ = candidate;
            topLocked_ = 0;
        } else if (candidate != top_ && ++topLocked_ >= (frames_ < 120 ? 2 : 30)) {
            top_ = candidate;
        }
    }
    if (drawing_) {
        using plum::Layer;
        using plum::Pixel;
        using plum::Shade;
        plum::VideoFrame& f = *frame_;
        f.width = Tia::kWidth;
        f.height = height;
        f.aspectLines = height;
        f.screenAspect = 0;
        f.oneBackground = true;
        f.interlaced = false;
        f.wideLeft = f.wideRight = 0;
        const uint32_t* palette = pal_ ? kPal : kNtsc;
        for (int y = 0; y < height; ++y) {
            const int src = top_ + y;
            const bool shown = src < lines && src < Tia::kMaxLines && !tia_.lineBlanked(src);
            const Tia::Pixel* line = shown ? tia_.line(src) : nullptr;
            uint32_t backdrop = 0xFF000000u;
            for (int x = 0; x < Tia::kWidth; ++x) {
                const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
                const Tia::Pixel p = line ? line[x] : Tia::Pixel{0, Tia::Blank};
                const uint32_t rgb = p.object == Tia::Blank ? 0xFF000000u : 0xFF000000u | palette[p.color >> 1];
                Layer layer = Layer::Backdrop;
                switch (p.object) {
                    case Tia::Playfield: layer = Layer::Back; break;
                    case Tia::Ball: layer = Layer::Front; break;
                    case Tia::Player0: case Tia::Player1: case Tia::Missile0: case Tia::Missile1: layer = Layer::Sprite; break;
                    default: break;
                }
                if (p.object == Tia::Background && x == 0) backdrop = rgb;
                const Pixel info{static_cast<uint8_t>(p.color >> 1), layer, false, Shade::Normal, static_cast<uint16_t>(p.object)};
                f.rgba[i] = rgb;
                f.info[i] = layer == Layer::Backdrop ? Pixel{} : info;
                f.planeB[i] = layer == Layer::Back ? rgb : 0;
                f.planeBInfo[i] = layer == Layer::Back ? info : Pixel{};
                f.planeA[i] = layer == Layer::Front ? rgb : 0;
                f.planeAInfo[i] = layer == Layer::Front ? info : Pixel{};
                f.sprites[i] = layer == Layer::Sprite ? rgb : 0;
                f.spriteInfo[i] = layer == Layer::Sprite ? info : Pixel{};
                if (layer == Layer::Backdrop) f.info[i].color = static_cast<uint8_t>(p.color >> 1);
            }
            if (line && backdrop == 0xFF000000u) {
                for (int x = 0; x < Tia::kWidth; ++x)
                    if (line[x].object == Tia::Background) {
                        backdrop = 0xFF000000u | palette[line[x].color >> 1];
                        break;
                    }
            }
            f.backdrop[static_cast<size_t>(y)] = backdrop;
            f.lines[static_cast<size_t>(y)] = plum::VideoFrame::Line{0, 0, shown};
        }
        f.frameNumber = frames_;
    }
    tia_.startFrame();
}

void Atari2600::mixAudio() {
    // The TIA's two samples a line, to the output's rate: each output sample the average
    // of the TIA's in its span.
    std::vector<uint8_t>& in = tia_.audio();
    const double tiaRate = (pal_ ? kPalClockHz : kNtscClockHz) * 3.0 / Tia::kLineClocks * 2.0;
    const double step = sampleRate_ / tiaRate;
    double acc = 0;
    int n = 0;
    for (uint8_t s : in) {
        acc += (s & 0x0F) + (s >> 4);
        ++n;
        samplePhase_ += step;
        while (samplePhase_ >= 1.0) {
            samplePhase_ -= 1.0;
            const double v = n ? acc / n : 0;
            if (n) acc = 0, n = 0;
            dc_ += (v - dc_) * 0.001;
            const int16_t out = static_cast<int16_t>(std::clamp((v - dc_) * 1000.0, -32768.0, 32767.0));
            samples_.push_back(out);
            samples_.push_back(out);
        }
    }
    in.clear();
}

uint32_t Atari2600::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t Atari2600::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string Atari2600::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de Atari 2600");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
        default: return plum::tr("el estado está dañado");
    }
}

void Atari2600::saveBlocks(StateBlocks& blocks) {
    blocks.add("A2CP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("A2TI", [&](plum::StateWriter& w) { tia_.serialize(w); });
    blocks.add("A2CA", [&](plum::StateWriter& w) { cart_.serialize(w); });
    blocks.add("A2MM", [&](plum::StateWriter& w) {
        w(ram_, bus_, timer_, timerShift_, timerCount_, timerFired_, timerFast_, swacnt_, swbcnt_, swchaOut_, swchbOut_,
          difficulty_[0], difficulty_[1], blackWhite_, pal_, palVotes_, top_, pendingTop_, topLocked_);
    });
}

bool Atari2600::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("A2CP")) cpu_.serialize(r);
    else if (id == fourcc("A2TI")) tia_.serialize(r);
    else if (id == fourcc("A2CA")) cart_.serialize(r);
    else if (id == fourcc("A2MM"))
        r(ram_, bus_, timer_, timerShift_, timerCount_, timerFired_, timerFast_, swacnt_, swbcnt_, swchaOut_, swchbOut_,
          difficulty_[0], difficulty_[1], blackWhite_, pal_, palVotes_, top_, pendingTop_, topLocked_);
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
        if (error) *error = plum::tr("un código de Atari 2600 es una dirección de la RAM y su byte: XX:YY");
        return false;
    }
    if (address > 0xFF) {
        if (error) *error = plum::tr("la dirección no es de la RAM (80-FF)");
        return false;
    }
    out->address = address & 0x7F;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumatari
