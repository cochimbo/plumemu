#pragma once

#include "frontend/neogeo_music.h"
#include <SDL.h>

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../../nintendo/src/core/console.h"
#include "../../../nintendo/src/frontend/instrument_editor.h"
#include "../../../sega/src/frontend/instrument_editor.h"
#include "../../../sega/src/frontend/music_batch.h"
#include "../../../sega/src/frontend/score_view.h"
#include "../core/system.h"
#include "core/cheat_list.h"
#include "frontend/achievements_ui.h"
#include "frontend/cheat_database.h"
#include "frontend/file_dialog.h"
#include "frontend/fps_counter.h"
#include "frontend/game_info.h"
#include "frontend/genres.h"
#include "imgui.h"
#include "frontend/input.h"
#include "level_games.h"
#include "level_maps.h"
#include "map_viewer.h"
#include "map_window.h"
#include "library.h"
#include "frontend/osk.h"
#include "frontend/manual.h"
#include "screenscraper.h"
#include "settings.h"
#include "video_player.h"

namespace plum {
class BoxShelf;  // render/box_shelf.h
}  // namespace plum

namespace plumemu {

using plumsg::MusicBatch;
using plumsg::ScoreMusic;
using plumsg::ScoreRequests;
using plumsg::ScoreWindow;
using plumsg::BiosInfo;

// What the user asked for this frame; main() carries it out.
struct UiActions {
    std::string load;            // ROM to open
    bool reset = false;
    bool stop = false;           // close the game and go back to the start screen
    bool togglePause = false;
    bool quit = false;
    int windowScale = 0;         // resize the window to this many times 320x224
    int saveState = -1;          // slot to save to / load from, 0-9 (-1 none)
    int loadState = -1;
    bool consoleChanged = false;  // region or pad types changed
    bool neoGeoBiosChanged = false;  // the Neo Geo game being played now wants another BIOS: it is loaded again
    bool fullscreenChanged = false;
    bool settingsChanged = false;  // something in Settings or the controls changed: save the .ini
    bool toggleSlowMotion = false;
    bool measureLag = false;       // measure the game's input lag again, from now
    std::string loadBot;           // a bot file to load for the game (Juego > Cargar bot)
    bool toggleBot = false;        // player 2 is played by the bot, or by the pad again
    bool rewindChanged = false;    // the rewind length changed
    int profile = -1;              // 1 give the game its own 3D profile, 0 drop it, -1 nothing
    int wideProfile = -1;          // the same for its own widescreen
    bool cheatsChanged = false;    // the cheat list was edited: apply it and save it
    bool netHost = false;          // host a netplay game on settings.netPort
    bool netJoin = false;          // join the host at settings.netAddress
    bool netLeave = false;         // leave the netplay game
    std::string cheatsFor;         // open the Trucos window for this game
    std::string optionsFor;        // open the Opciones de este juego window for this game
    bool gameOptionsChanged = false;  // a game's own options were edited: save them (and apply if loaded)
    bool soundChanged = false;        // the synthesizer was switched or retuned
    bool equalizerChanged = false;    // settings.equalizer moved: heard at once, saved with settingsChanged
    bool openEditor = false;          // open the instrument editor for editorFor (empty: no game)
    std::string editorFor;
    bool editorElsewhere = false;     // editorFor's songs are the app's to take out (songsRippedByApp)
    bool startRecording = false;      // the editor's requests: record the game's music,
    bool stopRecording = false;       // stop and hand it over,
    bool assignmentsChanged = false;  // and the game's instruments changed
    bool achievementsChanged = false; // RetroAchievements switched on or off, or hardcore
    int record = 0;                   // start or stop recording: 1 a GIF, 2 a video
    bool openRecordings = false;      // show the folder the recordings go to
    ScoreRequests score;              // the Partitura's transport and switches (a game's play button is togglePause)
    double musicSpeed = 1.0;          // the speed the Partitura asks the music to play at
    // "Borrar ROM...", once confirmed: the file goes (and its saves, states and media with
    // `withData`); the library forgets the game.
    struct DeleteRom {
        std::string path, stem;
        int system = 0;
        bool withData = false;
    } deleteRom;
};

// What the Estado menu shows for each savestate slot.
struct SlotInfo {
    bool used = false;
    std::string when;          // date and time it was saved
    unsigned int texture = 0;  // OpenGL texture with its thumbnail, 0 if none
    int width = 0, height = 0;
};

// What the Opciones de este juego window edits: which options the game has its own
// value of, and the values (the game's where it has its own, the general ones elsewhere).
struct GameOptionsView {
    std::string game;                     // file name, empty when no game was chosen
    std::string path;                     // and its whole path
    Settings* values = nullptr;
    std::set<std::string>* own = nullptr;
    const Settings* general = nullptr;    // to go back to when an option stops being the game's
    InputConfig* controls = nullptr;      // its own console buttons (the general ones are Input's)
    bool loaded = false;                  // the game is the one running: changes apply at once
};

struct UiState {
    bool romLoaded = false;
    int monitorHz = 0;         // the monitor's refresh rate, for Vídeo > Refresco alto
    bool vsyncFailed = false;  // and whether the driver would not wait for it
    int measuredLag = -1;      // the game's input lag as measured while playing it, -1 not yet
    bool measuringLag = false; // being measured now
    bool disc = false;  // a Mega CD disc or an MSU-MD cartridge: its music is CD audio, never Roland
    Family family = Family::Sega;  // whose game is loaded (Sega's with none)
    ConsoleSystem system = ConsoleSystem::MegaDrive;  // and its console
    bool synthOn = false;          // a Nintendo game's music goes through the synthesizer
    plumnin::Console* nintendo = nullptr;  // the Nintendo game's console, for its instrument editor
    std::string romPath;
    bool paused = false;
    bool slowMotion = false;
    bool botLoaded = false;   // the game has a bot loaded
    bool botPlaying = false;  // and it plays player 2
    std::string botName;
    std::string speed;     // badge in the corner while not at normal speed ("<< REBOBINANDO", "x4"...)
    bool hasProfile = false;  // the loaded game has its own 3D profile
    bool hasWideProfile = false;  // the loaded game has its own widescreen
    bool gameOwnPorts = false;    // the loaded game has its own pads in its ports (Opciones de este juego)
    std::string gameName;     // the ROM's file name, for the profile option
    std::vector<const char*> views;  // Renderer::name() of each available view
    std::vector<SlotInfo> slots;     // one per slot, 0-9
    std::vector<Cheat>* cheats = nullptr;  // the cheats of the Trucos window's game, edited in place
    std::string cheatsGame;                // that game's file name
    std::string cheatsPath;                // and its path
    ConsoleSystem cheatsSystem = ConsoleSystem::MegaDrive;  // and its console, whose codes it takes
    GameOptionsView gameOptions;
    // Netplay: a session exists (hosting, joining or playing), and what to say about it.
    bool netSession = false;
    bool netPlaying = false;  // connected: the options that would make the consoles differ are off
    std::string netStatus;
    float netProgress = -1;   // 0..1 while the game is sent, else -1
    // RetroAchievements' hardcore mode is on: no rewinding, slow motion, cheats or loading states.
    bool hardcore = false;
    int recording = 0;         // being recorded: 1 a GIF, 2 a video
    int recordingSeconds = 0;  // and for how long
    const FpsCounter* fps = nullptr;  // drawn over the game while settings.fpsCounter is on
    plumsg::EditorView editor;  // the Sega instrument editor's
    const ScoreMusic* score = nullptr;  // what the Partitura shows (null for nothing)
    // The light guns' crosshairs over the game, in window coordinates, and whether the
    // mouse is aiming one over the picture (its pointer is hidden there).
    struct Crosshair {
        float x = 0, y = 0;
        bool onPicture = false;  // off it, the gun points off the screen
        int gun = 0;             // 0 the first (blue on the Justifier), 1 the Justifier's pink one
    };
    std::vector<Crosshair> crosshairs;
    bool hideMouse = false;
};

// Menu bar and option windows, drawn with Dear ImGui (OpenGL 3) on top of the game.
class Ui {
public:
    Ui(SDL_Window* window, SDL_GLContext context, Settings& settings, Input& input);
    ~Ui();
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    // Feeds the event to ImGui. Returns true when the UI used it up (a binding being
    // assigned), so the emulator should ignore it.
    bool handleEvent(const SDL_Event& e);
    // True while the keyboard belongs to the UI rather than the game.
    bool keyboardBusy() const;
    // True while the mouse is over a menu or window.
    bool mouseBusy() const;

