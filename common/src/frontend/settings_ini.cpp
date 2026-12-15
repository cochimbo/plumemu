// Reads and writes the program's .ini (plumsg.ini or plumnin.ini): the sections both
// programs have. Built by each program with its own Settings (frontend/settings.h), whose
// parseKey, writeAudio, writeConsole and writeAfterLibrary add what only its consoles have.
#include "frontend/secret_store.h"
#include <filesystem>
#include "frontend/settings.h"

#include "core/app_info.h"
#include "core/ini_names.h"
#include "core/video_frame.h"
#include "render/profile3d.h"
#include "frontend/genre_data.h"

#include <algorithm>
#include <iterator>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace plum {

namespace ini {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool yes(const std::string& v) {
    const std::string l = lower(v);
    return l == "1" || iniName(l) == "yes" || l == "true";
}

const char* const kRegionNames[4] = {"auto", "japan", "usa", "europe"};

}  // namespace ini

namespace {

using ini::flag;
using ini::lower;
using ini::yes;

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

constexpr const char* kScaleNames[] = {"integer", "fit", "stretch"};
// (Only plumnin has the LCD, and it is not read back: as it was.)
constexpr const char* kFilterNames[] = {"none", "scanlines", "crt", "lcd"};
constexpr const char* kUpscaleNames[] = {"none", "xbr", "anime4k"};
constexpr const char* kLibrarySortKeys[] = {"title", "console", "year", "genre", "developer"};
static_assert(std::size(kLibrarySortKeys) == SettingsBase::kLibrarySorts, "one key per order");

}  // namespace

void SettingsBase::addRecent(const std::string& path) {
    removeRecent(path);
    recent.insert(recent.begin(), path);
    if (recent.size() > kMaxRecent) recent.resize(kMaxRecent);
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) lastFolder = path.substr(0, slash);
}

void SettingsBase::removeRecent(const std::string& path) {
    recent.erase(std::remove(recent.begin(), recent.end(), path), recent.end());
}

std::string SettingsBase::pathKey(const std::string& path) {
    std::string k = path;
    std::replace(k.begin(), k.end(), '\\', '/');
#ifdef _WIN32
    k = lower(k);
#endif
    return k;
}

bool SettingsBase::samePath(const std::string& a, const std::string& b) { return pathKey(a) == pathKey(b); }

void SettingsBase::removeHistory(const std::string& path) {
    history.erase(std::remove_if(history.begin(), history.end(), [&](const std::string& h) { return samePath(h, path); }),
                  history.end());
}

void SettingsBase::addHistory(const std::string& path) {
    if (path.empty()) return;
    removeHistory(path);
    history.insert(history.begin(), path);
    if (history.size() > kMaxHistory) history.resize(kMaxHistory);
}

bool SettingsBase::isFavorite(const std::string& path) const {
    return std::any_of(favorites.begin(), favorites.end(), [&](const std::string& f) { return samePath(f, path); });
}

void SettingsBase::setFavorite(const std::string& path, bool favorite) {
    if (path.empty() || isFavorite(path) == favorite) return;
    if (favorite) favorites.push_back(path);
    else
        favorites.erase(std::remove_if(favorites.begin(), favorites.end(), [&](const std::string& f) { return samePath(f, path); }),
                        favorites.end());
}

}  // namespace plum

