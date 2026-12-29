// The interface's regression tests: the real Ui (Dear ImGui over SDL2 and OpenGL) drawn into a
// window nobody sees, with a virtual pad pressing its buttons.
//
//   plumemu_ui_tests GOLDEN_DIR WORK_DIR [--update]
//
// Two kinds of checks, both small on purpose:
//  * Screenshots of the main screens (start, library, settings, the pause menu) at fixed sizes,
//    compared with the pictures in tests/ui_golden within a tolerance (a few pixels move with the
//    clock, the driver's rounding...). When one differs the picture it drew and a map of the
//    differences are left in WORK_DIR. After a change of looks on purpose, --update rewrites them.
//  * Walks with a pad: the focus reaches the toolbar of the library, every screen closes with B,
//    the start screen's doors open what they say. Checked on the Ui's own state, not on pixels.
// It needs an X server and OpenGL 3.3 (CI: xvfb-run, with Mesa's software renderer). Without a
// display it says so and exits with 77, which ctest counts as skipped.
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/systems.h"
#include "frontend/languages.h"
#include "frontend/input.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "miniz.h"
#include "render/gl.h"
#include "stb_image.h"
#include "ui.h"

namespace fs = std::filesystem;
using namespace plumemu;

static int failures = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            std::fprintf(stderr, "%s:%d: falla %s\n", __FILE__, __LINE__, #c);    \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

namespace {

struct Harness {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    SDL_Joystick* pad = nullptr;
    int padId = -1;
    SDL_GameController* controller = nullptr;
    Settings settings;
    std::unique_ptr<Input> input;
    std::unique_ptr<Ui> ui;
    UiState state;
    std::string work;

    ~Harness() {
        ui.reset();
        if (controller) SDL_GameControllerClose(controller);
        if (padId >= 0) SDL_JoystickDetachVirtual(padId);
        if (context) SDL_GL_DeleteContext(context);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }

    // One turn of the main loop: the events the window got, the interface, the picture.
    UiActions frame() {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            input->handleEvent(e);
            ui->handleEvent(e);
        }
        int w, h;
        SDL_GL_GetDrawableSize(window, &w, &h);
        const UiActions actions = ui->frame(state);
        gl::Viewport(0, 0, w, h);
        gl::ClearColor(0, 0, 0, 1);
        gl::Clear(gl::COLOR_BUFFER_BIT);
        ui->render();
        SDL_GL_SwapWindow(window);
        // Animations run on the clock: a little real time between the frames.
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        return actions;
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) frame();
    }
    // Until the covers are in, the screens have stopped moving (a carousel slides, the stars twinkle).
    void settle() {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        // (and the detail panel's "Downloading the games' data...", which looks in the network folder first)
        while ((ui->library().pending() > 0 || ui->libraryInfoBusy()) && std::chrono::steady_clock::now() < until) frame();
        const auto calm = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (std::chrono::steady_clock::now() < calm) frame();
    }

    void resize(int w, int h) {
        SDL_SetWindowSize(window, w, h);
        frames(3);
    }

    // A button of the virtual pad, pressed and let go, with a frame after each so that the interface
    // sees it as a press (ImGui reads the pad once per frame).
    void press(SDL_GameControllerButton b, int hold = 2) {
        SDL_JoystickSetVirtualButton(pad, b, 1);
        frames(hold);
        SDL_JoystickSetVirtualButton(pad, b, 0);
        frames(hold);
    }

    // What has the pad's focus in ImGui: the item (0 if none) and its window.
    static ImGuiID focusedItem() { return GImGui->NavId; }
    static std::string focusedWindow() {
        const ImGuiWindow* w = GImGui->NavWindow;
        return w ? w->Name : "";
    }
};

// Pixels of the window as RGBA, top row first.
std::vector<uint8_t> grab(SDL_Window* window, int* w, int* h) {
    SDL_GL_GetDrawableSize(window, w, h);
    std::vector<uint8_t> pixels(static_cast<size_t>(*w) * *h * 4), flipped(pixels.size());
    gl::ReadPixels(0, 0, *w, *h, gl::RGBA, gl::UNSIGNED_BYTE, pixels.data());
    const size_t row = static_cast<size_t>(*w) * 4;
    for (int y = 0; y < *h; ++y)
        std::copy_n(&pixels[static_cast<size_t>(*h - 1 - y) * row], row, &flipped[static_cast<size_t>(y) * row]);
    return flipped;
}