    // Builds this frame's interface. Call once per frame before drawing the game.
    UiActions frame(const UiState& state);
    // Pixels at the top of the window covered by the menu bar.
    int menuHeight() const { return menuHeight_; }
    // Draws the interface over whatever is already on screen.
    void render();

    void openRom() { openRequested_ = true; }
    // The game library: a grid of covers that the pad (or the keyboard) can drive.
    void toggleLibrary();
    void openSettings(int page = 0) { showSettings_ = true; settingsPage_ = page; }
    bool libraryOpen() const { return showLibrary_; }
    bool settingsOpen() const { return showSettings_; }
    // Puts the keyboard on the library's search box (Y on the pad): in console mode, with
    // the on-screen keyboard.
    void focusLibrarySearch() { libraryView_.focusSearch = true; }
    // For screenshots: only the games with maps.
    void filterLibraryByMaps() { libraryView_.withMaps = true; }
    // For screenshots: the library filtered by `genres` (keys), and its list of genres open.
    void filterLibraryByGenres(std::vector<std::string> genres, bool openList) {
        libraryView_.genres = std::move(genres);
        libraryView_.openGenres = openList;
    }
    // For screenshots: the library's 3D view holding still at that step (see BoxShelf::pose).
    void poseBoxes(int step) { boxesPose_ = step; }
    // The pad's right stick (-1 to 1, down positive), which zooms the library's 3D view.
    void setRightStick(float x, float y) { rightStickX_ = x, rightStickY_ = y; }
    // The pad's left stick, the same way, which turns the box or cartridge out in that view.
    void setLeftStick(float x, float y) { leftStickX_ = x, leftStickY_ = y; }
    void openBios() { showBios_ = true; }
    // A PNG or JPEG of the user's as the game's cover, for when ScreenScraper has none; or
    // the whole sleeve (back, spine and front side by side) or the cartridge's label, for
    // its 3D box.
    enum class CoverImage { Front, Sleeve, Label };
    void chooseCoverImage(size_t game, CoverImage kind = CoverImage::Front);
    void useCoverImage(const std::string& file);
    // The Trucos window, for the game main() handed it.
    void openCheats() { showCheats_ = true; }
    // Its lists from internet are still being looked for (or not asked for yet).
    bool cheatsBusy() const {
        return showCheats_ && (cheatDb_.view().busy || cheatDb_.view().game.empty() || cheatsRefit_ > 0);
    }
    void openNetplay() { showNetplay_ = true; }
    void openLevelMaps() { levelMaps_.open(); }
    // Opciones > Controles, on that console's page (-1: the general one).
    void openControls(int system) {
        showControls_ = true;
        controlsSystem_ = system;
        controlsWasOpen_ = true;
    }
    // Where each console's own buttons are kept (one .ini per console, as a game's): read now.
    void setConsoleButtonsFolder(std::string folder);
    // The console's own buttons, or nullptr when it uses the general ones.
    const InputConfig* consoleButtons(ConsoleSystem s) const {
        const auto& b = consoleButtons_[static_cast<size_t>(s)];
        return b ? &*b : nullptr;
    }
    // `controls`: on its Controles tab.
    void openGameOptions(bool controls = false) {
        showGameOptions_ = true;
        gameControlsTab_ = controls;
    }
    bool browserOpen() const { return browser_.isOpen(); }
    Library& library() { return library_; }
    GameInfo& gameInfo() { return gameInfo_; }
    GenreIndex& genres() { return genres_; }
    ScreenScraper& scraper() { return scraper_; }
    MusicBatch& musicBatch() { return musicBatch_; }
    // "Medios de ScreenScraper..." for the library's game `game`: what was downloaded of
    // it, and a search to pick the right game.
    void openMedia(size_t game);
    // Plays a downloaded video in a window in front of everything (or with the system's player).
    void playVideo(const std::string& file, const std::string& title);
    void drawVideo();
    // The Scraping menu's window: 0 its account tab, 1 what to download.
    void openScraping(int tab);
    // Every library game ScreenScraper was not asked about yet (or the account, if it cannot ask).
    // Every game's media: -1 as the Scraping options say, 0 only what is missing, 1 all again.
    void scrapeLibrary(int overwrite = -1);
    // For screenshots: the window for `game`, downloading its media (mode 1), searching for
    // its title (2) or downloading every game's (3).
    void startMedia(size_t game, int mode);
    bool mediaBusy() const {
        return showMedia_ && (scraper_.sheet().busy || scraper_.searchState().busy || scraper_.searchState().previewBusy ||
                              scraper_.batchLeft() > 0);
    }
    // The detail panel still looking for the chosen game's data, or the font still to be made
    // again with characters it lacks (screenshots wait for both).
    bool libraryInfoBusy() const {
        return fontsDirty_ || (showLibrary_ && settings_.libraryDetails && (gameInfo_.sheet().busy || gameInfo_.detailsBusy()));
    }
    // The instrument editor's window, drawn with the rest (not owned).
    void setEditor(plumsg::InstrumentEditor* editor) { editor_ = editor; }
    // The Nintendo games' synthesizer, for their instrument editor, and the folder of the
    // games' choices.
    void setSynth(plumnin::SynthMusic* synth, std::string soundFolder) {
        synth_ = synth;
        soundFolder_ = soundFolder;
        nintendoEditor_.setFolder(std::move(soundFolder));
    }
    void openInstrumentEditor() { nintendoEditor_.open(); }
    // A music file in the instrument editor of its console: a Nintendo one (Game Boy,
    // NES, SPC) in Nintendo's, played from `seek` seconds if not negative; true then.
    bool openNintendoTrack(const std::string& path, double seek = -1);
    // A song of the Nintendo instrument editor is playing: the game waits, and this is its sound.
    bool songPlaying() const { return nintendoEditor_.playing(); }
    const plumnin::InstrumentEditor& nintendoEditor() const { return nintendoEditor_; }
    bool editorOpen() const { return nintendoEditor_.isOpen(); }
    void playSong(double seconds, double rate, std::vector<int16_t>& out) { nintendoEditor_.play(seconds, rate, out); }
    // The Partitura is open: the game's notes are followed even with its own sound.
    bool scoreOpen() const { return score_.isOpen(); }
    void openScore() { score_.setOpen(true); }
    // Juego > Mapas de niveles: its window, which keeps the maps the game's frames make.
    LevelMapsWindow& levelMaps() { return levelMaps_; }
    MapViewerWindow& mapViewer() { return mapViewer_; }
    // The map over the game (the hotkey, the menus): shown or hidden.
    void toggleLevelMap();
    // The music, original or through the synthesizer (the hotkey): switched at the next frame.
    void toggleMusicMode();
    // RetroAchievements' menu, windows and notices (not owned).
    void setAchievements(Achievements* achievements);
    void openAchievements() {
        if (achievements_) achievements_->openAccount();
    }
    void showAchievement(const Achievements::Notice& notice) {
        if (achievements_) achievements_->show(notice);
    }
    // Where the SoundFonts to choose from are: the one that comes with plumsg, and the
    // user's folder (created if missing), listed in Sonido > SoundFont.
    void setSoundfonts(std::string included, std::string folder);
    // Where the 3D view's console models are, the user's first: each folder ends in a slash.
    void setModelFolders(std::vector<std::string> folders) { modelFolders_ = std::move(folders); }
    // Where the games' cheat lists are (ending in a slash): the library marks the games
    // with cheats on.
    void setCheatsFolder(std::string folder) {
        cheatsFolder_ = std::move(folder);
        cheatsRead_ = -1;
    }
    // The states menu: a list of the slots that the pad (or the keyboard) can drive.
    // `tab`: open it on that tab (0 the slots), else on the one it was left on.
    void toggleStateMenu(int tab = -1);
    bool stateMenuOpen() const { return stateMenu_.open; }
    void notify(std::string message);
    // A message the user has to acknowledge, drawn inside the window so that it is seen
    // in full screen too.
    void showError(std::string message) { error_ = std::move(message); }
    // Console mode, for PCs played from the sofa with a pad (Steam Deck, ROG Ally, Legion Go,
    // Big Picture...): Settings::consoleMode, automatic where consoleModeReason() says, or
    // --modo-consola for this session.
    bool consoleMode() const;
    void forceConsoleMode(bool on) { consoleForced_ = on ? 1 : 0; }
    // In console mode, the pad is driving one of the windows (Controles, BIOS, the menu
    // bar...): the game waits and its presses are not the game's.
    // So does the on-screen keyboard, which takes it to type in a text box.
    bool padInWindows() const { return padNav_ || osk_.isOpen(); }

private:
    struct Capture {
        bool active = false;
        int row = 0;          // 0..kButtons-1 console buttons, then hotkeys
        int column = 0;       // 0 keyboard player 1, 1 keyboard player 2, 2 gamepad
        bool append = false;  // add to the existing bindings instead of replacing them
        bool game = false;    // for the Opciones de este juego window's buttons, not the general ones
        int system = -1;      // for that console's own buttons (Opciones > Controles), not the general ones
    };

