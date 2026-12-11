#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../core/songs.h"
#include "../core/synth_music.h"
#include "../core/system.h"
#include "../core/vgm.h"

namespace plumnin {

class Console;

// What the editor needs to know about the emulator each frame.
struct EditorView {
    int mp3Kbps = 192;  // the bit rate Exportar a MP3 uses (the settings keep it)
    std::string game;            // the game it is for (its path), empty for none
    Console* console = nullptr;  // that game's console, when it is the one running
    SynthMusic* gameSynth = nullptr;  // the console's synthesizer: its SoundFont, and what it hears
    bool synthOn = false;        // the game's music goes through it
    int chipPercent = 0, reverb = 40, chorus = 20;
    bool effectsOriginal = true;  // the game's sound effects keep the chip's sound
    std::function<void()> drawSoundfont;  // the SoundFont drop-down, next to Sintetizador
    std::array<int, SynthMusic::kEqBands> equalizer{};  // the synthesizer's, dB a band
    std::function<void()> drawEqualizer;  // its sliders, in a popup by the SoundFont
};

// What the editor asks of the emulator.
struct EditorRequests {
    int mp3Kbps = 0;  // the bit rate chosen in Exportar a MP3, when it changed
    bool chooseTrack = false;  // pick a .vgm to open (then openTrack())
    std::string load;          // play this game (to record it)
};

// The instrument editor (Sonido > Editor de instrumentos, or a game's menu in the
// library), as plumsg's: plays a song of the game (taken out of the ROM with Sacar
// canciones, recorded while playing, or opened from a .vgm), lists the instruments in it
// and its channels, and lets each instrument be given a General MIDI one, a piece of the
// drum kit or its own sound, comparing with the original as it plays. With no song open
// and the game running through the synthesizer, the instruments heard so far.
//
// What is chosen is kept for the song alone (sound/tracks/<game>/<song>.ini), or for the
// whole game in sound/<game>.ini, in plumsg's format, and heard at once in the game: a
// song's choices while the game plays that song, told by its instruments. Its songs are in sound/tracks/<game>/; the instruments of its sound
// effects (Sacar canciones finds them), in sound/<game>.effects.
class InstrumentEditor {
public:
    InstrumentEditor();
    ~InstrumentEditor();
    InstrumentEditor(const InstrumentEditor&) = delete;
    InstrumentEditor& operator=(const InstrumentEditor&) = delete;
    // A console's channels, as the synthesizer counts them (the Partitura's too).
    static std::vector<std::string> voiceNames(ConsoleSystem system);

    // The sound folder, ending in a separator.
    void setFolder(std::string folder) {
        folder_ = std::move(folder);
        ++musicVersion_;
    }
    // What a game (its path) has chosen, from its file; none if it has none.
    static SynthMusic::Assignments load(const std::string& folder, const std::string& game);
    static std::string fileFor(const std::string& folder, const std::string& game);
    // A game's songs: what was chosen for each one alone, and its instruments (for telling
    // which one the game plays). In sound/tracks/<game>/<song>.ini, next to each song.
    static std::vector<SynthMusic::Song> songsFor(const std::string& folder, const std::string& game);
    // A game's sound effects, as Sacar canciones found them (none if it was not run).
    static std::set<uint32_t> effectsFor(const std::string& folder, const std::string& game);

    // The games with songs in their track folder (sound/tracks/<game>/), by file name
    // without extension, and how many: the library marks them with a note.
    const std::map<std::string, int>& gamesWithMusic();

    bool isOpen() const { return open_; }
    void open() { open_ = true; }
    // Draws the window, between ImGui::NewFrame and ImGui::Render.
    void draw(const EditorView& view, EditorRequests& out);

    // A song is playing: the game waits, and its sound is play()'s.
    bool playing() const { return open_ && playing_; }
    // The song playing, for the Partitura: the editor's synthesizer hears it (also when
    // it sounds original), and the channels of its console.
    const SynthMusic& synth() const { return synth_; }
    std::vector<std::string> songVoiceNames() const { return voiceNames(trackSystem()); }
    void play(double seconds, double rate, std::vector<int16_t>& out);
    // Opens a .vgm, .vgz or .spc, or a .zip of them (a vgmrips pack). A file from elsewhere is
    // copied into the game's track folder, so it is there next time.
    bool openTrack(const std::string& path);
    // Plays the open track from `seconds` (the command line's --seek), at the next draw.
    void playFrom(double seconds) { playFrom_ = seconds; }
    // The folder of a game's songs.
    static std::string tracksFor(const std::string& folder, const std::string& game);
    // Sacar canciones for `game` without the window (Sacar la música de todos los
    // juegos), saved as the editor saves them; on a thread of its own. False, with why
    // (or cancelled), when it found none.
    static bool ripGame(const std::string& folder, const std::string& game, SongRipper::Progress* progress, int* saved,
                        std::string* error);

private:
    struct Instrument {
        uint32_t fingerprint = 0;
        SynthMusic::Seen seen;
        bool heard = false;  // in this song (else only in the game's file)
        std::string label;   // "Pulso A", "Ruido B"...
    };
    struct Track {
        std::string path;
        std::string member;  // in a .zip; empty for a file
        std::string title;
        bool operator==(const Track& o) const { return path == o.path && member == o.member; }
    };
    // Exportar a MP3, on a thread of its own: the songs, as chosen on the main thread.
    struct Export {
        Track track;
        SynthMusic::Assignments assigned;  // the game's choices, and over them the song's
        std::string file, title;
        int number = 0;
    };
    struct ExportJob {
        std::thread thread;
        std::atomic<bool> cancel{false}, done{false};
        std::atomic<int> step{0}, steps{1};
        std::atomic<float> part{0};  // of the song it is on
        std::vector<std::string> labels;  // of each song
        std::vector<std::string> written;
        std::string error, folder;
        int kbps = 192;  // the MP3s' bit rate
    };

