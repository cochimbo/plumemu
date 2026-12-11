#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../core/roland.h"
#include "../core/song_export.h"
#include "../core/song_extract.h"
#include "../core/vgm.h"

namespace plumsg {

// What the editor needs to know about the emulator each frame.
struct EditorView {
    int mp3Kbps = 192;  // the bit rate Exportar a MP3 uses (the settings keep it)
    std::string loadedGame;  // path of the game running, empty for none
    bool recording = false;
    double recordedSeconds = 0;
    bool soundfontReady = false;  // the Roland sound can play
    std::function<void()> drawSoundfont;  // the SoundFont drop-down, next to Sintetizador
    std::function<void()> drawEqualizer;  // the synthesizer's equalizer, which the settings keep
    // For a game whose songs plumemu takes out by its own means (open(game, true)): that
    // Sacar canciones is running for it, how far, and whether one of another game is.
    bool ripRunning = false;
    int ripFound = 0;
    float ripFraction = 0;
    bool ripBusy = false;
};

// What the editor asks of the emulator this frame.
struct EditorRequests {
    int mp3Kbps = 0;  // the bit rate chosen in Exportar a MP3, when it changed
    bool chooseTrack = false;     // pick a .vgm to open
    std::string load;             // open this game (to record it)
    bool startRecording = false;  // record the running game's music
    bool stopRecording = false;   // and hand the file to saveRecording()
    bool assignmentsChanged = false;  // the running game's instruments may sound different now
    bool ripSongs = false;  // Sacar canciones for a game of another console (open(game, true))
    bool stopRip = false;   // and stop it
};

// The instrument editor (Sonido > Editor de instrumentos, or a game's menu in the
// library): plays a piece of a game's music, recorded while playing or opened from a
// .vgm, lists the instruments in it and lets each one be given a General MIDI
// instrument, a drum, or its own sound, comparing with the original as it plays.
//
// What is chosen is kept for the song open alone (next to it, in
// sonido/tracks/<game>/<song>.ini) or for the whole game in sonido/<game>.ini. With no
// game it goes to sonido/cache.ini, which every game reads (and where plumsg 0.0.22 and
// older also put each game's choices); the game's own file wins over it, and a song's
// over both while the game plays that song. A song's file also keeps its instruments and,
// for the songs Sacar canciones takes out, how the game asks for it: that is how the
// game's song is told while it plays.
class InstrumentEditor {
public:
    explicit InstrumentEditor(std::string soundFolder);
    ~InstrumentEditor();
    InstrumentEditor(const InstrumentEditor&) = delete;
    InstrumentEditor& operator=(const InstrumentEditor&) = delete;

    // What a game's instruments play: the shared cache, with the game's own on top.
    static RolandSound::Assignments assignmentsFor(const std::string& soundFolder, const std::string& game);
    // A game's sound effects, as Sacar canciones found them (none if it was not run).
    static std::set<uint32_t> effectsFor(const std::string& soundFolder, const std::string& game);
    // A game's songs: what was chosen for each one alone, its instruments and how the game
    // asks for it (an index in *ways, which gets each way the game asks once: for
    // MegaDrive::setSongRequests). From the files next to its songs and recordings.
    static std::vector<RolandSound::Song> songsFor(const std::string& soundFolder, const std::string& game,
                                                   std::vector<SongRequest>* ways);

    // Opens the editor for a game (its path; empty for none: then what is chosen goes
    // to the shared cache only). `songsElsewhere`: a game of a console whose songs the
    // emulator takes out itself (Neo Geo, Game Boy Advance, PC Engine, WonderSwan, Lynx):
    // the editor offers its Sacar canciones (EditorRequests::ripSongs) and lists what it
    // left in the game's track folder, which it does not play.
    void open(const std::string& game, bool songsElsewhere = false);
    bool isOpen() const { return open_; }
    const std::string& game() const { return game_; }
    // Playing a track: the game waits meanwhile and the sound comes from play().
    bool playing() const { return open_ && playing_; }

    // The SoundFont to play the Roland sound with, shared with the emulator's.
    void useSoundfont(const RolandSound& from, int reverb, int chorus, const std::array<int, RolandSound::kEqBands>& equalizer);
    void useEqualizer(const std::array<int, RolandSound::kEqBands>& equalizer) {
        equalizer_ = equalizer;
        synth_.setEqualizer(equalizer);
    }
    void play(double seconds, double rate, std::vector<int16_t>& out);

    // For the score: the open track's notes, all of them (in its player's clock), and
    // where it is.
    bool trackLoaded() const { return player_.loaded(); }
    const RolandSound::Score& trackScore() const { return trackScore_; }
    double trackClock() const { return player_.masterClock(); }
    double trackPosition() const;
    double trackLength() const { return player_.file().seconds(); }
    const RolandSound& synth() const { return synth_; }
    // Its transport, and the instruments switched off (not heard, in either sound).
    void togglePlay();
    void stopTrack();
    void seekTrack(double seconds);
    const std::set<uint32_t>& silencedInstruments() const { return silencedInstruments_; }
    void toggleInstrument(uint32_t fingerprint);

    // Opens a .vgm or .vgz, or a .zip of them (a vgmrips pack: all its songs go in the
    // list); false (and the reason shown in the window) if it cannot. A file from
    // elsewhere is copied into the game's track folder, so it is there next time.
    bool openTrack(const std::string& path);
    // A recording of `game` (its path): saved in sound/tracks/ and opened.
    void saveRecording(const std::vector<uint8_t>& file, const std::string& game);