    void drawMenuBar(const UiState& state, UiActions& out);
    void drawMenuFile(const UiState& state, UiActions& out);
    void drawMenuGame(const UiState& state, UiActions& out);
    void drawMenuState(const UiState& state, UiActions& out);
    void drawMenuConsole(const UiState& state, UiActions& out);
    void drawMenuScraping(const UiState& state, UiActions& out);
    void drawMenuNetwork(const UiState& state, UiActions& out);
    void drawMenuAchievements(const UiState& state, UiActions& out);
    void drawMenuSound(const UiState& state, UiActions& out);
    void drawMenuOptions(const UiState& state, UiActions& out);
    void drawMenuHelp(const UiState& state, UiActions& out);
    void drawMenuLook(const UiState& state, UiActions& out);

    void drawSoundMenu(const UiState& state, UiActions& out);
    void chooseSoundfont(UiActions& out);
    void chooseBot(UiActions& out);
    void chooseTrack(bool forNintendo);  // for that instrument editor
    bool trackForNintendo_ = false;
    bool pendingMusicMode_ = false;
    const std::map<std::string, int>& gamesWithMusic();
    std::string soundFolder_;  // sound/, for Sacar la música de todos los juegos
    std::map<std::string, int> withMusic_;
    // What withMusic_ was made from, to make it anew only when one of them changed.
    std::map<std::string, int> withMusicSega_, withMusicNintendo_;
    bool withMusicBuilt_ = false;
    void drawControls(const UiState& state, UiActions& out);
    void drawConsoleControls(const UiState& state, UiActions& out);
    // The table of bindings of `c`: the console buttons, and the hotkeys too when neither
    // `game` nor a console's (`system` >= 0: its own buttons). `names`: the buttons as that
    // console calls them, only those it has (nullptr: all, by the general names).
    // Returns whether a binding was cleared (a new one arrives later, in finishCapture).
    bool drawBindings(InputConfig& c, bool game, int system = -1, const ConsoleControls* names = nullptr);
    // What is plugged into the ports of `s`, as combos (`menu`: as menu items); whether one changed.
    bool drawPorts(ConsoleSystem s, PortDevices& ports, bool menu);
    // That console's own buttons changed: written to its file and used.
    void consoleButtonsChanged(int system);
    void drawVideo(const UiState& state, UiActions& out);
    void drawAbout();
    void drawMapGames();  // Ayuda > Juegos con mapas: a table a system
    void drawError();
    void drawCheats(const UiState& state, UiActions& out);
    void drawCheatDatabase(const UiState& state, UiActions& out);
    void drawGameOptions(const UiState& state, UiActions& out);
    void drawGameSettings(const UiState& state, UiActions& out);
    void drawGameControls(const GameOptionsView& v, UiActions& out);
    void drawLibrary(UiActions& out);
    void drawLibraryFolders(UiActions& out);
    void drawLibraryGrid(const std::vector<size_t>& visible);
    // The library's background behind the games (grid and list): the chosen colour, and the
    // chosen picture over it, filling `min`-`max` of the current window.
    void drawLibraryBackground(ImVec2 min, ImVec2 max, bool imageOnly = false);
    // The Fondo button's popup: colour or picture, which one and how opaque.
    void drawLibraryBackgroundMenu(UiActions& out);
    void drawLibraryBackgroundControls(UiActions& out);
    // Vista...: the details panel, the covers' size and the background, in one menu.
    void drawLibraryViewMenu(int libraryView, UiActions& out);
    void chooseLibraryBackgroundImage();
    // Decodes the chosen picture into libraryBgTexture_ when it changes; false if it cannot.
    bool loadLibraryBackground();
    unsigned int libraryBgTexture_ = 0;
    int libraryBgWidth_ = 0, libraryBgHeight_ = 0;
    std::string libraryBgLoaded_;  // the file in libraryBgTexture_ (or that failed)
    bool libraryBgFailed_ = false;
    void drawLibraryList(const std::vector<size_t>& visible);
    void drawLibraryBoxes(const std::vector<size_t>& visible);
    void drawLibraryDetails(const std::vector<size_t>& visible);
    void libraryItem(bool clicked, int n);
    // A direction held down in the library goes on moving, faster the longer it is held (the pad's
    // d-pad has no repeat of its own, and the keyboard's is slow and steady).
    bool held_ = false, heldPad_ = false, heldSynthetic_ = false;
    int heldCode_ = 0;
    double heldSince_ = 0, heldNext_ = 0;
    void repeatHeldDirection();
    int detailAction_ = 0;  // what the library's side panel asked for: 1 the cheats, 3 the instrument editor
    // 0 the grid, 1 the list, 2 the 3D boxes.
    void setLibraryView(int view);
    void buildFonts();
    void needGlyphs(const std::string& text);
    void drawMedia(UiActions& out);
    void drawScraping(UiActions& out);
    void drawMediaFound(const Library::Game& g);
    void drawMediaSearch(const Library::Game& g);
    void drawMediaAccount(UiActions& out);
    void drawMediaKinds(UiActions& out);
    // The account and the kinds of media, from the settings to the downloader.
    void applyScraperSettings();
    void drawBios(UiActions& out);
    void drawSystemCard(UiActions& out);
    void drawLynxBoot(UiActions& out);
    void drawNeoGeoBios(UiActions& out);
    void drawGbaBios(UiActions& out);
    void drawColecoBios(UiActions& out);
    void drawVectrexBios(UiActions& out);
    void draw5200Bios(UiActions& out);
    void drawBiosFile(UiActions& out, const char* id, const char* label, std::string& path, int slot, uintmax_t size,
                      const char* wrongSize, const char* problem, uintmax_t otherSize = 0);
    void drawNetplay(const UiState& state, UiActions& out);
    void rescanLibrary();
    void drawDeleteRom(UiActions& out);
    bool handleLibrary(const SDL_Event& e);
    // The games of the chosen tab that match the search and, with `byGenre`, the genres
    // chosen; sorted unless `sorted` is false.
    std::vector<size_t> visibleGames(bool byGenre = true, bool sorted = true);
    // The genres (ui_genres.cpp): a game's own (by hand, else ScreenScraper's, else
    // libretro-database's), as keys (see genre_data.h).
    std::vector<std::string> baseGenres(const Library::Game& g, bool* byHand = nullptr);
    // Those with the genre of each subgenre, for the filter: worked out again for every
    // game when any of them may have changed.
    const std::vector<std::string>& gameGenres(size_t game);
    // Their names to show ("Plataformas / Corre y Salta, Lucha"), empty if none.
    std::string genresText(size_t game);
    // Every genre some game has, by name, each genre's subgenres after it.
    std::vector<std::string> knownGenres();
    // The button next to the search box and its list of genres to tick, and the chosen
    // ones as tags to take off.
    void drawGenreFilter();
    void drawGenreChips();
    // "Géneros...": a game's genres by hand.
    void openGenreEditor(size_t game);
    // Reads the genres of every game's ScreenScraper sheet again.
    void readGenres();
    void drawGenreEditor();
    std::vector<std::vector<std::string>> gameGenres_;
    unsigned gameGenresFor_[4] = {~0u, ~0u, ~0u, ~0u};  // library, sheets, libretro, edits
    unsigned genreEdits_ = 0;                            // goes up with each change by hand
    bool showGenreEditor_ = false;
    std::string genreEditorPath_;
    char genreFind_[64] = "";  // over the filter's list
    char genreEditFind_[64] = "";
    char newGenre_[64] = "";
    bool genresBatch_ = false;  // ScreenScraper was downloading: read the sheets again when it ends
    // How many games the library's tabs have.
    struct LibraryCounts {
        int all = 0, played = 0, favorites = 0;
        int system[kSystemCount] = {};
        int group[kFamilyCount] = {};  // by Family
    };
    LibraryCounts libraryCounts();
    // The tabs the pad goes through: all, history, favourites, then each maker with games
    // and, if it has more than one, its consoles with games.
    std::vector<int> shownLibraryTabs(const LibraryCounts& n) const;
    void drawLibraryConsoles(int group, const LibraryCounts& n);
    void drawLibraryHeader(UiActions& out);
    void drawLibraryRail(const LibraryCounts& n);
    void drawLibraryCarousel(const std::vector<size_t>& visible);
    // The view in use: 0 the grid, 1 the list, 2 the 3D boxes, 3 the carousel.
    int libraryViewNow() const { return settings_.libraryBoxes ? 2 : settings_.libraryList ? 1 : settings_.libraryCarousel ? 3 : 0; }
    int railFor_ = -100;  // the console strip's tab last scrolled into view
    float carouselAt_ = 0.0f;  // where the carousel is, in games, moving to the chosen one
    void drawLibraryFoot();
    bool libraryTools_ = false;  // the library's folders, ScreenScraper and BIOS rows are shown
    // The consoles' icons ScreenScraper gave, as textures (again when more arrive).
    void loadConsoleIcons();
    struct ConsoleIcon {
        unsigned int texture = 0;
        int width = 0, height = 0;
    };
    ConsoleIcon consoleIcons_[kSystemCount];
    ConsoleIcon consolePhotos_[kSystemCount];  // the console's photo, for the start screen's cards
    // Each console's pad as ScreenScraper has it (Opciones > Controles), and for which of its arrivals.
    ConsoleIcon padPictures_[kSystemCount];
    unsigned padPicturesFor_ = ~0u;
    void loadPadPictures();
    // The console's pad, `height` tall: ScreenScraper's picture if there is one, else plumemu's drawing.
    void padPictureItem(ConsoleSystem s, float height);
    // Photos of what goes in the ports that come with plumemu (assets/pads), as textures.
    ConsoleIcon devicePhotos_[kDeviceCount];
    bool devicePhotosLoaded_ = false;
    void loadDevicePhotos();
    // What is plugged into a port of console `s`, `height` tall: the console's own pad as
    // padPictureItem, else its photo, else plumemu's drawing.
    void deviceItem(Device d, ConsoleSystem s, float height);
    // A texture in the drawings' box (1.6 by 1), as big as it fits, as an item.
    static void pictureItem(const ConsoleIcon& p, float height);
    unsigned consoleIconsFor_ = ~0u;
    std::string consoleIconsFolder_;
    // Whether the game is one of the favourites (settings_.favorites, by pathKey).
    bool isFavorite(const Library::Game& g);
    std::vector<std::string> favoriteKeysFor_;
    std::set<std::string> favoriteKeys_;
    int favoriteFrame_ = -1;
    // Goes to a tab of the library (Settings::librarySystem).
    void setLibraryTab(int tab);
    void drawStateMenu(const UiState& state, UiActions& out);
    void drawStateSlots(const UiState& state);
    // The options of the states menu's tab `tab` (1 on): the ones that change while playing.
    void drawStateOptions(int tab, const UiState& state, UiActions& out);
    bool handleStateMenu(const SDL_Event& e);
    void drawOverlays(const UiState& state);
    void drawHome(const UiState& state, UiActions& out);  // the start screen: backdrop, logo and the main buttons
    void drawCrosshairs(const UiState& state);
    // The FPS counter and its graph, in settings_.fpsCorner; `badge` says the speed badge
    // takes the top right corner.
    void drawFpsCounter(const FpsCounter& fps, bool badge);
    // Hides the mouse pointer while a game runs and the mouse has been still a while.
    void hideIdleCursor(const UiState& state);
    void finishCapture(int keyOrButton);
    void loadLogo();
    // The interface's size wanted now (1 is 100 %), from the settings and the window.
    float wantedScale() const;
    // Before ImGui's frame: the size, and whether the pad drives the windows (console mode).
    void prepareFrame();

