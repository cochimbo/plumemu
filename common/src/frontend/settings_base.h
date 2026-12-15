#pragma once

#include <istream>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "core/mp3_encode.h"
#include "render/renderer.h"

namespace plum {

// What both programs' menus change apart from the controls and the console's own
// settings (each program's Settings, which is one of these with its sound, ports and
// BIOS added). They live in plumsg.ini or plumnin.ini, read and written by
// settings_ini.cpp, which each program builds with its own Settings.
struct SettingsBase {
    static constexpr size_t kMaxRecent = 10;
    static constexpr size_t kMaxHistory = 200;
    // The library's tabs besides the consoles' (librarySystem): every game, the ones
    // played lately and the favourites.
    static constexpr int kTabAll = -1, kTabFavorites = -2, kTabHistory = -3;
    // A maker's consoles together (Settings::kGroupKeys): kTabGroupFirst, kTabGroupFirst - 1...
    static constexpr int kTabGroupFirst = -10;
    static constexpr int groupTab(int group) { return kTabGroupFirst - group; }
    static constexpr int tabGroup(int tab) { return tab <= kTabGroupFirst ? kTabGroupFirst - tab : -1; }
    static constexpr int kMaxRewindSeconds = 60;

    std::string language;  // "es", "en", "fr" or "pt"; empty: the system's, decided at start
    // Console mode, for PCs played from the sofa with a pad (Steam Deck, Big Picture): full
    // screen, no menu bar, the library at start, bigger letters and the pad in every window.
    // 0 automatic (on when Steam's game mode or Big Picture started the program), 1 on, 2 off.
    int consoleMode = 0;
    // The size of the interface in percent (kMinUiScale-kMaxUiScale); 0 automatic: 100,
    // or after the screen's height in console mode.
    static constexpr int kMinUiScale = 50, kMaxUiScale = 250;
    int uiScale = 0;
    // The size of the letters alone, in percent (kMinTextScale-kMaxTextScale), over the interface's size.
    static constexpr int kMinTextScale = 75, kMaxTextScale = 250;
    int textScale = 100;
    // The look (colours, typefaces) by name: one built in or a themes/*.ini of the user's.
    std::string look = "Noche";
    std::string view = "2D";  // Renderer::name() of the active view
    RenderOptions render;
    // Draw every sprite on a line, without the console's limit that makes them flicker.
    bool unlimitedSprites = false;
    // Widescreen: columns added on the left and on the right (up to
    // VideoFrame::kMaxWideSide), with the planes and sprites past the edges of the screen.
    int wideLeft = 0, wideRight = 0;
    int windowScale = 3;
    bool fullscreen = false;
    // High refresh: on a 100 or 120 Hz monitor, with vsync, each console frame on two
    // refreshes (PAL games ask for 100 Hz in fullscreen); 2 puts black on the second one
    // (black frame insertion: less motion blur, a darker picture). 0 off.
    int highRefresh = 0;
    bool showMenu = false;  // the menu bar: off, the game's menu and the settings screen replace it
    int volume = 80;  // 0-100
    // The bit rate of the MP3s the instrument editors export, in kbit/s (one of kMp3Kbps).
    int mp3Kbps = 192;
    bool mute = false;
    // The console's processor speed in percent (100 off, up to kMaxOverclock), for games
    // that slow down. In a netplay game the host's counts; hardcore mode keeps it at 100.
    static constexpr int kMaxOverclock = 400;
    int overclock = 100;
    int stateSlot = 0;  // 0-9
    // The automatic state, in its own slot (kAutoSlot) apart from the ten manual ones: saved
    // when the game is closed, loaded when a game is opened.
    bool autoSaveState = false;
    bool autoLoadState = false;
    // Cyclic autosave: the same automatic state rewritten every this many minutes while a game
    // runs, to lose little after a crash (0 off).
    static constexpr int kAutoSaveMinutes[] = {0, 1, 2, 5, 10, 15, 30};
    int autoSaveMinutes = 0;
    int rewindSeconds = 20;  // how far back rewinding reaches, 0 = off
    int fastForward = 4;     // fast-forward speed, times normal (2-10)
    int slowMotion = 50;     // slow-motion speed, percent of normal (10-90)
    // Run-ahead: frames of input lag taken away by showing the picture that many frames
    // ahead (0 off, up to kMaxRunAhead).
    static constexpr int kMaxRunAhead = 4;
    int runAhead = 0;
    // Frame delay: with vsync (high refresh), milliseconds to wait after the monitor's refresh
    // before reading the pads and running the frame, so they are read closer to the moment
    // the picture is shown (0 off, up to kMaxFrameDelay; less if the frame would not fit).
    // Each game's own input lag, measured while it is played (core/input_lag.h), by pathKey():
    // the frames it takes to show a press (0: none to take away). With autoRunAhead, a game
    // measured runs that many frames ahead (up to kMaxRunAhead) instead of runAhead.
    struct MeasuredLag {
        std::string path;
        int frames = 0;
    };
    std::map<std::string, MeasuredLag> inputLag;
    bool autoRunAhead = false;
    // The game's measured lag, -1 if it has not been measured.
    int measuredLag(const std::string& path) const {
        const auto it = inputLag.find(pathKey(path));
        return it == inputLag.end() ? -1 : it->second.frames;
    }
    static constexpr int kMaxFrameDelay = 12;
    int frameDelay = 0;
    // With vsync, wait for the graphics card to finish each picture (glFinish) so the driver
    // cannot keep frames queued: up to two frames less of lag, but on some drivers the loop
    // then misses refreshes (it is switched off by itself when that happens). Off at first.
    bool gpuSync = false;
    // The sound queued ahead of the speakers, in milliseconds (one of kAudioLatencies): less is
    // heard sooner, but crackles on a slow or busy computer.
    static constexpr int kAudioLatencies[] = {25, 35, 50, 80};
    int audioLatency = 50;
    // The frames-per-second counter over the game, with its graph, and the corner it is
    // in: 0 top left, 1 top right, 2 bottom left, 3 bottom right.
    static constexpr int kFpsCorners = 4;
    bool fpsCounter = false;
    int fpsCorner = 3;
    std::vector<std::string> recent;  // most recent first
    // Every game played (up to kMaxHistory), the last one first: the library's Histórico tab.
    std::vector<std::string> history;
    // The games marked as favourites in the library (its game menu), in the order marked.
    std::vector<std::string> favorites;
    // The genres given to games by hand (their menu, Géneros...), by pathKey(): the ROM as
    // written and its tags (keys, see genre_data.h), which replace what ScreenScraper and
    // libretro-database say of it. An empty list: no genre at all.
    struct GenreEdit {
        std::string path;
        std::vector<std::string> tags;
    };
    std::map<std::string, GenreEdit> gameGenres;
    std::string lastFolder;
    std::vector<std::string> libraryFolders;  // where the game library looks for games
    bool libraryAtStart = false;  // the library instead of Home (the consoles' carousel) when it starts without a ROM
    int librarySystem = -1;       // the library's tab: kTabAll, kTabHistory, kTabFavorites, a groupTab or a ConsoleSystem
    bool libraryList = false;     // the library as a list (title, console, year...) instead of a grid of covers
    bool libraryCarousel = true;  // the library as a carousel of covers (the view when neither the list nor the boxes is chosen; off: the grid)
    bool libraryBoxes = false;    // the library as a row of 3D boxes that open (wins over libraryList)
    bool libraryDetails = true;   // the panel on the right with the chosen game's cover, data and description
    static constexpr int kMinCoverWidth = 90, kMaxCoverWidth = 300;
    int libraryCoverWidth = 150;  // the width of the grid's covers, in pixels: smaller ones fit more to a row
    static constexpr int kLibrarySorts = 5;
    int librarySort = 0;          // what the games are sorted by: 0 title, 1 console, 2 year, 3 genre, 4 developer
    // The library's background: a plain colour (0xRRGGBB) or, with libraryBackgroundImage set and
    // libraryBackgroundIsImage, that picture over the colour at libraryBackgroundOpacity percent.
    static constexpr unsigned kDefaultLibraryBackground = 0x050506;
    unsigned libraryBackgroundColor = kDefaultLibraryBackground;
    bool libraryBackgroundIsImage = false;
    std::string libraryBackgroundImage;
    int libraryBackgroundOpacity = 100;  // 0-100
    // Netplay: the UDP port to host on (and to join when the address has none), the
    // last host joined and the input delay in frames.
    static constexpr int kDefaultNetPort = 7845;
    int netPort = kDefaultNetPort;
    std::string netAddress;
    int netInputDelay = 2;
    // RetroAchievements: on or off, the account (its token, never the password) and
    // hardcore mode.
    bool achievements = false;
    std::string raUser;
    std::string raToken;
    bool raHardcore = false;
    // ScreenScraper (screenscraper.fr), for the library's media: the user's account, a
    // developer account if the program was built without one, and the kinds of media to
    // download (SsKind ids with commas; empty: the usual ones).
    std::string ssUser, ssPassword;
    std::string ssDevId, ssDevPassword;
    std::string ssMedia;
    // Downloading a game again overwrites what it has (else only what is missing is added).
    bool ssOverwrite = false;

    void addRecent(const std::string& path);
    void removeRecent(const std::string& path);
    // Puts `path` first in the history.
    void addHistory(const std::string& path);
    void removeHistory(const std::string& path);
    bool isFavorite(const std::string& path) const;
    // Marks `path` as a favourite, or takes it out of them.
    void setFavorite(const std::string& path, bool favorite);
    // The same game's path however it was written: slashes either way and, on Windows,
    // letters in either case.
    static bool samePath(const std::string& a, const std::string& b);
    static std::string pathKey(const std::string& path);
};

// What settings_ini.cpp and each program's settings.cpp read and write values with.
namespace ini {
std::string lower(std::string s);
bool yes(const std::string& value);  // yes, 1 or true (iniName's spellings too)
inline const char* flag(bool b) { return b ? "yes" : "no"; }
extern const char* const kRegionNames[4];  // auto, japan, usa, europe
}  // namespace ini

}  // namespace plum
