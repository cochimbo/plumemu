// The 2600's bus, its RIOT, its frames and its sound.
#include "atari2600.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"
#include "palette.h"

namespace plumatari {

namespace {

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
        const uint32_t* palette = pal_ ? kPalPalette : kNtscPalette;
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