    SDL_Window* window_;
    Settings& settings_;
    Input& input_;
    FileBrowser browser_;
    Library library_;
    bool boxesDragged_ = false;  // the press on the 3D view has moved: no click when it ends
    std::unique_ptr<BoxShelf> shelf_;  // the library's 3D view, made the first time it is shown
    int boxesPose_ = 0;
    float rightStickX_ = 0, rightStickY_ = 0, leftStickX_ = 0, leftStickY_ = 0;
    GameInfo gameInfo_;
    GenreIndex genres_;
    ScreenScraper scraper_;
    MusicBatch musicBatch_;  // Sacar la música de todos los juegos
    NeoGeoSongJob neoGeoSongs_;  // Sacar las canciones de este juego, for the Neo Geo
    void startMusicBatch();
    // Sacar canciones of one game whose songs the app takes out itself (songsRippedByApp).
    void startSongs(const std::string& game, ConsoleSystem system);
    void drawMusicBatch();  // its progress, small, at the bottom right
    bool musicBatchRunning_ = false;
    // The chosen game's manual in the 3D view, and whether it has one (looked for again
    // every few seconds, as it may have just been downloaded).
    ManualReader manual_;
    std::string manualFor_;   // the ROM it was looked for
    std::string manualFile_;  // its manual.pdf, "" if none
    double manualChecked_ = 0;
    std::set<ImWchar> fontExtra_;  // characters beyond the base ranges that texts have needed
    ImVector<ImWchar> fontRanges_;  // the atlas's ranges, alive until it is built
    bool fontsDirty_ = false;
    CheatDatabase cheatDb_;
    plumsg::InstrumentEditor* editor_ = nullptr;  // a Sega game's (AppMain's)
    plumnin::SynthMusic* synth_ = nullptr;
    plumnin::InstrumentEditor nintendoEditor_;   // a Nintendo game's
    std::string editorGame_;     // the game it was opened for from the library (empty: the one running)
    std::string editorRunning_;  // the game running when it was
    ScoreWindow score_;
    LevelMapsWindow levelMaps_;
    MapViewerWindow mapViewer_;
    MapWindow mapWindow_;  // the level map in a window of its own
    std::unique_ptr<AchievementsUi> achievements_;
    std::string includedSoundfont_, soundfontFolder_;
    std::vector<std::string> modelFolders_;
    // The games (by file name without extension) whose cheat list has codes on, and how
    // many; read again every few seconds, and the frame after the Trucos window changes it.
    const std::map<std::string, int>& gamesWithCheats();
    std::string cheatsFolder_;
    std::map<std::string, int> gamesWithCheats_;
    double cheatsRead_ = -1;
    void drawSoundfontMenu(UiActions& out);
    void drawSoundfontCombo(UiActions& out, bool labelled = true);
    void drawEqualizer(UiActions& out);
    unsigned int logoTexture_ = 0;  // the PLUMSG marquee, 0 if it could not be decoded
    int logoWidth_ = 0, logoHeight_ = 0;
    unsigned int iconTexture_ = 0;  // the emu with its plum, 0 if it could not be decoded