namespace PLUM_APP_NAMESPACE {

using plum::ini::flag;
using plum::ini::lower;
using plum::ini::yes;

Settings Settings::load(const std::string& path) {
    Settings s;
    std::ifstream in(path);
    parse(in, s);
    return s;
}

void Settings::parse(std::istream& in, Settings& s) {
    std::string line, section;
    std::string genresRom;  // [genres]: the game the next "tags" line is for
    std::string lagRom;     // [input_lag]: the game the next "frames" line is for
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = iniName(lower(trim(line.substr(1, line.size() - 2))));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = iniName(lower(trim(line.substr(0, eq))));
        const std::string value = trim(line.substr(eq + 1));

        if (section == "interface") {
            if (key == "language") s.language = lower(value);
            else if (key == "console_mode") {
                const std::string v = iniName(lower(value));
                s.consoleMode = v == "yes" ? 1 : v == "no" ? 2 : 0;
            } else if (key == "size") {
                const int v = std::atoi(value.c_str());
                s.uiScale = v <= 0 ? 0 : std::clamp(v, kMinUiScale, kMaxUiScale);
            } else if (key == "look") {
                if (!value.empty()) s.look = value;
            } else if (key == "text_size") {
                const int v = std::atoi(value.c_str());
                s.textScale = v <= 0 ? 100 : std::clamp(v, kMinTextScale, kMaxTextScale);
            }
        } else if (section == "video") {
            if (key == "view") s.view = value;
            else if (key == "scale") {
                for (int i = 0; i < 3; ++i)
                    if (iniName(lower(value)) == kScaleNames[i]) s.render.scale = static_cast<ScaleMode>(i);
            } else if (key == "smooth") s.render.smooth = yes(value);
            else if (key == "filter") {
                for (int i = 0; i < 3; ++i)
                    if (iniName(lower(value)) == kFilterNames[i]) s.render.filter = static_cast<Filter2D>(i);
            } else if (key == "filter_strength") s.render.filterStrength = std::clamp(std::atoi(value.c_str()), 0, 100) / 100.0f;
            else if (key == "upscaling") {
                for (int i = 0; i < 3; ++i)
                    if (iniName(lower(value)) == kUpscaleNames[i]) s.render.upscale = static_cast<Upscale2D>(i);
            } else if (read3DKey(key, value, s.render)) continue;
            else if (key == "square_pixels") s.render.squarePixels = yes(value);
            else if (key == "no_sprite_limit") s.unlimitedSprites = yes(value);
            else if (key == "widescreen") {  // as the first version wrote it: no, 16:10 or 16:9
                s.wideLeft = s.wideRight = 0;
                for (const Widescreen& w : kWidescreens)
                    if (iniName(lower(value)) == w.name) s.wideLeft = s.wideRight = w.columns;
            } else if (key == "widescreen_left") s.wideLeft = std::clamp(std::atoi(value.c_str()), 0, VideoFrame::kMaxWideSide);
            else if (key == "widescreen_right") s.wideRight = std::clamp(std::atoi(value.c_str()), 0, VideoFrame::kMaxWideSide);
            else if (key == "window_scale") s.windowScale = std::clamp(std::atoi(value.c_str()), 1, 8);
            else if (key == "fullscreen") s.fullscreen = yes(value);
            else if (key == "high_refresh") s.highRefresh = std::clamp(std::atoi(value.c_str()), 0, 2);
            else if (key == "menu_bar") s.showMenu = yes(value);
        } else if (section == "audio") {
            if (key == "volume") s.volume = std::clamp(std::atoi(value.c_str()), 0, 100);
            else if (key == "mute") s.mute = yes(value);
            else if (key == "latency_ms") {
                const int ms = std::atoi(value.c_str());
                if (std::find(std::begin(kAudioLatencies), std::end(kAudioLatencies), ms) != std::end(kAudioLatencies))
                    s.audioLatency = ms;
            }
            else if (key == "mp3_bitrate") {
                const int kbps = std::atoi(value.c_str());
                if (std::find(std::begin(kMp3Choices), std::end(kMp3Choices), kbps) != std::end(kMp3Choices)) s.mp3Kbps = kbps;
            } else s.parseKey(section, key, value);
        } else if (section == "speed") {
            if (key == "rewind_seconds") s.rewindSeconds = std::clamp(std::atoi(value.c_str()), 0, kMaxRewindSeconds);
            else if (key == "fast_forward") s.fastForward = std::clamp(std::atoi(value.c_str()), 2, 10);
            else if (key == "slow_motion") s.slowMotion = std::clamp(std::atoi(value.c_str()), 10, 90);
            else if (key == "run_ahead") s.runAhead = std::clamp(std::atoi(value.c_str()), 0, kMaxRunAhead);
            else if (key == "frame_delay") s.frameDelay = std::clamp(std::atoi(value.c_str()), 0, kMaxFrameDelay);
            // (gpu_sync, its first name, was on by default and written to every .ini: it is not
            // read, so that the option starts off for everyone.)
            else if (key == "gpu_finish") s.gpuSync = yes(value);
            else if (key == "auto_run_ahead") s.autoRunAhead = yes(value);
            else if (key == "fps_counter") s.fpsCounter = yes(value);
            else if (key == "fps_counter_corner") s.fpsCorner = std::clamp(std::atoi(value.c_str()), 0, kFpsCorners - 1);
        } else if (section == "states") {
            if (key == "slot") s.stateSlot = std::clamp(std::atoi(value.c_str()), 0, 9);
            else if (key == "auto_save_on_exit") s.autoSaveState = yes(value);
            else if (key == "auto_load_on_start") s.autoLoadState = yes(value);
            else if (key == "auto_save_minutes") s.autoSaveMinutes = std::clamp(std::atoi(value.c_str()), 0, 120);
        } else if (section == "library") {
            if (key == "folder") {
                if (!value.empty() && std::find(s.libraryFolders.begin(), s.libraryFolders.end(), value) == s.libraryFolders.end())
                    s.libraryFolders.push_back(value);
            } else if (key == "library_at_start") s.libraryAtStart = yes(value);  // open_at_start (before Home) is left behind
            else if (key == "view") {
                const std::string view = iniName(lower(value));
                s.libraryList = view == "list";
                s.libraryBoxes = view == "boxes";
                s.libraryCarousel = view != "grid" && view != "list" && view != "boxes";
            }
            else if (key == "details") s.libraryDetails = yes(value);
            else if (key == "cover_width")
                s.libraryCoverWidth = std::clamp(std::atoi(value.c_str()), Settings::kMinCoverWidth, Settings::kMaxCoverWidth);
            else if (key == "background") s.libraryBackgroundIsImage = iniName(lower(value)) == "image";
            else if (key == "background_color") {
                const std::string v = value.size() && value[0] == '#' ? value.substr(1) : value;
                char* end = nullptr;
                const unsigned long c = std::strtoul(v.c_str(), &end, 16);
                if (v.size() == 6 && end && !*end) s.libraryBackgroundColor = static_cast<unsigned>(c);
            }
            else if (key == "background_image") s.libraryBackgroundImage = value;
            else if (key == "background_opacity")
                s.libraryBackgroundOpacity = std::clamp(std::atoi(value.c_str()), 0, 100);
            else if (key == "sort") {
                s.librarySort = 0;
                for (int i = 0; i < Settings::kLibrarySorts; ++i)
                    if (iniName(lower(value)) == kLibrarySortKeys[i]) s.librarySort = i;
            } else if (key == "system") {
                s.librarySystem = kTabAll;
                const std::string v = iniName(lower(value));
                if (v == "history") s.librarySystem = kTabHistory;
                else if (v == "favorites") s.librarySystem = kTabFavorites;
                for (int i = 0; i < kSystemCount; ++i)
                    if (v == kSystemKeys[i]) s.librarySystem = i;
                for (int i = 0; i < Settings::kGroupCount; ++i)
                    if (v == Settings::kGroupKeys[i]) s.librarySystem = groupTab(i);
            }
        } else if (section == "network") {
            if (key == "port") s.netPort = std::clamp(std::atoi(value.c_str()), 1, 65535);
            else if (key == "address") s.netAddress = value;
            else if (key == "input_delay") s.netInputDelay = std::clamp(std::atoi(value.c_str()), 0, 6);
        } else if (section == "achievements") {
            if (key == "enabled") s.achievements = yes(value);
            else if (key == "user") s.raUser = value;
            else if (key == "token") s.raToken = unprotectSecret(value);
            else if (key == "hardcore") s.raHardcore = yes(value);
        } else if (section == "screenscraper") {
            if (key == "user") s.ssUser = value;
            else if (key == "password") s.ssPassword = unprotectSecret(value);
            else if (key == "dev_id") s.ssDevId = value;
            else if (key == "dev_password") s.ssDevPassword = unprotectSecret(value);
            else if (key == "media") s.ssMedia = value;
            else if (key == "overwrite") s.ssOverwrite = yes(value);
        } else if (section == "recent") {
            if (key == "rom" && !value.empty() && s.recent.size() < kMaxRecent) s.recent.push_back(value);
            else if (key == "last_folder") s.lastFolder = value;
        } else if (section == "history") {
            if (key == "rom" && !value.empty() && s.history.size() < kMaxHistory) {
                bool seen = false;
                for (const auto& h : s.history) seen = seen || samePath(h, value);
                if (!seen) s.history.push_back(value);
            }
        } else if (section == "favorites") {
            if (key == "rom" && !value.empty()) s.setFavorite(value, true);
        } else if (section == "input_lag") {
            if (key == "rom") lagRom = value;
            else if (key == "frames" && !lagRom.empty()) {
                s.inputLag[pathKey(lagRom)] = {lagRom, std::clamp(std::atoi(value.c_str()), 0, 60)};
                lagRom.clear();
            }
        } else if (section == "genres") {
            if (key == "rom") genresRom = value;
            else if (key == "tags" && !genresRom.empty()) {
                s.gameGenres[pathKey(genresRom)] = {genresRom, splitGenres(value)};
                genresRom.clear();
            }
        } else {
            s.parseKey(section, key, value);
        }
    }
}