    // Draws the window; call between ImGui::NewFrame and ImGui::Render.
    void draw(const EditorView& view, EditorRequests& out);

private:
    struct Instrument {
        uint32_t fingerprint = 0;
        RolandSound::Seen seen;
        bool heard = false;  // in this track (else only in the game's file)
        std::string label;   // "FM 3", "PSG 1", "Ruido blanco"...
    };
    std::vector<Instrument> instruments() const;
    std::string gamePath() const;  // sonido/<game>.ini
    std::string cachePath() const { return folder_ + "cache.ini"; }
    std::string tracksFolder() const { return folder_ + "tracks/"; }
    // A song in the list: a file, or a file inside a .zip.
    struct Track {
        std::string path;
        std::string member;  // in the .zip; empty for a file
        std::string title;   // what the list shows
        bool operator==(const Track& o) const { return path == o.path && member == o.member; }
    };
    void listTracks();
    void addTracks(const std::string& path);  // a .vgm/.vgz, or every song in a .zip
    bool loadTrack(const Track& track);
    std::string gameTracksFolder() const { return tracksFolder() + gameName_ + "/"; }
    void loadAssignments();
    // A song's own file, next to it: what was chosen for it alone, its instruments and how
    // the game asks for it ("peticion = ...", kept as it is).
    static std::string songFile(const Track& track);
    static void writeSong(const std::string& path, const RolandSound::Assignments& assigned,
                          const std::set<uint32_t>& instruments, const std::string& request);
    bool songOpen() const { return !game_.empty() && player_.loaded() && !track_.path.empty(); }
    bool editingSong() const { return songOpen() && forSong_; }  // changes go to the song alone
    RolandSound::Assignments chosen() const;  // the shared ones, the game's over them, the song's over those
    std::set<uint32_t> trackInstruments() const;
    void assign(uint32_t fingerprint, const RolandSound::Assignment* a, EditorRequests& out);  // null: back to the rules
    void resetAll(const std::vector<Instrument>& list, EditorRequests& out);  // everything back to the rules
    void save(EditorRequests& out);  // writes the files and hands the synth what they say
    void applyListening();
    void stop();
    void drawTrack(const EditorView& view, EditorRequests& out);
    void drawInstruments(const std::vector<Instrument>& list);
    void drawChannels(const std::vector<Instrument>& list);
    void drawAssignment(const std::vector<Instrument>& list, EditorRequests& out);
    // Sacar canciones: the game's songs taken out of its ROM, on a thread of its own,
    // into its track folder as they are found.
    struct Extraction {
        std::thread thread;
        std::mutex mutex;
        SongExtractor::Progress progress;  // these three under the mutex
        int saved = 0;                     // songs written so far
        std::string error;
        std::atomic<bool> stop{false}, done{false};
        std::atomic<bool> effects{false};  // it wrote the game's sound effects
    };
    void startExtraction();
    void endExtraction();  // stops it if it is running, and waits
    void drawExtraction(EditorRequests& out);
    std::unique_ptr<Extraction> extraction_;
    int extractionSeen_ = 0;  // songs of it already in the list
    bool extracting() const { return extraction_ && !extraction_->done; }

    // Exportar a MP3, on a thread of its own: the songs, as chosen on the main thread.
    struct Export {
        Track track;
        RolandSound::Assignments song;  // what was chosen for it alone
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
    static bool readTrack(const Track& track, VgmFile* file);
    void startExport(const std::vector<Track>& which);
    void drawExport();
    void finishExport();
    int mp3Kbps_ = 192;  // Exportar a MP3: its bit rate
    std::unique_ptr<ExportJob> export_;
    std::unique_ptr<RolandSound> exportSynth_;  // the export's, sharing the SoundFont
    std::string exported_;  // the folder of the last export, to open it
    int reverb_ = 0, chorus_ = 0;
    std::array<int, RolandSound::kEqBands> equalizer_{};

    std::string folder_;  // sonido/, ending in a separator
    bool open_ = false;
    std::string game_;
    std::string gameName_;  // file name without extension
    bool smsGame_ = false;  // Master System or Game Gear: Get songs is experimental there
    // A game of another console (open(game, true)): its songs, as files in its folder.
    bool elsewhere_ = false;
    std::vector<std::string> elsewhereSongs_;  // the MP3s (or .vgz) there, by name
    bool wasRipping_ = false;
    void listElsewhere();
    void drawElsewhere(const EditorView& view, EditorRequests& out);
    RolandSound synth_;
    VgmPlayer player_;
    Track track_;               // the open one
    std::vector<Track> tracks_;  // the game's songs and recordings, and tracks opened since
    std::map<uint32_t, RolandSound::Seen> trackSeen_;  // the open track's instruments
    bool playing_ = false;
    bool rolandOutput_ = true;
    bool soundfontReady_ = false;
    bool loop_ = true;
    float seekTo_ = -1;  // seconds, while the position slider is dragged
    RolandSound::Assignments cache_, own_;
    RolandSound::Assignments songOwn_;  // for the song open alone
    bool forSong_ = true;               // what is changed goes to the song open, not the game
    uint32_t selected_ = 0;
    uint32_t mutedVoices_ = 0, soloVoices_ = 0;  // RolandSound voice bits, and bit 10 the DAC
    uint32_t soloInstrument_ = 0;
    std::set<uint32_t> silencedInstruments_;  // switched off, until another track opens
    RolandSound::Score trackScore_;
    bool pendingSlide_ = false;  // the volume slider changed an instrument not yet saved
    std::string message_;
};

}  // namespace plumsg
