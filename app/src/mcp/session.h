#pragma once

// The game plumemu-mcp is running: the console and everything a client can do with it
// (frames, pads, pictures, memory, states). It knows nothing of JSON or of the protocol:
// tools.cpp puts it in front of the client, tests can drive it directly.
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "controller.h"
#include "game_loader.h"
#include "json.h"

namespace plumemu {
namespace mcp {

// "up", "a", "start"...: every button name set_input takes (and mouse_left/right/middle).
const std::vector<std::string>& buttonNames();
// Presses what `names` lists on `pad`; false (and which name) if one is not a button.
bool pressButtons(plum::PadState& pad, const std::vector<std::string>& names, std::string* bad);
// What is pressed on `pad`, by those names.
std::vector<std::string> pressedButtons(const plum::PadState& pad);

struct StepResult {
    uint64_t frame = 0;      // frames run since the game was loaded
    uint32_t pictureHash = 0;  // plumemu-headless's hash of the last picture
    int audioPeak = 0;       // loudest sample of the frames run (0..32767)
    long ran = 0;
};

class Session {
public:
    Session();

    LoaderOptions& loaderOptions() { return options_; }
    // Opens a game (the previous one goes); false, with why, if it cannot.
    bool load(const std::string& path, std::string* error);
    bool loaded() const { return console_ != nullptr; }
    const std::string& path() const { return path_; }
    GameConsole& console() { return *console_; }

    // Players 1 and 2 (index 0 and 1).
    PlayerController& player(int index) { return *controllers_[index]; }
    ManualController* manual(int index);
    // Gives a player a controller (a bot, later); null puts the manual one back.
    void setController(int index, std::unique_ptr<PlayerController> controller);

    // Runs `frames` frames with what the controllers hold.
    StepResult step(long frames);
    void reset();
    void powerCycle();

    // The picture as PNG, scaled by an integer 1-8.
    bool screenshot(int scale, std::vector<uint8_t>* png, int* width, int* height, std::string* error);

    // The console's memory as RetroAchievements lays it out (readAchievementsMemory); the
    // bytes that could be read.
    std::vector<uint8_t> readMemory(uint32_t address, uint32_t length);
    // Writes `bytes` at `address`, in the console's own CPU address space (the one cheat codes
    // use), on the next `frames` frames.
    void poke(uint32_t address, const std::vector<uint8_t>& bytes, long frames);
    size_t activePokes() const { return pokes_.size(); }

    // Bot specs by name (define_bot); each is the JSON it was made from, which set_bot parses.
    std::map<std::string, Json>& bots() { return bots_; }

    // Savestates in memory (by slot name) or in files.
    bool saveState(const std::string& slot, std::string* error);
    bool loadState(const std::string& slot, std::string* error);
    bool saveStateFile(const std::string& path, std::string* error);
    bool loadStateFile(const std::string& path, std::string* error);
    std::vector<std::string> stateSlots() const;

    // Looking for what a value is stored in: a search starts with every byte of a range as a
    // candidate, and each filter keeps those whose byte changed in the way asked.
    enum class Filter { Changed, Unchanged, Increased, Decreased, Equals };
    bool searchStart(const std::string& name, uint32_t address, uint32_t length, std::string* error);
    // How many candidates are left (-1 if there is no such search); `values` has the first
    // `limit` of them, as address and current value.
    long searchFilter(const std::string& name, Filter filter, int value, size_t limit,
                      std::vector<std::pair<uint32_t, uint8_t>>* values);

    // 8-hex-digit CRC of the game (savestates' key) and the hash of the current picture.
    uint32_t gameCrc() { return console_->base().gameCrc(); }
    uint32_t pictureHash() { return pictureHash_(); }

private:
    uint32_t pictureHash_();
    void applyPokes();

    LoaderOptions options_;
    std::unique_ptr<GameConsole> console_;
    std::string path_;
    std::unique_ptr<PlayerController> controllers_[2];
    std::map<std::string, std::vector<uint8_t>> states_;
    std::map<std::string, Json> bots_;

    struct Poke {
        plum::CheatPatch patch;
        long remaining;
    };
    std::vector<Poke> pokes_;

    struct Search {
        uint32_t address = 0;
        std::vector<uint8_t> baseline;       // each byte of the range as last seen
        std::vector<uint32_t> candidates;    // offsets still in the running
    };
    std::map<std::string, Search> searches_;
};

}  // namespace mcp
}  // namespace plumemu
