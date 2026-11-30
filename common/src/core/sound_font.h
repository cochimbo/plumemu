// SoundFont 2 files: samples, the instruments made of them and the presets that play
// them. What Sacar canciones writes a game's instruments to (the Game Boy Advance's and the
// Neo Geo's), for the MIDIs it writes beside them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plum {

struct Sf2 {
    struct SampleHeader {
        std::string name;
        uint32_t start, end, loopStart, loopEnd, rate;
        uint8_t pitch;
        int8_t correction;
    };
    struct Gen {
        uint16_t op;
        uint16_t amount;
    };
    struct Zone {
        std::vector<Gen> gens;
    };
    struct Instrument {
        std::string name;
        std::vector<Zone> zones;
    };
    struct Preset {
        std::string name;
        int program, bank;
        int instrument;
    };
    std::vector<int16_t> pcm;
    std::vector<SampleHeader> samples;
    std::vector<Instrument> instruments;
    std::vector<Preset> presets;

    // A sample of mono `data` at `rate`, sounding as `rootKey` (MIDI) played at that rate;
    // looped from `loopStart` to its end, or not at all. Its index, for generator 53.
    int addSample(const std::string& name, const std::vector<int16_t>& data, double rate, int rootKey, bool looped,
                  uint32_t loopStart);
    // The whole file (RIFF sfbk), named `name`.
    std::vector<uint8_t> write(const std::string& name);
};

// Seconds as SoundFont timecents.
uint16_t timecents(double seconds);

}  // namespace plum
