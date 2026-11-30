// Neo Geo songs as scores, as the Game Boy Advance's come out: each song's VGM read back as
// notes into a standard MIDI file, and the game's instruments into one SoundFont that the
// MIDIs play with ("Instrumentos.sf2"). The YM2610 plays no scores, only what its sound
// program tells it, so the notes are its key-ons: the four FM channels (each FM patch an
// instrument, sampled from the chip itself), the SSG's three squares, the ADPCM-A samples (a
// drum kit on the tenth channel, each sample a key) and the ADPCM-B ones (each an
// instrument, its pitch from the rate it is played at). Volume changes within a note,
// vibrato and slides are not in the score.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace plumneo {

class NeoGeoScores {
public:
    // A song's VGM (or .vgz), as SongRipper writes them: its notes, and its instruments
    // joined to the game's. False if it is not a YM2610 VGM.
    bool add(const std::vector<uint8_t>& vgz);
    size_t songs() const { return songs_.size(); }

    // Song `i` as a MIDI file (format 1, 480 ticks a quarter at 120 bpm): a track for each
    // channel that plays, the FM on channels 1-4, the SSG on 5-7, ADPCM-B on 8 and ADPCM-A
    // on 10, and its loop between the markers "loopStart" and "loopEnd".
    std::vector<uint8_t> midi(size_t i, const std::string& title) const;
    // The instruments of every song added, as a SoundFont 2: the FM patches in banks 0 and
    // on (patch n: bank n / 128, program n % 128), the ADPCM-B samples from bank 64, the SSG's
    // square at bank 100, and the ADPCM-A samples as drum kits (bank 128, a kit for each 128).
    std::vector<uint8_t> soundFont(const std::string& name) const;

    size_t fmPatches() const { return patches_.size(); }
    size_t drums() const { return drums_.size(); }
    size_t samplesB() const { return samplesB_.size(); }

    struct Event {
        uint64_t at;  // VGM ticks (44.1 kHz)
        int channel;  // MIDI, 0-15
        int kind;     // 0 note off, 1 note on, 2 program
        int value;    // the note, or the program (bank * 128 + program)
        int velocity;
    };

private:
    // An FM patch: the four operators' registers (0x30-0x9F), the algorithm and feedback,
    // and the LFO's sensitivities; the carriers' levels as loud as the loudest of them.
    using Patch = std::array<uint8_t, 30>;
    struct SampleB {
        int index;
        uint32_t delta;  // the rate it was first played at: its sample's
    };
    struct Song {
        std::vector<Event> events;
        uint64_t loop = 0, end = 0;  // loop 0: it ends
    };
    std::vector<Song> songs_;
    std::map<Patch, int> patches_;
    std::map<std::pair<uint32_t, uint32_t>, int> drums_;                // start, end (256-byte units)
    std::map<std::pair<uint32_t, uint32_t>, SampleB> samplesB_;
    std::vector<uint8_t> romA_, romB_;  // what the songs' data blocks hold of the V ROMs
};

}  // namespace plumneo