    void setGame(const EditorView& view);
    void listTracks();
    void addTracks(const std::string& path);
    bool loadTrack(const Track& track);
    void stop();
    static std::string songFile(const Track& track);  // what was chosen for it alone
    // A song's file: its choices, its instruments and how the game asks for it.
    static void writeSong(const std::string& path, const SynthMusic::Song& song);
    static SynthMusic::Song readSong(const std::string& path);
    static int saveRipped(const std::string& folder, const std::string& game, const std::vector<SongRipper::Song>& songs,
                          const std::vector<std::set<uint32_t>>& instruments, const std::set<uint32_t>& effects);
    bool songOpen() const { return !live_ && player_.loaded() && !track_.path.empty(); }
    bool editingSong() const { return songOpen() && forSong_; }  // changes go to the song alone
    SynthMusic::Assignments chosen() const;  // the game's choices, and over them the song's
    SynthMusic::Assignments& target() { return editingSong() ? songOwn_ : own_; }
    std::vector<Instrument> instruments(const SynthMusic& synth) const;
    SynthMusic& listened(const EditorView& view);  // the synthesizer the lists are of
    void applyListening(const EditorView& view);
    void assign(const EditorView& view, uint32_t fingerprint, const SynthMusic::Assignment* a);
    void resetAll(const EditorView& view);
    void save(const EditorView& view);
    void drawTrack(const EditorView& view, EditorRequests& out);
    void drawInstruments(const EditorView& view, const std::vector<Instrument>& list);
    void drawChannels(const EditorView& view, const std::vector<Instrument>& list);
    void drawAssignment(const EditorView& view, const std::vector<Instrument>& list);
    void startRip();
    void drawRip();
    void finishRip();
    static bool readTrack(const Track& track, VgmFile* file);
    void startExport(const std::vector<Track>& which);
    void drawExport();
    void finishExport();
    void stopRecording(Console* console, bool keep);
    void saveSnapshot(Console* console);  // the SNES's music now, as an .spc
    static int songsIn(const std::string& folder);  // .vgm, .vgz and .zip
    ConsoleSystem trackSystem() const;  // whose channels the lists show

    std::string folder_;
    bool open_ = false;
    std::string game_, gameName_;
    ConsoleSystem system_ = ConsoleSystem::GameBoy;
    bool live_ = false;  // listing what the game plays, not a song

    SynthMusic synth_;  // the editor's own, for the songs
    VgmPlayer player_;
    Track track_;
    std::vector<Track> tracks_;
    std::map<uint32_t, SynthMusic::Seen> trackSeen_;
    bool playing_ = false;
    bool synthOutput_ = true;
    bool loop_ = true;
    float seekTo_ = -1;
    double playFrom_ = -1;
    int chipPercent_ = 0;
    SynthMusic::Assignments own_;      // for the whole game
    SynthMusic::Assignments songOwn_;  // for the song open alone
    bool forSong_ = true;              // what is changed goes to the song open, not the game
    uint32_t selected_ = 0;
    uint32_t mutedVoices_ = 0, soloVoices_ = 0;
    uint32_t soloInstrument_ = 0;
    std::set<uint32_t> silencedInstruments_;
    bool pendingSlide_ = false;
    std::string message_;
    int effectsVersion_ = 0, effectsSeen_ = 0;  // the .effects file was written again

    int musicVersion_ = 1, musicSeen_ = 0;  // songs changed: the library reads them again
    std::map<std::string, int> withMusic_;

    // Recording the game's music.
    VgmWriter writer_;
    Console* recording_ = nullptr;
    // Sacar canciones, on a thread of its own.
    std::thread ripThread_;
    std::unique_ptr<SongRipper::Progress> ripProgress_;
    std::atomic<bool> ripDone_{false};
    bool ripOk_ = false;
    std::vector<SongRipper::Song> ripSongs_;
    std::vector<std::set<uint32_t>> ripInstruments_;  // each song's
    std::set<uint32_t> ripEffects_;
    std::array<int, SynthMusic::kEqBands> equalizer_{};  // what the editor's synthesizer has
    std::string ripError_, ripGame_;

    std::unique_ptr<ExportJob> export_;
    std::unique_ptr<SynthMusic> exportSynth_;  // the export's, sharing the SoundFont
    bool effectsOriginal_ = true;
    int mp3Kbps_ = 192;  // Exportar a MP3: its bit rate
    bool exportOriginal_ = false;  // Exportar a MP3: the chip's own sound, no synthesizer
    int reverb_ = 40, chorus_ = 20;
    std::string exported_;  // the folder of the last export, to open it
};

}  // namespace plumnin
