#include "session.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "headless/headless_tools.h"
#include "miniz.h"

namespace plumemu {
namespace mcp {

namespace {

struct ButtonName {
    const char* name;
    bool plum::PadState::*field;
};

const ButtonName kButtons[] = {
    {"up", &plum::PadState::up},       {"down", &plum::PadState::down},   {"left", &plum::PadState::left},
    {"right", &plum::PadState::right}, {"a", &plum::PadState::a},         {"b", &plum::PadState::b},
    {"c", &plum::PadState::c},         {"x", &plum::PadState::x},         {"y", &plum::PadState::y},
    {"z", &plum::PadState::z},         {"l", &plum::PadState::l},         {"r", &plum::PadState::r},
    {"start", &plum::PadState::start}, {"select", &plum::PadState::select}, {"mode", &plum::PadState::mode},
    {"mouse_left", &plum::PadState::mouseLeft}, {"mouse_right", &plum::PadState::mouseRight},
    {"mouse_middle", &plum::PadState::mouseMiddle},
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

const std::vector<std::string>& buttonNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const ButtonName& b : kButtons) v.push_back(b.name);
        return v;
    }();
    return names;
}

bool pressButtons(plum::PadState& pad, const std::vector<std::string>& names, std::string* bad) {
    for (const std::string& raw : names) {
        const std::string n = lower(raw);
        bool found = false;
        for (const ButtonName& b : kButtons)
            if (n == b.name) {
                pad.*(b.field) = true;
                found = true;
                break;
            }
        if (!found) {
            if (bad) *bad = raw;
            return false;
        }
    }
    return true;
}

std::vector<std::string> pressedButtons(const plum::PadState& pad) {
    std::vector<std::string> out;
    for (const ButtonName& b : kButtons)
        if (pad.*(b.field)) out.push_back(b.name);
    return out;
}

Session::Session() {
    controllers_[0] = std::make_unique<ManualController>();
    controllers_[1] = std::make_unique<ManualController>();
}

ManualController* Session::manual(int index) { return dynamic_cast<ManualController*>(controllers_[index].get()); }

void Session::setController(int index, std::unique_ptr<PlayerController> controller) {
    controllers_[index] = controller ? std::move(controller) : std::make_unique<ManualController>();
}

bool Session::load(const std::string& path, std::string* error) {
    std::unique_ptr<GameConsole> next = openGameFile(path, options_, error);
    if (!next) return false;
    console_ = std::move(next);
    path_ = path;
    console_->setSampleRate(48000);
    console_->clearSamples();
    states_.clear();
    searches_.clear();
    pokes_.clear();
    console_->setCheats({});
    for (int i = 0; i < 2; ++i) setController(i, nullptr);
    return true;
}

void Session::applyPokes() {
    if (pokes_.empty()) return;
    std::vector<plum::CheatPatch> patches;
    for (const Poke& p : pokes_) patches.push_back(p.patch);
    console_->setCheats(patches);
}

StepResult Session::step(long frames) {
    StepResult r;
    plum::ConsoleBase& base = console_->base();
    for (long i = 0; i < frames; ++i) {
        const plum::PadState one = controllers_[0]->next(base);
        const plum::PadState two = controllers_[1]->next(base);
        base.setPads(one, two);
        applyPokes();
        base.runFrame();
        for (int16_t s : console_->samples()) r.audioPeak = std::max(r.audioPeak, std::abs(static_cast<int>(s)));
        console_->clearSamples();
        ++r.ran;
        // A poke lasts the frames it was asked for; then the console's cheats go back to none.
        if (!pokes_.empty()) {
            for (Poke& p : pokes_) --p.remaining;
            pokes_.erase(std::remove_if(pokes_.begin(), pokes_.end(), [](const Poke& p) { return p.remaining <= 0; }),
                         pokes_.end());
            if (pokes_.empty()) console_->setCheats({});
        }
    }
    r.frame = base.frames();
    r.pictureHash = pictureHash_();
    return r;
}

void Session::reset() {
    console_->base().reset();
    console_->clearSamples();
}

void Session::powerCycle() {
    console_->base().powerCycle();
    console_->clearSamples();
}

uint32_t Session::pictureHash_() { return plum::headless::frameHash(console_->frame()); }

bool Session::screenshot(int scale, std::vector<uint8_t>* png, int* width, int* height, std::string* error) {
    const plum::VideoFrame& f = console_->frame();
    scale = std::max(1, std::min(8, scale));
    const int w = f.width * scale, h = f.height * scale;
    if (f.width <= 0 || f.height <= 0) {
        if (error) *error = "the console has no picture yet: run a frame first";
        return false;
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t p = f.pixel(x / scale, y / scale);
            uint8_t* o = &rgba[(static_cast<size_t>(y) * w + x) * 3];
            o[0] = static_cast<uint8_t>(p >> 16);
            o[1] = static_cast<uint8_t>(p >> 8);
            o[2] = static_cast<uint8_t>(p);
        }
    size_t size = 0;
    void* data = tdefl_write_image_to_png_file_in_memory(rgba.data(), w, h, 3, &size);
    if (!data) {
        if (error) *error = "could not encode the picture";
        return false;
    }
    png->assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    mz_free(data);
    *width = w;
    *height = h;
    return true;
}

std::vector<uint8_t> Session::readMemory(uint32_t address, uint32_t length) {
    std::vector<uint8_t> bytes(length);
    const uint32_t got = console_->base().readAchievementsMemory(address, bytes.data(), length);
    bytes.resize(got);
    return bytes;
}

void Session::poke(uint32_t address, const std::vector<uint8_t>& bytes, long frames) {
    for (size_t i = 0; i < bytes.size(); ++i) {
        Poke p;
        p.patch.address = address + static_cast<uint32_t>(i);
        p.patch.value = bytes[i];
        p.patch.byte = true;
        p.patch.ram = true;
        p.remaining = std::max(1L, frames);
        pokes_.push_back(p);
    }
}

bool Session::saveState(const std::string& slot, std::string* error) {
    std::vector<uint8_t> data;
    if (!console_->saveState(data)) {
        if (error) *error = "this console cannot save a state now";
        return false;
    }
    states_[slot] = std::move(data);
    return true;
}

bool Session::loadState(const std::string& slot, std::string* error) {
    const auto it = states_.find(slot);
    if (it == states_.end()) {
        if (error) *error = "no state saved in slot '" + slot + "'";
        return false;
    }
    if (!console_->loadState(it->second, error)) return false;
    console_->clearSamples();
    return true;
}

bool Session::saveStateFile(const std::string& path, std::string* error) {
    std::vector<uint8_t> data;
    if (!console_->saveState(data)) {
        if (error) *error = "this console cannot save a state now";
        return false;
    }
    if (!plum::headless::writeFile(path, data.data(), data.size())) {
        if (error) *error = "cannot write " + path;
        return false;
    }
    return true;
}

bool Session::loadStateFile(const std::string& path, std::string* error) {
    std::vector<uint8_t> data;
    if (!plum::headless::readFile(path, data)) {
        if (error) *error = "cannot read " + path;
        return false;
    }
    if (!console_->loadState(data, error)) return false;
    console_->clearSamples();
    return true;
}

std::vector<std::string> Session::stateSlots() const {
    std::vector<std::string> out;
    for (const auto& s : states_) out.push_back(s.first);
    return out;
}

bool Session::searchStart(const std::string& name, uint32_t address, uint32_t length, std::string* error) {
    Search s;
    s.address = address;
    s.baseline = readMemory(address, length);
    if (s.baseline.empty()) {
        if (error) *error = "nothing can be read at that address";
        return false;
    }
    s.candidates.resize(s.baseline.size());
    for (uint32_t i = 0; i < s.candidates.size(); ++i) s.candidates[i] = i;
    searches_[name] = std::move(s);
    return true;
}

long Session::searchFilter(const std::string& name, Filter filter, int value,
                           size_t limit, std::vector<std::pair<uint32_t, uint8_t>>* values) {
    const auto it = searches_.find(name);
    if (it == searches_.end()) return -1;
    Search& s = it->second;
    const std::vector<uint8_t> now = readMemory(s.address, static_cast<uint32_t>(s.baseline.size()));
    std::vector<uint32_t> kept;
    for (uint32_t off : s.candidates) {
        if (off >= now.size()) continue;
        const uint8_t a = s.baseline[off], b = now[off];
        bool keep = false;
        switch (filter) {
            case Filter::Changed: keep = a != b; break;
            case Filter::Unchanged: keep = a == b; break;
            case Filter::Increased: keep = b > a; break;
            case Filter::Decreased: keep = b < a; break;
            case Filter::Equals: keep = b == value; break;
        }
        if (keep) kept.push_back(off);
    }
    s.candidates = std::move(kept);
    // The next filter compares with this moment.
    for (size_t i = 0; i < now.size(); ++i) s.baseline[i] = now[i];
    if (values) {
        values->clear();
        for (size_t i = 0; i < s.candidates.size() && i < limit; ++i)
            values->emplace_back(s.address + s.candidates[i], now[s.candidates[i]]);
    }
    return static_cast<long>(s.candidates.size());
}

}  // namespace mcp
}  // namespace plumemu