bool writePng(const fs::path& file, const uint8_t* rgba, int w, int h) {
    size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(rgba, w, h, 4, &size);
    if (!png) return false;
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).write(static_cast<const char*>(png), static_cast<std::streamsize>(size));
    mz_free(png);
    return true;
}

std::vector<uint8_t> readPng(const fs::path& file, int* w, int* h) {
    std::ifstream in(file, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> out;
    if (bytes.empty()) return out;
    int n = 0;
    if (stbi_uc* rgba = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), w, h, &n, 4)) {
        out.assign(rgba, rgba + static_cast<size_t>(*w) * *h * 4);
        stbi_image_free(rgba);
    }
    return out;
}

// A pixel differs when a channel is off by more than this (the driver's rounding, a font's edge)...
constexpr int kChannelTolerance = 40;
// ...and the picture fails when more than this share of its pixels differ (the clock, a star).
constexpr double kPixelsTolerance = 0.015;

struct Shots {
    fs::path golden, work;
    bool update = false;

    void check(Harness& h, const std::string& name) {
        int w, ht;
        const std::vector<uint8_t> now = grab(h.window, &w, &ht);
        const fs::path file = golden / (name + ".png");
        if (update) {
            CHECK(writePng(file, now.data(), w, ht));
            std::printf("  %s: written\n", name.c_str());
            return;
        }
        int gw = 0, gh = 0;
        const std::vector<uint8_t> want = readPng(file, &gw, &gh);
        if (want.empty() || gw != w || gh != ht) {
            std::fprintf(stderr, "%s: no reference picture of %dx%d (run with --update)\n", file.string().c_str(), w, ht);
            writePng(work / (name + ".png"), now.data(), w, ht);
            ++failures;
            return;
        }
        std::vector<uint8_t> diff(now.size());
        size_t different = 0;
        for (size_t i = 0; i < now.size(); i += 4) {
            int worst = 0;
            for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(int(now[i + c]) - int(want[i + c])));
            const bool bad = worst > kChannelTolerance;
            different += bad;
            diff[i] = bad ? 255 : static_cast<uint8_t>(want[i] / 4);
            diff[i + 1] = bad ? 0 : static_cast<uint8_t>(want[i + 1] / 4);
            diff[i + 2] = bad ? 0 : static_cast<uint8_t>(want[i + 2] / 4);
            diff[i + 3] = 255;
        }
        const double share = static_cast<double>(different) / static_cast<double>(now.size() / 4);
        std::printf("  %s: %.3f%% of the pixels differ\n", name.c_str(), share * 100);
        if (share > kPixelsTolerance) {
            std::fprintf(stderr, "%s differs from %s (%.2f%% of the pixels); see %s\n", name.c_str(), file.string().c_str(),
                         share * 100, (work / (name + ".png")).string().c_str());
            writePng(work / (name + ".png"), now.data(), w, ht);
            writePng(work / (name + "-diff.png"), diff.data(), w, ht);
            ++failures;
        }
    }
};

// Six made-up games for the library: empty files with a console's extension and header, which is
// all the scan asks of a Nintendo cartridge. Their covers are the pictures the library draws itself.
void makeLibrary(const fs::path& dir) {
    fs::create_directories(dir);
    const char* names[] = {"Alpha Quest", "Block Runner", "Cosmic Plum", "Dino Jump", "Echo Cave", "Fruit Fight"};
    for (const char* name : names) {
        std::string rom(40976, '\0');
        std::memcpy(&rom[0], "NES\x1a\x02\x01", 6);
        std::ofstream(dir / (std::string(name) + ".nes"), std::ios::binary) << rom;
    }
}