    bool showControls_ = false;
    bool showVideo_ = false;
    bool showAbout_ = false;
    bool showMapGames_ = false;
    bool showCheats_ = false;
    bool showLibrary_ = false;
    bool romLoaded_ = false;  // a game is running: B in the library goes back to it
    bool showBios_ = false;
    bool showNetplay_ = false;
    bool showGameOptions_ = false;
    bool gameControlsTab_ = false;  // bring the Opciones de este juego window's Controles tab forward
    char netAddress_[128] = "";
    std::vector<std::string> localAddresses_;  // this computer's, for the host to share
    bool showFolders_ = false;  // the library's list of folders, unfolded
    // What the file browser (or the system dialog) is choosing a file or folder for.
    enum class BrowseFor { Game, LibraryFolder, CdBios, Soundfont, Track, CoverImage, LibraryBackground, Bot };
    BrowseFor browseFor_ = BrowseFor::Game;
    int biosSlot_ = 0;  // the region whose BIOS is being chosen, or the System Card's
    static constexpr int kSystemCardSlot = 3, kLynxBootSlot = 4, kNeoGeoSlot = 5, kGbaBiosSlot = 6, kColecoBiosSlot = 7, k5200BiosSlot = 8,
                         kVectrexBiosSlot = 9;
    std::string coverImageFor_;  // the game (its path) whose cover image is being chosen
    CoverImage coverImageKind_ = CoverImage::Front;  // and what it is meant to be
    std::string biosStatus_;
    std::map<std::string, BiosInfo> biosChecked_;  // what each chosen file looks like, read once
    std::map<std::string, std::string> biosFileChecked_;  // the Lynx's boot ROM and the Advance's BIOS
    std::string neoGeoOptionsPath_;  // the game the Opciones de este juego window last looked at
    bool neoGeoOptionsGame_ = false;  // and whether it is a Neo Geo one
    ConsoleSystem optionsSystem_ = ConsoleSystem::MegaDrive;  // and its console
    // Each console's own buttons (Opciones > Controles), where they are kept, and which the
    // input has now (the console, and a count of changes; -1 none).
    std::array<std::optional<InputConfig>, kSystemCount> consoleButtons_;
    std::string consoleButtonsFolder_;
    int consoleButtonsUsed_ = -1, consoleButtonsChanges_ = 0, consoleButtonsUsedChanges_ = -1;
    int controlsSystem_ = -1;       // the console the Controles window shows (-1: the general buttons)
    bool controlsWasOpen_ = false;  // to show the running game's console when it opens
    std::map<std::string, std::string> neoGeoBiosChecked_;  // why each chosen neogeo.zip is not one
    std::map<std::string, std::string> systemCardChecked_;  // and each System Card: why it is not one
    bool openRequested_ = false;
    bool pendingSave_ = false;  // a binding changed outside frame()
    bool pendingGameOptions_ = false;  // one of a game's own buttons changed outside frame()
    InputConfig* gameControls_ = nullptr;  // the buttons the Opciones de este juego window shows
    bool peekMenu_ = false;  // menu bar hidden but shown while the mouse is at the top
    int consoleForced_ = -1;   // --modo-consola: 1 on, 0 off, -1 as the settings say
    float scale_ = 1.0f;       // the interface's size the fonts and the style were made at
    int textScaleApplied_ = 100;  // the letters' size (percent) the fonts were made at
    bool homeShown_ = false;   // the start screen was drawn last frame: the keys and the pad move through it
    // The file browser of our own instead of the system's dialog (which a pad cannot drive, and which can open
    // behind the game in full screen): in full screen, in console mode and when the pad was used last.
    bool builtInBrowser() const {
        return (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0 || consoleMode() || padDriving_;
    }
    bool padNav_ = false;      // the pad drives ImGui's windows this frame
    bool popupOpenBefore_ = false;  // a drop-down or popup was open when this frame began
    // The library's toolbar (search, genres, views, sort, Vista..., Herramientas, Inicio...) with the
    // pad on it: up from the first row of games gets in, B (or Play) gets out. ImGui drives it.
    bool libraryPadTools_ = false;
    bool libraryEnterTools_ = false;  // put the pad's focus on the toolbar's first item this frame
    // A window opened from the library (Trucos, Opciones de este juego, BIOS, the media, genres...) is
    // in front of it: the pad is that window's, not the library's.
    bool screenOverLibrary() const {
        return showBios_ || showCheats_ || showGameOptions_ || showMedia_ || showScraping_ || showGenreEditor_ || playerOpen_;
    }
    bool focusMenuBar_ = false;  // put the pad on the menu bar's first menu next frame
    bool menuForPad_ = false;
    OnScreenKeyboard osk_;       // console mode's, while a text box is being typed in with the pad
    bool typedOnKeys_ = false;   // the last thing pressed was a real keyboard's: no on-screen one    // the menu bar was hidden and is shown while the pad is on it
    int menuHeight_ = 0;
    void drawSettings(const UiState& state, UiActions& out);  // the global settings: a page per menu of the old menu bar
    bool showSettings_ = false;
    int settingsPage_ = 0;
    bool homeScanned_ = false;  // the start screen asked for the library to be scanned
    int homeCard_ = -1;         // the console of the carousel that has the focus
    int homeRow_ = 0;           // the start screen's focus: 0 the carousel, 1 the doors under it
    int homeDoor_ = 0;          // which door has it there
    int homeCards_ = 0, homeDoors_ = 0;  // how many of each were drawn last
    bool homeActivate_ = false;  // A or Intro on the start screen: drawHome opens what has the focus
    float homeScroll_ = 0.0f;    // where the carousel is sliding to the chosen card from
    int homeStickX_ = 0, homeStickY_ = 0;  // the left stick's direction, to move once per push
    bool handleHome(const SDL_Event& e);
    bool homeFocused_ = false;  // the start screen's first button was given the pad's focus
    Capture capture_;
    Uint32 captureSince_ = 0;  // when the binding being waited for began to be (0: none)
    static constexpr Uint32 kCaptureLapse = 8000;  // ms after which a binding still waited for is given up
    struct StateMenu {
        static constexpr int kTabs = 6;  // Estados, Imagen, 3D, Sonido, Velocidad, Sistema
        bool open = false;
        int selected = 0;
        int slots = 0;
        std::vector<bool> used;  // which slots hold a state, as last drawn
        int overwrite = -1;      // a full slot that Y was pressed on once: a second Y saves over it
        bool scroll = false;  // bring the selected row into view on the next frame
        int load = -1, save = -1;  // chosen this frame, handed over by frame()
        int tab = 0;               // 0 the slots, then the tabs of options (L1 / R1)
        bool tabChanged = false;   // changed with the pad or the keyboard: select it in the tab bar
        int option = 0;            // the option chosen on the tabs of options
        int options = 0;           // how many the tab had, as last drawn
        std::vector<int> changes;  // to the chosen option: -1 left, +1 right, 0 A; applied when drawn
        int held = 0;              // the pad's left (-1) or right (+1) held down, to repeat it
        Uint32 heldSince = 0, repeatAt = 0;
    } stateMenu_;
    struct LibraryView {
        int selected = 0;      // in the filtered list
        int columns = 1;       // of the grid, as last drawn
        bool scroll = false;
        bool focusSearch = false;
        int load = -1;         // index into the filtered list chosen this frame
        bool loadWithMap = false;  // and with the map over it (Jugar con el mapa)
        bool tabChanged = false;  // the console tab was changed with the pad or the keyboard
        bool tabsDrawn = false;   // the tab bar was drawn once (and shows the remembered tab)
        // The menu of one game (right click, X on the pad or the menu key): its index in
        // the filtered list, the item chosen with the pad or the keys, and a request to open it.
        // Jugar, Añadir a / Quitar de favoritos, (Quitar del histórico,) Trucos, Opciones de este juego, Editor de
        // instrumentos, Buscar en ScreenScraper por nombre, Carátula desde imagen, Portada completa, Etiqueta del
        // cartucho, Medios de ScreenScraper: how many it had, as last drawn.
        int menuItems = 10;
        int menuGame = -1;
        int menuItem = 0;
        bool openMenu = false;
        int menuAction = -1;   // item picked with the pad or the keys this frame
        // The confirmation of "Borrar ROM...": the game, and the item chosen (0 Cancelar, the default).
        bool deleteOpen = false, deleteAsk = false;
        int deleteItem = 0, deleteAction = -1;
        std::string deleteTitle, deletePath, deleteStem;
        int deleteSystem = 0;
        float detailScroll = 0;    // the right stick's up / down (-1..1): scrolls the game's sheet
        bool l2Down = false, r2Down = false;  // the triggers, pulled past half: L2 Medios, R2 Vídeo
        int padMedia = 0;          // asked with a trigger this frame: 1 Medios, 2 Vídeo
        char search[96] = "";
        std::vector<std::string> genres;  // the genres chosen to filter by (keys)
        bool genresAll = false;           // the game has every one of them, not just one
        bool openGenres = false;          // open the list of genres on the next frame
        bool withMaps = false;            // only the games whose levels plumemu can map (Con mapa)
        bool descending = false;  // the order, backwards
        bool syncSort = true;     // show the order on the list's headers
        unsigned order = 0;       // the order last drawn, to keep the chosen game when it changes
        size_t selectedGame = 0;  // the chosen one, as an index into the library's games
    } libraryView_;
    // The chosen game and the filtered list's size the covers were last put first for.
    int coversFirstFor_ = -1;
    unsigned libraryChanges_ = 0;  // library_.changes() when its games were last looked at
    size_t coversFirstCount_ = 0;
    // "Medios de ScreenScraper..." for one game of the library.
    bool showMedia_ = false;
    // The video player's modal.
    VideoPlayer video_;
    bool playerOpen_ = false, openVideoPopup_ = false;
    std::string videoTitle_, videoError_;
    // The chosen game's video.mp4, looked for now and then.
    std::string videoFor_, videoFile_;
    double videoChecked_ = 0;
    bool showScraping_ = false;
    bool scraperFailed_ = false;  // the round's error was already told
    int scrapingTab_ = -1;  // to bring forward
    struct MediaView {
        std::string path;    // the game's ROM
        char query[128] = "";
        int system = 0;      // to search in, a ConsoleSystem
        int selected = -1;   // in the search's results
        bool autoPick = false;  // pick the game it is (or the first) once the results arrive
        int tab = 0;         // to bring forward: 1 the search
        bool selectTab = false;
        char user[64] = "", password[64] = "";
    } media_;
    char cheatCode_[64] = "";
    char cheatName_[96] = "";
    std::string cheatError_;
    char cheatFilter_[64] = "";  // over the downloaded list
    int cheatsRefit_ = 0;        // frames left to fit the Trucos window to its new height
    float cheatsWidth_ = 560;
    std::string error_;  // showError(), until acknowledged
    std::string toast_;
    Uint32 toastUntil_ = 0;
    // The pad was used after the mouse: the pointer is hidden and hovers nothing until the mouse moves.
    bool padDriving_ = false;
    static constexpr int kPadAxisDeadZone = 12000;  // of 32767: a stick pushed on purpose
    Uint32 lastMouseMove_ = 0;  // SDL_GetTicks() of the last mouse motion, click or wheel
};

}  // namespace plumemu
