#include "pad_names.h"

#include <cctype>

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

}  // namespace mcp
}  // namespace plumemu