bool Settings::save(const std::string& path, const InputConfig& input) const {
    std::ofstream out(path);
    if (!out) return false;
#ifndef _WIN32
    // It may hold a password: the owner alone reads it.
    std::error_code permissionError;
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, permissionError);
#endif
    input.write(out);
    write(out);
    return static_cast<bool>(out);
}

void Settings::write(std::ostream& out) const {
    out << "\n[interface]\n"
        << "# language: es (español), en (English), fr (français) or pt (português); empty: the system's.\n"
        << "language = " << language << "\n"
        << "# console_mode: auto (on in Steam's game mode or Big Picture), yes or no. Full screen,\n"
        << "# no menu bar, the library at start, bigger letters and the pad in every window.\n"
        << "# size: the size of the interface in percent (75 to 250); auto: after the screen in console mode.\n"
        << "console_mode = " << (consoleMode == 1 ? "yes" : consoleMode == 2 ? "no" : "auto") << "\n"
        << "size = ";
    if (uiScale > 0) out << uiScale;
    else out << "auto";
    out << "\n"
        << "# text_size: the size of the letters alone, in percent (75 to 250), over the interface's size.\n"
        << "text_size = " << textScale << "\n"
        << "# look: the colours and typefaces, a built-in one (Noche, Atardecer, Bosque...) or a themes/*.ini's name.\n"
        << "look = " << look << "\n"
        << "\n[video]\n"
        << "# view: 2D or a debug view. scale: integer, fit or stretch.\n"
        << "view = " << view << "\n"
        << "scale = " << kScaleNames[static_cast<int>(render.scale)] << "\n"
        << "smooth = " << flag(render.smooth) << "\n"
        << "# filter for the 2D view: none, scanlines or crt. filter_strength: 0 to 100.\n"
        << "filter = " << kFilterNames[static_cast<int>(render.filter)] << "\n"
        << "filter_strength = " << static_cast<int>(render.filterStrength * 100.0f + 0.5f) << "\n"
        << "# upscaling (experimental) of the 2D view: none, xbr or anime4k. It replaces the filter.\n"
        << "upscaling = " << kUpscaleNames[static_cast<int>(render.upscale)] << "\n";
    write3D(out, render);
    out << "# square_pixels: do not stretch the picture to 4:3 like a TV.\n"
        << "square_pixels = " << flag(render.squarePixels) << "\n"
        << "# no_sprite_limit: draw every sprite on a line, without the console's limit that makes\n"
        << "# them flicker or vanish. The game does not notice.\n"
        << "no_sprite_limit = " << flag(unlimitedSprites) << "\n"
        << "# widescreen_left/right: extra columns on each side (0 to 56; " << kWidescreens[2].columns << " and "
        << kWidescreens[2].columns << " is 16:9).\n"
        << "# They show what lies beyond the edges; in some games you see things you were not meant to.\n"
        << "widescreen_left = " << wideLeft << "\n"
        << "widescreen_right = " << wideRight << "\n"
        << "window_scale = " << windowScale << "\n"
        << "fullscreen = " << flag(fullscreen) << "\n"
        << "# high_refresh: 0 off, 1 each frame shown twice on a 100 or 120 Hz monitor with vsync, 2 the\n"
        << "# second refresh black (less motion blur, a darker picture).\n"
        << "high_refresh = " << highRefresh << "\n"
        << "menu_bar = " << flag(showMenu) << "\n"
        << "\n[audio]\n"
        << "# volume: 0 to 100.\n"
        << "volume = " << volume << "\n"
        << "mute = " << flag(mute) << "\n"
        << "# latency_ms: sound queued ahead of the speakers: 25, 35, 50 or 80 (less is heard sooner, may crackle).\n"
        << "latency_ms = " << audioLatency << "\n"
        << "# mp3_bitrate: of the MP3s the instrument editor exports, in kbit/s: 64, 96, 128, 160, 192, 224, 256 or 320.\n"
        << "mp3_bitrate = " << mp3Kbps << "\n";
    writeAudio(out);
    out << "\n[console]\n";
    writeConsole(out);
    out << "\n[speed]\n"
        << "# rewind_seconds: how many seconds can be rewound (0 turns it off, up to 60).\n"
        << "# fast_forward: times faster, 2 to 10. slow_motion: percent of the speed, 10 to 90.\n"
        << "# run_ahead: frames of input lag removed, 0 (off) to 4.\n"
        << "# frame_delay: with vsync (high_refresh), ms to wait after the refresh before reading the pads, 0 to 12.\n"
        << "# gpu_finish: with vsync, wait for the graphics card to finish each picture (no frames queued in the driver).\n"
        << "rewind_seconds = " << rewindSeconds << "\n"
        << "fast_forward = " << fastForward << "\n"
        << "slow_motion = " << slowMotion << "\n"
        << "run_ahead = " << runAhead << "\n"
        << "# auto_run_ahead: each game measured (see [input_lag]) runs as many frames ahead as its lag.\n"
        << "auto_run_ahead = " << flag(autoRunAhead) << "\n"
        << "frame_delay = " << frameDelay << "\n"
        << "gpu_finish = " << flag(gpuSync) << "\n"
        << "# fps_counter: the frames per second counter with its graph (F key).\n"
        << "# fps_counter_corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right.\n"
        << "fps_counter = " << flag(fpsCounter) << "\n"
        << "fps_counter_corner = " << fpsCorner << "\n"
        << "\n[states]\n"
        << "# slot: the active state slot, 0 to 9.\n"
        << "slot = " << stateSlot << "\n"
        << "# auto_save_on_exit: save a state of its own when the game is closed. auto_load_on_start: load it\n"
        << "# when the game is opened. Neither touches the ten manual slots.\n"
        << "auto_save_on_exit = " << flag(autoSaveState) << "\n"
        << "auto_load_on_start = " << flag(autoLoadState) << "\n"
        << "# auto_save_minutes: rewrite that same state every so many minutes while playing, 0 (off) to 120.\n"
        << "auto_save_minutes = " << autoSaveMinutes << "\n"
        << "\n[library]\n"
        << "# folder: where your games are (one line per folder). library_at_start: the library, not Home, when\n"
        << "# " << appInfo().name << kLibraryComment
        << "# sort: title, console, year, genre or developer. cover_width: the grid's covers, in pixels.\n";
    for (const auto& f : libraryFolders) out << "folder = " << f << "\n";
    out << "library_at_start = " << flag(libraryAtStart) << "\n"
        << "system = "
        << (librarySystem >= 0 && librarySystem < kSystemCount ? kSystemKeys[librarySystem]
            : librarySystem == kTabHistory                    ? "history"
            : librarySystem == kTabFavorites                  ? "favorites"
            : tabGroup(librarySystem) >= 0 && tabGroup(librarySystem) < kGroupCount ? kGroupKeys[tabGroup(librarySystem)]
                                                              : "all")
        << "\n"
        << "view = " << (libraryBoxes ? "boxes" : libraryList ? "list" : libraryCarousel ? "carousel" : "grid") << "\n"
        << "details = " << flag(libraryDetails) << "\n"
        << "cover_width = " << libraryCoverWidth << "\n"
        << "sort = " << kLibrarySortKeys[std::clamp(librarySort, 0, kLibrarySorts - 1)] << "\n";
    char colour[8];
    std::snprintf(colour, sizeof colour, "#%06X", libraryBackgroundColor & 0xFFFFFFu);
    out << "# background: color (a plain colour, background_color as #RRGGBB) or image (background_image over\n"
        << "# that colour, background_opacity 0 to 100).\n"
        << "background = " << (libraryBackgroundIsImage ? "image" : "color") << "\n"
        << "background_color = " << colour << "\n"
        << "background_image = " << libraryBackgroundImage << "\n"
        << "background_opacity = " << libraryBackgroundOpacity << "\n";
    writeAfterLibrary(out);
    out << "\n[network]\n"
        << "# port: the UDP port for hosting games. address: the last host you joined.\n"
        << "# input_delay: frames between pressing a button and it taking effect in netplay (0 to 6).\n"
        << "port = " << netPort << "\n"
        << "address = " << netAddress << "\n"
        << "input_delay = " << netInputDelay << "\n"
        << "\n[achievements]\n"
        << "# RetroAchievements. enabled: yes or no. user and token: the account (the token stands in for\n"
        << "# the password, which is not saved). hardcore: no rewind, slow motion, cheats or loading states.\n"
        << "enabled = " << flag(achievements) << "\n"
        << "user = " << raUser << "\n"
        << "token = " << protectSecret(raToken) << "\n"
        << "hardcore = " << flag(raHardcore) << "\n"
        << "\n[screenscraper]\n"
        << "# The screenscraper.fr account for the library's media (ScreenScraper asks for the password\n"
        << "# with every request, so it is kept here). dev_id and dev_password: a developer account, only\n"
        << "# if this build of " << appInfo().name << " has none of its own. media: the kinds to download, with commas.\n"
        << "# overwrite: downloading again replaces every file (no: only what is missing is added).\n"
        << "user = " << ssUser << "\n"
        << "password = " << protectSecret(ssPassword) << "\n"
        << "dev_id = " << ssDevId << "\n"
        << "dev_password = " << protectSecret(ssDevPassword) << "\n"
        << "media = " << ssMedia << "\n"
        << "overwrite = " << flag(ssOverwrite) << "\n"
        << "\n[recent]\n";
    if (!lastFolder.empty()) out << "last_folder = " << lastFolder << "\n";
    for (const auto& r : recent) out << "rom = " << r << "\n";
    out << "\n[history]\n"
        << "# The games played, the last one first (the library's History tab).\n";
    for (const auto& h : history) out << "rom = " << h << "\n";
    out << "\n[favorites]\n"
        << "# The games marked as favourites in the library (right click on a game).\n";
    for (const auto& f : favorites) out << "rom = " << f << "\n";
    out << "\n[genres]\n"
        << "# The genres given to games by hand (right click on a game, Géneros...): each rom,\n"
        << "# then its tags separated by ';' (empty: none).\n";
    for (const auto& [key, g] : gameGenres) out << "rom = " << g.path << "\ntags = " << joinGenres(g.tags) << "\n";
    out << "\n[input_lag]\n"
        << "# Each game's input lag as measured while playing it: each rom, then the frames it takes\n"
        << "# to show a press (speed.auto_run_ahead runs that many frames ahead).\n";
    for (const auto& [key, l] : inputLag) out << "rom = " << l.path << "\nframes = " << l.frames << "\n";
}

}  // namespace PLUM_APP_NAMESPACE
