#pragma once

// Bots: a player's pad decided by the emulator itself on every frame, from the game's RAM,
// with no model in the loop (a model takes seconds to answer; a bot answers in the frame).
//
// A bot is data, a BotSpec: named variables that are bytes of the console's memory, and rules
// that press buttons when conditions on those variables hold. A model studies a game's RAM
// through the MCP (ram_search_*, read_memory), writes the spec with define_bot, gives it to a
// player with set_bot, and from then on the emulator plays that pad by itself. Specs are JSON,
// so they can be kept in files and shared:
//
//   { "vars":  { "me": {"address": "0x0300", "size": 2},
//                "foe": {"address": "0x0310", "size": 2} },
//     "rules": [ { "when": [ {"var": "me", "op": "<", "var2": "foe", "offset": -24} ],
//                  "press": ["right"] },
//                { "when": [ {"var": "me", "op": ">", "var2": "foe", "offset": 24} ],
//                  "press": ["left"] },
//                { "when": [], "press": ["b"], "every": 20, "for": 3, "chance": 70 } ] }
//
// Every rule whose conditions hold presses its buttons (the pad is the union of them).
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "controller.h"
#include "json.h"

namespace plumemu {
namespace mcp {

struct BotSpec {
    struct Var {
        std::string name;
        uint32_t address = 0;
        int size = 1;          // bytes: 1, 2, 3 or 4
        bool bigEndian = false;
        bool isSigned = false;
    };
    enum class Op { Eq, Ne, Lt, Le, Gt, Ge, BitsSet, BitsClear };
    struct Condition {
        int var = -1;          // index in vars
        Op op = Op::Eq;
        int var2 = -1;         // compared with another variable (plus offset)...
        long long value = 0;   // ...or with this number (or its offset)
    };
    struct Rule {
        std::vector<Condition> when;
        plum::PadState press;
        long every = 0, forFrames = 1;  // pressed the first `forFrames` of every `every` frames (0: always)
        int chance = 100;               // percent of the frames it presses, decided by the bot's own random numbers
    };
    std::vector<Var> vars;
    std::vector<Rule> rules;

    // Reads a spec from JSON; false, with what is wrong, if it is not one.
    static bool parse(const Json& json, BotSpec* out, std::string* error);
};

class BotController : public PlayerController {
public:
    BotController(std::string name, BotSpec spec, uint32_t seed = 1) : name_(std::move(name)), spec_(std::move(spec)), seed_(seed), rng_(seed) {
        kind_ = "bot:" + name_;
    }
    const char* kind() const override { return kind_.c_str(); }
    const std::string& name() const { return name_; }
    plum::PadState next(plum::ConsoleBase& console) override;
    const plum::PadState& last() const override { return last_; }
    // The variables as of the last frame, for bot_status.
    const std::vector<long long>& values() const { return values_; }
    const BotSpec& spec() const { return spec_; }

private:
    std::string name_, kind_;
    BotSpec spec_;
    uint32_t seed_, rng_;
    plum::PadState last_;
    std::vector<long long> values_;
};

}  // namespace mcp
}  // namespace plumemu

namespace plumemu {
namespace mcp {

// A bot from a JSON file, named after the file (without .bot.json or .json); null, with why, if it cannot be read.
std::unique_ptr<BotController> loadBotFile(const std::string& path, std::string* error);

}  // namespace mcp
}  // namespace plumemu