// libretro-database's metadat files the detail panel would download (see GameInfo::loadDetails),
// already in the folder and empty of games: the screenshots must not wait on the network.
void makeGameInfo(const fs::path& dir) {
    const char* fields[] = {"developer", "publisher", "genre", "releaseyear", "maxusers"};
    for (int s = 0; s < plum::systemCount(); ++s) {
        const plum::SystemInfo* info = plum::systemInfo(s);
        if (!info || !info->libretroName) continue;
        fs::create_directories(dir / info->key);
        for (const char* field : fields) {
            std::ofstream(dir / info->key / (std::string(field) + ".dat"), std::ios::binary)
                << "clrmamepro (\n\tname \"plumemu ui tests\"\n)\n";
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: %s GOLDEN_DIR WORK_DIR [--update]\n", argv[0]);
        return 2;
    }
    Shots shots;
    shots.golden = argv[1];
    shots.work = argv[2];
    shots.update = argc > 3 && std::string(argv[3]) == "--update";
    const fs::path work = fs::absolute(shots.work);
    std::error_code ec;
    fs::remove_all(work / "data", ec);
    fs::create_directories(work / "data");
    makeLibrary(work / "data" / "roms");
    makeGameInfo(work / "data" / "info");

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        std::printf("SKIP: no SDL video (%s)\n", SDL_GetError());
        return 77;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    Harness h;
    h.work = work.string();
    // Away from the pointer, wherever the X server leaves it: the mouse must not hover anything.
    h.window = SDL_CreateWindow("plumemu ui tests", 120, 120, 1280, 720, SDL_WINDOW_OPENGL);
    if (!h.window) {
        std::printf("SKIP: no window (%s)\n", SDL_GetError());
        return 77;
    }
    h.context = SDL_GL_CreateContext(h.window);
    const char* missing = h.context ? gl::load() : nullptr;
    if (!h.context || missing) {
        std::printf("SKIP: no OpenGL 3.3 (%s)\n", h.context ? missing : SDL_GetError());
        return 77;
    }
    SDL_GL_SetSwapInterval(0);
    SDL_WarpMouseGlobal(2, 2);

    // A pad that is not there: SDL makes it up, and both plumemu's Input and ImGui's backend read it
    // as they would a real one.
    SDL_VirtualJoystickDesc desc;
    SDL_zero(desc);
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = SDL_CONTROLLER_AXIS_MAX;
    desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
    desc.name = "plumemu test pad";
    h.padId = SDL_JoystickAttachVirtualEx(&desc);
    if (h.padId >= 0) {
        h.pad = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(h.padId));
        h.controller = SDL_GameControllerOpen(h.padId);
        if (h.controller) h.pad = SDL_GameControllerGetJoystick(h.controller);
    }
    if (!h.pad || !h.controller) {
        std::fprintf(stderr, "no virtual pad (%s)\n", SDL_GetError());
        return 1;
    }

    plum::applyLanguage("en");
    h.settings.language = "en";
    h.settings.uiScale = 100;  // not by the window's size or the screen's density
    h.settings.libraryFolders = {(work / "data" / "roms").u8string()};
    h.input = std::make_unique<Input>(InputConfig::defaults());
    h.ui = std::make_unique<Ui>(h.window, h.context, h.settings, *h.input);
    const std::string sep(1, static_cast<char>(fs::path::preferred_separator));
    h.ui->library().setCoversFolder((work / "data" / "covers").u8string() + sep);
    h.ui->library().setCacheFolder((work / "data" / "cache").u8string() + sep);
    h.ui->gameInfo().setFolder((work / "data" / "info").u8string() + sep);
    h.ui->scraper().setFolder((work / "data" / "info" / "screenscraper").u8string() + sep);
    h.ui->library().setMediaFolder((work / "data" / "info" / "screenscraper").u8string() + sep);
    h.ui->gameInfo().setMediaFolder((work / "data" / "info" / "screenscraper").u8string() + sep);
    h.ui->genres().setMediaFolder((work / "data" / "info" / "screenscraper").u8string() + sep);
    for (const char* v : {"Flat", "Layers"}) h.state.views.push_back(v);
    h.state.slots.resize(10);
    h.ui->forceConsoleMode(false);
    h.frames(5);
    h.settle();

    // ---- Screenshots --------------------------------------------------------------------------
    std::printf("Screenshots\n");
    h.resize(1280, 720);
    h.settle();
    shots.check(h, "inicio-1280x720");

    h.ui->toggleLibrary();
    h.settle();
    shots.check(h, "biblioteca-1280x720");

    // The handheld's size, with the list view.
    h.resize(800, 480);
    h.settle();
    shots.check(h, "biblioteca-800x480");
    h.ui->toggleLibrary();
    h.frames(3);

    h.resize(1280, 720);
    h.ui->openSettings(0);
    h.settle();
    shots.check(h, "ajustes-1280x720");
    // Desktop mode, Settings opened with the mouse: the first press of the pad, B, closes it (and does not
    // open the library, as the empty screen's fallback would).
    h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(3);
    CHECK(!h.ui->libraryOpen());
    h.ui->forceConsoleMode(true);  // the pad is what drives it, as on a handheld
    h.frames(3);
    if (h.ui->settingsOpen()) h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(3);
    CHECK(!h.ui->settingsOpen());
    h.ui->forceConsoleMode(false);
    h.settle();

    // The pause menu of a game that is running (the game itself is not drawn: no console).
    h.state.romLoaded = true;
    h.state.paused = true;
    h.state.gameName = "Alpha Quest.nes";
    h.ui->toggleStateMenu(0);
    h.settle();
    shots.check(h, "pausa-1280x720");
    CHECK(h.ui->stateMenuOpen());
    h.ui->toggleStateMenu();
    h.state.romLoaded = false;
    h.state.paused = false;
    h.settle();

    // ---- Walks with the pad -------------------------------------------------------------------
    std::printf("Pad walks\n");
    h.ui->forceConsoleMode(true);  // the pad is what drives it, as on a handheld
    h.resize(1280, 720);
    h.settle();
    CHECK(!h.ui->libraryOpen() && !h.ui->settingsOpen());

    // Start screen: the focus starts on the console cards; Down goes to the doors (Library, Open ROM,
    // Settings, Quit), and A on the third opens Settings.
    h.press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    h.press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    h.press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    h.press(SDL_CONTROLLER_BUTTON_A);
    h.frames(5);
    CHECK(h.ui->settingsOpen());
    CHECK(!h.ui->libraryOpen());
    // In Settings the pad moves the focus through the controls, and B leaves.
    {
        std::set<ImGuiID> seen;
        for (int i = 0; i < 6; ++i) {
            seen.insert(Harness::focusedItem());
            h.press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        }
        CHECK(seen.size() >= 4);
        CHECK(h.ui->padInWindows());
    }
    h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(5);
    CHECK(!h.ui->settingsOpen());

    // The first door opens the library; B closes it again.
    h.press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    h.press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    h.press(SDL_CONTROLLER_BUTTON_A);
    h.settle();
    CHECK(h.ui->libraryOpen());
    // Up from the first row goes to the toolbar (it enters by its top row: Tools, Home), and the pad
    // reaches its rows one after the other without leaving the library's window.
    h.press(SDL_CONTROLLER_BUTTON_DPAD_UP);
    h.frames(5);
    CHECK(h.ui->padInWindows());
    {
        std::set<ImGuiID> seen;
        bool left = false;
        for (SDL_GameControllerButton b :
             {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
              SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
              SDL_CONTROLLER_BUTTON_DPAD_LEFT}) {
            seen.insert(Harness::focusedItem());
            left = left || Harness::focusedWindow().rfind("Library", 0) != 0;
            h.press(b);
        }
        CHECK(seen.size() >= 4);  // the focus moves on, it does not stick
        CHECK(!left);
    }
    // ...B takes it back to the games (the library stays), and B again closes the library.
    h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(5);
    CHECK(h.ui->libraryOpen());
    CHECK(!h.ui->padInWindows());
    h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(5);
    CHECK(!h.ui->libraryOpen());

    // The pause menu: L1/R1 change its tab, B closes it.
    h.state.romLoaded = true;
    h.state.paused = true;
    h.ui->toggleStateMenu(0);
    h.frames(3);
    CHECK(h.ui->stateMenuOpen());
    h.press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    h.press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK(h.ui->stateMenuOpen());
    h.press(SDL_CONTROLLER_BUTTON_B);
    h.frames(3);
    CHECK(!h.ui->stateMenuOpen());

    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    else std::printf("ui tests: all passed\n");
    return failures ? 1 : 0;
}
