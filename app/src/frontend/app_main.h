#pragma once

// What plumemu's window does besides the common main loop (common/src/frontend/main.cpp),
// called by it at its moments. For a Sega game: the Roland sound, its instrument editor,
// recordings and the Partitura, the Mega CD's BIOS and the light guns. For a Nintendo one:
// its synthesizer, the songs the game asks for, the cartridges' firmware and the test
// pattern.
#include <memory>
#include <set>
#include <string>

#include "../../../nintendo/src/core/songs.h"
#include "../../../nintendo/src/core/synth_music.h"
#include "../../../sega/src/core/roland.h"
#include "../../../sega/src/core/vgm.h"
#include "../../../sega/src/frontend/instrument_editor.h"
#include "../../../sega/src/frontend/light_gun.h"
#include "../../../sega/src/frontend/score_view.h"
#include "core/rewind.h"
#include "mcp/bot.h"
#include "frontend/audio.h"
#include "frontend/main_parts.h"

namespace plumemu {

class AppMain {
public:
    // Before anything else: plumsg's and plumnin's data taken in the first time, and the
    // folders of plumsg's old versions renamed (prepareFolders); the firmware folder
    // (settingsLoaded).
    static void prepareFolders(const Paths& paths, const std::string& settingsDir);
    static void settingsLoaded(const Paths& paths);

    // Once the window, the interface and the console exist; started() after the rest is
    // set up, before any game is loaded.
    void setup(MainContext& m);
    void started() { applySound(); }

    // The region, the ports and the Master System's FM unit, as the settings say.
    void applyConsole();
    // A game's own options taken (or the general ones, for `path` empty).
    void gameOptionsUsed(const std::string& path);
    // A game being opened: before, once it is in (loaded), what to tell about it
    // (loadNotices), and when it could not be opened.
    void beforeLoad(const std::string& path);
    void loaded(const std::string& path);
    void loadNotices();
    void loadFailed(const std::string& path);
    // The game given on the command line, loaded (and its state, if one was asked for).
    void commandLineLoaded() { allNotesOff(); }
    // The windows the command line asks for, at the start: `stage` 0 before the
    // achievements', 1 after them and 2 before the cheats'.
    void openWindows(const AppCommandLine& cmd, int stage);
    // A savestate loaded (or not), by the player or by rewinding.
    void stateLoaded(bool loaded);
    void rewound() { allNotesOff(); }

    // The Trucos window opened for `path`.
    void cheatsFor(const std::string& path);
    // Netplay started (the guest plays on pad 2, which has to be plugged in) and ended.
    void netStarted(bool host);
    void netStopped();
    // In netplay: this player's pad with the light gun they hold (its aim and the
    // mouse's buttons), and the guns from both players' pads, before each frame runs.
    PadState netPad(const PadState& pad) const;
    void netGuns(const PadState& one, const PadState& two);
    // The game is being stopped, and has been (also when the program quits: stopping()).
    void stopping() { stopRecording(); }
    void stopped() {
        allNotesOff();
        bot_.reset();
        botPlays_ = false;
    }

    // Each turn of the loop: the picture's options, the processor's speed when `overclock`
    // can change, and the synthesizer.
    void everyTurn(bool canOverclock, int overclock);
    // The mouse aims a light gun (and does not turn the 3D camera).
    bool mouseAims() const;
    // The interface's state, and what it asked for.
    void fillUiState(UiState& state, bool paused, bool netSession);
    void actions(const UiActions& act, bool& paused, bool padMenuOpen);
    // Plays an instrument editor's track instead of the game, when one plays: true then.
    bool playMusic(double frameSeconds, Audio& audio, FramePacer& pacer, double& turnTarget);
    // How fast the game runs for the Partitura (1 normal).
    double musicSpeed() const { return musicSpeed_; }
    // The light guns' and paddles' state, after the pads', for the frame about to run.
    void aim(bool keyboard);
    // Player 2's pad: the one polled, or the bot's when it plays (and nothing forbids it).
    PadState playerTwo(const PadState& polled, bool allowed);

private:
    plumsg::MegaDrive* sega() const;
    plumnin::Console* nintendo() const;
    void allNotesOff();
    // Sega's: the Roland sound.
    bool loadSoundfont();
    void applyInstruments(const std::string& path);
    void applySound();
    void stopRecording();
    bool smsAimed(int port) const;
    // In netplay, the light gun this player holds (0 or 1, the Justifier's two), or -1.
    int netGun() const;
    int netPlayer_ = -1;  // in netplay, 0 the host and 1 the guest
    // Nintendo's: the synthesizer.
    void watchSongs(std::vector<plumnin::SynthMusic::Song> songs, bool keepAsked);
    void applySynth();

    // The bot of the game, a file of rules over its RAM (mcp/bot.h) that plays player 2.
    void loadBot(const std::string& path, bool announce);
    std::unique_ptr<mcp::BotController> bot_;
    bool botPlays_ = false;

    MainContext* m_ = nullptr;
    std::unique_ptr<plumsg::RolandSound> roland_ = std::make_unique<plumsg::RolandSound>();
    std::unique_ptr<plumsg::InstrumentEditor> editor_;
    // The Roland sound, when chosen and its SoundFont opens; else the chips' own.
    std::string rolandFont_;  // the SoundFont loaded (or tried)
    bool rolandFontOk_ = false;
    // The game's instruments switched off in the Partitura, until another game loads.
    std::set<uint32_t> gameSilenced_;
    // The instrument editor records the game's music while it is played.
    plumsg::VgmWriter recorder_;
    bool recording_ = false;
    double musicSpeed_ = 1.0;  // the Partitura's speed
    ConsoleSystem cheatsSystem_ = ConsoleSystem::MegaDrive;  // the cheats' game's console
    // The Partitura: the editor's track while it has one open, else the game's notes.
    plumsg::ScoreMusic scoreMusic_;
    bool trackScore_ = false;
    bool songScore_ = false;  // the Partitura shows the Nintendo editor's song
    // The light guns' crosshairs, while the second port has one and a Mega Drive game runs,
    // or a Master System game has a Light Phaser or a paddle (whose knob follows the
    // crosshair across) in a port.
    plumsg::LightGunAim gunAim_;
    std::string gunRom_;  // the game gunAim's second gun was last used in
    int lastMouseX_ = -1, lastMouseY_ = -1;
    Uint64 lastAim_ = 0;

    // Nintendo's synthesizer, when chosen and its SoundFont opens; else the chip's own sound.
    std::unique_ptr<plumnin::SynthMusic> synth_ = std::make_unique<plumnin::SynthMusic>();
    std::string synthFont_;  // the SoundFont loaded (or tried)
    bool synthFontOk_ = false;
    const plumnin::Console* synthConsole_ = nullptr;
    std::string synthGame_;
    // The songs the game asks for, as Sacar canciones found how: the synthesizer knows by
    // them which one is playing.
    plumnin::SongWatcher songWatcher_;
};

}  // namespace plumemu
