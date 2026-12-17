#include "ui.h"

#include "frontend/handheld.h"
#include "frontend/ui_helpers.h"
#include "controller_icons.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>

#include "imgui.h"
#include "imgui_internal.h"  // ImGui::TableSetColumnSortDirection
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#include "frontend/game_options.h"
#include "frontend/languages.h"
#include "frontend/library_names.h"
#include "frontend/theme.h"
#include "icon_png.h"
#include "logo_png.h"
#include "pad_photos.h"
#include "core/app_info.h"
#include "core/i18n.h"
#include "../core/system.h"
#include "../../../atari/src/core/lynx.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../pcengine/src/core/game_file.h"
#include "net/udp.h"
#include "render/box_shelf.h"
#include "render/gl.h"

#define STBI_NO_STDIO
#include "stb_image.h"

namespace plumemu {

using namespace ui_helpers;
using plumsg::RolandSound;
using plumsg::EditorRequests;
using plumsg::EditorView;
using plumsg::identifyCdBiosFile;
using plumsg::findCdBios;

const char* const ui_helpers::kRowNames[ui_helpers::kRows] = {
    N_("Arriba"), N_("Abajo"), N_("Izquierda"), N_("Derecha"), "A / Y", "B / B", "C / A", "Start / Start", "X / L", "Y / X",
    "Z / R", "Mode / Select",
    N_("Efecto 3D"), N_("Guardar estado"), N_("Cargar estado"), N_("Ranura anterior"), N_("Ranura siguiente"),
    N_("Menú de estados"), N_("Rebobinar (mantener)"), N_("Avance rápido (mantener)"), N_("Cámara lenta"),
    N_("Biblioteca"), N_("Parar emulación"), N_("Contador de FPS"), N_("Mapa de niveles sobre el juego"),
    N_("Música: original / sintetizador")};
static_assert(InputConfig::kButtons == 12 && InputConfig::kHotkeys == 14, "update kRowNames");

namespace {

constexpr const char* kNeoGeoDipTip =
    N_("Solo con la BIOS MVS (recreativa): en AES no tienen efecto. El modo de ajustes abre el menú de la BIOS\n"
       "(dificultad, sangre, continuaciones...); el botón de test de la placa, R del mando, lo abre mientras se mantiene.");
// The Game Boy's screens (plumnin::gb::Palette), in the menu and in a game's window. The Color's and the
// Super Game Boy's have too many to list in a row: each a menu of its own.
struct GbGroup {
    const char* name;
    int first, count;
};
constexpr GbGroup kGbGroups[] = {{N_("Game Boy Color: botones al arrancar"), plumnin::gb::PaletteColorKey0, 16},
                                 {"Super Game Boy 1", plumnin::gb::PaletteSgb0, 8},
                                 {"Super Game Boy 2", plumnin::gb::PaletteSgb0 + 8, 8},
                                 {"Super Game Boy 3", plumnin::gb::PaletteSgb0 + 16, 8},
                                 {"Super Game Boy 4", plumnin::gb::PaletteSgb0 + 24, 8}};
constexpr const char* kGbModelTip =
    N_("Con qué consola corre el juego y qué pantalla tiene: la Game Boy original es verde, la Pocket gris, la Light\n"
       "retroiluminada; la Color pinta los juegos antiguos con sus paletas; la Super Game Boy les pone borde y paletas\n"
       "(los juegos que la usan mandan las suyas). Un juego solo para Game Boy Color siempre corre en una Color.\n"
       "Cambiarlo reinicia el juego.");
constexpr const char* kGbPaletteTip =
    N_("Los colores de los cuatro tonos de un juego de Game Boy. Automática es la del modelo. En la Super Game Boy,\n"
       "elegir una la fija e ignora las que mande el juego.");

// The four colours of "Colores propios", lightest first; true if one changed.
bool gbCustomColours(plumnin::gb::Shades& custom) {
    bool changed = false;
    for (size_t i = 0; i < custom.size(); ++i) {
        float rgb[3] = {static_cast<float>((custom[i] >> 16) & 255) / 255.0f, static_cast<float>((custom[i] >> 8) & 255) / 255.0f,
                        static_cast<float>(custom[i] & 255) / 255.0f};
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::ColorEdit3(i == 0 ? tr("Tono más claro") : i == 3 ? tr("Tono más oscuro") : "", rgb,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
            custom[i] = 0xFF000000u | static_cast<uint32_t>(rgb[0] * 255.0f + 0.5f) << 16 |
                        static_cast<uint32_t>(rgb[1] * 255.0f + 0.5f) << 8 | static_cast<uint32_t>(rgb[2] * 255.0f + 0.5f);
            changed = true;
        }
        ImGui::PopID();
        if (i + 1 < custom.size()) ImGui::SameLine();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("del más claro al más oscuro"));
    return changed;
}

bool gbPaletteMenu(int& palette, plumnin::gb::Shades& custom) {
    using namespace plumnin::gb;
    bool changed = false;
    auto item = [&](int id) {
        if (ImGui::MenuItem(tr(paletteLabel(id)), nullptr, palette == id)) {
            palette = id;
            changed = true;
        }
    };
    for (int id = PaletteAuto; id < PaletteColorKey0; ++id) item(id);
    for (const GbGroup& g : kGbGroups)
        if (ImGui::BeginMenu(tr(g.name))) {
            for (int i = 0; i < g.count; ++i) item(g.first + i);
            ImGui::EndMenu();
        }
    item(PaletteCustom);
    if (palette == PaletteCustom) changed |= gbCustomColours(custom);
    return changed;
}

bool gbPaletteCombo(const char* label, int& palette, plumnin::gb::Shades& custom) {
    using namespace plumnin::gb;
    bool changed = false;
    if (ImGui::BeginCombo(label, tr(paletteLabel(palette)))) {
        for (int id = 0; id < PaletteCount; ++id)
            if (ImGui::Selectable(tr(paletteLabel(id)), palette == id)) {
                palette = id;
                changed = true;
            }
        ImGui::EndCombo();
    }
    if (palette == PaletteCustom) changed |= gbCustomColours(custom);
    return changed;
}
constexpr const char* kOverclockTip =
    N_("Hace más rápido el procesador de la consola, para los juegos que se ralentizan cuando hay\n"
       "mucho en pantalla. Cuanto más alto, más pide al ordenador. Algún juego puede ir demasiado\n"
       "rápido o fallar: si pasa, desactívalo para ese juego. En una partida en red manda el del\n"
       "anfitrión, y en modo hardcore se queda desactivado.");
// The synthesizer equalizer's bands.
constexpr const char* kEqBandNames[] = {N_("Graves"), N_("Medios graves"), N_("Medios"), N_("Medios agudos"), N_("Agudos")};
static_assert(std::size(kEqBandNames) == RolandSound::kEqBands, "a name per band");

// What a code writes, one line per write, for its tooltip.
std::string describePatches(const std::vector<CheatPatch>& patches) {
    std::string out;
    char line[64];
    for (const CheatPatch& p : patches) {
        std::snprintf(line, sizeof line, "%s%s %06X = %0*X (%s)", out.empty() ? "" : "\n", p.ram ? "RAM" : "ROM",
                      static_cast<unsigned>(p.address), p.byte ? 2 : 4, static_cast<unsigned>(p.value),
                      p.byte ? tr("byte") : tr("palabra"));
        out += line;
    }
    return out;
}

}  // namespace


UiActions Ui::frame(const UiState& state) {
    UiActions out;
    romLoaded_ = state.romLoaded;
    out.settingsChanged = pendingSave_;
    pendingSave_ = false;
    out.gameOptionsChanged = pendingGameOptions_;
    pendingGameOptions_ = false;
    if (pendingMusicMode_) out.settingsChanged = out.soundChanged = true;
    pendingMusicMode_ = false;

    if (openRequested_) {
        openRequested_ = false;
        std::string path;
        // In full screen the system dialog can open behind the game's window and never
        // be seen, so there the built-in browser is used instead.
        const bool fullscreen = builtInBrowser();
        browseFor_ = BrowseFor::Game;
        switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, settings_.lastFolder, Pick::Game, &path)) {
            case DialogResult::Chosen: out.load = path; break;
            case DialogResult::Cancelled: break;
            case DialogResult::Unavailable: browser_.open(settings_.lastFolder); break;
        }
    }

    prepareFrame();
    if (fontsDirty_) {
        // Characters that came in a game's description, or a new size: the atlas is made again.
        buildFonts();
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        ImGui_ImplOpenGL3_CreateFontsTexture();
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    // With the pad in hand, the pointer left where it was must not light what is under it.
    if (padDriving_) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    ImGui::NewFrame();

    drawMenuBar(state, out);
    // Opciones > Controles opens on the running game's console.
    if (showControls_ && !controlsWasOpen_) controlsSystem_ = state.romLoaded ? static_cast<int>(state.system) : -1;
    controlsWasOpen_ = showControls_;
    if (showControls_) drawControls(state, out);
    // The running game's console's own buttons, if it has them, under the game's own.
    const int consoleUsed = state.romLoaded && consoleButtons_[static_cast<size_t>(state.system)] ? static_cast<int>(state.system) : -1;
    if (consoleUsed != consoleButtonsUsed_ || consoleButtonsChanges_ != consoleButtonsUsedChanges_) {
        consoleButtonsUsed_ = consoleUsed;
        consoleButtonsUsedChanges_ = consoleButtonsChanges_;
        input_.setConsoleButtons(consoleUsed >= 0 ? &*consoleButtons_[static_cast<size_t>(consoleUsed)] : nullptr);
    }
    if (showVideo_) drawVideo(state, out);
    if (showAbout_) drawAbout();
    if (showMapGames_) drawMapGames();
    if (showCheats_) drawCheats(state, out);
    if (out.cheatsChanged) cheatsRead_ = -1;  // the library's marks, once it is saved
    if (showGameOptions_) drawGameOptions(state, out);
    levelMaps_.draw();
    // The map in a window of its own: opened, drawn and closed with it.
    if (levelMaps_.detached()) {
        if (!mapWindow_.isOpen() && !mapWindow_.open(window_, tr("Mapa de niveles"))) levelMaps_.attach();
        if (mapWindow_.closeAsked()) {
            levelMaps_.attach();
            levelMaps_.closeOverlay();
        } else {
            mapWindow_.frame([this] { levelMaps_.drawDetached(); });
        }
    }
    if (!levelMaps_.detached() && mapWindow_.isOpen()) mapWindow_.close();
    mapViewer_.draw();
    // With no game running, the covers can take more of each frame.
    library_.update(state.romLoaded && !state.paused ? 3 : 10);
    // A scan's games, once it is done (it runs on a thread of its own): from the first one.
    if (library_.changes() != libraryChanges_) {
        libraryChanges_ = library_.changes();
        libraryView_.selected = 0;
        coversFirstFor_ = -1;
        libraryView_.scroll = true;
        if (shelf_) shelf_->reset();
        readGenres();
    }
    gameInfo_.update();
    genres_.setLanguage(language());
    genres_.update();
    scraper_.update();
    // ScreenScraper's round of downloads over: the sheets it wrote have genres.
    if (const bool batch = scraper_.batchLeft() > 0; batch != genresBatch_) {
        genresBatch_ = batch;
        if (!batch) readGenres();
    }
    // A round of downloads that stops on an error says so wherever the user is.
    if (const bool failed = scraper_.batchFailed(); failed != scraperFailed_) {
        scraperFailed_ = failed;
        if (failed) notify(scraper_.batchStatus());
    }
    for (ScreenScraper::ForLibrary f; scraper_.takeForLibrary(f);) {
        library_.useDownloaded(f.path, f.cover, f.label, f.replace);
        gameInfo_.refresh(f.path);  // its description and screenshot, if it is in the panel
        for (const auto& g : library_.games())
            if (g.path == f.path) genres_.refresh({g.path, g.stem, g.system});
    }
    if (showLibrary_) drawLibrary(out);
    if (showMedia_) drawMedia(out);
    drawVideo();
    if (showGenreEditor_) drawGenreEditor();
    if (showScraping_) drawScraping(out);
    if (showBios_) drawBios(out);
    if (showNetplay_) drawNetplay(state, out);
    if (achievements_ && achievements_->drawWindows()) out.achievementsChanged = out.settingsChanged = true;
    if (editor_ && editor_->isOpen()) {
        EditorRequests r;
        EditorView view = state.editor;
        view.drawSoundfont = [&] { drawSoundfontCombo(out, false); };  // the same list as Sonido's
        view.drawEqualizer = [&] { drawEqualizer(out); };
        view.mp3Kbps = settings_.mp3Kbps;
        view.ripBusy = neoGeoSongs_.running();
        view.ripRunning = view.ripBusy && neoGeoSongs_.game() == editor_->game();
        view.ripFound = neoGeoSongs_.found();
        view.ripFraction = neoGeoSongs_.fraction();
        editor_->draw(view, r);
        if (r.mp3Kbps) settings_.mp3Kbps = r.mp3Kbps, out.settingsChanged = true;
        if (r.ripSongs && !neoGeoSongs_.running()) startSongs(editor_->game(), detectSystem(editor_->game()));
        if (r.stopRip) neoGeoSongs_.stop();
        if (r.chooseTrack) chooseTrack(false);
        if (!r.load.empty()) out.load = r.load;
        out.startRecording = r.startRecording;
        out.stopRecording = r.stopRecording;
        out.assignmentsChanged = r.assignmentsChanged;
    }
    if (score_.isOpen()) {
        score_.draw(state.score, out.score);
        if (!score_.isOpen()) out.soundChanged = true;  // closed: the game's notes need no following
        if (out.score.togglePlay && state.score && !state.score->track) {
            out.score.togglePlay = false;
            out.togglePause = true;
        }
    }
    out.musicSpeed = score_.speed();
    if (synth_) {
        // The Nintendo editor opened from a game's menu in the library is for that game
        // until it is closed or another game is played; its console only when it is the
        // one running.
        const std::string running = state.romLoaded && state.nintendo ? state.romPath : std::string();
        if (running != editorRunning_ || !nintendoEditor_.isOpen()) editorGame_.clear();
        editorRunning_ = running;
        const std::string& game = editorGame_.empty() ? running : editorGame_;
        plumnin::EditorView view;
        view.game = game;
        view.console = state.nintendo && game == running ? state.nintendo : nullptr;
        view.gameSynth = synth_;
        view.synthOn = state.synthOn;
        view.chipPercent = settings_.chipMix;
        view.reverb = settings_.reverb;
        view.chorus = settings_.chorus;
        view.effectsOriginal = settings_.effectsOriginal;
        view.drawSoundfont = [&] { drawSoundfontCombo(out, false); };
        view.equalizer = settings_.equalizer;
        view.drawEqualizer = [&] { drawEqualizer(out); };
        view.mp3Kbps = settings_.mp3Kbps;
        plumnin::EditorRequests asked;
        nintendoEditor_.draw(view, asked);
        if (asked.mp3Kbps) settings_.mp3Kbps = asked.mp3Kbps, out.settingsChanged = true;
        if (!asked.load.empty()) out.load = asked.load;
        if (asked.chooseTrack) chooseTrack(true);
    }
    stateMenu_.slots = static_cast<int>(state.slots.size());
    stateMenu_.used.assign(state.slots.size(), false);
    for (size_t i = 0; i < state.slots.size(); ++i) stateMenu_.used[i] = state.slots[i].used;
    if (stateMenu_.load >= 0) out.loadState = stateMenu_.load;
    if (stateMenu_.save >= 0) out.saveState = stateMenu_.save;
    stateMenu_.load = stateMenu_.save = -1;
    if (stateMenu_.open) drawStateMenu(state, out);
    if (showSettings_) drawSettings(state, out);
    if (!error_.empty()) drawError();
    std::string picked;
    if (browser_.draw(&picked)) {
        switch (browseFor_) {
            case BrowseFor::Game: out.load = picked; break;
            case BrowseFor::LibraryFolder:
                if (std::find(settings_.libraryFolders.begin(), settings_.libraryFolders.end(), picked) ==
                    settings_.libraryFolders.end())
                    settings_.libraryFolders.push_back(picked);
                out.settingsChanged = true;
                rescanLibrary();
                break;
            case BrowseFor::Soundfont:
                settings_.soundfont = picked;
                out.settingsChanged = out.soundChanged = true;
                break;
            case BrowseFor::Track:
                if (trackForNintendo_) nintendoEditor_.openTrack(picked);
                else if (!openNintendoTrack(picked) && editor_) editor_->openTrack(picked);
                break;
            case BrowseFor::CoverImage: useCoverImage(picked); break;
            case BrowseFor::Bot: out.loadBot = picked; break;
            case BrowseFor::LibraryBackground:
                settings_.libraryBackgroundImage = picked;
                settings_.libraryBackgroundIsImage = true;
                out.settingsChanged = true;
                break;
            case BrowseFor::CdBios: {
                (biosSlot_ == kSystemCardSlot  ? settings_.pceSystemCard
                 : biosSlot_ == kLynxBootSlot ? settings_.lynxBoot
                 : biosSlot_ == kNeoGeoSlot   ? settings_.neoGeoBios
                 : biosSlot_ == kGbaBiosSlot  ? settings_.gbaBios
                 : biosSlot_ == kColecoBiosSlot ? settings_.colecoBios
                 : biosSlot_ == k5200BiosSlot ? settings_.atari5200Bios
                 : biosSlot_ == kVectrexBiosSlot ? settings_.vectrexBios
                                              : settings_.cdBios[static_cast<size_t>(biosSlot_)]) = picked;
                out.settingsChanged = true;
                break;
            }
        }
    }
    osk_.draw();
    drawOverlays(state);
    drawHome(state, out);
    drawCrosshairs(state);
    hideIdleCursor(state);
    return out;
}

// Each light gun's crosshair over the game, behind the windows: a ring with a cross,
// outlined in black to be seen on any picture, in the gun's colour (the Justifier's
// blue and pink). Off the picture it waits at the edge, faded.
void Ui::drawCrosshairs(const UiState& state) {
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const float r = std::max(8.0f, ImGui::GetFontSize() * 0.75f);
    const ImVec2 lo = ImGui::GetMainViewport()->Pos;
    const ImVec2 hi(lo.x + ImGui::GetMainViewport()->Size.x, lo.y + ImGui::GetMainViewport()->Size.y);
    for (const UiState::Crosshair& c : state.crosshairs) {
        const ImVec2 p(std::clamp(c.x, lo.x, hi.x), std::clamp(c.y, lo.y, hi.y));
        const int alpha = c.onPicture ? 255 : 90;
        const ImU32 colour = c.gun == 0 ? IM_COL32(80, 170, 255, alpha) : IM_COL32(255, 105, 180, alpha);
        const ImU32 outline = IM_COL32(0, 0, 0, alpha * 3 / 4);
        for (int pass = 0; pass < 2; ++pass) {
            const ImU32 col = pass == 0 ? outline : colour;
            const float t = pass == 0 ? 4.0f : 2.0f;
            draw->AddCircle(p, r, col, 0, t);
            draw->AddLine(ImVec2(p.x - r * 1.5f, p.y), ImVec2(p.x - r * 0.4f, p.y), col, t);
            draw->AddLine(ImVec2(p.x + r * 0.4f, p.y), ImVec2(p.x + r * 1.5f, p.y), col, t);
            draw->AddLine(ImVec2(p.x, p.y - r * 1.5f), ImVec2(p.x, p.y - r * 0.4f), col, t);
            draw->AddLine(ImVec2(p.x, p.y + r * 0.4f), ImVec2(p.x, p.y + r * 1.5f), col, t);
        }
        draw->AddCircleFilled(p, 2.0f, colour);
    }
    // The pointer would hide the crosshair it is aiming.
    if (state.hideMouse && !ImGui::GetIO().WantCaptureMouse) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
}

// The backend reads the cursor ImGui asks for at the start of the next frame and hides
// the system pointer when it is None.
void Ui::hideIdleCursor(const UiState& state) {
    const bool windowOpen = showControls_ || showVideo_ || showAbout_ || showMapGames_ || showCheats_ || showGameOptions_ || showLibrary_ ||
                            showScraping_ || showBios_ || showNetplay_ || stateMenu_.open || showSettings_ || browser_.isOpen() ||
                            (editor_ && editor_->isOpen()) || nintendoEditor_.isOpen() || score_.isOpen() || (achievements_ && achievements_->windowOpen()) ||
                            !error_.empty() || capture_.active ||
                            ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ImGui::GetIO().WantCaptureMouse;
    if (padDriving_) {  // the pad is in use, in the game or in any menu: no pointer until the mouse moves
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        return;
    }
    const bool playing = state.romLoaded && !state.paused;
    if (playing && !windowOpen && SDL_GetTicks() - lastMouseMove_ >= kCursorIdleMs)
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
}

void Ui::drawMenuFile(const UiState& state, UiActions& out) {
        if (ImGui::MenuItem(tr("Abrir ROM..."), "Ctrl+O")) openRequested_ = true;
        if (ImGui::MenuItem(tr("Biblioteca..."), "F10", showLibrary_)) toggleLibrary();
        if (ImGui::BeginMenu(tr("Recientes"), !settings_.recent.empty())) {
            for (const auto& path : settings_.recent) {
                if (ImGui::MenuItem(fileName(path).c_str())) out.load = path;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
            }
            ImGui::Separator();
            if (ImGui::MenuItem(tr("Borrar lista"))) {
                settings_.recent.clear();
                out.settingsChanged = true;
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(tr("Salir"))) out.quit = true;
}

void Ui::drawMenuGame(const UiState& state, UiActions& out) {
        // In a netplay game these would make the two consoles go different.
        const bool solo = state.romLoaded && !state.netPlaying;
        if (ImGui::MenuItem(tr("Pausa"), "P", state.paused, solo)) out.togglePause = true;
        if (ImGui::MenuItem(tr("Reiniciar"), "F1", false, solo)) out.reset = true;
        if (ImGui::MenuItem(tr("Parar emulación"), "F12", false, state.romLoaded)) out.stop = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Cierra el juego (guarda su partida de cartucho) y vuelve a la\n"
                              "pantalla de inicio, o a la biblioteca si tienes carpetas en ella."));
        if (ImGui::MenuItem(tr("Trucos..."), nullptr, false, solo && !state.hardcore)) {
            out.cheatsFor = state.romPath;
            showCheats_ = true;
        }
        if (ImGui::MenuItem(tr("Opciones de este juego..."), nullptr, false, solo)) {
            out.optionsFor = state.romPath;
            showGameOptions_ = true;
        }
        ImGui::SeparatorText(tr("Jugador 2 con bot"));
        if (ImGui::MenuItem(tr("Cargar bot..."), nullptr, false, solo && !state.hardcore)) chooseBot(out);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Un bot es un archivo .bot.json con reglas sobre la RAM del juego. plumemu lo carga\n"
                              "solo si está junto al juego (juego.bot.json). Con él, el jugador 2 lo maneja plumemu."));
        if (ImGui::MenuItem(tr("Jugar con bot"), nullptr, state.botPlaying, solo && !state.hardcore && state.botLoaded)) out.toggleBot = true;
        if (state.botLoaded) ImGui::TextDisabled(tr("Bot cargado: %s"), state.botName.c_str());
        else ImGui::TextDisabled("%s", tr("Este juego no tiene bot cargado"));
        ImGui::SeparatorText(tr("Grabar"));
        if (ImGui::MenuItem(tr("Grabar vídeo"), "Ctrl+R", state.recording == 2, state.romLoaded)) out.record = 2;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Graba la partida con su sonido en un vídeo AVI, que abren Windows, VLC\n"
                              "y los editores de vídeo. Vuelve a pulsarlo para parar."));
        if (ImGui::MenuItem(tr("Grabar GIF"), "Ctrl+G", state.recording == 1, state.romLoaded)) out.record = 1;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Graba la partida, sin sonido, en un GIF animado para compartirlo.\n"
                              "Vuelve a pulsarlo para parar."));
        if (ImGui::MenuItem(tr("Abrir la carpeta de grabaciones"))) out.openRecordings = true;
        ImGui::SeparatorText(tr("Mapas"));
        if (ImGui::MenuItem(tr("Mapas de niveles..."), nullptr, levelMaps_.isOpen() && !levelMaps_.overlayShown())) levelMaps_.open();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Saca el mapa de cada nivel mientras lo juegas: junta el fondo de todas\n"
                              "las pantallas por las que pasas en una imagen que puedes recorrer y guardar."));
        if (ImGui::MenuItem(tr("Mapa del nivel"), "N", levelMaps_.overlayShown(), state.romLoaded))
            toggleLevelMap();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("Solo el mapa, encima de la partida y centrado en ti. En los juegos que plumemu\n"
                              "sabe leer (los del icono del mapa en la biblioteca) sale el nivel entero."));
        if (ImGui::MenuItem(tr("Visor de mapas..."), nullptr, mapViewer_.isOpen())) mapViewer_.open();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Los mapas guardados de todos los juegos, para verlos y exportarlos sin jugar.\n"
                              "Los niveles que plumemu lee del juego se guardan en ellos solos."));
        ImGui::SeparatorText(tr("Velocidad"));
        if (ImGui::MenuItem(tr("Cámara lenta"), "F9", state.slowMotion, solo && !state.hardcore)) out.toggleSlowMotion = true;
        if (state.hardcore) ImGui::TextDisabled("%s", tr("Modo hardcore: sin trucos, cámara lenta ni rebobinado"));
        ImGui::TextDisabled("%s", tr("Rebobinar: mantén Retroceso (o el gatillo izquierdo)"));
        ImGui::TextDisabled("%s", tr("Avance rápido: mantén Tab (o el gatillo derecho)"));
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt(tr("Segundos de rebobinado"), &settings_.rewindSeconds, 0, Settings::kMaxRewindSeconds,
                         settings_.rewindSeconds ? "%d s" : tr("desactivado"), ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = out.rewindChanged = true;
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt(tr("Avance rápido"), &settings_.fastForward, 2, 10, "%dx", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt(tr("Cámara lenta##velocidad"), &settings_.slowMotion, 10, 90, "%d%%", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
        if (ImGui::MenuItem(tr("Contador de FPS"), "F", settings_.fpsCounter)) {
            settings_.fpsCounter = !settings_.fpsCounter;
            out.settingsChanged = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Los fotogramas por segundo del juego y lo que tarda cada uno en emularse,\n"
                              "con una gráfica de los últimos 10 segundos."));
        if (ImGui::BeginMenu(tr("Posición del contador"), settings_.fpsCounter)) {
            for (int c = 0; c < Settings::kFpsCorners; ++c)
                if (ImGui::MenuItem(tr(kFpsCornerNames[c]), nullptr, settings_.fpsCorner == c)) {
                    settings_.fpsCorner = c;
                    out.settingsChanged = true;
                }
            ImGui::EndMenu();
        }
        ImGui::SeparatorText(tr("Latencia"));
        ImGui::SetNextItemWidth(160);
        runAheadSlider(tr("Run-ahead"), settings_.runAhead);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Quita fotogramas de retardo entre pulsar un botón y verlo en pantalla: en cada\n"
                              "fotograma el juego corre ese número de fotogramas por delante, enseña su imagen\n"
                              "y vuelve atrás. Con 1 suele bastar; más piden más al ordenador y pueden notarse saltos."));
        // The measured run-ahead: on offer once this game's lag is known and there is some.
        if (ImGui::MenuItem(tr("Run-ahead medido"), nullptr, settings_.autoRunAhead,
                            settings_.autoRunAhead || state.measuredLag > 0)) {
            settings_.autoRunAhead = !settings_.autoRunAhead;
            out.settingsChanged = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("plumemu mide solo, mientras juegas, cuántos fotogramas tarda cada juego en\n"
                              "responder al mando. Con esto activado, cada juego medido usa ese run-ahead\n"
                              "(hasta 4) en vez del de arriba: responde lo antes posible, sin saltos."));
        if (state.romLoaded) {
            const std::string lag = state.measuringLag      ? std::string(tr("Este juego: midiendo..."))
                                    : state.measuredLag < 0  ? std::string(tr("Este juego: aún sin medir (se mide al jugar)"))
                                    : state.measuredLag == 0 ? std::string(tr("Este juego: no tiene lag que quitar"))
                                    : trf("Este juego: %d fotogramas de lag", state.measuredLag);
            ImGui::TextDisabled("%s", lag.c_str());
        }
        if (ImGui::MenuItem(tr("Medir de nuevo"), nullptr, false, state.romLoaded && !state.netPlaying && !state.measuringLag))
            out.measureLag = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Vuelve a medir el input lag de este juego desde ahora, mientras juegas\n"
                              "(no en una pausa ni en una escena: el juego tiene que responder al mando)."));
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt(tr("Retardo de fotograma"), &settings_.frameDelay, 0, Settings::kMaxFrameDelay,
                         settings_.frameDelay ? "%d ms" : tr("desactivado"), ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Con refresco alto (vsync): espera estos milisegundos tras cada refresco del monitor\n"
                              "antes de leer el mando y correr el fotograma, para leerlo más cerca de cuando se ve.\n"
                              "Si el fotograma no cabría, espera menos."));
        if (ImGui::MenuItem(tr("Sincronizar la tarjeta gráfica"), nullptr, settings_.gpuSync)) {
            settings_.gpuSync = !settings_.gpuSync;
            out.settingsChanged = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Con refresco alto (vsync): espera a que la tarjeta termine cada imagen, para que\n"
                              "el controlador no guarde fotogramas en cola (hasta dos menos de retardo). Con\n"
                              "algunas tarjetas hace perder refrescos: si pasa, se desactiva sola."));
}

void Ui::drawMenuState(const UiState& state, UiActions& out) {
        if (ImGui::MenuItem(trf("Guardar estado (ranura %d)", settings_.stateSlot).c_str(), "F5", false, state.romLoaded))
            out.saveState = settings_.stateSlot;
        const bool used = settings_.stateSlot < static_cast<int>(state.slots.size()) &&
                          state.slots[static_cast<size_t>(settings_.stateSlot)].used;
        if (ImGui::MenuItem(trf("Cargar estado (ranura %d)", settings_.stateSlot).c_str(), "F8", false,
                            state.romLoaded && used && !state.netPlaying && !state.hardcore))
            out.loadState = settings_.stateSlot;
        if (ImGui::MenuItem(tr("Menú de estados..."), "F4")) toggleStateMenu();
        ImGui::Separator();
        if (ImGui::MenuItem(tr("Guardar estado al salir"), nullptr, settings_.autoSaveState)) {
            settings_.autoSaveState = !settings_.autoSaveState;
            out.settingsChanged = true;
        }
        if (ImGui::MenuItem(tr("Cargar último estado al iniciar"), nullptr, settings_.autoLoadState)) {
            settings_.autoLoadState = !settings_.autoLoadState;
            out.settingsChanged = true;
        }
        if (ImGui::BeginMenu(tr("Autoguardado cíclico"))) {
            for (const int m : Settings::kAutoSaveMinutes) {
                const std::string label = m == 0 ? std::string(tr("Desactivado")) : trf("Cada %d min", m);
                if (ImGui::MenuItem(label.c_str(), nullptr, settings_.autoSaveMinutes == m)) {
                    settings_.autoSaveMinutes = m;
                    out.settingsChanged = true;
                }
            }
            ImGui::EndMenu();
        }
        ImGui::SeparatorText(tr("Ranura (F6 / F7)"));
        for (int i = 0; i < static_cast<int>(state.slots.size()); ++i) {
            const SlotInfo& info = state.slots[static_cast<size_t>(i)];
            const std::string label = std::to_string(i) + "  " + (info.used ? info.when : std::string(tr("vacía")));
            if (ImGui::MenuItem(label.c_str(), nullptr, settings_.stateSlot == i)) {
                settings_.stateSlot = i;
                out.settingsChanged = true;
            }
            if (info.texture && ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Image(static_cast<ImTextureID>(info.texture),
                             ImVec2(static_cast<float>(info.width) * 1.5f, static_cast<float>(info.height) * 1.5f));
                ImGui::EndTooltip();
            }
        }
}

void Ui::drawMenuConsole(const UiState& state, UiActions& out) {
        ImGui::BeginDisabled(state.netPlaying);  // the host's console decides in a netplay game
        ImGui::SeparatorText(tr("Región"));
        for (int i = 0; i < 4; ++i)
            if (ImGui::MenuItem(tr(kRegionNames[i]), nullptr, static_cast<int>(settings_.region) == i)) {
                settings_.region = static_cast<Region>(i);
                out.consoleChanged = out.settingsChanged = true;
            }
        if (ImGui::MenuItem(tr("Sonido FM de la Master System"), nullptr, settings_.smsFm)) {
            settings_.smsFm = !settings_.smsFm;
            out.consoleChanged = out.settingsChanged = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", tr("La unidad FM (YM2413) venía en las Master System japonesas; con esto está "
                                       "también en las demás regiones, para los juegos que la usan si la encuentran."));
        // The Virtual Boy's two screens, one for each eye: how they are shown on one.
        if (state.romLoaded && state.system == ConsoleSystem::VirtualBoy) {
            ImGui::SeparatorText(tr("Virtual Boy: las dos pantallas"));
            static const char* const kStereo[] = {N_("Anaglifo (gafas rojo y cian)"), N_("Solo el ojo izquierdo"),
                                                  N_("Solo el ojo derecho")};
            for (int i = 0; i < 3; ++i)
                if (ImGui::MenuItem(tr(kStereo[i]), nullptr, static_cast<int>(settings_.vbStereo) == i)) {
                    settings_.vbStereo = static_cast<plumvb::Stereo>(i);
                    out.settingsChanged = true;
                }
        }
        // The Vectrex's overlays: the game's picture over the screen, as its plastic sheet was.
        if (state.romLoaded && state.system == ConsoleSystem::Vectrex) {
            ImGui::SeparatorText(tr("Vectrex"));
            if (ImGui::MenuItem(tr("Overlay del juego"), nullptr, settings_.vectrexOverlay)) {
                settings_.vectrexOverlay = !settings_.vectrexOverlay;
                out.settingsChanged = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", tr("La lámina de colores que cada juego ponía sobre la pantalla: plumemu la busca "
                                           "junto al juego (juego.overlay.png) o en una carpeta overlays (juego.png)."));
        }
        ImGui::SeparatorText(tr("Game Boy"));
        if (ImGui::BeginMenu(tr("Modelo"))) {
            for (int m = 0; m < plumnin::gb::kModelCount; ++m)
                if (ImGui::MenuItem(tr(plumnin::gb::modelLabel(static_cast<plumnin::gb::Model>(m))), nullptr,
                                    static_cast<int>(settings_.gbModel) == m)) {
                    settings_.gbModel = static_cast<plumnin::gb::Model>(m);
                    out.consoleChanged = out.settingsChanged = true;
                }
            ImGui::EndMenu();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kGbModelTip));
        if (ImGui::BeginMenu(tr("Colores de la pantalla"))) {
            if (gbPaletteMenu(settings_.gbPalette, settings_.gbCustom)) out.settingsChanged = true;
            ImGui::EndMenu();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kGbPaletteTip));
        // The ports of the running game's console, with what can be plugged into each.
        if (state.romLoaded && hasPortChoices(state.system) && drawPorts(state.system, settings_.portsOf(state.system), true))
            out.consoleChanged = out.settingsChanged = true;
        ImGui::EndDisabled();
        ImGui::Separator();
        if (ImGui::MenuItem(state.romLoaded ? trf("Mandos y botones de %s...", systemName(state.system)).c_str()
                                            : tr("Mandos y botones de cada consola...")))
            openControls(state.romLoaded ? static_cast<int>(state.system) : -1);
        ImGui::SeparatorText(tr("Overclock"));
        ImGui::BeginDisabled(state.netPlaying || state.hardcore);
        for (int k = 0; k < static_cast<int>(std::size(kOverclocks)); ++k) {
            if (ImGui::MenuItem(tr(kOverclockNames[k]), nullptr, settings_.overclock == kOverclocks[k])) {
                settings_.overclock = kOverclocks[k];
                out.settingsChanged = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kOverclockTip));
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        if (ImGui::MenuItem(tr("BIOS..."), nullptr, showBios_)) showBios_ = true;
}

void Ui::drawMenuScraping(const UiState& state, UiActions& out) {
        if (ImGui::MenuItem(tr("Cuenta de ScreenScraper..."))) openScraping(0);
        if (ImGui::MenuItem(tr("Qué descargar..."))) openScraping(1);
        ImGui::Separator();
        // Every game of the library: what it is missing, or all of it again.
        const bool running = scraper_.batchLeft() > 0;
        if (running) {
            if (ImGui::MenuItem(tr("Parar la descarga"))) scraper_.cancelAll();
        } else {
            // Only what is missing (quick, from what was found before), or all of it again.
            bool all = false;
            bool go = ImGui::MenuItem(tr("Descargar lo que falte en toda la biblioteca"), nullptr, false, !settings_.libraryFolders.empty());
            if (ImGui::MenuItem(tr("Volver a descargar todo en toda la biblioteca"), nullptr, false, !settings_.libraryFolders.empty()))
                go = all = true;
            if (go) {
                showLibrary_ = true;
                if (!library_.scanned() || library_.folders() != settings_.libraryFolders) rescanLibrary();
                library_.finishScan();  // every game's
                scrapeLibrary(all ? 1 : 0);
            }
        }
}

void Ui::drawMenuNetwork(const UiState& state, UiActions& out) {
        if (ImGui::MenuItem(tr("Jugar en red..."), nullptr, showNetplay_)) showNetplay_ = true;
        if (ImGui::MenuItem(tr("Salir de la partida en red"), nullptr, false, state.netSession)) out.netLeave = true;
}

void Ui::drawMenuAchievements(const UiState& state, UiActions& out) {
        if (achievements_->drawMenu(state.romLoaded)) out.achievementsChanged = out.settingsChanged = true;
}

void Ui::drawMenuSound(const UiState& state, UiActions& out) {
        drawSoundMenu(state, out);
}

namespace {

// The settings pages' own rows, drawn like the mock-up's. Each returns whether the value changed.
void rowTip(ImVec2 at, float width, const char* tip) {
    if (!tip) return;
    const float h = std::floor(ImGui::GetTextLineHeight() * 1.9f);
    if (ImGui::IsMouseHoveringRect(at, ImVec2(at.x + width, at.y + h)) && ImGui::IsWindowHovered()) ImGui::SetTooltip("%s", tip);
}

bool settingToggle(const char* label, bool& value, bool enabled = true, const char* tip = nullptr) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const theme::RowResult r = theme::optionRow(label, label, "", theme::RowKind::Toggle, 0.0f, value, false, enabled);
    rowTip(at, w, tip);
    if (enabled && (r.toggled || r.activated)) {
        value = !value;
        return true;
    }
    return false;
}

bool settingAmount(const char* label, int& value, int lo, int hi, bool enabled = true, const char* tip = nullptr) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const std::string text = std::to_string(value) + " %";
    const float fraction = hi > lo ? static_cast<float>(value - lo) / static_cast<float>(hi - lo) : 0.0f;
    const theme::RowResult r = theme::optionRow(label, label, text.c_str(), theme::RowKind::Amount, fraction, false, false, enabled);
    rowTip(at, w, tip);
    int now = value;
    if (r.fraction >= 0) now = lo + static_cast<int>(std::lround(r.fraction * static_cast<float>(hi - lo)));
    if (r.step) now = std::clamp(value + r.step * 5, lo, hi);
    if (now == value) return false;
    value = now;
    return true;
}

// A row that opens a screen of its own.
bool settingAction(const char* label) {
    const theme::RowResult r = theme::optionRow(label, label, "", theme::RowKind::Action, 0.0f, false, false, true);
    return r.activated || r.clicked;
}

// One of several values, between arrows: Left / Right (or the arrows, or a click) go through them.
// Returns the index chosen, or -1 if it did not change.
int settingChoice(const char* label, int count, int current, const std::function<std::string(int)>& name, const char* tip = nullptr) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const std::string text = name(current);
    const theme::RowResult r = theme::optionRow(label, label, text.c_str(), theme::RowKind::Choice, 0.0f, false, false, true);
    rowTip(at, w, tip);
    int step = r.step;
    if (!step && (r.activated || r.clicked)) step = 1;
    if (!step) return -1;
    return ((current + step) % count + count) % count;
}

}  // namespace

void Ui::drawMenuOptions(const UiState& state, UiActions& out) {
    if (settingAction(tr("Controles"))) showControls_ = true;
    if (settingAction(tr("Vídeo"))) showVideo_ = true;
    if (achievements_ && settingAction("RetroAchievements")) achievements_->openAccount();
    ImGui::Spacing();
    if (settingToggle(tr("Efecto 3D"), settings_.render.pseudo3d)) out.settingsChanged = true;
    if (settingToggle(tr("Pantalla completa"), settings_.fullscreen, true, tr("Atajo: F11"))) out.fullscreenChanged = out.settingsChanged = true;
    if (settingToggle(tr("Barra de menús"), settings_.showMenu)) out.settingsChanged = true;
    {
        int scaleIndex = 0;
        for (int k = 0; k < kUiScaleCount; ++k)
            if (settings_.uiScale == kUiScales[k]) scaleIndex = k;
        const int n = settingChoice(tr("Tamaño de la interfaz"), kUiScaleCount, scaleIndex, [](int i) { return uiScaleName(i); });
        if (n >= 0) {
            settings_.uiScale = kUiScales[n];
            out.settingsChanged = true;
        }
    }
    {
        const int n = settingChoice(tr("Tamaño del texto"), kTextScaleCount, textScaleIndex(settings_.textScale),
                                    [](int i) { return textScaleName(i); });
        if (n >= 0) {
            settings_.textScale = kTextScales[n];
            out.settingsChanged = true;
        }
    }
    {
        const int n = settingChoice(tr("Modo consola"), 3, settings_.consoleMode, [](int i) { return consoleModeName(i); },
                                    tr("Para jugar con mando desde el sofá o en una portátil\n"
                                       "(Steam Deck, ROG Ally, Legion Go, MSI Claw...): letra\n"
                                       "más grande y el mando en todas las ventanas."));
        if (n >= 0) {
            settings_.consoleMode = n;
            out.settingsChanged = true;
        }
    }
    ImGui::Separator();
    // "Language" too, for whoever cannot read the language it is in.
    {
        const std::string languageLabel = std::string(tr("Idioma")) + (language() == "en" ? "" : " (Language)");
        int current = 0;
        const int count = static_cast<int>(sizeof(kLanguages) / sizeof(kLanguages[0]));
        for (int k = 0; k < count; ++k)
            if (language() == kLanguages[k].code) current = k;
        const int n = settingChoice(languageLabel.c_str(), count, current, [](int i) { return std::string(kLanguages[i].name); });
        if (n >= 0) {
            settings_.language = kLanguages[n].code;
            applyLanguage(kLanguages[n].code);
            out.settingsChanged = true;
        }
    }
}

void Ui::drawMenuHelp(const UiState& state, UiActions& out) {
        if (ImGui::MenuItem(tr("Juegos con mapas de niveles"))) showMapGames_ = true;
        if (ImGui::MenuItem(tr("Acerca de plumemu"))) showAbout_ = true;
}

void Ui::drawMenuBar(const UiState& state, UiActions& out) {
    const ImGuiIO& io = ImGui::GetIO();
    const float barHeight = ImGui::GetFrameHeight();
    if (!settings_.showMenu) {
        // Hidden bar: reveal it while the mouse sits at the top edge or a menu is open.
        const bool atTop = io.MousePos.y >= 0 && io.MousePos.y < (peekMenu_ ? barHeight : 4.0f);
        peekMenu_ = atTop || (peekMenu_ && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    }
    menuHeight_ = settings_.showMenu ? static_cast<int>(barHeight) : 0;
    if (!settings_.showMenu && !peekMenu_) return;
    if (!ImGui::BeginMainMenuBar()) return;

    if (focusMenuBar_) {
        // Asked from the states menu with the pad: the pad on the first menu.
        focusMenuBar_ = false;
        ImGuiWindow* bar = ImGui::GetCurrentWindow();
        ImGui::FocusWindow(bar);
        ImGui::SetFocusID(ImGui::GetID(tr("Archivo")), bar);
        GImGui->NavCursorVisible = GImGui->NavHighlightItemUnderNav = true;
    }
    if (ImGui::BeginMenu(tr("Archivo"))) {
        drawMenuFile(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Juego"))) {
        drawMenuGame(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Estado"))) {
        drawMenuState(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Consola"))) {
        drawMenuConsole(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Scraping"))) {
        drawMenuScraping(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Red"))) {
        drawMenuNetwork(state, out);
        ImGui::EndMenu();
    }
    if (achievements_ && ImGui::BeginMenu(tr("Logros"))) {
        drawMenuAchievements(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Sonido"))) {
        drawMenuSound(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Opciones"))) {
        drawMenuOptions(state, out);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("Ayuda"))) {
        drawMenuHelp(state, out);
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

// Apariencia: the colours and typefaces (a look), the size of the letters and the background.
void Ui::drawMenuLook(const UiState&, UiActions& out) {
    ImGui::TextDisabled("%s", tr("Los colores y las tipografías de todo el programa."));
    {
        // A card per look: its sky, its plate, its red and its gold, side by side, and its name.
        const float cardW = theme::px(150.0f), cardH = theme::px(72.0f), gap = ImGui::GetStyle().ItemSpacing.x;
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        bool firstCard = true;
        for (const theme::Look& l : theme::looks()) {
            if (!firstCard && ImGui::GetItemRectMax().x + gap + cardW <= right) ImGui::SameLine();
            firstCard = false;
            ImGui::PushID(l.name.c_str());
            const ImVec2 a = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##tema", ImVec2(cardW, cardH))) {
                settings_.look = l.name;
                theme::setLook(l.name);
                theme::apply(scale_);
                fontsDirty_ = true;
                out.settingsChanged = true;
            }
            const bool chosen = l.name == settings_.look, lit = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            ImDrawList* d = ImGui::GetWindowDrawList();
            const ImVec2 b(a.x + cardW, a.y + cardH);
            d->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
            d->AddRectFilled(ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3), theme::tintWith(l, IM_COL32(0x0B, 0x10, 0x30, 255)));
            const ImU32 swatch[] = {theme::tintWith(l, IM_COL32(0x2A, 0x31, 0x70, 255)), theme::tintWith(l, IM_COL32(0xC2, 0x26, 0x1E, 255)),
                                    theme::tintWith(l, IM_COL32(0xFF, 0xD2, 0x3A, 255)), theme::tintWith(l, IM_COL32(0x4A, 0x7C, 0xD0, 255))};
            const float sw = (cardW - 12.0f - 3.0f * 4.0f) / 4.0f;
            for (int i = 0; i < 4; ++i)
                d->AddRectFilled(ImVec2(a.x + 6 + i * (sw + 4.0f), a.y + 6), ImVec2(a.x + 6 + i * (sw + 4.0f) + sw, a.y + 6 + cardH * 0.34f), swatch[i]);
            d->AddText(ImVec2(a.x + 8, b.y - ImGui::GetTextLineHeight() - 6.0f), theme::tintWith(l, IM_COL32(0xF4, 0xE9, 0xC8, 255)), l.name.c_str(),
                       nullptr);
            if (chosen || lit)
                d->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), chosen ? theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)) : IM_COL32(255, 255, 255, 160),
                           0.0f, 0, chosen ? 4.0f : 2.0f);
            ImGui::PopID();
        }
    }
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::BeginCombo(tr("Tamaño de la interfaz"), uiScaleName([&] {
                              int i = 0;
                              for (int k = 0; k < kUiScaleCount; ++k)
                                  if (settings_.uiScale == kUiScales[k]) i = k;
                              return i;
                          }()).c_str())) {
        for (int i = 0; i < kUiScaleCount; ++i)
            if (ImGui::Selectable(uiScaleName(i).c_str(), settings_.uiScale == kUiScales[i])) {
                settings_.uiScale = kUiScales[i];
                out.settingsChanged = true;
            }
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo(tr("Tamaño del texto"), textScaleName(textScaleIndex(settings_.textScale)).c_str())) {
        for (int i = 0; i < kTextScaleCount; ++i)
            if (ImGui::Selectable(textScaleName(i).c_str(), i == textScaleIndex(settings_.textScale))) {
                settings_.textScale = kTextScales[i];
                out.settingsChanged = true;
            }
        ImGui::EndCombo();
    }
    drawLibraryBackgroundMenu(out);
    ImGui::Separator();
    if (ImGui::Button(tr("Abrir la carpeta de temas"))) openInSystem(theme::looksFolder());
    ImGui::TextWrapped("%s", tr("Para crear un tema, copia en esa carpeta un archivo .ini con: bg_hue, bg_sat, bg_val (los azules), "
                                "accent_hue (el rojo), gold_hue (el dorado), text (color 0xRRGGBB), stars (yes/no), font y "
                                "title_font (archivos TTF)."));
}

// The global settings, full screen: a page for each of the old menu bar's menus on the left,
// the chosen one on the right (its items are the menu's own, drawn here instead of dropped down).
void Ui::drawSettings(const UiState& state, UiActions& out) {
    struct Page {
        const char* name;
        void (Ui::*draw)(const UiState&, UiActions&);
    };
    std::vector<Page> pages = {{N_("Apariencia"), &Ui::drawMenuLook}, {N_("Opciones"), &Ui::drawMenuOptions}, {N_("Sonido"), &Ui::drawMenuSound},
                               {N_("Consola"), &Ui::drawMenuConsole}, {N_("Scraping"), &Ui::drawMenuScraping},
                               {N_("Red"), &Ui::drawMenuNetwork}};
    if (achievements_) pages.push_back({N_("Logros"), &Ui::drawMenuAchievements});
    pages.push_back({N_("Ayuda"), &Ui::drawMenuHelp});
    const int count = static_cast<int>(pages.size());
    settingsPage_ = std::clamp(settingsPage_, 0, count - 1);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float top = vp->Pos.y + static_cast<float>(menuHeight_);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, vp->Size.y - static_cast<float>(menuHeight_)), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin("##ajustes", &showSettings_, flags);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    // B / Esc close it (unless a drop-down is open: that one closes first), L1 / R1 change the page.
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (!popup && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) showSettings_ = false;
    // On opening, and when L1 / R1 change the page, the cursor goes to the page chosen, so the
    // gold frame is somewhere from the start and always next to the red one.
    bool focusPage = ImGui::IsWindowAppearing();
    if (!popup && (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_PageUp, false))) {
        settingsPage_ = (settingsPage_ + count - 1) % count;
        focusPage = true;
    }
    if (!popup && (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_PageDown, false))) {
        settingsPage_ = (settingsPage_ + 1) % count;
        focusPage = true;
    }
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    d->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), theme::tint(IM_COL32(0x0B, 0x10, 0x30, state.romLoaded ? 235 : 190)));
    // A narrow window (a phone held upright): the pages go in rows across the top, the page below.
    const bool narrow = size.x < 640.0f;
    const float pad = narrow ? theme::px(12.0f) : theme::px(28.0f);
    const float menuW = std::min(theme::px(330.0f), size.x * 0.32f);
    ImFont* title = theme::fonts().title;
    const float big = narrow ? title->FontSize : title->FontSize * 2.0f;
    {
        const char* word = tr("Ajustes");
        const ImVec2 at(origin.x + pad, origin.y + pad);
        d->AddText(title, big, ImVec2(at.x + (narrow ? 2 : 6), at.y + (narrow ? 2 : 6)), theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)), word);
        d->AddText(title, big, ImVec2(at.x + (narrow ? 1 : 3), at.y + (narrow ? 1 : 3)), IM_COL32(0, 0, 0, 255), word);
        d->AddText(title, big, at, theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), word);
    }
    const float rowH = std::floor(ImGui::GetTextLineHeight() * (narrow ? 1.6f : 1.9f));
    float y = origin.y + (narrow ? pad * 1.3f : pad * 1.6f) + big + theme::px(14.0f);
    float rowX = origin.x + pad;
    for (int i = 0; i < count; ++i) {
        const char* name = tr(pages[static_cast<size_t>(i)].name);
        const float w = narrow ? ImGui::CalcTextSize(name).x + rowH * 1.3f : menuW;
        if (narrow && rowX + w > origin.x + size.x - pad && rowX > origin.x + pad) {
            rowX = origin.x + pad;
            y += rowH + theme::px(6.0f);
        }
        const ImVec2 a(narrow ? rowX : origin.x + pad, y), b(a.x + w, a.y + rowH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##pagina", ImVec2(w, rowH))) settingsPage_ = i;
        if (focusPage && settingsPage_ == i) {
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            GImGui->NavCursorVisible = GImGui->NavHighlightItemUnderNav = true;
        }
        // The page shown is red; the gold frame only where the pad's or keyboard's cursor is.
        const bool chosen = settingsPage_ == i, hover = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
        d->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
        d->AddRectFilled(ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3),
                         chosen ? theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)) : hover ? theme::tint(IM_COL32(0x2A, 0x3A, 0x8A, 255)) : theme::tint(IM_COL32(0x1A, 0x25, 0x52, 255)));
        if (focused) theme::focusFrame(d, ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3));
        else if (hover) theme::hoverFrame(d, ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3));
        if (chosen) {
            if (!narrow) {
                const float s = rowH * 0.3f;
                d->AddTriangleFilled(ImVec2(a.x + 12, a.y + rowH * 0.5f - s * 0.6f), ImVec2(a.x + 12, a.y + rowH * 0.5f + s * 0.6f),
                                     ImVec2(a.x + 12 + s, a.y + rowH * 0.5f), theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)));
            }
        }
        d->AddText(ImVec2(a.x + (narrow ? rowH * 0.65f : 12 + rowH * 0.45f), a.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
                   theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), name);
        ImGui::PopID();
        if (narrow) rowX += w + theme::px(6.0f);
        else y += rowH + theme::px(8.0f);
    }
    if (narrow) y += rowH + theme::px(10.0f);
    const float footH = ImGui::GetTextLineHeight() + theme::px(36.0f);
    const ImVec2 panelPos = narrow ? ImVec2(origin.x + pad, y) : ImVec2(origin.x + pad + menuW + pad, origin.y + pad);
    const ImVec2 panelSize(size.x - (panelPos.x - origin.x) - pad, size.y - (panelPos.y - origin.y) - footH - (narrow ? theme::px(8.0f) : pad));
    ImGui::SetCursorScreenPos(panelPos);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::px(18.0f), theme::px(14.0f)));
    theme::beginChild("pagina", panelSize, ImGuiChildFlags_Borders);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::PushFont(title);
    ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.23f, 1.0f), "%s", tr(pages[static_cast<size_t>(settingsPage_)].name));
    ImGui::PopFont();
    ImGui::Spacing();
    (this->*pages[static_cast<size_t>(settingsPage_)].draw)(state, out);
    ImGui::EndChild();
    d->AddRectFilled(ImVec2(origin.x, origin.y + size.y - footH), ImVec2(origin.x + size.x, origin.y + size.y), theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
    d->AddRectFilled(ImVec2(origin.x, origin.y + size.y - footH), ImVec2(origin.x + size.x, origin.y + size.y - footH + 4), theme::tint(IM_COL32(0x3B, 0x4A, 0x8F, 255)));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + size.y - footH + theme::px(14.0f)));
    theme::hint(tr("L1 / R1 (o RePág / AvPág): cambiar de pestaña   B / Esc: cerrar"));
    ImGui::End();
}

// Volume, and the synthesizer: the consoles' music played on a SoundFont.
void Ui::drawSoundMenu(const UiState& state, UiActions& out) {
    if (settingToggle(tr("Silenciar"), settings_.mute, true, tr("Atajo: M"))) out.settingsChanged = true;
    if (settingAmount(tr("Volumen"), settings_.volume, 0, 100)) out.settingsChanged = true;
    if (ImGui::BeginMenu(tr("Latencia del sonido"))) {
        for (const int ms : Settings::kAudioLatencies) {
            const std::string label = ms == 50 ? trf("%d ms (normal)", ms) : trf("%d ms", ms);
            if (ImGui::MenuItem(label.c_str(), nullptr, settings_.audioLatency == ms)) {
                settings_.audioLatency = ms;
                out.settingsChanged = true;
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("El sonido que espera en cola antes de salir por los altavoces: con menos se oye antes\n"
                                   "lo que pasa en el juego, pero en un ordenador lento o ocupado puede chasquear."));

    ImGui::SeparatorText(tr("Música"));
    if (settingToggle(tr("Sintetizador: la música con un SoundFont"), settings_.synth, true,
                      tr("La música suena con instrumentos General MIDI del SoundFont elegido, como en un\n"
                         "módulo SC-55. En la Mega Drive, las notas del YM2612 y del PSG (las voces y la batería\n"
                         "digital siguen siendo las del juego); en la Game Boy y la NES, los pulsos, el triángulo,\n"
                         "la onda y el ruido; en la Super Nintendo, cada muestra según su nota y su timbre.\n"
                         "Cada instrumento se cambia a mano en el Editor de instrumentos.")))
        out.settingsChanged = out.soundChanged = true;
    ImGui::BeginDisabled(!settings_.synth);
    if (state.disc && settings_.synth)
        ImGui::TextDisabled("%s", tr("Los discos de Mega CD y los juegos MSU-MD suenan\nsiempre originales: su música son pistas de audio del CD."));
    if (settingToggle(tr("Efectos de sonido originales"), settings_.effectsOriginal, true,
                      tr("Los efectos (anillos, saltos, golpes...) suenan como en la consola y solo la música\n"
                         "pasa por el SoundFont. Para saber cuáles son, usa antes Sacar canciones en el Editor\n"
                         "de instrumentos. Cada efecto se puede cambiar también a mano en el editor.")))
        out.settingsChanged = out.soundChanged = true;
    // (Only the Mega Drive's FM instruments are compared.)
    if (settingToggle(tr("Elegir instrumentos comparando el sonido"), settings_.compareSound, state.family != Family::Nintendo,
                      tr("Cuando un instrumento FM lleva 8 notas, se toca a escondidas junto a cada instrumento de\n"
                         "su familia en el SoundFont (bajos, pianos, metales...) y suena el más parecido.\n"
                         "Los que elijas a mano en el Editor de instrumentos no cambian.")))
        out.settingsChanged = out.soundChanged = true;
    drawSoundfontMenu(out);
    if (settingAmount(tr("Sonido original"), settings_.chipMix, 0, 100, true, tr("Cuánto se oye además la música original del chip.")))
        out.settingsChanged = out.soundChanged = true;
    if (settingAmount(tr("Reverb"), settings_.reverb, 0, 100)) out.settingsChanged = out.soundChanged = true;
    if (settingAmount(tr("Chorus"), settings_.chorus, 0, 100)) out.settingsChanged = out.soundChanged = true;
    ImGui::EndDisabled();
    ImGui::Separator();
    // The music tools only for the consoles whose songs plumemu takes out: not the oldest
    // (a few crude tones), nor the discs (their music is CD audio).
    const bool musicTools = !state.romLoaded || songsSupported(state.system, state.disc);
    // The consoles whose songs the app takes out itself: the editor (Sega's) offers their
    // Sacar canciones too, and lists what it left.
    const bool ripped = state.romLoaded && songsRippedByApp(state.system, state.disc);
    if (musicTools && ImGui::MenuItem(tr("Editor de instrumentos..."))) {
        if (state.family == Family::Nintendo && !ripped) {
            nintendoEditor_.open();
        } else {
            out.openEditor = true;
            out.editorFor = state.romLoaded && (state.family == Family::Sega || ripped) ? state.romPath : std::string();
            out.editorElsewhere = ripped;
        }
    }
    if (musicTools && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", ripped ? tr("Saca las canciones del juego (Sacar canciones) y muestra las que ya están sacadas.")
                                       : tr("Graba un trozo de la música del juego (o abre un .vgm), escucha cada instrumento\n"
                                            "y elige con qué instrumento General MIDI suena en el sintetizador."));
    if (ripped) {
        if (neoGeoSongs_.running()) {
            if (ImGui::MenuItem(tr("Parar de sacar las canciones de este juego"))) neoGeoSongs_.stop();
        } else if (ImGui::MenuItem(tr("Sacar las canciones de este juego"))) {
            startSongs(state.romPath, state.system);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", state.system == ConsoleSystem::NeoGeo
                                        ? tr("Pide al programa de sonido del juego cada canción, una a una, y la graba en un .vgz\n"
                                             "(un minuto o dos, por detrás). Quedan en la carpeta tracks del sonido, con las demás.")
                                    : state.system == ConsoleSystem::GameBoyAdvance
                                        ? tr("Lee las partituras del programa de sonido del juego (el m4a de Nintendo): cada canción\n"
                                             "queda en un MIDI y un MP3, y sus instrumentos en un SoundFont (Instrumentos.sf2) con el\n"
                                             "que suenan los MIDI. Quedan en la carpeta tracks del sonido.")
                                        : tr("Mira cómo pide el juego su música, le pide cada canción, una a una, y la graba: cada\n"
                                             "una queda en un .vgz (con su bucle) y un MP3 (un minuto o dos, por detrás). Quedan en\n"
                                             "la carpeta tracks del sonido."));
    }
    if (musicBatch_.status().running) {
        if (ImGui::MenuItem(tr("Parar de sacar la música de todos los juegos"))) musicBatch_.stop();
    } else if (musicTools && ImGui::MenuItem(tr("Sacar la música de todos los juegos"))) {
        startMusicBatch();
    }
    if ((musicTools || musicBatch_.status().running) && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Sacar canciones con cada juego de la biblioteca (salvo los discos de Mega CD), poco a poco y\n"
                          "por detrás: se para mientras juegas y sigue al volver. Las canciones quedan en el Editor de\n"
                          "instrumentos de cada juego, y los juegos con música llevan una nota en la biblioteca."));
    if (ImGui::MenuItem(tr("Partitura"), nullptr, score_.isOpen())) {
        score_.setOpen(!score_.isOpen());
        out.soundChanged = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Las notas de la música en pentagramas, un instrumento en cada uno, mientras suena:\n"
                          "la del juego o la pista del Editor de instrumentos. Se puede pausar, cambiar la\n"
                          "velocidad, moverse por ella y silenciar cada instrumento."));
}

// The synthesizer's equalizer, in the instrument editor: a slider per band, heard as it
// moves and saved when let go.
void Ui::drawEqualizer(UiActions& out) {
    const float height = ImGui::GetFrameHeight() * 4;
    for (int b = 0; b < RolandSound::kEqBands; ++b) {
        ImGui::PushID(b);
        if (b) ImGui::SameLine();
        ImGui::BeginGroup();
        int& gain = settings_.equalizer[static_cast<size_t>(b)];
        if (ImGui::VSliderInt("##banda", ImVec2(ImGui::GetFrameHeight() * 1.6f, height), &gain, -RolandSound::kEqRange,
                              RolandSound::kEqRange, "%+d", ImGuiSliderFlags_AlwaysClamp))
            out.equalizerChanged = true;
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
        // Right-click: back to 0 dB.
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && gain) {
            gain = 0;
            out.equalizerChanged = out.settingsChanged = true;
        }
        const double hz = RolandSound::kEqFrequencies[b];
        char freq[16];
        if (hz >= 1000) std::snprintf(freq, sizeof freq, "%gk", hz / 1000);
        else std::snprintf(freq, sizeof freq, "%g", hz);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(tr("%s: %s Hz, %+d dB. Clic derecho: 0 dB."), tr(kEqBandNames[b]), freq, gain);
        ImGui::TextDisabled("%s", freq);
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (ImGui::Button(tr("Plano"))) {
        settings_.equalizer = {};
        out.equalizerChanged = out.settingsChanged = true;
    }
    ImGui::TextDisabled("%s", tr("dB por banda.\nSolo el sintetizador."));
    ImGui::EndGroup();
}

// The SoundFonts to choose from, in a drop-down: the included one, and every .sf2 in
// the user's folder (read while it is open, so new downloads show up at once).
void Ui::drawSoundfontMenu(UiActions& out) {
    drawSoundfontCombo(out);
    if (ImGui::MenuItem(tr("Abrir la carpeta de SoundFonts"))) openInSystem(soundfontFolder_);
    if (ImGui::MenuItem(tr("Elegir otro (.sf2)..."))) chooseSoundfont(out);
}

void Ui::drawSoundfontCombo(UiActions& out, bool labelled) {
    auto choose = [&](const std::string& path) {
        settings_.soundfont = path;
        out.settingsChanged = out.soundChanged = true;
    };
    auto name = [](const std::string& path) { return std::filesystem::u8path(path).stem().u8string(); };
    const std::string current = settings_.soundfont.empty() ? std::string(tr("GeneralUser GS (incluido)")) : name(settings_.soundfont);
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo(labelled ? "SoundFont" : "##soundfont", current.c_str())) {
        if (ImGui::Selectable(tr("GeneralUser GS (incluido)"), settings_.soundfont.empty())) choose("");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", includedSoundfont_.c_str());
        std::vector<std::string> fonts;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(soundfontFolder_), ec)) {
            std::string ext = e.path().extension().u8string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (e.is_regular_file(ec) && ext == ".sf2") fonts.push_back(e.path().u8string());
        }
        std::sort(fonts.begin(), fonts.end());
        bool listed = settings_.soundfont.empty();
        for (const std::string& f : fonts) {
            const bool on = settings_.soundfont == f;
            listed = listed || on;
            if (ImGui::Selectable(name(f).c_str(), on)) choose(f);
        }
        if (!listed) ImGui::Selectable(current.c_str(), true);  // chosen from elsewhere
        if (fonts.empty()) ImGui::TextDisabled("%s", tr("Deja tus .sf2 en la carpeta de SoundFonts\ny aparecerán aquí."));
        ImGui::EndCombo();
    }
    if (!labelled && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("El SoundFont del sintetizador"));
}

void Ui::chooseSoundfont(UiActions& out) {
    const std::string start = settings_.soundfont.empty() ? settings_.lastFolder
                                                          : settings_.soundfont.substr(0, settings_.soundfont.find_last_of("/\\"));
    std::string chosen;
    browseFor_ = BrowseFor::Soundfont;
    const bool fullscreen = builtInBrowser();
    switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
        case DialogResult::Chosen:
            settings_.soundfont = chosen;
            out.settingsChanged = out.soundChanged = true;
            break;
        case DialogResult::Cancelled: break;
        case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
    }
}

// A bot file for the game, next to the game's folder when asked.
void Ui::chooseBot(UiActions& out) {
    std::string start = settings_.lastFolder;
    std::string chosen;
    browseFor_ = BrowseFor::Bot;
    const bool fullscreen = builtInBrowser();
    switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
        case DialogResult::Chosen: out.loadBot = chosen; break;
        case DialogResult::Cancelled: break;
        case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
    }
}

// A .vgm or .vgz for the instrument editor.
// The games with songs taken out, by file name without extension: Sega's (Sacar la música
// de todos los juegos) and Nintendo's (their instrument editor's).
const std::map<std::string, int>& Ui::gamesWithMusic() {
    // (The same folders, which each counts in its own way.) Made anew only when either
    // changed: made every time, what one call returned was overwritten by the next, and the
    // game sheet, which looked up its game in one and its end in another, showed the count
    // of whatever game the reused entry held then, a different one each frame.
    const std::map<std::string, int>& sega = musicBatch_.gamesWithMusic();
    const std::map<std::string, int>& nintendo = nintendoEditor_.gamesWithMusic();
    if (withMusicBuilt_ && sega == withMusicSega_ && nintendo == withMusicNintendo_) return withMusic_;
    withMusicBuilt_ = true;
    withMusicSega_ = sega;
    withMusicNintendo_ = nintendo;
    withMusic_ = sega;
    for (const auto& [stem, songs] : nintendo) withMusic_[stem] = std::max(withMusic_[stem], songs);
    return withMusic_;
}

bool Ui::openNintendoTrack(const std::string& path, double seek) {
    std::vector<uint8_t> bytes;
    plumnin::VgmFile file;
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (bytes.empty() || !file.parse(std::move(bytes), nullptr)) return false;
    nintendoEditor_.open();
    if (nintendoEditor_.openTrack(path) && seek >= 0) nintendoEditor_.playFrom(seek);
    return true;
}

void Ui::chooseTrack(bool forNintendo) {
    trackForNintendo_ = forNintendo;
    std::string chosen;
    browseFor_ = BrowseFor::Track;
    const bool fullscreen = builtInBrowser();
    switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, settings_.lastFolder, Pick::AnyFile, &chosen)) {
        case DialogResult::Chosen:
            if (forNintendo) nintendoEditor_.openTrack(chosen);
            else if (!openNintendoTrack(chosen) && editor_) editor_->openTrack(chosen);
            break;
        case DialogResult::Cancelled: break;
        case DialogResult::Unavailable: browser_.open(settings_.lastFolder, Pick::AnyFile); break;
    }
}

void Ui::drawVideo(const UiState& state, UiActions& out) {
    ImGui::SetNextWindowSize(ImVec2(theme::px(420), 0), ImGuiCond_Appearing);
    if (!theme::beginScreen(tr("Vídeo"), &showVideo_)) {
        ImGui::End();
        return;
    }
    bool changed = false;

    if (ImGui::BeginCombo(tr("Vista"), settings_.view.c_str())) {
        for (const char* v : state.views) {
            if (ImGui::Selectable(v, settings_.view == v)) {
                settings_.view = v;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("2D: la imagen normal de la consola.\n"
                          "capas (depuración): pinta cada píxel según su capa (plano B azul, plano A\n"
                          "verde, ventana cian, sprites rojo, fondo gris; amarillento si tiene\n"
                          "prioridad alta); no son los colores del juego."));

    ImGui::SeparatorText(tr("Imagen"));
    int scale = static_cast<int>(settings_.render.scale);
    changed |= ImGui::RadioButton(tr("Escala entera"), &scale, static_cast<int>(ScaleMode::Integer));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Ajustar"), &scale, static_cast<int>(ScaleMode::Fit));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Estirar"), &scale, static_cast<int>(ScaleMode::Stretch));
    settings_.render.scale = static_cast<ScaleMode>(scale);
    changed |= ImGui::Checkbox(tr("Suavizar píxeles"), &settings_.render.smooth);
    changed |= ImGui::Checkbox(tr("Píxeles cuadrados (sin estirar a 4:3)"), &settings_.render.squarePixels);
    changed |= ImGui::Checkbox(tr("Sin límite de sprites (sin parpadeo)"), &settings_.unlimitedSprites);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("La consola solo dibuja 20 sprites (16 en modo estrecho) por línea; los juegos alternan cuáles\n"
                          "cada fotograma y por eso parpadean. Así se ven todos. El juego no lo nota, así que\n"
                          "no afecta a partidas en red, logros ni estados. Si un juego parpadea igual, es que\n"
                          "lo hace él mismo."));

    ImGui::SeparatorText(tr("Pantalla ancha"));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Enseña a los lados lo que el juego tiene más allá de los bordes de la pantalla.\n"
                          "Cada lado se ajusta por separado y se ve al momento, con la imagen siempre centrada.\n"
                          "En muchos juegos se ve bien; en otros aparecen enemigos antes de tiempo, trozos\n"
                          "del nivel sin dibujar o cosas que se esconden fuera: entonces quita columnas de ese lado.\n"
                          "El juego no lo nota, así que no afecta a partidas en red, logros ni estados."));
    changed |= widescreenControls(settings_.wideLeft, settings_.wideRight);
    ImGui::BeginDisabled(!state.romLoaded);
    bool wideProfile = state.hasWideProfile;
    if (ImGui::Checkbox(tr("Guardar la pantalla ancha solo para este juego"), &wideProfile)) out.wideProfile = wideProfile ? 1 : 0;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", state.romLoaded ? trf("Los lados de arriba se guardan para %s y se recuperan al abrirlo.\n"
                                                      "Al desmarcarlo, el juego vuelve a usar los generales.",
                                                      state.gameName.c_str()).c_str()
                                                : tr("Abre una ROM para guardarle su propia pantalla ancha."));
    ImGui::Separator();
    const bool upscaled = settings_.render.upscale != Upscale2D::None;
    ImGui::BeginDisabled(upscaled);
    int filter = static_cast<int>(settings_.render.filter);
    ImGui::TextUnformatted(tr("Filtro 2D:"));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Ninguno"), &filter, static_cast<int>(Filter2D::None));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Scanlines"), &filter, static_cast<int>(Filter2D::Scanlines));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("CRT"), &filter, static_cast<int>(Filter2D::Crt));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Scanlines: las líneas oscuras entre las líneas de la imagen, como en una tele.\n"
                          "CRT: además, la pantalla un poco curva, la máscara de colores y las esquinas\n"
                          "más oscuras. Solo en la vista 2D; se ve mejor a pantalla completa."));
    ImGui::SameLine();
    changed |= ImGui::RadioButton("LCD", &filter, static_cast<int>(Filter2D::Lcd));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("LCD: la pantalla de una consola portátil, pensado para la Game Boy y la Game Gear: la\n"
                          "rejilla fina entre los píxeles y el rastro que dejan las cosas al moverse, como en una\n"
                          "pantalla de cristal líquido de verdad. Solo en la vista 2D; se nota más en grande."));
    settings_.render.filter = static_cast<Filter2D>(filter);
    ImGui::BeginDisabled(settings_.render.filter == Filter2D::None);
    float strength = settings_.render.filterStrength * 100.0f;
    if (ImGui::SliderFloat(tr("Intensidad del filtro"), &strength, 0.0f, 100.0f, "%.0f %%"))
        settings_.render.filterStrength = strength / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::PushID("reescalado");
    int upscale = static_cast<int>(settings_.render.upscale);
    ImGui::TextUnformatted(tr("Reescalado (experimental):"));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Dibuja la imagen 2D más grande de lo que la hace la consola, adivinando el detalle,\n"
                          "en la tarjeta gráfica y a 60 fps. Sustituye al filtro 2D mientras está puesto.\n"
                          "xBR: redondea los bordes en escalera de las diagonales; el pixel art se ve\n"
                          "como dibujado a mano.\n"
                          "Anime4K: una red neuronal pequeña que dobla la imagen una o dos veces según\n"
                          "el tamaño de la ventana. Más suave; pensada para dibujos animados."));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Ninguno"), &upscale, static_cast<int>(Upscale2D::None));
    ImGui::SameLine();
    changed |= ImGui::RadioButton("xBR", &upscale, static_cast<int>(Upscale2D::Xbr));
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Anime4K", &upscale, static_cast<int>(Upscale2D::Anime4K));
    settings_.render.upscale = static_cast<Upscale2D>(upscale);
    ImGui::PopID();

    ImGui::SeparatorText(tr("Ventana"));
    ImGui::BeginDisabled(settings_.fullscreen);
    ImGui::TextUnformatted(tr("Tamaño:"));
    for (int s = 1; s <= 6; ++s) {
        ImGui::SameLine();
        const std::string label = std::to_string(s) + "x";
        if (ImGui::Button(label.c_str())) {
            settings_.windowScale = s;
            out.windowScale = s;
            changed = true;
        }
    }
    ImGui::EndDisabled();
    if (ImGui::Checkbox(tr("Pantalla completa (F11)"), &settings_.fullscreen)) {
        out.fullscreenChanged = true;
        changed = true;
    }
    changed |= ImGui::Checkbox(tr("Mostrar la barra de menús"), &settings_.showMenu);
    {
        const char* const kRefresh[] = {N_("No"), N_("Cada fotograma dos veces"), N_("Con fotograma negro (BFI)")};
        if (ImGui::BeginCombo(tr("Refresco alto (100/120 Hz)"), tr(kRefresh[settings_.highRefresh]))) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(tr(kRefresh[i]), i == settings_.highRefresh)) {
                    settings_.highRefresh = i;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Para monitores de 100 Hz o más: con vsync, cada fotograma de la consola sale en dos\n"
                                       "refrescos del monitor, sin tirones. Los juegos PAL (50 Hz) piden al monitor 100 Hz a\n"
                                       "pantalla completa, si los admite; la Neo Geo va un poco más rápida (a 60 Hz\n"
                                       "en vez de 59,18) para caber en 120 Hz. Con fotograma negro, el segundo\n"
                                       "refresco sale en negro: menos estela al moverse, a cambio de una imagen más oscura."));
        if (settings_.highRefresh > 0) {
            if (state.vsyncFailed)
                ImGui::TextDisabled("%s", tr("La tarjeta gráfica no deja esperar al monitor (vsync): está desactivado."));
            else if (state.monitorHz > 0 && state.monitorHz < 90)
                ImGui::TextDisabled("%s", trf("El monitor va a %d Hz: hace falta uno de 100 Hz o más.", state.monitorHz).c_str());
            else if (state.monitorHz > 0)
                ImGui::TextDisabled("%s", trf("El monitor va a %d Hz.", state.monitorHz).c_str());
        }
    }
    {
        int scale = 0;
        for (int i = 0; i < kUiScaleCount; ++i)
            if (settings_.uiScale == kUiScales[i]) scale = i;
        const std::string current = uiScaleName(scale);
        if (ImGui::BeginCombo(tr("Tamaño de la interfaz"), current.c_str())) {
            for (int i = 0; i < kUiScaleCount; ++i)
                if (ImGui::Selectable(uiScaleName(i).c_str(), i == scale)) {
                    settings_.uiScale = kUiScales[i];
                    changed = true;
                }
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo(tr("Tamaño del texto"), textScaleName(textScaleIndex(settings_.textScale)).c_str())) {
            for (int i = 0; i < kTextScaleCount; ++i)
                if (ImGui::Selectable(textScaleName(i).c_str(), i == textScaleIndex(settings_.textScale))) {
                    settings_.textScale = kTextScales[i];
                    changed = true;
                }
            ImGui::EndCombo();
        }
        const std::string mode = consoleModeName(settings_.consoleMode);
        if (ImGui::BeginCombo(tr("Modo consola"), mode.c_str())) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(consoleModeName(i).c_str(), i == settings_.consoleMode)) {
                    settings_.consoleMode = i;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Para jugar con mando desde el sofá o en una portátil\n"
                                       "(Steam Deck, ROG Ally, Legion Go, MSI Claw...): letra\n"
                                       "más grande y el mando en todas las ventanas."));
    }

    ImGui::SeparatorText(tr("Pseudo-3D"));
    ImGui::BeginDisabled(!state.romLoaded);
    bool profile = state.hasProfile;
    if (ImGui::Checkbox(tr("Guardar el 3D solo para este juego"), &profile)) out.profile = profile ? 1 : 0;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", state.romLoaded ? trf("Los ajustes de abajo (también el efecto 3D y la cámara) se guardan\n"
                                                      "para %s y se recuperan al abrirlo.\n"
                                                      "Al desmarcarlo, el juego vuelve a usar los ajustes generales.",
                                                      state.gameName.c_str()).c_str()
                                                : tr("Abre una ROM para guardarle un perfil 3D propio."));
    if (state.hasProfile) {
        ImGui::SameLine();
        ImGui::TextDisabled(tr("(perfil de %s)"), state.gameName.c_str());
    }
    changed |= ImGui::Checkbox(tr("Efecto 3D"), &settings_.render.pseudo3d);
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("(atajo en Opciones > Controles)"));
    RenderOptions& r = settings_.render;
    ImGui::BeginDisabled(!r.pseudo3d);
    int style = static_cast<int>(r.style);
    ImGui::TextUnformatted(tr("Estilo:"));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Vóxeles"), &style, static_cast<int>(Style3D::Voxels));
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("Capas"), &style, static_cast<int>(Style3D::Layers));
    r.style = static_cast<Style3D>(style);
    // Sliders save once released rather than on every frame of the drag.
    float depth = r.depth * 100.0f, thickness = r.thickness * 100.0f;
    if (ImGui::SliderFloat(tr("Profundidad"), &depth, 0.0f, 100.0f, "%.0f %%")) r.depth = depth / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    changed |= ImGui::Checkbox(tr("Inclinar la cámara"), &r.tiltCamera);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Sin marcar, la cámara mira de frente y la imagen se ve como en 2D;\n"
                          "la profundidad se nota con la iluminación y la cámara viva."));
    ImGui::BeginDisabled(!r.tiltCamera);
    ImGui::SliderFloat(tr("Inclinación"), &r.tilt, kMinTilt, kMaxTilt, "%.0f°");
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SliderFloat(tr("Giro"), &r.yaw, -kMaxYaw, kMaxYaw, "%.0f°");
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    ImGui::SliderFloat(tr("Zoom"), &r.zoom, kMinZoom, kMaxZoom, "%.2fx");
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::SliderFloat(tr("Grosor"), &thickness, 0.0f, 100.0f, "%.0f %%")) r.thickness = thickness / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::BeginDisabled(r.style != Style3D::Voxels);
    float extrusion = r.extrusion * 100.0f;
    if (ImGui::SliderFloat(tr("Extrusión"), &extrusion, 0.0f, 100.0f, "%.0f %%")) r.extrusion = extrusion / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    changed |= ImGui::Checkbox(tr("Iluminación"), &r.lighting);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Luz lateral sobre los bloques y sombras suaves de cada plano sobre los de detrás.\n"
                          "Hace que el relieve se vea también con la cámara de frente."));
    changed |= ImGui::Checkbox(tr("Cámara viva"), &r.liveCamera);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("La cámara se balancea unos grados siguiendo la acción y,\n"
                          "con la imagen quieta, flota suavemente: así las capas se mueven\n"
                          "entre sí aunque mires de frente. Desmárcala para una vista fija."));
    ImGui::BeginDisabled(!r.liveCamera);
    float sway = r.swayAmount * 100.0f;
    if (ImGui::SliderFloat(tr("Amplitud del balanceo"), &sway, 0.0f, 100.0f, "%.0f %%")) r.swayAmount = sway / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    changed |= ImGui::Checkbox(tr("Sombra de los sprites"), &r.shadows);
    ImGui::BeginDisabled(!r.shadows);
    float shadow = r.shadowStrength * 100.0f;
    if (ImGui::SliderFloat(tr("Intensidad de la sombra"), &shadow, 0.0f, 100.0f, "%.0f %%")) r.shadowStrength = shadow / 100.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    changed |= ImGui::Checkbox(tr("Plano B con prioridad delante"), &r.highBInFront);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Los tiles del plano B con prioridad alta se ponen delante, con los del plano A."));
    changed |= ImGui::Checkbox(tr("Plano B plano (como el cielo)"), &r.flatB);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Para juegos que pintan el cielo en el plano B: no lo levanta en 3D."));
    if (ImGui::Button(tr("Valores por defecto"))) {
        reset3D(r);
        changed = true;
    }
    ImGui::TextDisabled("%s", tr("Cámara: arrastra con el ratón o usa el stick derecho para girar,\n"
                        "la rueda para acercar y doble clic o el clic del stick para centrarla."));
    ImGui::EndDisabled();

    out.settingsChanged |= changed;
    ImGui::End();
}

// The options that change while playing, as on the Vídeo window, the Sonido menu and the
// Emulación menu, in lines that the pad can drive. They change the general settings, or
// the game's own ones where it has them, as those windows do.
void Ui::drawStateOptions(int tab, const UiState& state, UiActions& out) {
    std::vector<MenuOption> options;
    RenderOptions& r = settings_.render;
    if (tab == 1) {
        // The view: the views main() has, by name.
        auto view = std::find_if(state.views.begin(), state.views.end(),
                                 [&](const char* v) { return settings_.view == v; });
        const int views = static_cast<int>(state.views.size());
        options.push_back({tr("Vista"), settings_.view, views > 1,
                           [this, &state, view, views](int dir) {
                               const int i = view == state.views.end() ? 0 : static_cast<int>(view - state.views.begin());
                               settings_.view = state.views[static_cast<size_t>((i + (dir < 0 ? views - 1 : 1)) % views)];
                           }});
        static const char* const kScales[] = {N_("Escala entera"), N_("Ajustar"), N_("Estirar")};
        options.push_back(choice(N_("Escala"), static_cast<int>(r.scale), kScales, 3,
                                 [&r](int v) { r.scale = static_cast<ScaleMode>(v); }));
        options.push_back(toggle(N_("Suavizar píxeles"), r.smooth));
        options.push_back(toggle(N_("Píxeles cuadrados (sin estirar a 4:3)"), r.squarePixels));
        static const char* const kFilters[] = {N_("Ninguno"), N_("Scanlines"), N_("CRT"), "LCD"};
        options.push_back(choice(N_("Filtro 2D"), static_cast<int>(r.filter), kFilters, 4,
                                 [&r](int v) { r.filter = static_cast<Filter2D>(v); }, kSave,
                                 r.upscale == Upscale2D::None));
        options.push_back(amount(N_("Intensidad del filtro"), r.filterStrength, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f,
                                 kSave, r.filter != Filter2D::None && r.upscale == Upscale2D::None));
        static const char* const kUpscales[] = {N_("Ninguno"), "xBR", "Anime4K"};
        options.push_back(choice(N_("Reescalado (experimental)"), static_cast<int>(r.upscale), kUpscales, 3,
                                 [&r](int v) { r.upscale = static_cast<Upscale2D>(v); }));
        options.push_back(toggle(N_("Sin límite de sprites (sin parpadeo)"), settings_.unlimitedSprites));
        // The widescreen: the ready-made widths, then each side on its own.
        int preset = -1;
        for (int i = 0; i < kWidescreenCount; ++i)
            if (settings_.wideLeft == kWidescreens[i].columns && settings_.wideRight == kWidescreens[i].columns) preset = i;
        options.push_back({tr("Pantalla ancha"),
                           preset >= 0 ? std::string(kWidescreens[preset].name)
                                       : trf("%d / %d px", settings_.wideLeft, settings_.wideRight),
                           true,
                           [this, preset](int dir) {
                               const int next = preset < 0 ? (dir < 0 ? kWidescreenCount - 1 : 0)
                                                           : (preset + (dir < 0 ? kWidescreenCount - 1 : 1)) % kWidescreenCount;
                               settings_.wideLeft = settings_.wideRight = kWidescreens[next].columns;
                           },
                           kSave});
        options.push_back(number(N_("Izquierda##ancha"), settings_.wideLeft, 0, VideoFrame::kMaxWideSide, 4, "%.0f px"));
        options.push_back(number(N_("Derecha##ancha"), settings_.wideRight, 0, VideoFrame::kMaxWideSide, 4, "%.0f px"));
        options.push_back(toggle(N_("Pantalla completa (F11)"), settings_.fullscreen, kSave | kFullscreen));
        options.push_back(toggle(N_("Mostrar la barra de menús"), settings_.showMenu));
        int scale = 0;
        for (int i = 0; i < kUiScaleCount; ++i)
            if (settings_.uiScale == kUiScales[i]) scale = i;
        options.push_back({tr("Tamaño de la interfaz"), uiScaleName(scale), true,
                           [this, scale](int dir) {
                               settings_.uiScale = kUiScales[(scale + (dir < 0 ? kUiScaleCount - 1 : 1)) % kUiScaleCount];
                           },
                           kSave});
        const int text = textScaleIndex(settings_.textScale);
        options.push_back({tr("Tamaño del texto"), textScaleName(text), true,
                           [this, text](int dir) {
                               settings_.textScale = kTextScales[(text + (dir < 0 ? kTextScaleCount - 1 : 1)) % kTextScaleCount];
                           },
                           kSave});
    } else if (tab == 2) {
        options.push_back(toggle(N_("Efecto 3D"), r.pseudo3d));
        const bool on = r.pseudo3d;
        static const char* const kStyles[] = {N_("Vóxeles"), N_("Capas")};
        options.push_back(choice(N_("Estilo"), static_cast<int>(r.style), kStyles, 2,
                                 [&r](int v) { r.style = static_cast<Style3D>(v); }, kSave, on));
        options.push_back(amount(N_("Profundidad"), r.depth, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f, kSave, on));
        options.push_back(toggle(N_("Inclinar la cámara"), r.tiltCamera, kSave, on));
        options.push_back(amount(N_("Inclinación"), r.tilt, kMinTilt, kMaxTilt, 5.0f, "%.0f°", 1.0f, kSave, on && r.tiltCamera));
        options.push_back(amount(N_("Giro"), r.yaw, -kMaxYaw, kMaxYaw, 5.0f, "%.0f°", 1.0f, kSave, on && r.tiltCamera));
        options.push_back(amount(N_("Zoom"), r.zoom, kMinZoom, kMaxZoom, 0.1f, "%.2fx", 1.0f, kSave, on));
        options.push_back(amount(N_("Grosor"), r.thickness, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f, kSave, on));
        options.push_back(amount(N_("Extrusión"), r.extrusion, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f, kSave,
                                 on && r.style == Style3D::Voxels));
        options.push_back(toggle(N_("Iluminación"), r.lighting, kSave, on));
        options.push_back(toggle(N_("Cámara viva"), r.liveCamera, kSave, on));
        options.push_back(amount(N_("Amplitud del balanceo"), r.swayAmount, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f, kSave,
                                 on && r.liveCamera));
        options.push_back(toggle(N_("Sombra de los sprites"), r.shadows, kSave, on));
        options.push_back(amount(N_("Intensidad de la sombra"), r.shadowStrength, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f,
                                 kSave, on && r.shadows));
        options.push_back(toggle(N_("Plano B con prioridad delante"), r.highBInFront, kSave, on));
        options.push_back(toggle(N_("Plano B plano (como el cielo)"), r.flatB, kSave, on));
        options.push_back({tr("Valores por defecto"), tr("A: aplicar"), on, [&r](int dir) {
                               if (dir == 0) reset3D(r);
                           }, kSave, false});
    } else if (tab == 3) {
        options.push_back(number(N_("Volumen"), settings_.volume, 0, 100, 5, "%.0f%%"));
        options.push_back(toggle(N_("Silenciar"), settings_.mute));
        static const char* const kMusic[] = {N_("Original"), N_("Sintetizador: la música con un SoundFont")};
        options.push_back(choice(N_("Música"), settings_.synth ? 1 : 0, kMusic, 2,
                                 [this](int v) { settings_.synth = v == 1; }, kSave | kSound));
        const bool synth = settings_.synth && !state.disc;
        options.push_back(toggle(N_("Efectos de sonido originales"), settings_.effectsOriginal, kSave | kSound, synth));
        options.push_back(number(N_("Sonido original"), settings_.chipMix, 0, 100, 5, "%.0f%%", kSave | kSound, synth));
        options.push_back(number(N_("Reverb"), settings_.reverb, 0, 100, 5, "%.0f%%", kSave | kSound, synth));
        options.push_back(number(N_("Chorus"), settings_.chorus, 0, 100, 5, "%.0f%%", kSave | kSound, synth));
        for (int b = 0; b < RolandSound::kEqBands; ++b)
            options.push_back(number(kEqBandNames[b], settings_.equalizer[static_cast<size_t>(b)], -RolandSound::kEqRange,
                                     RolandSound::kEqRange, 1, "%+.0f dB", kSave | kEqualizer, synth));
    } else if (tab == 4) {
        const bool solo = !state.netSession;
        const bool canChange = !state.netPlaying && !state.hardcore;
        int overclock = 0;
        for (int k = 0; k < static_cast<int>(std::size(kOverclocks)); ++k)
            if (settings_.overclock >= kOverclocks[k]) overclock = k;
        options.push_back(choice(N_("Overclock"), overclock, kOverclockNames, static_cast<int>(std::size(kOverclocks)),
                                 [this](int v) { settings_.overclock = kOverclocks[v]; }, kSave, canChange));
        options.push_back({tr("Run-ahead"),
                           settings_.runAhead == 0   ? std::string(tr("desactivado"))
                           : settings_.runAhead == 1 ? std::string(tr("1 fotograma"))
                                                     : trf("%d fotogramas", settings_.runAhead),
                           true,
                           [this](int dir) {
                               settings_.runAhead = std::clamp(settings_.runAhead + (dir ? dir : 1), 0, Settings::kMaxRunAhead);
                           },
                           kSave});
        options.push_back({tr("Cámara lenta"), onOff(state.slowMotion), solo && !state.hardcore && state.romLoaded,
                           [&out](int) { out.toggleSlowMotion = true; }, 0});
        options.push_back(number(N_("Cámara lenta##velocidad"), settings_.slowMotion, 10, 90, 10, "%.0f%%"));
        options.push_back(number(N_("Avance rápido"), settings_.fastForward, 2, 10, 1, "%.0fx"));
        options.push_back({tr("Segundos de rebobinado"),
                           settings_.rewindSeconds ? trf("%d s", settings_.rewindSeconds) : std::string(tr("desactivado")),
                           true,
                           [this](int dir) {
                               settings_.rewindSeconds =
                                   std::clamp(settings_.rewindSeconds + (dir ? dir : 1) * 5, 0, Settings::kMaxRewindSeconds);
                           },
                           kSave | kRewind});
        options.push_back(toggle(N_("Contador de FPS (F)"), settings_.fpsCounter));
        options.push_back({tr("Mapa del nivel (N)"), onOff(levelMaps_.overlayShown()), state.romLoaded,
                           [this](int) { toggleLevelMap(); }, 0});
        options.push_back(choice(N_("Posición del contador"), settings_.fpsCorner, kFpsCornerNames, Settings::kFpsCorners,
                                 [this](int v) { settings_.fpsCorner = v; }, kSave, settings_.fpsCounter));
        if (state.hardcore) ImGui::TextDisabled("%s", tr("Modo hardcore: sin trucos, cámara lenta ni rebobinado"));
    } else {
        // What the Juego menu does, with A only: each closes the menu, and the press that
        // closed it does not reach the game (main() ignores the buttons still held).
        const bool solo = state.romLoaded && !state.netPlaying;  // as on the Juego menu
        options.push_back({tr("Pausa"), state.paused ? tr("A: continuar") : tr("A: pausar"), solo,
                           [this, &out](int dir) {
                               if (dir != 0) return;
                               out.togglePause = true;
                               stateMenu_.open = false;
                           }, 0, false});
        options.push_back({tr("Reiniciar"), tr("A: reiniciar"), solo, [this, &out](int dir) {
                               if (dir != 0) return;
                               out.reset = true;
                               stateMenu_.open = false;
                           }, 0, false});
        options.push_back({tr("Parar emulación"), tr("A: salir del juego"), state.romLoaded, [this, &out](int dir) {
                               if (dir != 0) return;
                               out.stop = true;
                               stateMenu_.open = false;
                           }, 0, false});
        // And what the menu bar's windows are for, so that a pad alone (a Steam Deck, a ROG
        // Ally...) reaches everything: each opens its window with the pad on it.
        auto open = [this](const char* label, const char* value, bool enabled, std::function<void()> act) {
            return MenuOption{tr(label), tr(value), enabled, [this, act = std::move(act)](int dir) {
                                  if (dir != 0) return;
                                  act();
                                  stateMenu_.open = false;
                              }, 0, false};
        };
        options.push_back(open(N_("Biblioteca de juegos"), N_("A: abrir"), true, [this] {
            if (!showLibrary_) toggleLibrary();
        }));
        options.push_back(open(N_("Abrir ROM"), N_("A: buscar el archivo"), true, [this] { openRequested_ = true; }));
        options.push_back(open(N_("Controles"), N_("A: abrir"), true, [this] { showControls_ = true; }));
        options.push_back(open(N_("Trucos"), N_("A: abrir"), solo && !state.hardcore, [this, &state, &out] {
            out.cheatsFor = state.romPath;
            showCheats_ = true;
        }));
        options.push_back(open(N_("Opciones de este juego"), N_("A: abrir"), solo, [this, &state, &out] {
            out.optionsFor = state.romPath;
            showGameOptions_ = true;
        }));
        options.push_back(open(N_("Ajustes (todas las opciones)"), N_("A: abrir"), true, [this] {
            stateMenu_.open = false;
            showSettings_ = true;
        }));
        options.push_back({tr("Modo consola"), consoleModeName(settings_.consoleMode), true,
                           [this](int dir) { settings_.consoleMode = (settings_.consoleMode + (dir < 0 ? 2 : 1)) % 3; },
                           kSave});
        options.push_back(open(N_("Salir de plumemu"), N_("A: salir"), true, [&out] { out.quit = true; }));
        if (state.romLoaded && state.netPlaying)
            ImGui::TextDisabled("%s", tr("En una partida en red no se puede pausar ni reiniciar."));
    }

    const int count = static_cast<int>(options.size());
    stateMenu_.options = count;
    stateMenu_.option = std::clamp(stateMenu_.option, 0, std::max(0, count - 1));
    theme::hint(tr("Arriba / abajo: elegir   Izquierda / derecha: cambiar   A / Intro: activar"));
    ImGui::Separator();

    // The pad's and the keyboard's changes, and the mouse's below, all to one option.
    auto apply = [&](int index, int dir) {
        MenuOption& o = options[static_cast<size_t>(index)];
        if (!o.enabled || !o.change) return;
        o.change(dir);
        if (o.effects & kSave) out.settingsChanged = true;
        if (o.effects & kSound) out.soundChanged = true;
        if (o.effects & kEqualizer) out.equalizerChanged = true;
        if (o.effects & kRewind) out.rewindChanged = true;
        if (o.effects & kFullscreen) out.fullscreenChanged = true;
    };
    // One change a frame, so that each option shows its new value before the next.
    if (!stateMenu_.changes.empty() && count > 0) {
        apply(stateMenu_.option, stateMenu_.changes.front());
        stateMenu_.changes.erase(stateMenu_.changes.begin());
    }

    theme::beginChild("opciones");
    for (int i = 0; i < count; ++i) {
        MenuOption& o = options[static_cast<size_t>(i)];
        const bool selected = i == stateMenu_.option;
        theme::RowKind kind = theme::RowKind::Choice;
        if (!o.arrows) kind = theme::RowKind::Action;
        else if (o.kind == MenuOption::Kind::Toggle) kind = theme::RowKind::Toggle;
        else if (o.kind == MenuOption::Kind::Amount) kind = theme::RowKind::Amount;
        const ImVec2 rowPos = ImGui::GetCursorScreenPos();
        const theme::RowResult r = theme::optionRow(("o" + std::to_string(i)).c_str(), o.label.c_str(), o.value.c_str(), kind,
                                                    o.fraction, o.on, selected, o.enabled);
        if (selected && stateMenu_.scroll) {
            // Bring the chosen row into view: the scroll that puts its middle in the middle.
            const float rowH = ImGui::GetCursorScreenPos().y - rowPos.y;
            const float top = rowPos.y - ImGui::GetWindowPos().y + ImGui::GetScrollY();
            ImGui::SetScrollY(std::max(0.0f, top + rowH * 0.5f - ImGui::GetWindowHeight() * 0.5f));
            stateMenu_.scroll = false;
        }
        if (r.clicked || r.toggled || r.step || r.fraction >= 0) stateMenu_.option = i;
        if (!o.enabled) continue;
        if (r.toggled) apply(i, 0);
        else if (r.step) apply(i, r.step);
        else if (r.fraction >= 0 && o.setFraction) {
            o.setFraction(r.fraction);
            if (o.effects & kSave) out.settingsChanged = true;
        } else if (r.clicked && kind == theme::RowKind::Action) apply(i, 0);
        else if (r.clicked && kind == theme::RowKind::Choice && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) apply(i, 0);
    }
    ImGui::EndChild();
}

void Ui::drawAbout() {
    if (!theme::beginWindow(tr("Acerca de plumemu"), &showAbout_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    if (logoTexture_) {  // the emu with its plum and the marquee
        const float w = ImGui::GetFontSize() * 29.0f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f));
        ImGui::Image(static_cast<ImTextureID>(logoTexture_), ImVec2(w, w * logoHeight_ / logoWidth_));
    }
    ImGui::TextUnformatted(tr("plumemu, emulador de Sega (Mega Drive, 32X, Mega CD, Master System y Game Gear), de\n"
                              "Nintendo (Game Boy, Game Boy Color, NES y Super Nintendo) y de la PC Engine con efecto pseudo-3D."));
    ImGui::TextDisabled("%s", trf("Versión %s", appInfo().version).c_str());
    ImGui::Spacing();
    ImGui::TextUnformatted(tr("Arrastra una ROM a la ventana o usa Archivo > Abrir ROM."));
    ImGui::SeparatorText(tr("Atajos"));
    ImGui::BulletText("%s", tr("Ctrl+O  abrir ROM;  F10  biblioteca de juegos"));
    ImGui::BulletText("%s", tr("F1  reiniciar;  F12  parar la emulación y volver al inicio"));
    ImGui::BulletText("%s", tr("F2  cambiar de vista"));
    ImGui::BulletText("%s", tr("Ctrl+R  grabar vídeo;  Ctrl+G  grabar GIF (otra vez para parar)"));
    ImGui::BulletText("%s", tr("P  pausa"));
    ImGui::BulletText("%s", tr("M  silenciar el sonido"));
    ImGui::BulletText("%s", tr("F11  pantalla completa"));
    ImGui::BulletText("%s", tr("Esc  mostrar u ocultar la barra de menús"));
    ImGui::BulletText("%s", tr("F3  efecto 3D (se puede cambiar en Opciones > Controles)"));
    ImGui::BulletText("%s", tr("F5 / F8  guardar / cargar estado; F6 / F7  cambiar de ranura"));
    ImGui::BulletText("%s", tr("F4 o clic del stick izquierdo  menú de estados, manejable con el mando"));
    ImGui::BulletText("%s", tr("Retroceso o gatillo izquierdo (mantener)  rebobinar"));
    ImGui::BulletText("%s", tr("Tab o gatillo derecho (mantener)  avance rápido;  F9  cámara lenta"));
    ImGui::BulletText("%s", tr("F  contador de FPS con su gráfica"));
    ImGui::SeparatorText(tr("Mando (teclado)"));
    ImGui::BulletText("%s", tr("Flechas  cruceta;  A S D  botones A B C;  Q W E  botones X Y Z"));
    ImGui::BulletText("%s", tr("Intro  Start;  Mayús derecha  Mode"));
    ImGui::End();
}

// The games whose levels plumemu reads whole, a table for each system that has some.
void Ui::drawMapGames() {
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 40, ImGui::GetFontSize() * 30), ImGuiCond_FirstUseEver);
    if (!theme::beginScreen(tr("Juegos con mapas de niveles"), &showMapGames_)) {
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("%s", tr("En estos juegos plumemu lee el nivel entero del propio juego, no solo lo que ha pasado por "
                                "la pantalla. En la biblioteca llevan el icono del mapa. Mientras juegas, pulsa N (o Juego > "
                                "Mapa del nivel) y el mapa se abre en otra ventana, siguiendo a la cámara."));
    size_t count = 0;
    const LevelMapGame* games = levelMapGames(count);
    for (int system = 0; system < kSystemCount; ++system) {
        bool any = false;
        for (size_t i = 0; i < count; ++i) any = any || static_cast<int>(games[i].system) == system;
        if (!any) continue;
        ImGui::SeparatorText(systemName(static_cast<ConsoleSystem>(system)));
        ImGui::PushID(system);
        if (ImGui::BeginTable("games", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn(tr("Juego"));
            ImGui::TableSetupColumn(tr("Qué mapas salen"));
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < count; ++i) {
                if (static_cast<int>(games[i].system) != system) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(games[i].title);
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", tr(games[i].what));
                if (games[i].americanOnly) ImGui::TextDisabled("%s", tr("Solo el cartucho americano"));
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    }
    ImGui::End();
}

void Ui::drawOverlays(const UiState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    const float top = vp->Pos.y + static_cast<float>(menuHeight_);

    const char* badge = nullptr;
    if (state.romLoaded) {
        if (state.paused) badge = tr("PAUSA");
        else if (!state.speed.empty()) badge = state.speed.c_str();
    }
    if (state.romLoaded && state.recording) {
        // At the top in the middle: the achievements' corner is on the left, the speed's on the right.
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, top + 10), ImGuiCond_Always, ImVec2(0.5f, 0));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##grabando", nullptr, flags);
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "%s", state.recording == 1 ? "GIF" : "REC");
        ImGui::SameLine();
        ImGui::Text("%d:%02d", state.recordingSeconds / 60, state.recordingSeconds % 60);
        ImGui::End();
    }
    if (badge) {
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 10, top + 10), ImGuiCond_Always, ImVec2(1, 0));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##pausa", nullptr, flags);
        ImGui::TextUnformatted(badge);
        ImGui::End();
    }
    if (state.romLoaded && state.botLoaded) {
        // The game has a bot: dim while it only waits, green while it plays player 2.
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 10, top + (badge ? 46 : 10)), ImGuiCond_Always, ImVec2(1, 0));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##bot", nullptr, flags);
        const ImVec4 color = state.botPlaying ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f) : ImVec4(0.6f, 0.6f, 0.6f, 1.0f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        // A little robot: a head with two eyes and an antenna.
        ImDrawList* d = ImGui::GetWindowDrawList();
        const ImU32 c = ImGui::ColorConvertFloat4ToU32(color);
        d->AddRect(ImVec2(p.x, p.y + h * 0.25f), ImVec2(p.x + h, p.y + h), c, 2.0f, 0, 1.5f);
        d->AddCircleFilled(ImVec2(p.x + h * 0.3f, p.y + h * 0.58f), h * 0.09f, c);
        d->AddCircleFilled(ImVec2(p.x + h * 0.7f, p.y + h * 0.58f), h * 0.09f, c);
        d->AddLine(ImVec2(p.x + h * 0.5f, p.y + h * 0.25f), ImVec2(p.x + h * 0.5f, p.y), c, 1.5f);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
        ImGui::TextColored(color, "%s", state.botPlaying ? "BOT P2" : "BOT");
        ImGui::End();
    }
    if (state.romLoaded && settings_.fpsCounter && state.fps) drawFpsCounter(*state.fps, badge != nullptr);
    if (achievements_) achievements_->drawOverlay(top, showLibrary_ || stateMenu_.open || browser_.isOpen());
    drawMusicBatch();
    if (!toast_.empty() && SDL_TICKS_PASSED(SDL_GetTicks(), toastUntil_)) toast_.clear();
    if (!toast_.empty()) {
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 10, vp->Pos.y + vp->Size.y - 10), ImGuiCond_Always, ImVec2(0, 1));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##aviso", nullptr, flags);
        ImGui::TextUnformatted(toast_.c_str());
        ImGui::End();
    }
}

// The start screen, until a game is running: a pixel-art night sky behind everything, the
// emu with its marquee and the main doors (Continuar, Biblioteca, Abrir ROM, Salir) as big
// buttons the pad, the keyboard and the mouse all move through.
void Ui::drawHome(const UiState& state, UiActions& out) {
    if (state.romLoaded) {
        homeFocused_ = false;
        return;
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float top = vp->Pos.y + static_cast<float>(menuHeight_);
    theme::drawBackdrop(ImGui::GetBackgroundDrawList(), ImVec2(vp->Pos.x, top), ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                        ImGui::GetTime());
    // The user's picture, when they chose one for the library, over the sky.
    drawLibraryBackground(ImVec2(vp->Pos.x, top), ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), true);
    if (showLibrary_ || showSettings_) {  // the library and the settings cover the rest
        homeFocused_ = false;  // it takes the focus again when it is back
        return;
    }
    // Any other screen on top (the instrument editor, the cheats, the maps...): the start screen
    // stays behind it, without taking the focus or the clicks away from it.
    if (showControls_ || showVideo_ || showAbout_ || showMapGames_ || showCheats_ || showGameOptions_ || showScraping_ || showBios_ ||
        showNetplay_ || (editor_ && editor_->isOpen()) || nintendoEditor_.isOpen() || score_.isOpen() ||
        (achievements_ && achievements_->windowOpen())) {
        homeFocused_ = false;  // it takes the focus again when it is back
        return;
    }
    // The library's games, for the consoles' carousel (looked for once, from the start screen).
    if (!settings_.libraryFolders.empty() && !homeScanned_) {
        homeScanned_ = true;
        if (!library_.scanned() || library_.folders() != settings_.libraryFolders) rescanLibrary();
    }
    homeShown_ = true;
    repeatHeldDirection();  // a direction held on the start screen goes on, faster and faster
    const LibraryCounts counts = libraryCounts();
    // The carousel's cards: the history and the favourites first, then each console with games.
    std::vector<int> consoles;
    if (counts.all > 0) {
        consoles.push_back(Settings::kTabHistory);
        consoles.push_back(Settings::kTabFavorites);
    }
    for (int i = 0; i < kSystemCount; ++i)
        if (counts.system[i] > 0) consoles.push_back(i);
    loadConsoleIcons();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const float W = vp->Size.x, H = vp->Size.y - static_cast<float>(menuHeight_);
    const bool narrow = W < theme::px(760.0f);
    const float pad = theme::px(22.0f), spacing = theme::px(10.0f);
    ImFont* title = theme::fonts().title;
    const ImU32 gold = theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)), cream = theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255));
    // The header: the emu and the name on the left, the screen's name, the counts and the clock on the right.
    const float headH = theme::px(64.0f);
    const float logoH = logoTexture_ ? headH : 0.0f;
    const float logoW = logoTexture_ ? std::min(logoH * logoWidth_ / logoHeight_, W * (narrow ? 0.55f : 0.4f)) : 0.0f;
    if (logoTexture_) {
        const float h = logoW * logoHeight_ / logoWidth_;
        const ImVec2 a(vp->Pos.x + pad, top + pad * 0.5f);
        const float bob = (static_cast<int>(ImGui::GetTime() * 2.0) % 2) ? theme::px(3.0f) : 0.0f;  // two steps, like a sprite
        draw->AddImage(static_cast<ImTextureID>(logoTexture_), ImVec2(a.x, a.y - bob), ImVec2(a.x + logoW, a.y + h - bob));
    }
    {
        const std::string inicio = tr("INICIO");
        const float tw = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0.0f, inicio.c_str()).x;
        const float right = vp->Pos.x + W - pad;
        draw->AddText(title, title->FontSize, ImVec2(right - tw, top + pad * 0.5f), gold, inicio.c_str());
        int games = 0;
        for (int i = 0; i < kSystemCount; ++i) games += counts.system[i];
        char clock[16] = "";
        const std::time_t now = std::time(nullptr);
        if (const std::tm* lt = std::localtime(&now)) std::strftime(clock, sizeof clock, "%H:%M", lt);
        const std::string info = narrow ? std::string(clock) : trf("%d consolas · %d juegos", static_cast<int>(consoles.size()) - (counts.all > 0 ? 2 : 0), games) + "   " + clock;
        const float iw = ImGui::CalcTextSize(info.c_str()).x;
        draw->AddText(ImVec2(right - iw, top + pad * 0.5f + title->FontSize + theme::px(8.0f)), theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), info.c_str());
    }
    const bool recent = !settings_.recent.empty();
    // The mock's tile: five to a row, 1.3 times as tall as wide, as far as the height allows.
    const float winW0 = std::min(W * 0.96f, theme::px(1240.0f));
    float cardW = std::floor(winW0 / (narrow ? 2.4f : 5.2f));
    cardW = std::min(cardW, std::floor(H * 0.42f / 1.3f));
    const float cardH = std::floor(cardW * 1.3f);
    const float carouselH = consoles.empty() ? 0.0f : cardH + theme::px(30.0f);
    const float buttonH = std::floor(title->FontSize * 2.4f + ImGui::GetStyle().FramePadding.y);
    const int perRow = narrow ? 2 : 5;
    const int count = (recent ? 1 : 0) + 4;
    const int rows = narrow ? (recent ? 1 : 0) + 2 : 1;
    const float asking = consoles.empty() ? 0.0f : title->FontSize + theme::px(16.0f);
    const float footH = ImGui::GetTextLineHeight() + theme::px(18.0f);
    const float stack = asking + carouselH + rows * buttonH + (rows - 1) * spacing + (consoles.empty() ? 0.0f : spacing * 2.0f);
    (void)perRow;
    (void)count;
    const float bodyTop = pad * 0.5f + headH + theme::px(10.0f);
    const float bodyY = std::max(bodyTop, bodyTop + (H - bodyTop - footH - stack) * 0.45f);
    const float winW = std::min(W * 0.96f, theme::px(1240.0f));
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, top));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing, spacing));
    // The start screen moves its own focus (handleHome): ImGui's navigation stays out of it,
    // so the right stick scrolls nothing and the pad's presses go nowhere else.
    if (ImGui::Begin("##inicio", nullptr, flags | ImGuiWindowFlags_NoNav)) {
        const float left = (W - winW) * 0.5f;
        float y = bodyY;
        // The doors, side by side: keep playing, the library, a ROM, the settings, quit.
        struct Door {
            std::string label;
            float weight;
            int what;
        };
        std::vector<Door> doors;
        if (recent) doors.push_back({trf("Continuar: %s", fileName(settings_.recent.front()).c_str()), narrow ? 2.0f : 2.2f, 0});
        doors.push_back({tr("Biblioteca"), 1.0f, 1});
        doors.push_back({tr("Abrir ROM..."), 1.0f, 2});
        doors.push_back({tr("Ajustes"), 1.0f, 3});
        doors.push_back({tr("Salir"), 1.0f, 4});
        homeCards_ = static_cast<int>(consoles.size());
        homeDoors_ = static_cast<int>(doors.size());
        if (homeCards_ == 0) homeRow_ = 0;  // the doors have the focus meanwhile (row 1 in effect); the cards take it when they come
        // The focus starts on the first card that has games (not the empty history).
        if (homeCard_ < 0 || homeCard_ >= homeCards_) {
            homeCard_ = -1;
            for (size_t k = 0; k < consoles.size(); ++k) {
                const int t = consoles[k];
                if (t != Settings::kTabHistory && t != Settings::kTabFavorites && counts.system[t] > 0) {
                    homeCard_ = static_cast<int>(k);
                    break;
                }
            }
            homeScroll_ = static_cast<float>(std::max(homeCard_, 0));
        }
        homeDoor_ = std::clamp(homeDoor_, 0, homeDoors_ - 1);
        const int row = homeCards_ > 0 && homeCard_ >= 0 ? homeRow_ : 1;
        const bool activate = homeActivate_;
        homeActivate_ = false;
        auto openCard = [&](int sys) {
            setLibraryTab(sys);
            toggleLibrary();
        };
        auto openDoor = [&](int what) {
            switch (what) {
            case 0: out.load = settings_.recent.front(); break;
            case 1:
                setLibraryTab(Settings::kTabAll);
                toggleLibrary();
                break;
            case 2: openRequested_ = true; break;
            case 3: showSettings_ = true; break;
            default: out.quit = true; break;
            }
        };
        if (activate) {
            if (row == 0) openCard(consoles[static_cast<size_t>(homeCard_)]);
            else openDoor(doors[static_cast<size_t>(homeDoor_)].what);
        }
        if (!consoles.empty()) {
            // "What shall we play today?", then the carousel: a card per console that has games,
            // the chosen one in the middle; it slides there instead of scrolling.
            const std::string ask = tr("¿A QUÉ JUGAMOS HOY?");
            const float aw = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0.0f, ask.c_str()).x;
            ImGui::GetWindowDrawList()->AddText(title, title->FontSize, ImVec2(vp->Pos.x + (W - std::min(aw, W)) * 0.5f, top + y), cream,
                                                ask.c_str(), nullptr, W - pad * 2.0f);
            y += asking;
            homeScroll_ += (static_cast<float>(homeCard_) - homeScroll_) * std::min(1.0f, ImGui::GetIO().DeltaTime * 14.0f);
            if (std::fabs(homeScroll_ - homeCard_) < 0.002f) homeScroll_ = static_cast<float>(homeCard_);
            const float stride = cardW + spacing * 2.0f;
            const float centreX = vp->Pos.x + W * 0.5f;
            const float cardTop = top + y + theme::px(14.0f);
            // The chosen card goes to the middle, but the row never leaves empty room at its ends;
            // if it all fits, it simply stands centred.
            const float margin = (W - winW) * 0.5f + pad;
            const float offMin = W * 0.5f - cardW * 0.5f - margin;
            const float offMax = W * 0.5f + (homeCards_ - 1) * stride + cardW * 0.5f - (W - margin);
            const float offset = offMax <= offMin ? (homeCards_ - 1) * stride * 0.5f : std::clamp(homeScroll_ * stride, offMin, offMax);
            ImDrawList* d = ImGui::GetWindowDrawList();
            d->PushClipRect(ImVec2(vp->Pos.x, top + y), ImVec2(vp->Pos.x + W, top + y + carouselH), true);
            for (size_t k = 0; k < consoles.size(); ++k) {
                const float x = centreX + static_cast<float>(k) * stride - offset - cardW * 0.5f;
                if (x + cardW < vp->Pos.x || x > vp->Pos.x + W) continue;
                const int sys = consoles[k];
                ImGui::PushID(sys);
                const ImVec2 at(x, cardTop);
                ImGui::SetCursorScreenPos(at);
                if (ImGui::InvisibleButton("##tarjeta", ImVec2(cardW, cardH))) {
                    homeRow_ = 0;
                    homeCard_ = static_cast<int>(k);
                    openCard(sys);
                }
                const bool chosen = row == 0 && static_cast<int>(k) == homeCard_;
                const bool lit = chosen || ImGui::IsItemHovered();
                const ImVec2 b(at.x + cardW, at.y + cardH);
                const float lift = chosen ? -theme::px(10.0f) : 0.0f;
                const bool history = sys == Settings::kTabHistory, favorites = sys == Settings::kTabFavorites;
                const char* name = history ? tr("Histórico") : favorites ? tr("Favoritos") : systemName(static_cast<ConsoleSystem>(sys));
                const int total = history ? counts.played : favorites ? counts.favorites : counts.system[sys];
                const float stripH = title->FontSize + ImGui::GetTextLineHeight() + theme::px(18.0f);
                // The console's photo when ScreenScraper has one, else its little icon.
                const ConsoleIcon* photo = (history || favorites) ? nullptr : &consolePhotos_[sys];
                const ConsoleIcon* icon = (history || favorites) ? nullptr : &consoleIcons_[sys];
                const ConsoleIcon* picture = photo && photo->texture ? photo : icon && icon->texture ? icon : nullptr;
                // The plate: the console's colours, darker for the cards not chosen.
                const ImU32 top0 = theme::tint(IM_COL32(0x2A, 0x3A, 0x8A, 255)), bottom0 = theme::tint(IM_COL32(0x0B, 0x10, 0x30, 255));
                d->AddRectFilled(ImVec2(at.x + 6, at.y + lift + 6), ImVec2(b.x + 6, b.y + lift + 6), IM_COL32(0, 0, 0, 140));
                d->AddRectFilledMultiColor(ImVec2(at.x, at.y + lift), ImVec2(b.x, b.y + lift), top0, top0, bottom0, bottom0);
                if (!picture && !history && !favorites) theme::drawPixelCover(d, ImVec2(at.x, at.y + lift), ImVec2(b.x, b.y + lift - stripH), name);
                {
                    const float room = cardH - stripH - theme::px(16.0f);
                    const ImVec2 mid(at.x + cardW * 0.5f, at.y + lift + theme::px(8.0f) + room * 0.5f);
                    const float u = std::min(room, cardW * 0.6f) * 0.5f;
                    if (history) {
                        d->AddCircle(mid, u * 0.95f, cream, 24, 4.0f);
                        d->AddLine(mid, ImVec2(mid.x, mid.y - u * 0.6f), cream, 4.0f);
                        d->AddLine(mid, ImVec2(mid.x + u * 0.45f, mid.y), cream, 4.0f);
                    } else if (favorites) {
                        drawStar(d, ImVec2(mid.x - u * 0.9f, mid.y - u * 0.9f), u * 1.8f, kFavoriteColour);
                    } else if (picture) {
                        // As big as the plate allows, keeping its shape; a small icon only grows by whole steps, so its pixels stay square.
                        const float maxW = cardW - theme::px(20.0f);
                        float scale = std::min(maxW / picture->width, room / picture->height);
                        if (picture == icon && scale > 1.0f) scale = std::floor(scale);
                        const float iw = picture->width * scale, ih = picture->height * scale;
                        d->AddImage(static_cast<ImTextureID>(picture->texture), ImVec2(std::floor(mid.x - iw * 0.5f), std::floor(mid.y - ih * 0.5f)),
                                    ImVec2(std::floor(mid.x - iw * 0.5f) + iw, std::floor(mid.y - ih * 0.5f) + ih));
                    }
                }
                d->AddRectFilled(ImVec2(at.x, b.y + lift - stripH), ImVec2(b.x, b.y + lift), IM_COL32(0, 0, 0, 200));
                const ImVec4 clip(at.x, b.y + lift - stripH, b.x, b.y + lift);
                d->AddText(title, title->FontSize, ImVec2(at.x + theme::px(8.0f), b.y + lift - stripH + theme::px(6.0f)), lit ? gold : cream, name,
                           nullptr, 0.0f, &clip);
                const std::string num = trf("%d juegos", total);
                d->AddText(ImVec2(at.x + theme::px(8.0f), b.y + lift - ImGui::GetTextLineHeight() - theme::px(5.0f)),
                           theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), num.c_str());
                if (chosen) d->AddRect(ImVec2(at.x - 4, at.y + lift - 4), ImVec2(b.x + 4, b.y + lift + 4), gold, 0.0f, 0, 4.0f);
                else if (lit) d->AddRect(ImVec2(at.x - 2, at.y + lift - 2), ImVec2(b.x + 2, b.y + lift + 2), IM_COL32(255, 255, 255, 170), 0.0f, 0, 2.0f);
                ImGui::PopID();
            }
            d->PopClipRect();
            y += carouselH + spacing * 2.0f;
        }
        size_t at = 0;
        while (at < doors.size()) {
            // A row takes as many doors as fit; on a narrow screen, two at a time (the first one alone if it is wide).
            size_t end = doors.size();
            if (narrow) end = std::min(doors.size(), at + ((recent && at == 0) ? 1u : 2u));
            float weights = 0.0f;
            for (size_t i = at; i < end; ++i) weights += doors[i].weight;
            const float room = winW - spacing * static_cast<float>(end - at - 1);
            ImGui::SetCursorPos(ImVec2(left, y));
            for (size_t i = at; i < end; ++i) {
                if (i > at) ImGui::SameLine();
                const float w = std::floor(room * doors[i].weight / weights);
                ImGui::PushID(static_cast<int>(i));
                const bool pressed = theme::primaryButton(doors[i].label.c_str(), w);
                if (row == 1 && static_cast<int>(i) == homeDoor_) {
                    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRect(ImVec2(r0.x - 4, r0.y - 4), ImVec2(r1.x + 4, r1.y + 4), gold, 0.0f, 0, 4.0f);
                }
                ImGui::PopID();
                if (pressed) {
                    homeRow_ = 1;
                    homeDoor_ = static_cast<int>(i);
                    openDoor(doors[i].what);
                }
            }
            y += buttonH + spacing;
            at = end;
        }
        // The help bar, at the bottom.
        ImGui::SetCursorPos(ImVec2(pad, H - footH + theme::px(6.0f)));
        theme::hint(tr("Izquierda / derecha: elegir   A / Intro: entrar   L3 / Esc: menú"));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void Ui::startMusicBatch() {
    if (!library_.scanned() || library_.folders() != settings_.libraryFolders) rescanLibrary();
    library_.finishScan();  // the whole library
    std::vector<MusicBatch::Game> games;
    for (const Library::Game& g : library_.games()) {
        if (g.system == ConsoleSystem::GameBoyAdvance || g.system == ConsoleSystem::PcEngine ||
            familyOf(g.system) == Family::WonderSwan || g.system == ConsoleSystem::Lynx) {
            games.push_back({g.path, g.stem, g.title, true});
        } else if (familyOf(g.system) == Family::Nintendo) {
            if (plumnin::SongRipper::supported(toNintendo(g.system))) games.push_back({g.path, g.stem, g.title, true});
        } else if (familyOf(g.system) == Family::Sega && g.system != ConsoleSystem::MegaCD) {
            games.push_back({g.path, g.stem, g.title});
        } else if (familyOf(g.system) == Family::NeoGeo && !isNeoGeoPocket(g.system)) {
            games.push_back({g.path, g.stem, g.title, true});
        }
    }
    // Nintendo's games, by their instrument editor's Sacar canciones, on a thread of its
    // own so that the round sees how far it has got and can stop it.
    musicBatch_.setOtherRipper([folder = soundFolder_, bios = settings_.neoGeoBios, kind = settings_.neoGeoBiosKind,
                                boot = settings_.lynxBoot](
                                   const MusicBatch::Game& g, const std::function<bool(float)>& fraction) {
        const ConsoleSystem system = detectSystem(g.path);
        const bool gba = system == ConsoleSystem::GameBoyAdvance, pce = system == ConsoleSystem::PcEngine;
        const bool ws = familyOf(system) == Family::WonderSwan, lynx = system == ConsoleSystem::Lynx;
        if (gba || pce || ws || lynx || (familyOf(g.path) == Family::NeoGeo && !isNeoGeoPocketGame(g.path))) {
            plumneo::SongRipper::Progress progress;
            std::atomic<bool> done{false};
            int saved = 0;
            std::thread rip([&] {
                std::string error;
                saved = gba   ? ripGbaSongs(folder, g.path, &progress, &error)
                        : pce ? ripPceSongs(folder, g.path, &progress, &error)
                        : ws  ? ripWonderSwanSongs(folder, g.path, &progress, &error)
                        : lynx ? ripLynxSongs(folder, g.path, boot, &progress, &error)
                              : ripNeoGeoSongs(folder, g.path, bios, kind, &progress, &error);
                done = true;
            });
            while (!done) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                const float f = static_cast<float>(progress.step.load()) / static_cast<float>(std::max(1, progress.steps.load()));
                if (!fraction(f)) progress.cancel = true;
            }
            rip.join();
            return progress.cancel ? -1 : std::max(saved, 0);
        }
        plumnin::SongRipper::Progress progress;
        std::atomic<bool> done{false};
        int saved = 0;
        std::string error;
        std::thread rip([&] {
            plumnin::InstrumentEditor::ripGame(folder, g.path, &progress, &saved, &error);
            done = true;
        });
        while (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const float f = static_cast<float>(progress.step.load()) / static_cast<float>(std::max(1, progress.steps.load()));
            if (!fraction(f)) progress.cancel = true;
        }
        rip.join();
        return progress.cancel ? -1 : saved;
    });
    if (games.empty()) {
        notify(tr("No hay juegos en la biblioteca de los que sacar la música."));
        return;
    }
    musicBatch_.start(games);
}

void Ui::startSongs(const std::string& game, ConsoleSystem system) {
    const std::string folder = soundFolder_;
    switch (system) {
    case ConsoleSystem::NeoGeo:
        neoGeoSongs_.start(folder, game, settings_.neoGeoBios, settings_.neoGeoBiosKind);
        break;
    case ConsoleSystem::GameBoyAdvance:
        neoGeoSongs_.start(game, [folder, game](SongProgress* p, std::string* e) { return ripGbaSongs(folder, game, p, e); });
        break;
    case ConsoleSystem::PcEngine:
        neoGeoSongs_.start(game, [folder, game](SongProgress* p, std::string* e) { return ripPceSongs(folder, game, p, e); });
        break;
    case ConsoleSystem::WonderSwan:
    case ConsoleSystem::WonderSwanColor:
        neoGeoSongs_.start(game, [folder, game](SongProgress* p, std::string* e) { return ripWonderSwanSongs(folder, game, p, e); });
        break;
    case ConsoleSystem::Lynx:
        neoGeoSongs_.start(game, [folder, game, boot = settings_.lynxBoot](SongProgress* p, std::string* e) {
            return ripLynxSongs(folder, game, boot, p, e);
        });
        break;
    default: notify(tr("plumemu aún no saca las canciones de los juegos de esta consola.")); break;
    }
}

void Ui::drawMusicBatch() {
    // The Neo Geo game's own Sacar canciones: a word when it ends, its progress meanwhile.
    int saved = 0;
    std::string why;
    if (neoGeoSongs_.finished(&saved, &why)) {
        musicBatch_.changed();
        if (saved > 0) {
            const std::string dir = soundFolder_ + "tracks/" + std::filesystem::u8path(neoGeoSongs_.game()).stem().u8string();
            notify(trf("%d canciones sacadas en %s", saved, dir.c_str()));
        } else if (saved == 0) {
            notify(trf("No se sacó ninguna canción: %s", why.c_str()));
        }
    }
    if (neoGeoSongs_.running()) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 10, vp->Pos.y + vp->Size.y - 10), ImGuiCond_Always, ImVec2(1, 1));
        ImGui::SetNextWindowBgAlpha(0.95f);
        ImGui::Begin("##canciones", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        drawMusicNote(ImGui::GetWindowDrawList(), at, ImGui::GetTextLineHeight(), IM_COL32(255, 214, 90, 255));
        ImGui::Dummy(ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
        ImGui::SameLine();
        ImGui::TextDisabled("%s", trf("Sacando canciones: %d", neoGeoSongs_.found()).c_str());
        ImGui::ProgressBar(neoGeoSongs_.fraction(), ImVec2(220.0f, 6.0f), "");
        ImGui::End();
        return;
    }
    const MusicBatch::Status st = musicBatch_.status();
    // When a round ends on its own, a word on how it went.
    if (musicBatchRunning_ && !st.running && st.done == st.total && st.total > 0)
        notify(trf("Música sacada: %d de %d juegos tienen canciones.", st.withMusic, st.total));
    musicBatchRunning_ = st.running;
    if (!st.running || st.paused || st.total <= 0) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 10, vp->Pos.y + vp->Size.y - 10), ImGuiCond_Always, ImVec2(1, 1));
    ImGui::SetNextWindowBgAlpha(0.95f);
    ImGui::Begin("##musica", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    const float w = 220.0f;
    std::string name = st.game;
    needGlyphs(name);
    while (!name.empty() && ImGui::CalcTextSize(name.c_str()).x > w - 60) {  // cut to fit, on a character
        name.pop_back();
        while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
    }
    if (name != st.game) name += "...";
    const ImVec2 at = ImGui::GetCursorScreenPos();
    drawMusicNote(ImGui::GetWindowDrawList(), at, ImGui::GetTextLineHeight(), IM_COL32(255, 214, 90, 255));
    ImGui::Dummy(ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
    ImGui::SameLine();
    ImGui::TextDisabled("%d/%d %s", std::min(st.done + 1, st.total), st.total, name.c_str());
    const float fraction = (static_cast<float>(st.done) + std::clamp(st.gameFraction, 0.0f, 1.0f)) / static_cast<float>(st.total);
    ImGui::ProgressBar(fraction, ImVec2(w, 6.0f), "");
    ImGui::End();
}

void Ui::toggleLibrary() {
    showLibrary_ = !showLibrary_;
    if (!showLibrary_) return;
    if (!library_.scanned() || library_.folders() != settings_.libraryFolders) rescanLibrary();
    musicBatch_.changed();  // the instrument editor may have taken songs out
    libraryView_.scroll = true;
    if (shelf_) shelf_->reset();
}

bool Ui::handleHome(const SDL_Event& e) {
    if (stateMenu_.open || browser_.isOpen() || osk_.isOpen() || padNav_) return false;
    enum { None, Up, Down, Left, Right, Go, Back } action = None;
    int code = -1;
    bool pad = false;
    if (e.type == SDL_KEYUP || e.type == SDL_CONTROLLERBUTTONUP) {
        if (held_ && ((e.type == SDL_KEYUP && !heldPad_ && e.key.keysym.scancode == heldCode_) ||
                      (e.type == SDL_CONTROLLERBUTTONUP && heldPad_ && e.cbutton.button == heldCode_)))
            held_ = false;
        return false;
    }
    if (e.type == SDL_KEYDOWN) {
        if (ImGui::GetIO().WantTextInput) return false;
        switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_UP: action = Up; break;
            case SDL_SCANCODE_DOWN: action = Down; break;
            case SDL_SCANCODE_LEFT: action = Left; break;
            case SDL_SCANCODE_RIGHT: action = Right; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
                if (e.key.keysym.mod & KMOD_ALT) return false;  // Alt+Intro is full screen
                action = Go;
                break;
            case SDL_SCANCODE_BACKSPACE: action = Back; break;
            default: return false;
        }
        code = static_cast<int>(e.key.keysym.scancode);
    } else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        switch (e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: action = Up; break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: action = Down; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: action = Left; break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: action = Right; break;
            case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: action = Go; break;
            case SDL_CONTROLLER_BUTTON_B: action = Back; break;
            default: return false;  // L3 and the rest: the menu and the hotkeys
        }
        code = static_cast<int>(e.cbutton.button);
        pad = true;
    } else if (e.type == SDL_CONTROLLERAXISMOTION) {
        // The left stick moves like the d-pad, once each time it is pushed past half way.
        const int v = e.caxis.value;
        const int dir = v > 16000 ? 1 : v < -16000 ? -1 : (std::abs(v) < 8000 ? 0 : 2);
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
            if (dir == 2 || dir == homeStickX_) return true;
            homeStickX_ = dir;
            action = dir > 0 ? Right : dir < 0 ? Left : None;
        } else if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
            if (dir == 2 || dir == homeStickY_) return true;
            homeStickY_ = dir;
            action = dir > 0 ? Down : dir < 0 ? Up : None;
        } else {
            return true;  // the right stick and the triggers: nothing to scroll here
        }
        if (action == None) return true;
    } else {
        return false;
    }
    if (action == Up || action == Down || action == Left || action == Right) {
        if (e.type == SDL_KEYDOWN && e.key.repeat) return true;
        if (!heldSynthetic_ && code >= 0) {
            held_ = true;
            heldPad_ = pad;
            heldCode_ = code;
            heldSince_ = ImGui::GetTime();
            heldNext_ = heldSince_ + 0.4;
        }
    }
    const bool cards = homeCards_ > 0;
    switch (action) {
        case Left:
            if (homeRow_ == 0 && cards) homeCard_ = std::max(0, homeCard_ - 1);
            else homeDoor_ = std::max(0, homeDoor_ - 1);
            break;
        case Right:
            if (homeRow_ == 0 && cards) homeCard_ = std::min(homeCards_ - 1, homeCard_ + 1);
            else homeDoor_ = std::min(homeDoors_ - 1, homeDoor_ + 1);
            break;
        case Down: homeRow_ = 1; break;
        case Up: if (cards) homeRow_ = 0; break;
        case Go: homeActivate_ = true; break;
        case Back: if (cards) homeRow_ = 0; break;
        default: break;
    }
    return true;
}

void Ui::repeatHeldDirection() {
    if (!held_) return;
    const bool home = !showLibrary_ && homeShown_;
    if (!showLibrary_ && !home) {
        held_ = false;
        return;
    }
    const double now = ImGui::GetTime();
    // Faster the longer it is held: from ten a second to over thirty.
    const double interval = std::max(0.03, 0.10 - 0.045 * (now - heldSince_ - 0.4));
    for (int i = 0; i < 3 && held_ && now >= heldNext_; ++i) {
        SDL_Event fake;
        std::memset(&fake, 0, sizeof fake);
        if (heldPad_) {
            fake.type = SDL_CONTROLLERBUTTONDOWN;
            fake.cbutton.button = static_cast<Uint8>(heldCode_);
        } else {
            fake.type = SDL_KEYDOWN;
            fake.key.keysym.scancode = static_cast<SDL_Scancode>(heldCode_);
        }
        heldSynthetic_ = true;
        if (home) handleHome(fake);
        else handleLibrary(fake);
        heldSynthetic_ = false;
        heldNext_ += interval;
    }
    if (held_ && now >= heldNext_) heldNext_ = now + interval;
}

bool Ui::handleLibrary(const SDL_Event& e) {
    // The pad on the library's toolbar belongs to ImGui (padNav_): its presses are not the grid's.
    if (libraryPadTools_ && (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP || e.type == SDL_CONTROLLERAXISMOTION))
        return false;
    // The right stick scrolls the chosen game's sheet (to read its description); the
    // triggers open its media (L2) and play its video (R2).
    if (e.type == SDL_CONTROLLERAXISMOTION) {
        if (browser_.isOpen() || screenOverLibrary() || libraryView_.menuGame >= 0 || libraryView_.deleteOpen) return false;
        const float v = static_cast<float>(e.caxis.value) / 32767.0f;
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY) {
            libraryView_.detailScroll = std::abs(v) > 0.25f ? v : 0.0f;
            return true;
        }
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            const bool left = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT;
            bool& down = left ? libraryView_.l2Down : libraryView_.r2Down;
            if (!down && v > 0.5f) libraryView_.padMedia = left ? 1 : 2;
            if (v > 0.5f) down = true;
            else if (v < 0.25f) down = false;  // a little gap, so a trigger resting halfway does not flicker
            return true;
        }
        return false;
    }
    if (e.type != SDL_KEYDOWN && e.type != SDL_CONTROLLERBUTTONDOWN && e.type != SDL_KEYUP &&
        e.type != SDL_CONTROLLERBUTTONUP && e.type != SDL_TEXTINPUT)
        return false;
    // The key or button that was held is let go: the repetition stops.
    if (held_ && ((e.type == SDL_KEYUP && !heldPad_ && e.key.keysym.scancode == heldCode_) ||
                  (e.type == SDL_CONTROLLERBUTTONUP && heldPad_ && e.cbutton.button == heldCode_)))
        held_ = false;
    if (browser_.isOpen() || screenOverLibrary()) return false;
    const bool typing = ImGui::GetIO().WantTextInput;
    if (typing && e.type != SDL_CONTROLLERBUTTONDOWN && e.type != SDL_CONTROLLERBUTTONUP) {
        // The search box gets the keys; Enter or the arrows hand them back to the grid.
        if (e.type == SDL_KEYDOWN && (e.key.keysym.scancode == SDL_SCANCODE_RETURN ||
                                      e.key.keysym.scancode == SDL_SCANCODE_DOWN)) {
            ImGui::SetWindowFocus(nullptr);
            return true;
        }
        return false;
    }
    // Releases always reach ImGui, so it never thinks a key is still held.
    if (e.type != SDL_KEYDOWN && e.type != SDL_CONTROLLERBUTTONDOWN) return e.type == SDL_TEXTINPUT;
    if (input_.hotkeyFor(e) == Hotkey::Library) {
        showLibrary_ = false;
        return true;
    }
    enum { None, Up, Down, Left, Right, Play, Close, Search, PrevTab, NextTab, Menu, View } action = None;
    if (e.type == SDL_KEYDOWN) {
        const bool ctrl = (e.key.keysym.mod & KMOD_CTRL) != 0;
        const bool shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
        switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_APPLICATION: action = Menu; break;
            case SDL_SCANCODE_F10: if (shift) action = Menu; else return false; break;
            case SDL_SCANCODE_UP: action = Up; break;
            case SDL_SCANCODE_DOWN: action = Down; break;
            case SDL_SCANCODE_LEFT: action = Left; break;
            case SDL_SCANCODE_RIGHT: action = Right; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER:
                if (e.key.keysym.mod & KMOD_ALT) return false;  // Alt+Intro is full screen
                action = Play;
                break;
            case SDL_SCANCODE_ESCAPE: action = Close; break;
            case SDL_SCANCODE_PAGEUP: action = PrevTab; break;
            case SDL_SCANCODE_PAGEDOWN: action = NextTab; break;
            case SDL_SCANCODE_F: if (ctrl) action = Search; break;
            case SDL_SCANCODE_V: if (!ctrl) action = View; else return false; break;
            default: return false;  // let ImGui have the rest (clicks on buttons, Tab...)
        }
    } else {
        switch (e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: action = Up; break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: action = Down; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: action = Left; break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: action = Right; break;
            case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: action = Play; break;
            case SDL_CONTROLLER_BUTTON_B: action = Close; break;
            case SDL_CONTROLLER_BUTTON_Y: action = Search; break;
            case SDL_CONTROLLER_BUTTON_X: action = Menu; break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: action = PrevTab; break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: action = NextTab; break;
            case SDL_CONTROLLER_BUTTON_BACK: action = View; break;
            default: break;
        }
    }
    // A direction: the system's own repetition is swallowed, ours takes over (see repeatHeldDirection).
    if (action == Up || action == Down || action == Left || action == Right) {
        if (e.type == SDL_KEYDOWN && e.key.repeat) return true;
        if (!heldSynthetic_) {
            held_ = true;
            heldPad_ = e.type == SDL_CONTROLLERBUTTONDOWN;
            heldCode_ = heldPad_ ? static_cast<int>(e.cbutton.button) : static_cast<int>(e.key.keysym.scancode);
            heldSince_ = ImGui::GetTime();
            heldNext_ = heldSince_ + 0.4;  // a pause, then it goes on
        }
    }
    // The confirmation of "Borrar ROM...": Cancelar, Borrar la ROM, Borrar la ROM y sus datos.
    if (libraryView_.deleteOpen) {
        switch (action) {
            case Up: libraryView_.deleteItem = (libraryView_.deleteItem + 2) % 3; break;
            case Down: libraryView_.deleteItem = (libraryView_.deleteItem + 1) % 3; break;
            case Play: libraryView_.deleteAction = libraryView_.deleteItem; break;
            case Close: case Menu: libraryView_.deleteOpen = false; break;
            default: break;
        }
        return true;
    }
    // With a game's menu open the arrows move through it, A picks and B closes it.
    if (libraryView_.menuGame >= 0) {
        switch (action) {
            case Up: libraryView_.menuItem = (libraryView_.menuItem + libraryView_.menuItems - 1) % libraryView_.menuItems; break;
            case Down: libraryView_.menuItem = (libraryView_.menuItem + 1) % libraryView_.menuItems; break;
            case Play: libraryView_.menuAction = libraryView_.menuItem; break;
            case Close: case Menu: libraryView_.menuGame = -1; break;
            default: break;
        }
        return true;
    }
    // While a manual is read, Page Up/Down and the shoulders turn its pages too.
    if (settings_.libraryBoxes && shelf_ && shelf_->stage() == BoxShelf::Stage::Manual && (action == PrevTab || action == NextTab)) {
        shelf_->turnPage(action == NextTab ? 1 : -1);
        return true;
    }
    if (action == PrevTab || action == NextTab) {
        // Tabs: all, history, favourites, then each maker and its consoles; wraps around.
        const std::vector<int> tabs = shownLibraryTabs(libraryCounts());
        const int count = static_cast<int>(tabs.size());
        const auto at = std::find(tabs.begin(), tabs.end(), settings_.librarySystem);
        const int now = at == tabs.end() ? 0 : static_cast<int>(at - tabs.begin());
        setLibraryTab(tabs[static_cast<size_t>((now + (action == NextTab ? 1 : -1) + count) % count)]);
        libraryView_.tabChanged = true;
        return true;
    }
    if (action == View) {
        {
            const int now = libraryViewNow();
            setLibraryView(now == 3 ? 0 : now == 0 ? 1 : now == 1 ? 2 : 3);  // carousel, grid, list, boxes, round again
        }
        return true;
    }
    // In the 3D view A opens the chosen box and then takes its cartridge out, B closes
    // it, and the chosen game stays while a box is open.
    if (settings_.libraryBoxes && shelf_) {
        if (action == Play) {
            shelf_->activate();
            return true;
        }
        if (action == Close && shelf_->back()) return true;
        // Left opens the manual of an open box; Left and Right turn its pages.
        if ((action == Left || action == Right) && shelf_->side(action == Right ? 1 : -1)) return true;
        if (shelf_->busy() && action != Close && action != Search && action != Menu) return true;
    }
    const int count = static_cast<int>(visibleGames().size());
    const int cols = std::max(1, libraryView_.columns);
    // In the list, left and right go a page up or down.
    const int side = settings_.libraryList ? 10 : 1;
    int& sel = libraryView_.selected;
    switch (action) {
        case Up:
            if (sel - cols >= 0) sel -= cols;
            else if (e.type == SDL_CONTROLLERBUTTONDOWN && !heldSynthetic_ && (!settings_.libraryBoxes || !shelf_ || shelf_->stage() == BoxShelf::Stage::Shelf)) {
                // Up from the first row: the toolbar above (search, genres, views, sort, Herramientas, Inicio...).
                libraryPadTools_ = libraryEnterTools_ = true;
                held_ = false;
                return true;
            }
            break;
        case Down: sel = std::min(count - 1, sel + cols); break;
        case Left: sel = std::max(0, sel - side); break;
        case Right: sel = std::min(count - 1, sel + side); break;
        case Play: if (count > 0) libraryView_.load = sel; break;
        // B goes back to the game; with none running there is nowhere to go back to, and
        // closing it would leave a pad alone on an empty screen (Esc still closes it).
        case Close:
            showLibrary_ = false;  // with no game running this leaves for Home, the console carousel
            break;
        case Search: libraryView_.focusSearch = true; break;
        case Menu:
            if (count > 0) {
                libraryView_.menuGame = sel;
                libraryView_.menuItem = 0;
                libraryView_.openMenu = true;
            }
            break;
        default: break;
    }
    sel = std::clamp(sel, 0, std::max(0, count - 1));
    libraryView_.scroll = action == Up || action == Down || action == Left || action == Right;
    return true;
}

Ui::LibraryCounts Ui::libraryCounts() {
    LibraryCounts n;
    const auto& games = library_.games();
    n.all = static_cast<int>(games.size());
    std::set<std::string> inLibrary;
    for (const auto& g : games) {
        ++n.system[static_cast<int>(g.system)];
        ++n.group[static_cast<int>(makerOf(g.system))];
        n.favorites += isFavorite(g);
        inLibrary.insert(Settings::pathKey(g.path));
    }
    for (const auto& h : settings_.history) n.played += inLibrary.count(Settings::pathKey(h)) > 0;
    return n;
}

std::vector<int> Ui::shownLibraryTabs(const LibraryCounts& n) const {
    std::vector<int> tabs = {Settings::kTabAll, Settings::kTabHistory, Settings::kTabFavorites};
    const int chosen = settings_.librarySystem;
    for (int f = 0; f < kFamilyCount; ++f) {
        std::vector<int> consoles;
        for (int i = 0; i < kSystemCount; ++i)
            if (static_cast<int>(makerOf(static_cast<ConsoleSystem>(i))) == f && (n.system[i] > 0 || i == chosen)) consoles.push_back(i);
        if (consoles.empty() && chosen != Settings::groupTab(f)) continue;
        tabs.push_back(Settings::groupTab(f));
        // A maker with one console: its tab is that console's already.
        if (consoles.size() > 1 || (consoles.size() == 1 && consoles[0] == chosen))
            tabs.insert(tabs.end(), consoles.begin(), consoles.end());
    }
    return tabs;
}

void Ui::loadConsoleIcons() {
    const std::string key = scraper_.consoleIcon(ConsoleSystem::MegaDrive);
    if (consoleIconsFor_ == scraper_.consoleIconsSerial() && consoleIconsFolder_ == key) return;
    consoleIconsFor_ = scraper_.consoleIconsSerial();
    consoleIconsFolder_ = key;
    auto load = [](ConsoleIcon& icon, const std::string& file) {
        std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<uint32_t> pixels;
        int w = 0, h = 0;
        if (file.empty() || data.empty() || !Library::decodeImage(data, pixels, &w, &h) || w <= 0 || h <= 0) {
            if (icon.texture) gl::DeleteTextures(1, &icon.texture);
            icon = ConsoleIcon();
            return;
        }
        icon.texture = Library::uploadTexture(icon.texture, pixels, w, h);
        icon.width = w;
        icon.height = h;
    };
    for (int i = 0; i < kSystemCount; ++i) {
        load(consoleIcons_[i], scraper_.consoleIcon(static_cast<ConsoleSystem>(i)));
        load(consolePhotos_[i], scraper_.consolePhoto(static_cast<ConsoleSystem>(i)));
    }
}

void Ui::loadPadPictures() {
    if (padPicturesFor_ == scraper_.padPicturesSerial()) return;
    padPicturesFor_ = scraper_.padPicturesSerial();
    for (int i = 0; i < kSystemCount; ++i) {
        ConsoleIcon& icon = padPictures_[i];
        const std::string file = scraper_.padPicture(static_cast<ConsoleSystem>(i));
        std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<uint32_t> pixels;
        int w = 0, h = 0;
        if (file.empty() || data.empty() || !Library::decodeImage(data, pixels, &w, &h) || w <= 0 || h <= 0) {
            if (icon.texture) gl::DeleteTextures(1, &icon.texture);
            icon = ConsoleIcon();
            continue;
        }
        icon.texture = Library::uploadTexture(icon.texture, pixels, w, h);
        icon.width = w;
        icon.height = h;
    }
}

void Ui::pictureItem(const ConsoleIcon& p, float height) {
    const float boxW = height * 1.6f;
    const float k = std::min(boxW / static_cast<float>(p.width), height / static_cast<float>(p.height));
    const ImVec2 size(static_cast<float>(p.width) * k, static_cast<float>(p.height) * k);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(boxW, height));
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(p.texture),
                                         ImVec2(at.x + (boxW - size.x) / 2, at.y + (height - size.y) / 2),
                                         ImVec2(at.x + (boxW + size.x) / 2, at.y + (height + size.y) / 2));
}

void Ui::padPictureItem(ConsoleSystem s, float height) {
    const ConsoleIcon& p = padPictures_[static_cast<size_t>(s)];
    if (p.texture) pictureItem(p, height);
    else padIconItem(padIcon(s), height);
}

void Ui::loadDevicePhotos() {
    if (devicePhotosLoaded_) return;
    devicePhotosLoaded_ = true;
    for (int i = 0; i < kDeviceCount; ++i) {
        const char* word = deviceIni(static_cast<Device>(i));
        for (const PadPhoto* photo = kPadPhotos; photo->word; ++photo) {
            if (std::strcmp(photo->word, word) != 0) continue;
            const std::vector<uint8_t> data(photo->data, photo->data + photo->size);
            std::vector<uint32_t> pixels;
            int w = 0, h = 0;
            if (!Library::decodeImage(data, pixels, &w, &h) || w <= 0 || h <= 0) break;
            ConsoleIcon& icon = devicePhotos_[i];
            icon.texture = Library::uploadTexture(icon.texture, pixels, w, h);
            icon.width = w;
            icon.height = h;
            break;
        }
    }
}

void Ui::deviceItem(Device d, ConsoleSystem s, float height) {
    // ScreenScraper's Mega Drive pad is the 3-button one: the 6-button one is never it.
    const ConsoleIcon& own = padPictures_[static_cast<size_t>(s)];
    if (d == Device::Pad3 && own.texture) {
        pictureItem(own, height);
        return;
    }
    if (d != Device::Pad6 && d != Device::Pad3 && padIcon(d, s) == padIcon(s)) {
        padPictureItem(s, height);
        return;
    }
    loadDevicePhotos();
    const ConsoleIcon& p = devicePhotos_[static_cast<size_t>(d)];
    if (p.texture) pictureItem(p, height);
    else padIconItem(padIcon(d, s), height);
}

// Under a maker's tab: "Todas" (its consoles together) and each of its consoles with
// games, as buttons with the console's icon, on as many lines as they need.
void Ui::drawLibraryConsoles(int group, const LibraryCounts& n) {
    loadConsoleIcons();
    std::vector<int> consoles;
    for (int i = 0; i < kSystemCount; ++i)
        if (static_cast<int>(makerOf(static_cast<ConsoleSystem>(i))) == group && (n.system[i] > 0 || i == settings_.librarySystem))
            consoles.push_back(i);
    if (consoles.empty()) return;
    const bool together = consoles.size() > 1;  // one console alone is its maker's tab
    std::vector<int> chips;
    if (together) chips.push_back(Settings::groupTab(group));
    chips.insert(chips.end(), consoles.begin(), consoles.end());

    const ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float iconH = std::round(ImGui::GetFontSize() * 1.3f);
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first = true;
    for (const int tab : chips) {
        const bool all = tab < 0;
        const int count = all ? n.group[group] : n.system[tab];
        const std::string label = std::string(all ? tr("Todas") : systemName(static_cast<ConsoleSystem>(tab))) + " (" +
                                  std::to_string(count) + ")";
        const ConsoleIcon* icon = all ? nullptr : &consoleIcons_[tab];
        const float iconW = icon && icon->texture ? std::min(iconH * 3.0f, iconH * icon->width / icon->height) : 0.0f;
        const ImVec2 text = ImGui::CalcTextSize(label.c_str());
        const ImVec2 size(style.FramePadding.x * 2 + text.x + (iconW > 0 ? iconW + style.ItemInnerSpacing.x : 0.0f),
                          std::max(text.y, iconH) + style.FramePadding.y * 2);
        if (!first) {
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + size.x > right) ImGui::NewLine();
        }
        first = false;
        ImGui::PushID(tab);
        const bool clicked = ImGui::InvisibleButton("##consola", size);
        ImGui::PopID();
        const bool on = settings_.librarySystem == tab || (!together && settings_.librarySystem == Settings::groupTab(group));
        const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
        const ImU32 fill = ImGui::GetColorU32(on ? ImGuiCol_TabActive : ImGui::IsItemHovered() ? ImGuiCol_TabHovered : ImGuiCol_Tab);
        draw->AddRectFilled(p0, p1, fill, size.y * 0.5f);
        float x = p0.x + style.FramePadding.x;
        if (iconW > 0) {
            const float y = p0.y + (size.y - iconH) * 0.5f;
            draw->AddImage(static_cast<ImTextureID>(icon->texture), ImVec2(x, y), ImVec2(x + iconW, y + iconH));
            x += iconW + style.ItemInnerSpacing.x;
        }
        draw->AddText(ImVec2(x, p0.y + (size.y - text.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
        if (clicked && !on) {
            setLibraryTab(tab);
            libraryView_.scroll = false;
        }
    }
    ImGui::Spacing();
}

void Ui::drawLibrary(UiActions& out) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float top = static_cast<float>(menuHeight_);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, vp->Size.y - top), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.9f);
    // A full screen of its own: no title bar and no frame, the header and the foot are drawn here.
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::Begin(tr("Biblioteca"), &showLibrary_, flags);
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }
    if (pendingSave_) {
        out.settingsChanged = true;
        pendingSave_ = false;
    }
    repeatHeldDirection();
    drawLibraryHeader(out);
    auto& games = library_.games();

    if (settings_.libraryFolders.empty()) {
        ImGui::Spacing();
        ImGui::TextUnformatted(tr("Elige la carpeta donde tienes tus juegos de Sega o de Nintendo."));
        ImGui::TextDisabled("%s", tr("Se buscan también en sus subcarpetas, y luego puedes añadir más carpetas."));
        if (ImGui::Button(tr("Elegir carpeta..."))) {
            browseFor_ = BrowseFor::LibraryFolder;
            browser_.open(settings_.lastFolder, Pick::Folder);
        }
        ImGui::End();
        return;
    }

    const float margin = theme::px(14.0f);
    if (libraryTools_) {
        ImGui::SetCursorPosX(margin);
        theme::beginChild("herramientas", ImVec2(ImGui::GetContentRegionAvail().x - margin, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    const std::string foldersLabel = settings_.libraryFolders.size() == 1
                                         ? trf("Carpeta: %s", settings_.libraryFolders[0].c_str())
                                         : trf("%d carpetas", static_cast<int>(settings_.libraryFolders.size()));
    if (ImGui::TreeNodeEx("carpetas", showFolders_ ? ImGuiTreeNodeFlags_DefaultOpen : 0, "%s", foldersLabel.c_str())) {
        showFolders_ = true;
        drawLibraryFolders(out);
        ImGui::TreePop();
    } else {
        showFolders_ = false;
    }
    if (ImGui::Button(tr("Volver a buscar"))) rescanLibrary();
    ImGui::SameLine();
    // Everything ScreenScraper has of the games it was not asked about yet.
    if (scraper_.batchLeft() > 0) {
        if (ImGui::Button(tr("Parar ScreenScraper"))) scraper_.cancelAll();
    } else if (ImGui::Button(tr("Descargar de ScreenScraper"))) {
        scrapeLibrary();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Busca en ScreenScraper (internet) cada juego que aún no tenga sus medios: portada completa,\n"
                                   "etiqueta del cartucho, capturas, logo... Las carátulas que ya hay se quedan, salvo\n"
                                   "que ScreenScraper tenga la portada completa. Uno a uno, así que tarda un poco."));
    ImGui::SameLine();
    if (ImGui::Button(tr("BIOS..."))) showBios_ = true;
    ImGui::SameLine();
    if (ImGui::Checkbox(tr("Abrir la biblioteca al empezar"), &settings_.libraryAtStart)) out.settingsChanged = true;

        ImGui::EndChild();
    }
    const LibraryCounts n = libraryCounts();
    // The body: the consoles' list on the left, and the games with their data on the right.
    const float footH = (ImGui::GetTextLineHeight() + 2) * 2 + theme::px(30.0f);
    const float bodyH = std::max(40.0f, ImGui::GetContentRegionAvail().y - footH);
    ImGui::SetCursorPosX(margin);
    theme::beginChild("cuerpo", ImVec2(ImGui::GetContentRegionAvail().x - margin, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    theme::beginChild("centro", ImVec2(0, 0), ImGuiChildFlags_None);
    drawLibraryRail(n);
    if (libraryView_.focusSearch) {
        ImGui::SetKeyboardFocusHere();
        libraryView_.focusSearch = false;
    }
    // As wide as its hint, so it is never cut.
    const char* searchHint = tr("Buscar (Ctrl+F o Y)");
    ImGui::SetNextItemWidth(std::max(theme::px(190.0f), ImGui::CalcTextSize(searchHint).x + ImGui::GetStyle().FramePadding.x * 2 + theme::px(24.0f)));
    if (ImGui::InputTextWithHint("##buscar", searchHint, libraryView_.search, sizeof libraryView_.search))
        libraryView_.selected = 0;
    // The genres to filter by, next to it.
    ImGui::SameLine();
    drawGenreFilter();
    // Next to the last item if it fits in the row, else on a row of its own (a small window).
    const float rowRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    auto next = [&](float width) {
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width < rowRight) ImGui::SameLine();
    };
    const float box = ImGui::GetFrameHeight();
    auto labelled = [&](const char* label) { return ImGui::CalcTextSize(label).x + box + ImGui::GetStyle().ItemInnerSpacing.x; };
    // Only the games plumemu can draw the maps of.
    next(labelled(tr("Con mapa")));
    if (ImGui::Checkbox(tr("Con mapa"), &libraryView_.withMaps)) {
        libraryView_.selected = 0;
        libraryView_.scroll = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Solo los juegos de los que plumemu lee los niveles enteros: se juegan con el mapa encima."));
    // How the games are shown: a grid or a list, in what order, and with the panel or not.
    const int libraryView = libraryViewNow();
    // The four views as a row of buttons, the one in use in red.
    auto viewButton = [&](const char* label, int view) {
        const bool on = libraryView == view;
        next(ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2);
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)));
        if (ImGui::Button(label)) setLibraryView(view);
        if (on) ImGui::PopStyleColor();
    };
    viewButton(tr("Carrusel"), 3);
    viewButton(tr("Cuadrícula"), 0);
    viewButton(tr("Lista"), 1);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Cambia de vista con V o con Select en el mando."));
    viewButton(tr("Cajas 3D"), 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Las cajas de los juegos en 3D: ábrelas y lleva el cartucho a la consola para jugar."));
    next(theme::px(170.0f));
    ImGui::SetNextItemWidth(theme::px(170.0f));
    const bool historyTab = settings_.librarySystem == Settings::kTabHistory;
    ImGui::BeginDisabled(settings_.libraryBoxes || historyTab);  // the shelf goes by console, then title; the history by date
    static const char* const sorts[Settings::kLibrarySorts] = {N_("Por título"), N_("Por consola"), N_("Por año"),
                                                               N_("Por género"), N_("Por desarrolladora")};
    if (ImGui::BeginCombo("##orden", tr(sorts[std::clamp(settings_.librarySort, 0, Settings::kLibrarySorts - 1)]))) {
        for (int i = 0; i < Settings::kLibrarySorts; ++i)
            if (ImGui::Selectable(tr(sorts[i]), settings_.librarySort == i)) {
                settings_.librarySort = i;
                libraryView_.descending = i == 2;  // the newest first
                libraryView_.syncSort = true;
                out.settingsChanged = true;
            }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (historyTab && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tr("El histórico va del último juego al que has jugado al primero."));
    else if (settings_.libraryBoxes && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tr("En las cajas 3D los juegos van por consola y, en cada una, por título."));
    // What is changed once and left (the panel, the covers' size, the background): in one menu.
    next(ImGui::CalcTextSize(tr("Vista...")).x + ImGui::GetStyle().FramePadding.x * 2);
    drawLibraryViewMenu(libraryView, out);
    drawGenreChips();
    const std::vector<size_t> visible = visibleGames();
    // A new order (or the data to sort by arriving) keeps the same game chosen.
    const unsigned order = historyTab              ? 0u
                           : settings_.libraryBoxes ? 1u
                                                  : static_cast<unsigned>(settings_.librarySort) * 2 + libraryView_.descending + 2 +
                                                        (settings_.librarySort ? gameInfo_.detailsVersion() * 16 : 0);
    if (order != libraryView_.order) {
        libraryView_.order = order;
        const auto it = std::find(visible.begin(), visible.end(), libraryView_.selectedGame);
        if (it != visible.end()) {
            libraryView_.selected = static_cast<int>(it - visible.begin());
            libraryView_.scroll = true;
        }
    }
    if (libraryView_.selected >= 0 && libraryView_.selected < static_cast<int>(visible.size()))
        libraryView_.selectedGame = visible[static_cast<size_t>(libraryView_.selected)];
    if (library_.scanning() && library_.games().empty())
        ImGui::Text(tr("Buscando juegos en las carpetas de la biblioteca (%d archivos mirados)..."), library_.scanProgress());
    else if (library_.pending() > 0) ImGui::Text(tr("%d juegos. Buscando carátulas, quedan %d..."), static_cast<int>(visible.size()), library_.pending());
    else ImGui::Text(tr("%d juegos."), static_cast<int>(visible.size()));
    // Games still without a cover: one click away from ScreenScraper.
    if (library_.pending() == 0 && scraper_.batchLeft() == 0 && !scraper_.batchFailed()) {
        int noCover = 0;
        for (const auto& g : games) noCover += g.cover == Library::Cover::Missing;
        if (noCover > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", trf(noCover == 1 ? N_("· %d sin carátula") : N_("· %d sin carátulas"), noCover).c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(tr("Descargarlas de ScreenScraper"))) scrapeLibrary();
        }
    }
    // ScreenScraper's round of downloads, on a line of its own: how it goes, or why it
    // stopped (the account, the connection...), in colour.
    if (const std::string ss = scraper_.batchStatus(); !ss.empty()) {
        if (scraper_.batchFailed()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.4f, 1.0f));
            ImGui::TextWrapped("%s", ss.c_str());
            ImGui::PopStyleColor();
            if (ImGui::SmallButton(tr("Cuenta de ScreenScraper..."))) openScraping(0);
            ImGui::SameLine();
            if (ImGui::SmallButton(tr("Volver a intentarlo"))) scrapeLibrary();
        } else {
            ImGui::TextDisabled("%s", ss.c_str());
        }
    }

    ImGui::Separator();

    if (games.empty()) {
        // (While they are being looked for, the line above says so.)
        if (!library_.scanning())
            ImGui::TextDisabled("%s", tr("No hay juegos (.md, .bin, .gen, .smd, .32x, .sms, .gg, .cue, .chd, .iso, .gb, .gbc, .nes, .sfc, .smc, .zip) en estas carpetas."));
    }
    else if (visible.empty() && (libraryView_.search[0] || !libraryView_.genres.empty() || libraryView_.withMaps)) ImGui::TextDisabled("%s", tr("Ningún juego coincide con la búsqueda."));
    else if (visible.empty() && historyTab)
        ImGui::TextDisabled("%s", tr("Aún no has jugado a ningún juego de la biblioteca: los que abras aparecerán aquí, el último el primero."));
    else if (visible.empty() && settings_.librarySystem == Settings::kTabFavorites)
        ImGui::TextDisabled("%s", tr("Aún no tienes favoritos: pulsa con el botón derecho sobre un juego y elige «Añadir a favoritos»."));
    else if (visible.empty()) ImGui::TextDisabled("%s", tr("No hay juegos de esta consola en tus carpetas."));

    // The games on the left (a grid of covers or a list), the chosen one's data on the right.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float full = ImGui::GetContentRegionAvail().x;
    // The panel needs room: with less than ~520 points left of it, the games get the whole width.
    const float panelW = settings_.libraryDetails && full >= 520.0f ? std::clamp(full * 0.3f, theme::px(200.0f), theme::px(460.0f)) : 0.0f;
    theme::beginChild("juegos", ImVec2(panelW > 0 ? full - panelW - style.ItemSpacing.x : 0.0f, 0.0f), 0,
                      libraryPadTools_ ? ImGuiWindowFlags_NoNav : 0);  // the pad on the toolbar does not wander into the games
    // While covers are still being looked for, the ones around the chosen game (what is on
    // screen) go first, the nearest first.
    if (library_.pending() > 0 && !visible.empty() &&
        (libraryView_.selected != coversFirstFor_ || visible.size() != coversFirstCount_)) {
        coversFirstFor_ = libraryView_.selected;
        coversFirstCount_ = visible.size();
        const int n = static_cast<int>(visible.size());
        const int at = std::clamp(libraryView_.selected, 0, n - 1);
        std::vector<size_t> first;
        for (int d = 0; d <= 48; ++d) {
            if (at + d < n) first.push_back(visible[static_cast<size_t>(at + d)]);
            if (d > 0 && at - d >= 0) first.push_back(visible[static_cast<size_t>(at - d)]);
        }
        library_.prioritize(first);
    }
    if (!settings_.libraryBoxes) {
        const ImRect inner = ImGui::GetCurrentWindow()->InnerRect;
        drawLibraryBackground(inner.Min, inner.Max);
    }
    if (settings_.libraryBoxes) drawLibraryBoxes(visible);
    else if (settings_.libraryList) drawLibraryList(visible);
    else if (settings_.libraryCarousel) drawLibraryCarousel(visible);
    else drawLibraryGrid(visible);
    ImGui::EndChild();
    // L2 / R2: the chosen game's media, and its video (the media when it has none yet).
    if (const int media = libraryView_.padMedia; media) {
        libraryView_.padMedia = 0;
        if (libraryView_.selected >= 0 && libraryView_.selected < static_cast<int>(visible.size())) {
            const size_t index = visible[static_cast<size_t>(libraryView_.selected)];
            const Library::Game& g = games[index];
            std::string video;
            if (media == 2) {
                const std::string dir = scraper_.gameFolder({g.path, g.stem, g.title, g.tags, g.system});
                std::error_code ec;
                if (!dir.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(dir + "video.mp4"), ec)) video = dir + "video.mp4";
            }
            if (!video.empty()) playVideo(video, g.title);
            else openMedia(index);
        }
    }
    if (panelW > 0) {
        ImGui::SameLine();
        // The scrollbar always there: appearing only once the description and screenshot
        // arrive, it would narrow the panel and shrink the cover and the screenshot (and,
        // with content just at the edge, bring it back and take it away frame after frame).
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::px(12.0f), theme::px(10.0f)));
        theme::beginChild("detalles", ImVec2(panelW, 0.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        // The right stick held up or down scrolls it, faster the further it is pushed.
        if (libraryView_.detailScroll != 0.0f) {
            const float speed = theme::px(900.0f) * libraryView_.detailScroll * std::abs(libraryView_.detailScroll);
            ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + speed * ImGui::GetIO().DeltaTime, 0.0f, ImGui::GetScrollMaxY()));
        }
        detailAction_ = 0;
        drawLibraryDetails(visible);
        ImGui::EndChild();
        // What its buttons asked for (they have no `out` of their own).
        const int detail = detailAction_;
        detailAction_ = 0;
        if (detail && libraryView_.selected >= 0 && libraryView_.selected < static_cast<int>(visible.size())) {
            const Library::Game& g = games[visible[static_cast<size_t>(libraryView_.selected)]];
            if (detail == 1) {
                out.cheatsFor = g.path;
                showCheats_ = true;
            } else if (familyOf(g.system) == Family::Nintendo && !songsRippedByApp(g.system)) {
                editorGame_ = g.path;
                nintendoEditor_.open();
                showLibrary_ = false;
            } else {
                const bool ripped = songsRippedByApp(g.system) && !isNeoGeoPocketGame(g.path);
                out.editorFor = familyOf(g.system) == Family::Sega || ripped ? g.path : std::string();
                out.editorElsewhere = ripped;
                out.openEditor = true;
                showLibrary_ = false;
            }
        }
    }

    // The game's menu, opened with the right button, X on the pad or the menu key.
    if (libraryView_.openMenu) {
        ImGui::OpenPopup("menu_juego");
        libraryView_.openMenu = false;
    }
    if (ImGui::BeginPopup("menu_juego")) {
        const int n = libraryView_.menuGame;
        if (n < 0 || n >= static_cast<int>(visible.size())) {
            ImGui::CloseCurrentPopup();
        } else {
            const Library::Game& g = games[visible[static_cast<size_t>(n)]];
            ImGui::TextDisabled("%s", g.title.c_str());
            ImGui::Separator();
            // What each item does: the place in `items`, then the favourite and the history.
            enum { Favorite = 100, Unplayed, WithMap, Genres, DeleteRom };
            static const char* items[] = {N_("Jugar"), N_("Trucos..."), N_("Opciones de este juego..."),
                                          N_("Editor de instrumentos..."), N_("Buscar en ScreenScraper por nombre..."),
                                          N_("Carátula desde imagen..."), N_("Portada completa..."),
                                          N_("Etiqueta del cartucho..."), N_("Medios de ScreenScraper...")};
            const bool favorite = isFavorite(g);
            std::vector<std::pair<int, const char*>> entries = {{0, tr(items[0])}};
            if (hasLevelMaps(g.system, g.title, g.stem)) entries.push_back({WithMap, tr("Jugar con el mapa")});
            entries.push_back({Favorite, favorite ? tr("Quitar de favoritos") : tr("Añadir a favoritos")});
            if (historyTab) entries.push_back({Unplayed, tr("Quitar del histórico")});
            entries.push_back({Genres, tr("Géneros...")});
            for (int i = 1; i < static_cast<int>(std::size(items)); ++i) entries.push_back({i, tr(items[i])});
            entries.push_back({DeleteRom, tr("Borrar ROM...")});
            libraryView_.menuItems = static_cast<int>(entries.size());
            int picked = libraryView_.menuAction >= 0 && libraryView_.menuAction < libraryView_.menuItems
                             ? entries[static_cast<size_t>(libraryView_.menuAction)].first
                             : -1;
            for (int i = 0; i < libraryView_.menuItems; ++i) {
                const auto& [action, label] = entries[static_cast<size_t>(i)];
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float star = action == Favorite ? ImGui::GetTextLineHeight() + 4 : 0.0f;
                if (star > 0) ImGui::Indent(star);
                if (ImGui::Selectable(label, libraryView_.menuItem == i, ImGuiSelectableFlags_NoAutoClosePopups)) picked = action;
                if (star > 0) {
                    ImGui::Unindent(star);
                    drawStar(ImGui::GetWindowDrawList(), ImVec2(at.x, at.y + 1), ImGui::GetTextLineHeight() - 2,
                             favorite ? kFavoriteColour : IM_COL32(150, 150, 160, 255));
                }
            }
            switch (picked) {
                case Favorite:
                    settings_.setFavorite(g.path, !favorite);
                    out.settingsChanged = true;
                    notify(favorite ? trf("%s ya no está en favoritos", g.title.c_str()) : trf("%s, en favoritos", g.title.c_str()));
                    break;
                case Unplayed:
                    settings_.removeHistory(g.path);
                    out.settingsChanged = true;
                    break;
                case Genres: openGenreEditor(visible[static_cast<size_t>(n)]); break;
                case DeleteRom:
                    // Asked before anything goes; Cancelar is where it starts.
                    libraryView_.deleteAsk = true;
                    libraryView_.deleteItem = 0;
                    libraryView_.deleteTitle = g.title;
                    libraryView_.deletePath = g.path;
                    libraryView_.deleteStem = g.stem;
                    libraryView_.deleteSystem = static_cast<int>(g.system);
                    break;
                case 0: libraryView_.load = n; break;
                case WithMap:
                    libraryView_.load = n;
                    libraryView_.loadWithMap = true;
                    break;
                case 1: out.cheatsFor = g.path; showCheats_ = true; break;
                case 2: out.optionsFor = g.path; showGameOptions_ = true; break;
                case 3:
                    if (familyOf(g.system) == Family::Nintendo && !songsRippedByApp(g.system)) {
                        editorGame_ = g.path;
                        nintendoEditor_.open();
                    } else {
                        // (A game whose songs the app takes out: the editor offers its Sacar canciones.)
                        const bool ripped = songsRippedByApp(g.system) && !isNeoGeoPocketGame(g.path);
                        out.editorFor = familyOf(g.system) == Family::Sega || ripped ? g.path : std::string();
                        out.editorElsewhere = ripped;
                        out.openEditor = true;
                    }
                    showLibrary_ = false;
                    break;
                case 4: startMedia(visible[static_cast<size_t>(n)], 2); break;  // ScreenScraper's search by name
                case 5: chooseCoverImage(visible[static_cast<size_t>(n)]); break;
                case 6: chooseCoverImage(visible[static_cast<size_t>(n)], CoverImage::Sleeve); break;
                case 7: chooseCoverImage(visible[static_cast<size_t>(n)], CoverImage::Label); break;
                case 8: openMedia(visible[static_cast<size_t>(n)]); break;
                default: break;
            }
            if (picked >= 0) {
                libraryView_.menuGame = -1;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    } else {
        libraryView_.menuGame = -1;  // closed by clicking elsewhere
    }
    libraryView_.menuAction = -1;
    drawDeleteRom(out);
    ImGui::EndChild();  // centro
    ImGui::EndChild();  // cuerpo
    drawLibraryFoot();

    if (libraryView_.load >= 0 && libraryView_.load < static_cast<int>(visible.size())) {
        out.load = games[visible[static_cast<size_t>(libraryView_.load)]].path;
        showLibrary_ = false;
        if (libraryView_.loadWithMap) levelMaps_.openOverlay();
    }
    libraryView_.load = -1;
    libraryView_.loadWithMap = false;
    ImGui::End();
}

// The library's header: the emu, the name, where you are, and the two doors out.
void Ui::drawLibraryHeader(UiActions& out) {
    const float pad = theme::px(14.0f), h = theme::px(64.0f);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + h), theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
    d->AddRectFilled(ImVec2(origin.x, origin.y + h - 4), ImVec2(origin.x + width, origin.y + h), theme::tint(IM_COL32(0x3B, 0x4A, 0x8F, 0xFF)));
    d->AddRectFilled(ImVec2(origin.x, origin.y + h), ImVec2(origin.x + width, origin.y + h + 4), IM_COL32(0, 0, 0, 0xFF));
    const float icon = h - theme::px(8.0f);
    if (iconTexture_)
        d->AddImage(static_cast<ImTextureID>(iconTexture_), ImVec2(origin.x + pad, origin.y + 2), ImVec2(origin.x + pad + icon, origin.y + 2 + icon));
    ImFont* title = theme::fonts().title;
    const float tx = origin.x + pad + icon + theme::px(12.0f);
    const float ty = origin.y + (h - 4 - title->FontSize) * 0.5f;
    d->AddText(title, title->FontSize, ImVec2(tx + 3, ty + 3), IM_COL32(0, 0, 0, 255), "PLUM");
    d->AddText(title, title->FontSize, ImVec2(tx, ty), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), "PLUM");
    const float plumW = title->CalcTextSizeA(title->FontSize, 1e9f, 0, "PLUM").x;
    d->AddText(title, title->FontSize, ImVec2(tx + plumW + 3, ty + 3), IM_COL32(0, 0, 0, 255), "EMU");
    d->AddText(title, title->FontSize, ImVec2(tx + plumW, ty), theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)), "EMU");
    const float emuW = title->CalcTextSizeA(title->FontSize, 1e9f, 0, "EMU").x;
    const int tab = settings_.librarySystem;
    const char* where = tab == Settings::kTabAll ? tr("Todos") : tab == Settings::kTabHistory ? tr("Histórico")
                        : tab == Settings::kTabFavorites ? tr("Favoritos")
                        : Settings::tabGroup(tab) >= 0 ? familyName(static_cast<Family>(Settings::tabGroup(tab)))
                                                       : systemName(static_cast<ConsoleSystem>(std::clamp(tab, 0, kSystemCount - 1)));
    const std::string crumb = std::string(tr("Biblioteca")) + " · " + where;
    const ImVec2 cs = ImGui::CalcTextSize(crumb.c_str());
    d->AddText(ImVec2(tx + plumW + emuW + theme::px(24.0f), origin.y + (h - 4 - cs.y) * 0.5f), theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), crumb.c_str());
    // The doors, at the right end.
    const float bw1 = ImGui::CalcTextSize(tr("Herramientas")).x + ImGui::GetStyle().FramePadding.x * 2;
    const float bw2 = ImGui::CalcTextSize(romLoaded_ ? tr("Volver al juego") : tr("Inicio")).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetCursorScreenPos(ImVec2(origin.x + width - pad - bw1 - bw2 - ImGui::GetStyle().ItemSpacing.x, origin.y + (h - 4 - ImGui::GetFrameHeight()) * 0.5f));
    if (ImGui::Button(tr("Herramientas"))) libraryTools_ = !libraryTools_;
    if (libraryEnterTools_) {
        // Up from the first game: the pad's focus on the first item of the toolbar, which ImGui drives from here.
        libraryEnterTools_ = false;
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        GImGui->NavCursorVisible = GImGui->NavHighlightItemUnderNav = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(romLoaded_ ? tr("Volver al juego") : tr("Inicio"))) showLibrary_ = false;
    // B on the toolbar (with no drop-down to close first) gives the pad back to the games.
    if (libraryPadTools_ && !libraryEnterTools_ && !popupOpenBefore_ && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        libraryPadTools_ = false;
        ImGui::SetWindowFocus(nullptr);
        input_.ignoreHeld();
    }
    (void)out;
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + h + 4 + theme::px(10.0f)));
}

// The consoles' list: all, history, favourites, then each maker and its consoles, with their
// counts. The pad's L and R and the mouse change the one chosen.
void Ui::drawLibraryRail(const LibraryCounts& n) {
    // The consoles as a strip of plates across the top: Todos, Histórico, Favoritos, then each maker and
    // its consoles, with their icons and counts. It scrolls sideways, and keeps the chosen one in view.
    loadConsoleIcons();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float rowH = ImGui::GetTextLineHeight() + theme::px(14.0f);
    theme::beginChild("consolas", ImVec2(0, rowH + style.ScrollbarSize + theme::px(6.0f)), ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoBackground);
    ImDrawList* d = ImGui::GetWindowDrawList();
    bool first = true;
    for (const int tab : shownLibraryTabs(n)) {
        const int group = Settings::tabGroup(tab);
        const bool system = tab >= 0;
        const int count = tab == Settings::kTabAll ? n.all : tab == Settings::kTabHistory ? n.played
                          : tab == Settings::kTabFavorites ? n.favorites : group >= 0 ? n.group[group] : n.system[tab];
        const char* name = tab == Settings::kTabAll ? tr("Todos") : tab == Settings::kTabHistory ? tr("Histórico")
                           : tab == Settings::kTabFavorites ? tr("Favoritos")
                           : group >= 0 ? familyName(static_cast<Family>(group)) : systemName(static_cast<ConsoleSystem>(tab));
        const bool chosen = settings_.librarySystem == tab;
        const std::string num = std::to_string(count);
        const ConsoleIcon* icon = system ? &consoleIcons_[tab] : nullptr;
        const float ih = rowH - theme::px(12.0f);
        const float iw = icon && icon->texture && icon->height > 0 ? std::min(ih * 1.7f, ih * icon->width / icon->height) : 0.0f;
        const float pad = theme::px(10.0f);
        const float w = pad + (iw > 0 ? iw + theme::px(6.0f) : 0.0f) + ImGui::CalcTextSize(name).x + theme::px(10.0f) +
                        ImGui::CalcTextSize(num.c_str()).x + pad;
        if (!first) ImGui::SameLine(0.0f, theme::px(6.0f));
        first = false;
        ImGui::PushID(tab + 100);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##consola", ImVec2(w, rowH))) setLibraryTab(tab);
        if (chosen && railFor_ != tab) {
            railFor_ = tab;
            ImGui::SetScrollHereX(0.5f);
        }
        // A plate like the mock-up's: black frame, navy fill; the chosen one in red with the gold frame.
        // The console shown is red; the gold frame is the games' (where A acts), unless the
        // keyboard's Tab has brought the cursor here.
        const bool lit = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
        const ImVec2 q(at.x + w, at.y + rowH);
        d->AddRectFilled(at, q, IM_COL32(0, 0, 0, 255));
        d->AddRectFilled(ImVec2(at.x + 2, at.y + 2), ImVec2(q.x - 2, q.y - 2),
                         chosen ? theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)) : lit ? theme::tint(IM_COL32(0x2A, 0x3A, 0x8A, 255))
                                                                                    : theme::tint(IM_COL32(0x1A, 0x25, 0x52, 255)));
        if (focused) theme::focusFrame(d, ImVec2(at.x + 2, at.y + 2), ImVec2(q.x - 2, q.y - 2));
        else if (lit) theme::hoverFrame(d, ImVec2(at.x + 2, at.y + 2), ImVec2(q.x - 2, q.y - 2));
        float x = at.x + pad;
        const float ty = at.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f;
        if (iw > 0) {
            d->AddImage(static_cast<ImTextureID>(icon->texture), ImVec2(x, at.y + (rowH - ih) * 0.5f), ImVec2(x + iw, at.y + (rowH + ih) * 0.5f));
            x += iw + theme::px(6.0f);
        }
        d->AddText(ImVec2(x, ty), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), name);
        x += ImGui::CalcTextSize(name).x + theme::px(10.0f);
        d->AddText(ImVec2(x, ty), chosen ? theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)) : theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), num.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// The foot: what each button does here, as the pad's buttons.
void Ui::drawLibraryFoot() {
    const float h = (ImGui::GetTextLineHeight() + 2) * 2 + theme::px(30.0f);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x + 0.0f;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 winMin = ImGui::GetWindowPos();
    const float x0 = winMin.x, x1 = winMin.x + ImGui::GetWindowSize().x;
    (void)width;
    d->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1, origin.y + h + 400), theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
    d->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1, origin.y + 4), theme::tint(IM_COL32(0x3B, 0x4A, 0x8F, 0xFF)));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + theme::px(14.0f), origin.y + theme::px(12.0f)));
    ImGui::Indent(theme::px(14.0f));
    // The pad on the toolbar (up from the first row of games): what its buttons do there.
    if (libraryPadTools_) {
        theme::hint(tr("Cruceta: moverse por la barra   A: elegir o cambiar   B: volver a los juegos"));
        ImGui::Unindent(theme::px(14.0f));
        return;
    }
    const char* full = romLoaded_
                           ? tr("Flechas o cruceta: elegir   A o Intro: jugar   X, botón derecho o tecla de menú: trucos, opciones e instrumentos\n"
                                "B o Esc: volver al juego   L / R o RePág / AvPág: consola   Select o V: cuadrícula, lista o cajas 3D")
                           : tr("Flechas o cruceta: elegir   A o Intro: jugar   X, botón derecho o tecla de menú: trucos, opciones e instrumentos\n"
                                "Esc: cerrar   L / R o RePág / AvPág: consola   Select o V: cuadrícula, lista o cajas 3D");
    // Too narrow for the whole hints (in the theme's pad-button style they are wide): the essentials.
    const char* eol = std::strchr(full, '\n');
    if (ImGui::CalcTextSize(full, eol).x + theme::px(80.0f) > ImGui::GetWindowSize().x) {
        theme::hint(tr("A o Intro: jugar   X: opciones   B o Esc: volver\nL / R: consola   Select: vista"));
        ImGui::Unindent(theme::px(14.0f));
        return;
    }
    theme::hint(full);
    ImGui::Unindent(theme::px(14.0f));
}

const std::map<std::string, int>& Ui::gamesWithCheats() {
    const double now = ImGui::GetTime();
    if (cheatsRead_ >= 0 && now - cheatsRead_ < 2.0) return gamesWithCheats_;
    cheatsRead_ = now;
    gamesWithCheats_.clear();
    if (cheatsFolder_.empty()) return gamesWithCheats_;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(cheatsFolder_), ec)) {
        if (!e.is_regular_file(ec) || e.path().extension() != ".txt") continue;
        std::ifstream in(e.path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        int on = 0;
        for (const Cheat& c : parseCheats(text)) on += c.enabled && !c.code.empty();
        if (on > 0) gamesWithCheats_[e.path().stem().u8string()] = on;
    }
    return gamesWithCheats_;
}

bool Ui::loadLibraryBackground() {
    const std::string& file = settings_.libraryBackgroundImage;
    if (file == libraryBgLoaded_) return !libraryBgFailed_;
    libraryBgLoaded_ = file;
    libraryBgFailed_ = true;
    std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
    const std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    int w = 0, h = 0, n = 0;
    stbi_uc* rgba = data.empty() ? nullptr : stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &n, 4);
    if (!rgba || w <= 0 || h <= 0) {
        if (rgba) stbi_image_free(rgba);
        return false;
    }
    // A huge photo is shrunk (by whole steps, nearest pixel) to what a texture surely holds.
    int step = 1;
    while (w / step > 4096 || h / step > 4096) ++step;
    const int ow = w / step, oh = h / step;
    std::vector<uint32_t> pixels(static_cast<size_t>(ow) * oh);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x)
            std::memcpy(&pixels[static_cast<size_t>(y) * ow + x], rgba + (static_cast<size_t>(y) * step * w + x * step) * 4, 4);
    stbi_image_free(rgba);
    libraryBgTexture_ = Library::uploadTexture(libraryBgTexture_, pixels, ow, oh);
    libraryBgWidth_ = ow;
    libraryBgHeight_ = oh;
    libraryBgFailed_ = false;
    return true;
}

void Ui::drawLibraryBackground(ImVec2 min, ImVec2 max, bool imageOnly) {
    ImDrawList* d = imageOnly ? ImGui::GetBackgroundDrawList() : ImGui::GetWindowDrawList();
    const unsigned c = settings_.libraryBackgroundColor;
    if (!imageOnly) d->AddRectFilled(min, max, IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF));
    if (!settings_.libraryBackgroundIsImage || settings_.libraryBackgroundImage.empty() || !loadLibraryBackground()) return;
    // The picture fills the area keeping its shape: what is left over is cut, centred.
    const float aw = max.x - min.x, ah = max.y - min.y;
    if (aw <= 0 || ah <= 0) return;
    const float iw = static_cast<float>(libraryBgWidth_), ih = static_cast<float>(libraryBgHeight_);
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (iw * ah > ih * aw) {  // wider than the area: cut the sides
        const float keep = (aw / ah) * ih / iw;
        uv0.x = (1 - keep) * 0.5f;
        uv1.x = 1 - uv0.x;
    } else {  // taller: cut top and bottom
        const float keep = (ah / aw) * iw / ih;
        uv0.y = (1 - keep) * 0.5f;
        uv1.y = 1 - uv0.y;
    }
    const int alpha = std::clamp(settings_.libraryBackgroundOpacity, 0, 100) * 255 / 100;
    d->AddImage(static_cast<ImTextureID>(libraryBgTexture_), min, max, uv0, uv1, IM_COL32(255, 255, 255, alpha));
}

void Ui::chooseLibraryBackgroundImage() {
    const std::string& current = settings_.libraryBackgroundImage;
    const std::string start = current.empty() ? settings_.lastFolder : current.substr(0, current.find_last_of("/\\"));
    std::string chosen;
    browseFor_ = BrowseFor::LibraryBackground;
    const bool fullscreen = builtInBrowser();
    switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::Image, &chosen)) {
        case DialogResult::Chosen:
            settings_.libraryBackgroundImage = chosen;
            settings_.libraryBackgroundIsImage = true;
            pendingSave_ = true;
            break;
        case DialogResult::Cancelled: break;
        case DialogResult::Unavailable: browser_.open(start, Pick::Image); break;
    }
}

void Ui::drawLibraryViewMenu(int libraryView, UiActions& out) {
    if (ImGui::Button(tr("Vista..."))) ImGui::OpenPopup("vista");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("El panel de detalles, el tamaño de las carátulas y el fondo de la biblioteca."));
    if (!ImGui::BeginPopup("vista")) return;
    Settings& s = settings_;
    if (ImGui::Checkbox(tr("Detalles"), &s.libraryDetails)) out.settingsChanged = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Un panel a la derecha con la carátula, los datos y la descripción del juego elegido."));
    // The covers' size (in the grid and the carousel): smaller ones fit more to a row.
    if (libraryView == 0 || libraryView == 3) {
        ImGui::SetNextItemWidth(theme::px(200.0f));
        ImGui::SliderInt(tr("Tamaño de las carátulas"), &s.libraryCoverWidth, Settings::kMinCoverWidth, Settings::kMaxCoverWidth, "%d px",
                         ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
    }
    ImGui::SeparatorText(tr("Fondo"));
    drawLibraryBackgroundControls(out);
    ImGui::EndPopup();
}

// The background on its own, for Ajustes > Apariencia.
void Ui::drawLibraryBackgroundMenu(UiActions& out) {
    if (ImGui::Button(tr("Fondo..."))) ImGui::OpenPopup("fondo");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("El fondo de la biblioteca: un color o una imagen tuya."));
    if (!ImGui::BeginPopup("fondo")) return;
    drawLibraryBackgroundControls(out);
    ImGui::EndPopup();
}

// The library's background: a colour or an image of one's own, and how opaque it is.
void Ui::drawLibraryBackgroundControls(UiActions& out) {
    Settings& s = settings_;
    if (ImGui::RadioButton(tr("Color"), !s.libraryBackgroundIsImage)) {
        s.libraryBackgroundIsImage = false;
        out.settingsChanged = true;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton(tr("Imagen"), s.libraryBackgroundIsImage)) {
        if (s.libraryBackgroundImage.empty()) chooseLibraryBackgroundImage();
        else s.libraryBackgroundIsImage = true;
        out.settingsChanged = true;
    }
    float rgb[3] = {((s.libraryBackgroundColor >> 16) & 0xFF) / 255.0f, ((s.libraryBackgroundColor >> 8) & 0xFF) / 255.0f,
                    (s.libraryBackgroundColor & 0xFF) / 255.0f};
    if (ImGui::ColorEdit3(tr("Color de fondo"), rgb, ImGuiColorEditFlags_DisplayHex)) {
        auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
        s.libraryBackgroundColor = byte(rgb[0]) << 16 | byte(rgb[1]) << 8 | byte(rgb[2]);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
    if (s.libraryBackgroundIsImage)
        ImGui::TextDisabled("%s", tr("Se ve debajo de la imagen, más cuanto más transparente sea."));
    if (ImGui::SmallButton(tr("Color por defecto"))) {
        s.libraryBackgroundColor = Settings::kDefaultLibraryBackground;
        out.settingsChanged = true;
    }
    ImGui::Separator();
    if (ImGui::Button(tr("Elegir imagen..."))) chooseLibraryBackgroundImage();
    if (!s.libraryBackgroundImage.empty()) {
        ImGui::SameLine();
        if (ImGui::Button(tr("Quitar imagen"))) {
            s.libraryBackgroundImage.clear();
            s.libraryBackgroundIsImage = false;
            out.settingsChanged = true;
        }
        const std::string& f = s.libraryBackgroundImage;
        ImGui::TextDisabled("%s", f.substr(f.find_last_of("/\\") + 1).c_str());
        if (s.libraryBackgroundIsImage && !loadLibraryBackground())
            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.4f, 1.0f), "%s", tr("No se ha podido abrir esa imagen."));
    }
    ImGui::BeginDisabled(!s.libraryBackgroundIsImage);
    ImGui::SetNextItemWidth(theme::px(200));
    ImGui::SliderInt(tr("Opacidad"), &s.libraryBackgroundOpacity, 0, 100, "%d %%", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) out.settingsChanged = true;
    ImGui::EndDisabled();
}

void Ui::toggleMusicMode() {
    settings_.synth = !settings_.synth;
    pendingMusicMode_ = true;
    notify(settings_.synth ? tr("Música: sintetizador") : tr("Música: original"));
}

void Ui::toggleLevelMap() {
    if (levelMaps_.overlayShown()) {
        levelMaps_.closeOverlay();
        notify(tr("Mapa oculto"));
    } else {
        levelMaps_.openOverlay();
        notify(levelMaps_.detached() ? tr("Mapa en otra ventana") : tr("Mapa sobre el juego"));
    }
}

// The games as a carousel: the chosen one big in the middle, its neighbours smaller on either side,
// and its title under it. Left / Right (the arrows, the d-pad or the wheel) move along it.
void Ui::drawLibraryCarousel(const std::vector<size_t>& visible) {
    const auto& games = library_.games();
    libraryView_.columns = 1;  // up and down go one game too
    const int count = static_cast<int>(visible.size());
    if (count == 0) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y;
    const float labelH = ImGui::GetTextLineHeight() * 2.4f;
    // The chosen card's size: as tall as the room allows (the cover size slider scales it).
    const float scale = static_cast<float>(settings_.libraryCoverWidth) / 150.0f;
    float h = std::clamp((H - labelH) * 0.92f * std::min(1.0f, scale * 0.8f + 0.2f), theme::px(120.0f), theme::px(560.0f));
    float w = h / 1.4f;
    if (w * 1.2f > W) {
        w = W / 1.2f;
        h = w * 1.4f;
    }
    // The wheel and the pad go along it; a smooth glide to the chosen game.
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f) {
        libraryView_.selected = std::clamp(libraryView_.selected + (ImGui::GetIO().MouseWheel < 0 ? 1 : -1), 0, count - 1);
        libraryView_.selectedGame = visible[static_cast<size_t>(libraryView_.selected)];
    }
    const float target = static_cast<float>(libraryView_.selected);
    if (std::fabs(target - carouselAt_) > 8.0f) carouselAt_ = target;  // a far jump (another console): no long glide
    carouselAt_ += (target - carouselAt_) * std::min(1.0f, ImGui::GetIO().DeltaTime * 14.0f);
    if (std::fabs(target - carouselAt_) < 0.002f) carouselAt_ = target;
    const float midX = origin.x + W * 0.5f;
    const float midY = origin.y + (H - labelH) * 0.5f;
    const int from = std::max(0, static_cast<int>(std::floor(carouselAt_)) - 5), to = std::min(count - 1, static_cast<int>(std::ceil(carouselAt_)) + 5);
    // From the farthest in: the near ones over the far ones.
    std::vector<int> order;
    for (int i = from; i <= to; ++i) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return std::fabs(a - carouselAt_) > std::fabs(b - carouselAt_); });
    const std::map<std::string, int>& withMusic = gamesWithMusic();
    for (const int i : order) {
        const Library::Game& g = games[visible[static_cast<size_t>(i)]];
        const float d = static_cast<float>(i) - carouselAt_, ad = std::fabs(d);
        const float k = std::max(0.42f, 1.0f - 0.26f * ad);
        const float cw = w * k, ch = h * k;
        // The gap grows with the distance: close to the chosen card, then tighter.
        const float off = (ad <= 1.0f ? ad * (w * 0.5f + cw * 0.5f + theme::px(14.0f)) : (w * 0.5f + w * 0.74f * 0.5f + theme::px(14.0f)) + (ad - 1.0f) * cw * 0.62f);
        const float cx = midX + (d < 0 ? -off : off);
        if (cx + cw * 0.5f < origin.x || cx - cw * 0.5f > origin.x + W) continue;
        const ImVec2 a(cx - cw * 0.5f, midY - ch * 0.5f), b(a.x + cw, a.y + ch);
        const bool selected = i == libraryView_.selected;
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(a);
        // ImGui's own red highlight would show around the card: the frames below mark it.
        ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(0, 0, 0, 0));
        libraryItem(ImGui::Selectable("##juego", false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(cw, ch)), i);
        ImGui::PopStyleColor(3);
        // The file's path, only after the pointer rests on it (it covers the next card).
        const bool lit = ImGui::IsItemHovered();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s\n%s", systemName(g.system), g.path.c_str());
        // The card: a shadow, a black frame and the cover over it; the far ones a little dimmer.
        draw->AddRectFilled(ImVec2(a.x + 6, a.y + 6), ImVec2(b.x + 6, b.y + 6), IM_COL32(0, 0, 0, 140));
        draw->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
        const ImVec2 in0(a.x + 4, a.y + 4), in1(b.x - 4, b.y - 4);
        if (g.texture && g.height > 0) {
            const std::array<float, 4> r = BoxShelf::coverFrontRect(g.width, g.height, g.system);
            const float aspect = static_cast<float>(g.width) * (r[2] - r[0]) / (static_cast<float>(g.height) * (r[3] - r[1]));
            float iw = in1.x - in0.x, ih = iw / aspect;
            if (ih > in1.y - in0.y) {
                ih = in1.y - in0.y;
                iw = ih * aspect;
            }
            const ImVec2 p0(in0.x + (in1.x - in0.x - iw) * 0.5f, in1.y - ih);
            draw->AddImage(static_cast<ImTextureID>(g.texture), p0, ImVec2(p0.x + iw, p0.y + ih), ImVec2(r[0], r[1]), ImVec2(r[2], r[3]));
        } else {
            theme::drawPixelCover(draw, in0, in1, g.stem.c_str());
        }
        if (ad > 0.5f) draw->AddRectFilled(a, b, IM_COL32(0, 0, 0, static_cast<int>(std::min(150.0f, ad * 55.0f))));
        // The console's badge, and a star if it is a favourite, a note if its music is out.
        if (selected || ad < 1.5f) {
            const char* badge = systemName(g.system);
            ImVec2 size = ImGui::CalcTextSize(badge);
            size.x = std::min(size.x, cw - 14.0f);
            const ImVec2 b0(b.x - size.x - 12, a.y + 8);
            draw->AddRectFilled(b0, ImVec2(b0.x + size.x + 8, b0.y + size.y + 4), IM_COL32(0, 0, 0, 225));
            const ImVec4 clip(b0.x, b0.y, b0.x + size.x + 8, b0.y + size.y + 4);
            draw->AddText(nullptr, 0.0f, ImVec2(b0.x + 4, b0.y + 2), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), badge, nullptr, 0.0f, &clip);
            float sx = a.x + 8;
            const float s = std::clamp(cw * 0.12f, 14.0f, 24.0f);
            if (isFavorite(g)) {
                draw->AddRectFilled(ImVec2(sx, a.y + 8), ImVec2(sx + s, a.y + 8 + s), IM_COL32(20, 20, 24, 210), 4.0f);
                drawStar(draw, ImVec2(sx + s * 0.1f, a.y + 8 + s * 0.08f), s * 0.8f, kFavoriteColour);
                sx += s + 4;
            }
            if (withMusic.count(g.stem)) {
                draw->AddRectFilled(ImVec2(sx, a.y + 8), ImVec2(sx + s, a.y + 8 + s), IM_COL32(20, 20, 24, 210), 4.0f);
                drawMusicNote(draw, ImVec2(sx + s * 0.15f, a.y + 8 + s * 0.1f), s * 0.8f, IM_COL32(255, 214, 90, 255));
            }
        }
        if (selected)
            draw->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)), 0.0f, 0, 4.0f);
        else if (lit)
            draw->AddRect(a, b, IM_COL32(255, 255, 255, 170), 0.0f, 0, 2.0f);
        ImGui::PopID();
    }
    // Under the chosen one: its title, big and gold, and a line with the position.
    if (libraryView_.selected >= 0 && libraryView_.selected < count) {
        const Library::Game& g = games[visible[static_cast<size_t>(libraryView_.selected)]];
        needGlyphs(g.title);
        ImFont* title = theme::fonts().title;
        const std::string name = g.title;
        const float tw = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0.0f, name.c_str()).x;
        const float y = origin.y + H - labelH + ImGui::GetTextLineHeight() * 0.3f;
        const ImVec4 clip(origin.x + 8, y, origin.x + W - 8, y + title->FontSize + 6);
        draw->AddText(title, title->FontSize, ImVec2(origin.x + std::max(8.0f, (W - tw) * 0.5f), y), theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)),
                      name.c_str(), nullptr, 0.0f, &clip);
        const std::string where = trf("%d de %d", libraryView_.selected + 1, count);
        const float ww = ImGui::CalcTextSize(where.c_str()).x;
        draw->AddText(ImVec2(origin.x + (W - ww) * 0.5f, y + title->FontSize + theme::px(8.0f)), theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), where.c_str());
    }
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + H - 1));
    ImGui::Dummy(ImVec2(W, 1));
}

void Ui::drawLibraryGrid(const std::vector<size_t>& visible) {
    const auto& games = library_.games();
    const float coverW = static_cast<float>(settings_.libraryCoverWidth);
    // The cards are as tall as a cover of 1:1.4, unless only one console is shown: then
    // they take the shape of most of its covers (square for Game Boy, wide for a Lynx...),
    // and any cover of another shape is scaled down to fit it, with no big gaps around.
    float cardAspect = 1 / 1.4f;
    if (!visible.empty()) {
        bool one = true;
        std::map<int, std::vector<float>> bins;  // by aspect rounded to 0.05
        const ConsoleSystem first = games[visible.front()].system;
        for (const size_t i : visible) {
            const Library::Game& v = games[i];
            if (v.system != first) {
                one = false;
                break;
            }
            if (!v.texture || v.height <= 0) continue;
            const std::array<float, 4> r = BoxShelf::coverFrontRect(v.width, v.height, v.system);
            const float a = static_cast<float>(v.width) * (r[2] - r[0]) / (static_cast<float>(v.height) * (r[3] - r[1]));
            if (a > 0.25f && a < 4.0f) bins[static_cast<int>(std::lround(a / 0.05f))].push_back(a);
        }
        if (one && !bins.empty()) {
            const std::vector<float>* best = nullptr;
            for (const auto& b : bins)
                if (!best || b.second.size() > best->size()) best = &b.second;
            std::vector<float> m = *best;
            std::nth_element(m.begin(), m.begin() + static_cast<std::ptrdiff_t>(m.size() / 2), m.end());
            cardAspect = std::clamp(m[m.size() / 2], 0.5f, 2.0f);
        }
    }
    const float coverH = std::round(coverW / cardAspect);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float stripH = ImGui::GetTextLineHeight() * 2 + 8;  // the title, under the cover
    const ImVec2 card(coverW + 12, coverH + 12 + stripH);
    const float avail = ImGui::GetContentRegionAvail().x;
    const int cols = std::max(1, static_cast<int>((avail + style.ItemSpacing.x) / (card.x + style.ItemSpacing.x)));
    libraryView_.columns = cols;
    const std::map<std::string, int>& withMusic = gamesWithMusic();
    const std::map<std::string, int>& withCheats = gamesWithCheats();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int n = 0; n < static_cast<int>(visible.size()); ++n) {
        const Library::Game& g = games[visible[static_cast<size_t>(n)]];
        if (n % cols) ImGui::SameLine();
        ImGui::PushID(n);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const bool selected = n == libraryView_.selected;
        // ImGui's own red highlight would show around the card: the frames below mark it.
        ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(0, 0, 0, 0));
        libraryItem(ImGui::Selectable("##juego", selected, ImGuiSelectableFlags_AllowDoubleClick, card), n);
        ImGui::PopStyleColor(3);
        // The file's path, only after the pointer rests on it (it covers the next card).
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s\n%s", systemName(g.system), g.path.c_str());
        if (selected && libraryView_.scroll) {
            ImGui::SetScrollHereY(0.5f);
            libraryView_.scroll = false;
        }
        // The card: a navy plate with a black frame and a shadow to the lower right.
        const bool lit = ImGui::IsItemHovered();
        draw->AddRectFilled(ImVec2(pos.x + 5, pos.y + 5), ImVec2(pos.x + card.x + 3, pos.y + card.y + 3), IM_COL32(0, 0, 0, 150));
        draw->AddRectFilled(pos, ImVec2(pos.x + card.x, pos.y + card.y), IM_COL32(0, 0, 0, 255));
        draw->AddRectFilled(ImVec2(pos.x + 2, pos.y + 2), ImVec2(pos.x + card.x - 2, pos.y + card.y - 2),
                            theme::tint(IM_COL32(0x0B, 0x10, 0x30, 255)));
        // The cover, fitted into its box; a plain box with the console's name if there is none.
        const ImVec2 box(pos.x + 6, pos.y + 6);
        if (g.texture && g.height > 0) {
            // Of a whole sleeve (back, spine and front), only the front.
            const std::array<float, 4> r = BoxShelf::coverFrontRect(g.width, g.height, g.system);
            const float aspect = static_cast<float>(g.width) * (r[2] - r[0]) / (static_cast<float>(g.height) * (r[3] - r[1]));
            float w = coverW, h = coverW / aspect;
            if (h > coverH) {
                h = coverH;
                w = coverH * aspect;
            }
            const ImVec2 a(box.x + (coverW - w) * 0.5f, box.y + (coverH - h));
            draw->AddImage(static_cast<ImTextureID>(g.texture), a, ImVec2(a.x + w, a.y + h), ImVec2(r[0], r[1]), ImVec2(r[2], r[3]));
        } else {
            theme::drawPixelCover(draw, box, ImVec2(box.x + coverW, box.y + coverH), g.stem.c_str());
            if (g.cover == Library::Cover::Pending) {
                const ImVec2 size = ImGui::CalcTextSize("...");
                draw->AddText(ImVec2(box.x + (coverW - size.x) * 0.5f, box.y + coverH - size.y - 6), IM_COL32_WHITE, "...");
            }
        }
        // A note at the top left: its music has been taken out (Sacar canciones).
        if (withMusic.count(g.stem)) {
            const float s = std::clamp(coverW * 0.16f, 16.0f, 26.0f);
            const ImVec2 b0(box.x + 4, box.y + 4);
            draw->AddRectFilled(b0, ImVec2(b0.x + s, b0.y + s), IM_COL32(20, 20, 24, 210), 4.0f);
            drawMusicNote(draw, ImVec2(b0.x + s * 0.15f, b0.y + s * 0.1f), s * 0.8f, IM_COL32(255, 214, 90, 255));
        }
        // A bolt next to it: the game has cheats on, which apply when it is opened.
        if (const auto c = withCheats.find(g.stem); c != withCheats.end()) {
            const float s = std::clamp(coverW * 0.16f, 16.0f, 26.0f);
            const ImVec2 b0(box.x + 4 + (withMusic.count(g.stem) ? s + 4 : 0), box.y + 4);
            draw->AddRectFilled(b0, ImVec2(b0.x + s, b0.y + s), IM_COL32(20, 20, 24, 210), 4.0f);
            drawCheatIcon(draw, ImVec2(b0.x + s * 0.12f, b0.y + s * 0.1f), s * 0.8f, kCheatColour);
            if (ImGui::IsMouseHoveringRect(b0, ImVec2(b0.x + s, b0.y + s)))
                ImGui::SetTooltip("%s", trf(c->second == 1 ? N_("%d truco activo") : N_("%d trucos activos"), c->second).c_str());
        }
        // A map after them: plumemu can read its levels (Mapas de niveles).
        if (hasLevelMaps(g.system, g.title, g.stem)) {
            const float s = std::clamp(coverW * 0.16f, 16.0f, 26.0f);
            const int before = (withMusic.count(g.stem) ? 1 : 0) + (withCheats.count(g.stem) ? 1 : 0);
            const ImVec2 b0(box.x + 4 + before * (s + 4), box.y + 4);
            draw->AddRectFilled(b0, ImVec2(b0.x + s, b0.y + s), IM_COL32(20, 20, 24, 210), 4.0f);
            drawMapIcon(draw, ImVec2(b0.x + s * 0.1f, b0.y + s * 0.1f), s * 0.8f, kMapColour);
            if (ImGui::IsMouseHoveringRect(b0, ImVec2(b0.x + s, b0.y + s)))
                ImGui::SetTooltip("%s", tr("Mapa de niveles: plumemu lee sus niveles enteros del juego"));
        }
        // A star in the cover's bottom right corner: one of the favourites.
        if (isFavorite(g)) {
            const float s = std::clamp(coverW * 0.18f, 18.0f, 30.0f);
            const ImVec2 b0(box.x + coverW - s - 4, box.y + coverH - s - 4);
            draw->AddRectFilled(b0, ImVec2(b0.x + s, b0.y + s), IM_COL32(20, 20, 24, 210), 4.0f);
            drawStar(draw, ImVec2(b0.x + s * 0.1f, b0.y + s * 0.08f), s * 0.8f, kFavoriteColour);
            if (ImGui::IsMouseHoveringRect(b0, ImVec2(b0.x + s, b0.y + s))) ImGui::SetTooltip("%s", tr("En favoritos"));
        }
        // On the "Todos" tab, a badge on every cover says which console, Mega Drive too.
        {
            const char* badge = systemName(g.system);
            ImVec2 size = ImGui::CalcTextSize(badge);
            size.x = std::min(size.x, coverW - 14.0f);  // a long name is cut to the cover
            const ImVec2 b0(box.x + coverW - size.x - 10, box.y + 4);
            const ImU32 colour = IM_COL32(0, 0, 0, 225);
            draw->AddRectFilled(b0, ImVec2(b0.x + size.x + 8, b0.y + size.y + 4), colour, 3.0f);
            const ImVec4 badgeClip(b0.x, b0.y, b0.x + size.x + 8, b0.y + size.y + 4);
            draw->AddText(nullptr, 0.0f, ImVec2(b0.x + 4, b0.y + 2), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), badge, nullptr, 0.0f, &badgeClip);
        }
        // The title on a dark strip under the cover, two lines cut to the card's width.
        const ImVec2 s0(box.x, box.y + coverH), s1(box.x + coverW, box.y + coverH + stripH);
        draw->AddRectFilled(s0, s1, IM_COL32(0, 0, 0, 205));
        const ImVec4 clip(s0.x, s0.y, s1.x, s1.y);
        draw->AddText(nullptr, 0.0f, ImVec2(s0.x + 4, s0.y + 4), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), g.title.c_str(), nullptr,
                      coverW - 8, &clip);
        // The chosen one has the gold frame; the one under the pointer, a light one.
        if (selected)
            draw->AddRect(ImVec2(pos.x + 2, pos.y + 2), ImVec2(pos.x + card.x - 2, pos.y + card.y - 2), theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)),
                          0.0f, 0, 4.0f);
        else if (lit)
            draw->AddRect(ImVec2(pos.x, pos.y), ImVec2(pos.x + card.x, pos.y + card.y), IM_COL32(255, 255, 255, 170), 0.0f, 0, 2.0f);
        ImGui::PopID();
    }

}

// The games' boxes on a shelf in 3D: a click (or A) takes one out, a second its cartridge
// and a third puts that into the console to play; dragging turns what is out, or moves
// along the shelf, and the wheel zooms.
void Ui::drawLibraryBoxes(const std::vector<size_t>& visible) {
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (visible.empty() || size.x < 16 || size.y < 16) return;
    if (!shelf_) {
        shelf_ = std::make_unique<BoxShelf>();
        shelf_->loadConsoleModels(modelFolders_);
    }
    if (boxesPose_) {
        shelf_->pose(boxesPose_);
        boxesPose_ = 0;
    }
    const auto& games = library_.games();
    std::vector<BoxShelf::Item> items;
    items.reserve(visible.size());
    for (size_t i : visible) {
        const Library::Game& g = games[i];
        items.push_back({g.texture, g.width, g.height, g.system, g.label, g.labelWidth, g.labelHeight, false, g.tinted,
                         {g.tint[0], g.tint[1], g.tint[2]}, {g.edge[0], g.edge[1], g.edge[2]}});
    }
    // The chosen game's manual, from what ScreenScraper downloaded of it.
    const int chosen = libraryView_.selected;
    if (chosen >= 0 && chosen < static_cast<int>(visible.size())) {
        const Library::Game& g = games[visible[static_cast<size_t>(chosen)]];
        const double now = ImGui::GetTime();
        if (g.path != manualFor_ || now - manualChecked_ > 3.0) {
            manualFor_ = g.path;
            manualChecked_ = now;
            const std::string dir = scraper_.gameFolder({g.path, g.stem, g.title, g.tags, g.system});
            std::error_code ec;
            manualFile_ = !dir.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(dir + "manual.pdf"), ec)
                              ? dir + "manual.pdf" : std::string();
        }
        items[static_cast<size_t>(chosen)].manual = !manualFile_.empty();
        // Opened with the box, so that its cover is in the lid.
        const BoxShelf::Stage stage = shelf_->stage();
        if (stage == BoxShelf::Stage::Cartridge || stage == BoxShelf::Stage::Manual) manual_.open(manualFile_);
        manual_.update();
        int first = 0, last = 0;
        shelf_->manualPages(&first, &last);
        manual_.want(first, last);
        std::vector<BoxShelf::Page> pages;
        if (manual_.path() == manualFile_ && manual_.pageCount() > 0) {
            pages.resize(static_cast<size_t>(manual_.pageCount()));
            for (int i = 0; i < manual_.pageCount(); ++i) {
                const ManualReader::Page p = manual_.page(i);
                pages[static_cast<size_t>(i)] = {p.texture, p.width, p.height};
            }
        }
        shelf_->setManual(std::move(pages));
    }
    // Drawn at twice the window's pixels and shrunk, for smooth edges.
    const ImGuiIO& io = ImGui::GetIO();
    float scale = 2.0f * std::max(1.0f, io.DisplayFramebufferScale.x);
    scale = std::min(scale, 4096.0f / std::max(size.x, size.y));
    const unsigned int texture = shelf_->render(items, libraryView_.selected, static_cast<int>(size.x * scale),
                                                static_cast<int>(size.y * scale), io.DeltaTime);
    const ImVec2 pos = ImGui::GetCursorScreenPos(), end(pos.x + size.x, pos.y + size.y);
    ImGui::InvisibleButton("cajas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddImage(static_cast<ImTextureID>(texture), pos, end, ImVec2(0, 1), ImVec2(1, 0));
    const int count = static_cast<int>(visible.size());
    libraryView_.columns = shelf_->columns();
    // A press that moves is a drag; one that lets go where it was, a click.
    const ImVec2 m = ImGui::GetMousePos();
    const float x = (m.x - pos.x) / size.x, y = (m.y - pos.y) / size.y;
    if (ImGui::IsItemActivated()) boxesDragged_ = false;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {
        boxesDragged_ = true;
        shelf_->drag(io.MouseDelta.x / size.x, io.MouseDelta.y / size.y);
    }
    if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !boxesDragged_ && ImGui::IsItemHovered()) {
        const int n = shelf_->click(x, y);
        if (n >= 0) libraryView_.selected = n;
    }
    if (ImGui::IsItemHovered()) {
        if (!ImGui::IsItemActive() && shelf_->hover(x, y) != BoxShelf::Target::None) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (io.MouseWheel != 0) shelf_->zoom(io.MouseWheel);
    }
    // The pad's right stick zooms too: up comes closer, down steps back, about three of the
    // wheel's steps a second at full tilt.
    if (rightStickY_ != 0) shelf_->zoom(-rightStickY_ * 3.0f * io.DeltaTime);
    // The left stick turns the box or cartridge out every way, up to 180 degrees a second:
    // pushed up its top goes away, as when dragging up.
    if (leftStickX_ != 0 || leftStickY_ != 0) shelf_->turn(leftStickX_ * 180.0f * io.DeltaTime, leftStickY_ * 180.0f * io.DeltaTime);
    libraryItem(false, libraryView_.selected);  // the right button opens the game's menu
    if (shelf_->takeLaunch()) libraryView_.load = libraryView_.selected;
    // The chosen game's name under the boxes, and what to do next.
    if (libraryView_.selected >= 0 && libraryView_.selected < count) {
        const Library::Game& g = games[visible[static_cast<size_t>(libraryView_.selected)]];
        const char* hint = "";
        switch (shelf_->stage()) {
            case BoxShelf::Stage::Shelf: hint = tr("Clic o A: sacar la caja   Rueda o stick derecho: zoom   Arrastrar o flechas: moverse"); break;
            case BoxShelf::Stage::Box: hint = tr("Arrastrar o stick izquierdo: girarla   Rueda o stick derecho: zoom   Clic en la caja o A: sacar el cartucho   Clic fuera o B: devolverla"); break;
            case BoxShelf::Stage::Cartridge:
                hint = !manualFile_.empty() ? tr("Clic en el cartucho o A: jugar   Clic en el manual o flecha izquierda: leerlo   Stick izquierdo: girarlo   Rueda o stick derecho: zoom   B: guardarlo")
                                            : tr("Arrastrar o stick izquierdo: girarlo   Rueda o stick derecho: zoom   Clic en el cartucho o A: jugar   Clic fuera o B: guardarlo");
                break;
            case BoxShelf::Stage::Manual:
                hint = !manual_.error().empty() ? manual_.error().c_str()
                       : manual_.pageCount() < 0 ? tr("Abriendo el manual...")
                                                 : tr("Clic en una página o flechas: pasar páginas   Rueda: zoom   Arrastrar: moverse   B: cerrarlo");
                break;
            case BoxShelf::Stage::Console: break;
        }
        const float line = ImGui::GetTextLineHeightWithSpacing();
        // With cheats on, a bolt before the name and how many after it.
        const auto cheats = gamesWithCheats().find(g.stem);
        const bool withCheats = cheats != gamesWithCheats().end();
        const std::string title = withCheats ? g.title + "   (" +
                                                   trf(cheats->second == 1 ? N_("%d truco activo") : N_("%d trucos activos"), cheats->second) + ")"
                                             : g.title;
        const float icon = withCheats ? ImGui::GetTextLineHeight() + 6 : 0;
        const ImVec2 h = ImGui::CalcTextSize(hint);
        ImVec2 t = ImGui::CalcTextSize(title.c_str());
        t.x += icon;
        const float cx = (pos.x + end.x) * 0.5f, y = end.y - line * 2 - 10;
        draw->AddRectFilled(ImVec2(cx - std::max(t.x, h.x) * 0.5f - 12, y - 6), ImVec2(cx + std::max(t.x, h.x) * 0.5f + 12, end.y - 4),
                            IM_COL32(0, 0, 0, 150), 6.0f);
        if (withCheats) drawCheatIcon(draw, ImVec2(cx - t.x * 0.5f, y), ImGui::GetTextLineHeight(), kCheatColour);
        draw->AddText(ImVec2(cx - t.x * 0.5f + icon, y), ImGui::GetColorU32(ImGuiCol_Text), title.c_str());
        draw->AddText(ImVec2(cx - h.x * 0.5f, y + line), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
    }
}

// The chosen game: its cover, a button to play it, libretro-database's data, and
// ScreenScraper's screenshot and description.
void Ui::drawLibraryDetails(const std::vector<size_t>& visible) {
    const int n = libraryView_.selected;
    if (n < 0 || n >= static_cast<int>(visible.size())) {
        gameInfo_.show({}, {}, {}, ConsoleSystem::MegaDrive);
        ImGui::TextDisabled("%s", tr("Elige un juego para ver sus datos."));
        return;
    }
    const Library::Game& g = library_.games()[visible[static_cast<size_t>(n)]];
    gameInfo_.show(g.path, g.stem, g.title, g.system);
    const GameInfo::Sheet& sheet = gameInfo_.sheet();
    const float width = ImGui::GetContentRegionAvail().x;
    // The cover takes at most 40% of the panel's height, so the data shows below it.
    const float coverMax = std::clamp(ImGui::GetContentRegionAvail().y * 0.4f, 140.0f, 320.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    needGlyphs(g.title);
    ImGui::PushFont(theme::fonts().title);
    ImGui::SetWindowFontScale(1.25f);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)));
    ImGui::TextWrapped("%s", g.title.c_str());
    ImGui::PopStyleColor();
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", g.path.c_str());

    // An image fitted into the panel's width and at most `maxH` tall, centred.
    // From `u0` across: a whole sleeve shows only its front.
    // `r` the part of it shown (u0, v0, u1, v1).
    auto image = [&](unsigned int texture, int w, int h, float maxH, std::array<float, 4> r = {0, 0, 1, 1}) {
        const float aspect = static_cast<float>(w) * (r[2] - r[0]) / (static_cast<float>(h) * (r[3] - r[1]));
        float iw = width, ih = width / aspect;
        if (ih > maxH) {
            ih = maxH;
            iw = maxH * aspect;
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - iw) * 0.5f);
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(iw, ih), ImVec2(r[0], r[1]), ImVec2(r[2], r[3]));
    };
    ImGui::Spacing();
    if (g.texture && g.width > 0 && g.height > 0) {
        image(g.texture, g.width, g.height, coverMax, BoxShelf::coverFrontRect(g.width, g.height, g.system));
    } else {
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const float h = std::min(width * 1.4f, coverMax);
        theme::drawPixelCover(draw, a, ImVec2(a.x + width, a.y + h), g.stem.c_str());
        ImGui::Dummy(ImVec2(width, h));
    }
    // The data, as the mock's sheet: a blue label and its value, a row each.
    ImGui::Spacing();
    {
        const GameDetails* d = gameInfo_.details(g.system, g.stem);
        const std::string genres = genresText(visible[static_cast<size_t>(n)]);
        const std::string console = std::string(systemName(g.system)) + (g.tags.empty() ? "" : " · " + g.tags);
        std::vector<std::pair<const char*, std::string>> rows = {{N_("Consola"), console}};
        if (d) {
            rows.push_back({N_("Año"), d->year});
            rows.push_back({N_("Jugadores"), d->players});
            rows.push_back({N_("Desarrolladora"), d->developer});
            rows.push_back({N_("Distribuidora"), d->publisher});
        }
        // The labels' column as wide as the widest from the first frame: fitted only after
        // one, the values would wrap a letter per line until then.
        float labels = ImGui::CalcTextSize(tr("Género")).x;
        for (const auto& row : rows)
            if (!row.second.empty()) labels = std::max(labels, ImGui::CalcTextSize(tr(row.first)).x);
        const ImVec4 blue = ImGui::ColorConvertU32ToFloat4(theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)));
        if (ImGui::BeginTable("datos", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("##campo", ImGuiTableColumnFlags_WidthFixed, labels + ImGui::GetStyle().ItemSpacing.x);
            ImGui::TableSetupColumn("##valor", ImGuiTableColumnFlags_WidthStretch);
            for (const auto& [label, value] : rows) {
                if (value.empty()) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(blue, "%s", tr(label));
                ImGui::TableNextColumn();
                if (label == rows[0].first) {
                    // The console's icon, when it has been downloaded, before its name.
                    loadConsoleIcons();
                    const ConsoleIcon& icon = consoleIcons_[static_cast<int>(g.system)];
                    if (icon.texture && icon.width > 0 && icon.height > 0) {
                        const float ih = ImGui::GetTextLineHeight() * 1.5f;
                        const float iw = std::min(ih * 1.7f, ih * icon.width / icon.height);
                        ImGui::Image(static_cast<ImTextureID>(icon.texture), ImVec2(iw, ih));
                        ImGui::SameLine();
                    }
                }
                ImGui::TextWrapped("%s", value.c_str());
            }
            // Its genres, from ScreenScraper's sheet or by hand, and the button to change them.
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(blue, "%s", tr("Género"));
            ImGui::TableNextColumn();
            if (!genres.empty()) {
                needGlyphs(genres);
                ImGui::TextWrapped("%s", genres.c_str());
            }
            if (ImGui::SmallButton(genres.empty() ? tr("Ponerle géneros...") : tr("Cambiar..."))) openGenreEditor(visible[static_cast<size_t>(n)]);
            ImGui::EndTable();
        }
        if (!d && gameInfo_.detailsBusy()) ImGui::TextDisabled("%s", tr("Descargando los datos de los juegos..."));
    }
    ImGui::Spacing();
    // The chips, as the mock-up's: Mapas, Música, Medios and Vídeo, each when the game has it.
    {
        const double now = ImGui::GetTime();
        if (g.path != videoFor_ || now - videoChecked_ > 3.0) {
            videoFor_ = g.path;
            videoChecked_ = now;
            const std::string dir = scraper_.gameFolder({g.path, g.stem, g.title, g.tags, g.system});
            std::error_code ec;
            videoFile_ = !dir.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(dir + "video.mp4"), ec)
                             ? dir + "video.mp4" : std::string();
        }
        const float right = ImGui::GetCursorScreenPos().x + width;
        bool first = true;
        auto chip = [&](const char* label, const char* tip) {
            const float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
            if (!first && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w <= right) ImGui::SameLine();
            first = false;
            const bool pressed = ImGui::Button(label);
            if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
            return pressed;
        };
        if (hasLevelMaps(g.system, g.title, g.stem) &&
            chip(tr("Mapas"), tr("plumemu lee sus niveles enteros del juego: lo abre con el mapa encima,\ncentrado en ti. Se muestra u oculta con N."))) {
            libraryView_.load = n;
            libraryView_.loadWithMap = true;
        }
        if (gamesWithMusic().count(g.stem) && chip(tr("Música"), tr("Sus canciones, en el Editor de instrumentos."))) detailAction_ = 3;
        if (chip(tr("Medios (L2)"), tr("Carátulas, imágenes, vídeos y demás que se han descargado\nde ScreenScraper, y descargar lo que falte."))) openMedia(visible[static_cast<size_t>(n)]);
        if (!videoFile_.empty() && chip(tr("Vídeo (R2)"), tr("Reproduce el vídeo descargado de ScreenScraper"))) playVideo(videoFile_, g.title);
    }
    ImGui::Spacing();
    // JUGAR, big and red with its triangle, then Favorito and Trucos side by side.
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = std::floor(ImGui::GetFrameHeight() * 1.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, (h - ImGui::GetTextLineHeight()) * 0.5f));
        if (theme::primaryButton(tr("Jugar"), width)) libraryView_.load = n;
        ImGui::PopStyleVar();
        const float t = h * 0.3f;
        draw->AddTriangleFilled(ImVec2(at.x + h * 0.5f, at.y + h * 0.5f - t), ImVec2(at.x + h * 0.5f, at.y + h * 0.5f + t),
                                ImVec2(at.x + h * 0.5f + t * 1.6f, at.y + h * 0.5f), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)));
    }
    {
        const float gap = ImGui::GetStyle().ItemSpacing.x, half = (width - gap) * 0.5f;
        const bool favorite = isFavorite(g);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetFrameHeight();
        if (favorite) ImGui::PushStyleColor(ImGuiCol_Button, theme::tint(IM_COL32(0x8A, 0x6A, 0x10, 255)));
        if (ImGui::Button("##favorito", ImVec2(half, 0))) {
            settings_.setFavorite(g.path, !favorite);
            pendingSave_ = true;
        }
        if (favorite) ImGui::PopStyleColor();
        const char* label = tr("Favorito");
        const float s = h * 0.55f, tw = ImGui::CalcTextSize(label).x;
        const float x0 = at.x + (half - (s + 6.0f + tw)) * 0.5f;
        drawStar(draw, ImVec2(x0, at.y + (h - s) * 0.5f), s, favorite ? kFavoriteColour : IM_COL32(150, 150, 160, 255));
        draw->AddText(ImVec2(x0 + s + 6.0f, at.y + (h - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", favorite ? tr("Quitar de favoritos") : tr("Añadir a favoritos"));
        ImGui::SameLine();
        if (ImGui::Button(tr("Trucos"), ImVec2(half, 0))) detailAction_ = 1;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tr("Se aplican al abrir el juego. Se cambian en Trucos..., en el menú del juego."));
    }
    if (const auto c = gamesWithCheats().find(g.stem); c != gamesWithCheats().end()) {
        ImGui::TextDisabled("%s", trf(c->second == 1 ? N_("%d truco activo") : N_("%d trucos activos"), c->second).c_str());
    }
    ImGui::Spacing();

    if (sheet.snap && sheet.width > 0 && sheet.height > 0) {
        ImGui::Spacing();
        image(sheet.snap, sheet.width, sheet.height, coverMax);
    }

    ImGui::Spacing();
    ImGui::SeparatorText(tr("Descripción"));
    const std::map<std::string, int>& withMusic = gamesWithMusic();
    if (const auto music = withMusic.find(g.stem); music != withMusic.end()) {
        const int songs = music->second;
        const float s = ImGui::GetTextLineHeight();
        drawMusicNote(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), s, IM_COL32(255, 214, 90, 255));
        ImGui::Dummy(ImVec2(s, s));
        ImGui::SameLine();
        ImGui::TextWrapped("%s", trf(songs == 1 ? N_("Música sacada: %d canción, en el Editor de instrumentos.")
                                               : N_("Música sacada: %d canciones, en el Editor de instrumentos."),
                                     songs).c_str());
        ImGui::Spacing();
    }
    if (sheet.busy) {
        ImGui::TextDisabled("...");
        return;
    }
    if (!sheet.description.empty()) {
        needGlyphs(sheet.description);
        ImGui::TextWrapped("%s", sheet.description.c_str());
        ImGui::Spacing();
        ImGui::TextDisabled("%s", tr("Fuente: ScreenScraper"));
    } else {
        ImGui::TextWrapped("%s", sheet.status.c_str());
        if (!sheet.known && ImGui::Button(tr("Descargar de ScreenScraper"))) startMedia(visible[static_cast<size_t>(n)], 1);
    }
}

void Ui::chooseCoverImage(size_t game, CoverImage kind) {
    const auto& games = library_.games();
    if (game >= games.size()) return;
    coverImageFor_ = games[game].path;
    coverImageKind_ = kind;
    const std::string start = coverImageFor_.substr(0, coverImageFor_.find_last_of("/\\"));
    std::string chosen;
    browseFor_ = BrowseFor::CoverImage;
    const bool fullscreen = builtInBrowser();
    switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::Image, &chosen)) {
        case DialogResult::Chosen: useCoverImage(chosen); break;
        case DialogResult::Cancelled: break;
        case DialogResult::Unavailable: browser_.open(start, Pick::Image); break;
    }
}

// The game is found again by its path: the library may have been scanned meanwhile.
void Ui::useCoverImage(const std::string& file) {
    const auto& games = library_.games();
    for (size_t i = 0; i < games.size(); ++i)
        if (games[i].path == coverImageFor_) {
            std::string error;
            const bool label = coverImageKind_ == CoverImage::Label;
            if (!(label ? library_.labelFromFile(i, file, &error) : library_.coverFromFile(i, file, &error))) {
                if (!error.empty()) showError(error);
                break;
            }
            // A whole sleeve is told apart by its shape: much wider than tall.
            if (coverImageKind_ == CoverImage::Sleeve) {
                int w = 0, h = 0, channels = 0;
                std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
                const std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (stbi_info_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &channels) &&
                    BoxShelf::coverFront(w, h, games[i].system) <= 0 &&
                    !BoxShelf::coverTurned(w, h, games[i].system))
                    notify(tr("Esa imagen no es una portada completa (contraportada, lomo y portada): se usa como portada."));
            }
            break;
        }
    coverImageFor_.clear();
}

// The Mega CD BIOS of each region, the PC Engine CD's System Card, the Lynx's boot ROM and
// the Game Boy Advance's BIOS. plumemu cannot include them: they are Sega's, NEC's, Atari's
// and Nintendo's.
void Ui::drawBios(UiActions& out) {
    // As tall as what it holds, but never taller than the window (it scrolls then).
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(theme::px(680), view->Size.x - 20), 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::max(theme::px(200), view->Size.y - 40)));
    ImGui::SetNextWindowPos(ImVec2(view->Pos.x + view->Size.x * 0.5f, view->Pos.y + view->Size.y * 0.5f), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!theme::beginScreen(tr("BIOS"), &showBios_)) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowAppearing()) {  // the files may have changed meanwhile
        biosChecked_.clear();
        systemCardChecked_.clear();
        biosFileChecked_.clear();
        neoGeoBiosChecked_.clear();
    }
    ImGui::TextWrapped("%s", tr("El Mega CD necesita la BIOS de la consola para arrancar los discos, y plumemu no la "
                       "incluye. Indica dónde tienes la de cada región (un archivo de 128 KB, como "
                       "bios_CD_U.bin); cada disco usa la de su región."));
    ImGui::Spacing();
    static const char* regionNames[3] = {N_("Japón (Mega-CD)"), N_("EE. UU. (Sega CD)"), N_("Europa (Mega-CD)")};
    static const plumsg::Region regions[3] = {plumsg::Region::JapanNtsc, plumsg::Region::UsaNtsc, plumsg::Region::EuropePal};
    if (ImGui::BeginTable("bios", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(tr("Región"), ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn(tr("Archivo"));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < 3; ++i) {
            std::string& path = settings_.cdBios[static_cast<size_t>(i)];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(tr(regionNames[i]));
            ImGui::TableNextColumn();
            if (path.empty()) {
                ImGui::TextDisabled("%s", tr("Sin elegir"));
            } else {
                ImGui::TextUnformatted(fileName(path).c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
                auto checked = biosChecked_.find(path);
                if (checked == biosChecked_.end()) checked = biosChecked_.emplace(path, identifyCdBiosFile(path)).first;
                const BiosInfo& info = checked->second;
                if (!info.valid) {
                    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), tr("No parece una BIOS: %s"), info.problem.c_str());
                } else if (info.region != plumsg::Region::Auto && info.region != regions[i]) {
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%s", tr("Parece de otra región"));
                } else {
                    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), tr("Correcta%s%s"), info.name.empty() ? "" : ": ",
                                       info.name.c_str());
                }
            }
            ImGui::TableNextColumn();
            if (ImGui::Button(tr("Elegir..."))) {
                biosSlot_ = i;
                browseFor_ = BrowseFor::CdBios;
                std::string start = path.empty() ? (settings_.libraryFolders.empty() ? settings_.lastFolder
                                                                                     : settings_.libraryFolders[0])
                                                 : path.substr(0, path.find_last_of("/\\"));
                std::string chosen;
                const bool fullscreen = builtInBrowser();
                switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
                    case DialogResult::Chosen:
                        path = chosen;
                        out.settingsChanged = true;
                        break;
                    case DialogResult::Cancelled: break;
                    case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
                }
            }
            if (!path.empty()) {
                ImGui::SameLine();
                if (ImGui::Button(tr("Quitar"))) {
                    path.clear();
                    out.settingsChanged = true;
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(settings_.libraryFolders.empty());
    if (ImGui::Button(tr("Buscar en las carpetas de la biblioteca"))) {
        const std::array<std::string, 3> found = findCdBios(settings_.libraryFolders);
        int added = 0;
        for (size_t i = 0; i < 3; ++i)
            if (!found[i].empty() && found[i] != settings_.cdBios[i]) {
                settings_.cdBios[i] = found[i];
                ++added;
            }
        if (added) out.settingsChanged = true;
        const int total = static_cast<int>(!found[0].empty()) + !found[1].empty() + !found[2].empty();
        biosStatus_ = total == 0 ? std::string(tr("No se ha encontrado ninguna BIOS del Mega CD en esas carpetas."))
                                 : trf("Encontradas %d de 3.", total);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tr("Busca archivos de 128 KB con la cabecera de la BIOS del Mega CD en las carpetas\n"
                          "de la biblioteca y sus subcarpetas, y elige una para cada región."));
    if (!biosStatus_.empty()) {
        ImGui::SameLine();
        ImGui::TextUnformatted(biosStatus_.c_str());
    }
    drawSystemCard(out);
    drawLynxBoot(out);
    drawNeoGeoBios(out);
    drawGbaBios(out);
    drawColecoBios(out);
    draw5200Bios(out);
    drawVectrexBios(out);
    ImGui::End();
}

// The PC Engine CD's: a System Card, a HuCard image the discs boot from.
void Ui::drawSystemCard(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("PC Engine CD"));
    ImGui::TextWrapped("%s", tr("Los discos de PC Engine CD arrancan con la System Card, que plumemu tampoco incluye. Usa "
                       "la 3.0 (o la Super System Card): sirve para todos los discos, también los de Super CD-ROM², "
                       "y es la que hace falta para los de la Arcade Card."));
    std::string& path = settings_.pceSystemCard;
    ImGui::PushID("systemcard");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("System Card"));
    ImGui::SameLine();
    if (path.empty()) {
        ImGui::TextDisabled("%s", tr("Sin elegir"));
    } else {
        ImGui::TextUnformatted(fileName(path).c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        auto checked = systemCardChecked_.find(path);
        if (checked == systemCardChecked_.end()) {
            std::vector<uint8_t> card;
            std::string why;
            if (plumpce::readGameFile(path, card, &why) && card.size() < 0x20000) why = tr("es demasiado pequeña");
            checked = systemCardChecked_.emplace(path, why).first;
        }
        ImGui::SameLine();
        if (!checked->second.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), tr("No parece una System Card: %s"), checked->second.c_str());
        else
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", tr("Correcta"));
    }
    if (ImGui::Button(tr("Elegir..."))) {
        biosSlot_ = kSystemCardSlot;
        browseFor_ = BrowseFor::CdBios;
        std::string start = path.empty() ? (settings_.libraryFolders.empty() ? settings_.lastFolder : settings_.libraryFolders[0])
                                         : path.substr(0, path.find_last_of("/\\"));
        std::string chosen;
        const bool fullscreen = builtInBrowser();
        switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
            case DialogResult::Chosen:
                path = chosen;
                out.settingsChanged = true;
                break;
            case DialogResult::Cancelled: break;
            case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
        }
    }
    if (!path.empty()) {
        ImGui::SameLine();
        if (ImGui::Button(tr("Quitar"))) {
            path.clear();
            out.settingsChanged = true;
        }
    }
    ImGui::PopID();
}

// The Lynx's: its boot ROM, which checks a cartridge and starts it.
void Ui::drawLynxBoot(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Atari Lynx"));
    ImGui::TextWrapped("%s", tr("Los cartuchos de la Lynx (.lnx) arrancan con la ROM de arranque de la consola "
                       "(lynxboot.img, 512 bytes), que plumemu tampoco incluye."));
    drawBiosFile(out, "lynxboot", tr("ROM de arranque"), settings_.lynxBoot, kLynxBootSlot, plumatari::Lynx::kBiosSize,
                 tr("no tiene 512 bytes"), tr("No parece la ROM de arranque: %s"));
}

// The Game Boy Advance's: its BIOS, which shows the logo and then starts the cartridge.
// Without it the games start all the same, and plumemu answers the calls to it.
void Ui::drawGbaBios(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Game Boy Advance"));
    ImGui::TextWrapped("%s", tr("Con la BIOS de la Game Boy Advance (gba_bios.bin, 16 KB) los juegos arrancan con el logo "
                       "de la consola, como en ella. Sin la BIOS arrancan igual: plumemu hace lo que ella haría."));
    drawBiosFile(out, "gbabios", tr("BIOS"), settings_.gbaBios, kGbaBiosSlot, 0x4000, tr("no tiene 16 KB"),
                 tr("No parece una BIOS: %s"));
}

// The ColecoVision's: Coleco's BIOS, which shows its screen and then starts the cartridge.
// Without one the games do not start (nearly all of them call it).
void Ui::drawColecoBios(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("ColecoVision"));
    ImGui::TextWrapped("%s", tr("Los cartuchos de ColecoVision necesitan la BIOS de la consola (coleco.rom, 8 KB), "
                       "que plumemu tampoco incluye. Sin elegirla se busca junto al juego o en una carpeta bios, "
                       "como coleco.rom o con un nombre que diga ColecoVision; sin ninguna, los juegos no arrancan."));
    drawBiosFile(out, "colecobios", tr("BIOS"), settings_.colecoBios, kColecoBiosSlot, 0x2000, tr("no tiene 8 KB"),
                 tr("No parece una BIOS: %s"));
}

// The Atari 5200's: Atari's BIOS, which shows the cartridge's title before starting it.
// Without it plumemu's own does the same, with the same entry points games call.
void Ui::draw5200Bios(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Atari 5200"));
    ImGui::TextWrapped("%s", tr("Los cartuchos de Atari 5200 usan la BIOS de la consola (5200.rom, 2 KB). Sin elegirla se "
                       "usa la que esté junto al juego; sin ninguna, plumemu usa la suya, que hace lo mismo."));
    drawBiosFile(out, "a5200bios", tr("BIOS"), settings_.atari5200Bios, k5200BiosSlot, 0x800, tr("no tiene 2 KB"),
                 tr("No parece una BIOS: %s"));
}

// The Vectrex's: its BIOS (the executive and Mine Storm), which every cartridge calls.
void Ui::drawVectrexBios(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Vectrex"));
    ImGui::TextWrapped("%s", tr("Los cartuchos de Vectrex necesitan la BIOS de la consola (8 KB, o 4 KB sin Mine Storm), "
                       "que plumemu tampoco incluye. Sin elegirla se usa vectrex.bin, si está junto al juego."));
    drawBiosFile(out, "vectrexbios", tr("BIOS"), settings_.vectrexBios, kVectrexBiosSlot, 0x2000, tr("no tiene 8 KB ni 4 KB"),
                 tr("No parece una BIOS: %s"), 0x1000);
}

// One BIOS file of the window: its name and whether it looks right (`size` bytes), and the
// buttons to choose it and to take it away.
void Ui::drawBiosFile(UiActions& out, const char* id, const char* label, std::string& path, int slot, uintmax_t size,
                      const char* wrongSize, const char* problem, uintmax_t otherSize) {
    ImGui::PushID(id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    if (path.empty()) {
        ImGui::TextDisabled("%s", tr("Sin elegir"));
    } else {
        ImGui::TextUnformatted(fileName(path).c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        auto checked = biosFileChecked_.find(path);
        if (checked == biosFileChecked_.end()) {
            std::error_code ec;
            const auto bytes = std::filesystem::file_size(std::filesystem::u8path(path), ec);
            std::string why;
            if (ec) why = tr("no se pudo leer el archivo");
            else if (bytes != size && (!otherSize || bytes != otherSize)) why = wrongSize;
            checked = biosFileChecked_.emplace(path, why).first;
        }
        ImGui::SameLine();
        if (!checked->second.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), problem, checked->second.c_str());
        else
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", tr("Correcta"));
    }
    if (ImGui::Button(tr("Elegir..."))) {
        biosSlot_ = slot;
        browseFor_ = BrowseFor::CdBios;
        std::string start = path.empty() ? (settings_.libraryFolders.empty() ? settings_.lastFolder : settings_.libraryFolders[0])
                                         : path.substr(0, path.find_last_of("/\\"));
        std::string chosen;
        const bool fullscreen = builtInBrowser();
        switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
            case DialogResult::Chosen:
                path = chosen;
                out.settingsChanged = true;
                break;
            case DialogResult::Cancelled: break;
            case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
        }
    }
    if (!path.empty()) {
        ImGui::SameLine();
        if (ImGui::Button(tr("Quitar"))) {
            path.clear();
            out.settingsChanged = true;
        }
    }
    ImGui::PopID();
}

// The Neo Geo's: MAME's BIOS set, neogeo.zip, and which of its BIOS the games start with.
void Ui::drawNeoGeoBios(UiActions& out) {
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Neo Geo"));
    ImGui::TextWrapped("%s", tr("Los juegos de Neo Geo (los .zip de MAME) arrancan con la BIOS de la consola, el "
                       "neogeo.zip de MAME, que plumemu tampoco incluye. Sin elegirla se usa la que esté junto al juego."));
    std::string& path = settings_.neoGeoBios;
    ImGui::PushID("neogeo");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("BIOS"));
    ImGui::SameLine();
    if (path.empty()) {
        ImGui::TextDisabled("%s", tr("Sin elegir (la de junto al juego)"));
    } else {
        ImGui::TextUnformatted(fileName(path).c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        auto checked = neoGeoBiosChecked_.find(path);
        if (checked == neoGeoBiosChecked_.end()) {
            plumneo::Bios bios;
            std::string why;
            if (!plumneo::readBios(path, settings_.neoGeoBiosKind, bios, &why)) checked = neoGeoBiosChecked_.emplace(path, why).first;
            else checked = neoGeoBiosChecked_.emplace(path, std::string()).first;
        }
        ImGui::SameLine();
        if (!checked->second.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), tr("No parece la BIOS: %s"), checked->second.c_str());
        else
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", tr("Correcta"));
    }
    if (ImGui::Button(tr("Elegir..."))) {
        biosSlot_ = kNeoGeoSlot;
        browseFor_ = BrowseFor::CdBios;
        std::string start = path.empty() ? (settings_.libraryFolders.empty() ? settings_.lastFolder : settings_.libraryFolders[0])
                                         : path.substr(0, path.find_last_of("/\\"));
        std::string chosen;
        const bool fullscreen = builtInBrowser();
        switch (fullscreen ? DialogResult::Unavailable : openFileDialog(window_, start, Pick::AnyFile, &chosen)) {
            case DialogResult::Chosen:
                path = chosen;
                out.settingsChanged = true;
                break;
            case DialogResult::Cancelled: break;
            case DialogResult::Unavailable: browser_.open(start, Pick::AnyFile); break;
        }
    }
    if (!path.empty()) {
        ImGui::SameLine();
        if (ImGui::Button(tr("Quitar"))) {
            path.clear();
            out.settingsChanged = true;
        }
    }
    // Which BIOS: a home console's, an arcade board's (with coins: Select) or the Universe BIOS.
    int kind = static_cast<int>(settings_.neoGeoBiosKind);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("Consola"));
    ImGui::SameLine();
    bool changed = ImGui::RadioButton(tr("AES (doméstica)"), &kind, 0);
    ImGui::SameLine();
    changed |= ImGui::RadioButton(tr("MVS (recreativa: Select echa monedas)"), &kind, 1);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Universe BIOS", &kind, 2);
    if (changed) {
        settings_.neoGeoBiosKind = static_cast<plumneo::BiosKind>(kind);
        neoGeoBiosChecked_.clear();
        out.settingsChanged = true;
    }
    // The arcade board's DIP switches and test button.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("DIP de la MVS"));
    ImGui::SameLine();
    if (ImGui::Checkbox(tr("Modo de ajustes (menú de la BIOS)"), &settings_.neoGeoDipSetting)) out.settingsChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox(tr("Juego gratis"), &settings_.neoGeoFreePlay)) out.settingsChanged = true;
    ImGui::TextDisabled("%s", tr(kNeoGeoDipTip));
    ImGui::PopID();
}

void Ui::drawCheats(const UiState& state, UiActions& out) {
    const CheatDecoder decoder = cheatDecoderFor(state.cheatsSystem);
    ImGui::SetNextWindowSize(ImVec2(std::min(theme::px(560), ImGui::GetMainViewport()->Size.x - 20), 0), ImGuiCond_Appearing);
    if (cheatsRefit_ > 0) ImGui::SetNextWindowSize(ImVec2(cheatsWidth_, 0));  // grow to fit the list that arrived
    if (!theme::beginScreen(tr("Trucos"), &showCheats_)) {
        ImGui::End();
        return;
    }
    if (!state.cheats) {
        ImGui::TextDisabled("%s", tr("Abre una ROM, o elige un juego en la biblioteca con el botón derecho."));
        ImGui::End();
        return;
    }
    std::vector<Cheat>& cheats = *state.cheats;
    ImGui::TextWrapped(tr("Códigos %s de %s. Se guardan para este juego y se activan al abrirlo."),
                       tr(cheatFormatsFor(state.cheatsSystem)), state.cheatsGame.c_str());
    ImGui::Spacing();
    int remove = -1;
    if (cheats.empty()) ImGui::TextDisabled("%s", tr("Este juego no tiene trucos todavía."));
    else if (ImGui::BeginTable("trucos", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        ImGui::TableSetupColumn(tr("Código"), ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableSetupColumn(tr("Nombre"));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        for (int i = 0; i < static_cast<int>(cheats.size()); ++i) {
            Cheat& c = cheats[static_cast<size_t>(i)];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Checkbox("##activo", &c.enabled)) out.cheatsChanged = true;
            ImGui::TableNextColumn();
            std::vector<CheatPatch> patches;
            std::string error;
            const bool valid = decodeCheatCodes(c.code, decoder, &patches, &error);
            const std::string shown = shortCode(c.code);
            if (valid) ImGui::TextUnformatted(shown.c_str());
            else ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", shown.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", valid ? describePatches(patches).c_str() : error.c_str());
            ImGui::TableNextColumn();
            char name[96];
            std::snprintf(name, sizeof name, "%s", c.name.c_str());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##nombre", name, sizeof name)) c.name = name;
            if (ImGui::IsItemDeactivatedAfterEdit()) out.cheatsChanged = true;
            ImGui::TableNextColumn();
            if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0))) remove = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (remove >= 0) {
        cheats.erase(cheats.begin() + remove);
        out.cheatsChanged = true;
    }

    ImGui::SeparatorText(tr("Añadir"));
    ImGui::SetNextItemWidth(130);
    bool add = ImGui::InputTextWithHint("##codigo", tr("Código"), cheatCode_, sizeof cheatCode_,
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsUppercase);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize(tr("Añadir")).x - ImGui::GetStyle().FramePadding.x * 2 -
                            ImGui::GetStyle().ItemSpacing.x);
    add |= ImGui::InputTextWithHint("##nombre_nuevo", tr("Nombre (opcional)"), cheatName_, sizeof cheatName_,
                                    ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    add |= ImGui::Button(tr("Añadir"));
    if (add) {
        std::vector<CheatPatch> patches;
        if (decodeCheatCodes(cheatCode_, decoder, &patches, &cheatError_)) {
            cheats.push_back({normalizeCheat(cheatCode_), cheatName_, true});
            cheatCode_[0] = cheatName_[0] = '\0';
            cheatError_.clear();
            out.cheatsChanged = true;
        }
    }
    if (!cheatError_.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", cheatError_.c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", tr("Los Game Genie cambian la ROM; los Action Replay y GameShark fijan un valor en la RAM en cada cuadro. "
                       "Algunos juegos comprueban la ROM al arrancar: si no arranca con un truco, reinicia sin él."));
    ImGui::PopStyleColor();
    drawCheatDatabase(state, out);
    ImGui::End();
}

// The game's ready-made cheat lists from libretro-database, looked for when the window
// is opened for it: pick a list (the one named like the ROM comes first) and add codes.
void Ui::drawCheatDatabase(const UiState& state, UiActions& out) {
    const CheatDecoder decoder = cheatDecoderFor(state.cheatsSystem);
    ImGui::SeparatorText(tr("Trucos de internet"));
    if (cheatDb_.view().game != state.cheatsPath) {
        cheatFilter_[0] = '\0';
        cheatDb_.search(state.cheatsPath, static_cast<int>(detectSystem(state.cheatsPath)));
    }
    const bool wasBusy = cheatDb_.view().busy;
    cheatDb_.update();
    const CheatDatabase::View& db = cheatDb_.view();
    // Two frames: the first lays the list out, the second fits the window to it.
    if (cheatsRefit_ > 0) --cheatsRefit_;
    if (wasBusy && !db.busy) cheatsRefit_ = 2;
    cheatsWidth_ = ImGui::GetWindowWidth();
    std::vector<Cheat>& cheats = *state.cheats;

    if (db.files.size() > 1 || (!db.files.empty() && db.file != db.files.front())) {
        ImGui::SetNextItemWidth(-ImGui::CalcTextSize(tr("Lista")).x - ImGui::GetStyle().ItemInnerSpacing.x);
        if (ImGui::BeginCombo(tr("Lista"), db.file.c_str())) {
            for (const std::string& f : db.files)
                if (ImGui::Selectable(f.c_str(), f == db.file)) cheatDb_.load(f);
            ImGui::EndCombo();
        }
    } else if (!db.file.empty()) {
        ImGui::TextDisabled(tr("Lista: %s"), db.file.c_str());
    }
    if (db.busy) {
        static const char* dots[] = {"", ".", "..", "..."};
        ImGui::TextDisabled(tr("Buscando en la base de trucos de libretro%s"), dots[(SDL_GetTicks() / 300) % 4]);
    }
    if (!db.status.empty()) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "%s", db.status.c_str());
    if (!db.busy && !db.status.empty() && ImGui::Button(tr("Reintentar"))) cheatDb_.search(state.cheatsPath, static_cast<int>(detectSystem(state.cheatsPath)));

    if (!db.cheats.empty()) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##filtro", tr("Filtrar (lives, energy, invincible...)"), cheatFilter_, sizeof cheatFilter_);
        const std::string filter = searchKey(cheatFilter_);
        const float rowH = ImGui::GetFrameHeightWithSpacing();
        const float height = std::min(static_cast<float>(db.cheats.size()) * rowH + rowH, rowH * 9.5f);
        if (ImGui::BeginTable("trucos_libretro", 3,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY,
                              ImVec2(0, height))) {
            const float addW = ImGui::CalcTextSize(tr("Añadido")).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(tr("Truco"));
            ImGui::TableSetupColumn(tr("Código"), ImGuiTableColumnFlags_WidthFixed, 130.0f);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, addW);
            ImGui::TableHeadersRow();
            int shown = 0;
            for (size_t i = 0; i < db.cheats.size(); ++i) {
                const Cheat& c = db.cheats[i];
                if (!filter.empty() && searchKey(c.name).find(filter) == std::string::npos) continue;
                ++shown;
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(c.name.empty() ? tr("(sin nombre)") : c.name.c_str());
                if (ImGui::IsItemHovered() && ImGui::CalcTextSize(c.name.c_str()).x > ImGui::GetColumnWidth())
                    ImGui::SetTooltip("%s", c.name.c_str());
                ImGui::TableNextColumn();
                std::vector<CheatPatch> patches;
                std::string error;
                const bool valid = decodeCheatCodes(c.code, decoder, &patches, &error);
                const std::string code = shortCode(c.code);
                ImGui::AlignTextToFramePadding();
                if (valid) ImGui::TextUnformatted(code.c_str());
                else ImGui::TextDisabled("%s", code.c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", valid ? describePatches(patches).c_str() : error.c_str());
                ImGui::TableNextColumn();
                bool added = false;
                for (const Cheat& mine : cheats) added |= mine.code == c.code;
                if (!valid) {
                    ImGui::TextDisabled("%s", tr("No vale"));
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", error.c_str());
                } else if (added) {
                    ImGui::BeginDisabled();
                    ImGui::Button(tr("Añadido"), ImVec2(-1, 0));
                    ImGui::EndDisabled();
                } else if (ImGui::Button(tr("Añadir"), ImVec2(-1, 0))) {
                    cheats.push_back({c.code, c.name, true});
                    out.cheatsChanged = true;
                    // Many games check the ROM and stop (Sonic's red screen) unless the
                    // list's master code goes with the codes that patch it.
                    bool patchesRom = false;
                    for (const CheatPatch& p : patches) patchesRom |= p.address < 0x400000;
                    for (const Cheat& m : db.cheats) {
                        if (!patchesRom || searchKey(m.name).find("master code") == std::string::npos) continue;
                        bool have = false;
                        for (const Cheat& mine : cheats) have |= mine.code == m.code;
                        if (!have) {
                            cheats.push_back({m.code, m.name, true});
                            notify(tr("Añadido también su código maestro, sin el que el juego no arrancaría"));
                        }
                    }
                }
                ImGui::PopID();
            }
            if (shown == 0) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", tr("Ningún truco tiene ese nombre."));
            }
            ImGui::EndTable();
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", tr("Listas de libretro-database, la base de trucos de RetroArch (licencia CC BY-SA 4.0). "
                       "Los nombres vienen en inglés; los añadidos quedan activados en la lista de arriba, "
                       "con el código maestro (Master Code) del juego cuando lo pide."));
    ImGui::PopStyleColor();
}


// The Ajustes tab: each option has a switch; on ("Propio"), the game has its own value
// (edited here); off ("General"), it follows the general one (shown greyed).
void Ui::drawGameSettings(const UiState& state, UiActions& out) {
    const GameOptionsView& v = state.gameOptions;
    Settings& s = *v.values;
    std::set<std::string>& own = *v.own;
    std::string group;
    for (const GameOption& opt : gameOptions()) {
        const std::string key = opt.key;
        if (key == "neogeo_bios" && !neoGeoOptionsGame_) continue;
        if (key == "pads" && !hasPortChoices(optionsSystem_)) continue;  // its pads are always the same
        if ((key == "gb_model" || key == "gb_palette") && optionsSystem_ != ConsoleSystem::GameBoy &&
            optionsSystem_ != ConsoleSystem::GameBoyColor)
            continue;
        if (group != opt.group) {
            group = opt.group;
            ImGui::SeparatorText(tr(opt.group));
        }
        ImGui::PushID(opt.key);
        bool mine = own.count(key) != 0;
        bool edited = false;
        if (theme::switchButton("##propio", &mine, tr("Propio"), tr("General"))) {
            if (mine) own.insert(key);
            else {
                own.erase(key);
                opt.copy(*v.general, s);
            }
            edited = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", mine ? tr("Propio de este juego") : tr("Usa el valor general"));
        ImGui::SameLine();
        ImGui::BeginDisabled(!mine);
        ImGui::SetNextItemWidth(220);
        if (key == "view") {
            if (ImGui::BeginCombo(tr(opt.label), s.view.c_str())) {
                for (const char* view : state.views)
                    if (ImGui::Selectable(view, s.view == view)) {
                        s.view = view;
                        edited = true;
                    }
                ImGui::EndCombo();
            }
        } else if (key == "scale") {
            static const char* names[] = {N_("Escala entera"), N_("Ajustar"), N_("Estirar")};
            int i = static_cast<int>(s.render.scale);
            if (comboTr(tr(opt.label), &i, names, 3)) {
                s.render.scale = static_cast<ScaleMode>(i);
                edited = true;
            }
        } else if (key == "smooth") {
            edited |= yesNo(tr("Suavizar píxeles"), s.render.smooth);
        } else if (key == "filter") {
            static const char* names[] = {N_("Ninguno"), N_("Scanlines"), "CRT", "LCD"};
            int i = static_cast<int>(s.render.filter);
            if (comboTr(tr(opt.label), &i, names, 3)) {
                s.render.filter = static_cast<Filter2D>(i);
                edited = true;
            }
        } else if (key == "upscaling") {
            static const char* names[] = {N_("Ninguno"), "xBR", "Anime4K"};
            int i = static_cast<int>(s.render.upscale);
            if (comboTr(tr(opt.label), &i, names, 3)) {
                s.render.upscale = static_cast<Upscale2D>(i);
                edited = true;
            }
        } else if (key == "filter_strength") {
            float strength = s.render.filterStrength * 100.0f;
            if (ImGui::SliderFloat(tr(opt.label), &strength, 0.0f, 100.0f, "%.0f %%")) s.render.filterStrength = strength / 100.0f;
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "square_pixels") {
            edited |= yesNo(tr("Píxeles cuadrados (sin estirar a 4:3)"), s.render.squarePixels);
        } else if (key == "no_sprite_limit") {
            edited |= yesNo(tr("Sin límite de sprites (sin parpadeo)"), s.unlimitedSprites);
        } else if (key == "widescreen") {
            ImGui::TextUnformatted(tr(opt.label));
            edited |= widescreenControls(s.wideLeft, s.wideRight);
        } else if (key == "profile_3d") {
            ImGui::TextUnformatted(tr(opt.label));
            ImGui::SameLine();
            ImGui::TextDisabled("%s", v.loaded ? tr("(se ajustan en Opciones > Vídeo)") : tr("(se ajustan en Vídeo con el juego abierto)"));
        } else if (key == "volume") {
            ImGui::SliderInt(tr(opt.label), &s.volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "mute") {
            edited |= yesNo(tr("Silenciar"), s.mute);
        } else if (key == "mode") {
            int i = s.synth ? 1 : 0;
            static const char* names[] = {N_("Original"), N_("Sintetizador (SoundFont)")};
            if (comboTr(tr(opt.label), &i, names, 2)) {
                s.synth = i == 1;
                edited = true;
            }
        } else if (key == "soundfont") {
            char path[512];
            std::snprintf(path, sizeof path, "%s", s.soundfont.c_str());
            if (ImGui::InputTextWithHint(tr(opt.label), tr("el incluido"), path, sizeof path)) s.soundfont = path;
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "chip_mix" || key == "reverb" || key == "chorus") {
            int& amount = key == "chip_mix" ? s.chipMix : key == "reverb" ? s.reverb : s.chorus;
            ImGui::SliderInt(tr(opt.label), &amount, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "effects") {
            edited |= yesNo(tr("Efectos de sonido originales"), s.effectsOriginal);
        } else if (key == "region") {
            int i = static_cast<int>(s.region);
            if (comboTr(tr(opt.label), &i, kRegionNames, 4)) {
                s.region = static_cast<Region>(i);
                edited = true;
            }
        } else if (key == "gb_model") {
            const char* names[plumnin::gb::kModelCount];
            for (int m = 0; m < plumnin::gb::kModelCount; ++m) names[m] = plumnin::gb::modelLabel(static_cast<plumnin::gb::Model>(m));
            int i = static_cast<int>(s.gbModel);
            if (comboTr(tr(opt.label), &i, names, plumnin::gb::kModelCount)) {
                s.gbModel = static_cast<plumnin::gb::Model>(i);
                edited = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kGbModelTip));
        } else if (key == "gb_palette") {
            edited |= gbPaletteCombo(tr(opt.label), s.gbPalette, s.gbCustom);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kGbPaletteTip));
        } else if (key == "pads") {
            // Only what this game's console takes.
            ImGui::TextUnformatted(tr(opt.label));
            ImGui::Indent();
            edited |= drawPorts(optionsSystem_, s.portsOf(optionsSystem_), false);
            ImGui::Unindent();
        } else if (key == "neogeo_bios") {
            static const char* names[] = {N_("AES (doméstica)"), N_("MVS (recreativa: Select echa monedas)"), N_("Universe BIOS")};
            int i = static_cast<int>(s.neoGeoBiosKind);
            if (comboTr(tr(opt.label), &i, names, 3)) {
                s.neoGeoBiosKind = static_cast<plumneo::BiosKind>(i);
                edited = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", tr("Si el neogeo.zip no tiene esa BIOS, se usa otra de las que tenga. Cambiarla reinicia el juego."));
        } else if (key == "neogeo_dip_setting" || key == "neogeo_free_play") {
            bool& v = key == "neogeo_dip_setting" ? s.neoGeoDipSetting : s.neoGeoFreePlay;
            edited |= ImGui::Checkbox(tr(opt.label), &v);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kNeoGeoDipTip));
        } else if (key == "overclock") {
            edited |= overclockCombo(tr(opt.label), s.overclock);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr(kOverclockTip));
        } else if (key == "rewind_seconds") {
            ImGui::SliderInt(tr(opt.label), &s.rewindSeconds, 0, Settings::kMaxRewindSeconds,
                             s.rewindSeconds ? "%d s" : tr("desactivado"), ImGuiSliderFlags_AlwaysClamp);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "fast_forward") {
            ImGui::SliderInt(tr(opt.label), &s.fastForward, 2, 10, "%dx", ImGuiSliderFlags_AlwaysClamp);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "slow_motion") {
            ImGui::SliderInt(tr(opt.label), &s.slowMotion, 10, 90, "%d%%", ImGuiSliderFlags_AlwaysClamp);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else if (key == "run_ahead") {
            runAheadSlider(tr(opt.label), s.runAhead);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
        } else {
            ImGui::TextUnformatted(tr(opt.label));  // a key with no control of its own here: at least name its box
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        if (!edited) continue;
        out.gameOptionsChanged = true;
        if (v.loaded && (key == "region" || key == "pads" || key == "neogeo_bios" || key == "gb_model")) out.consoleChanged = true;
        if (v.loaded && key == "neogeo_bios") out.neoGeoBiosChanged = true;
        if (v.loaded && key == "rewind_seconds") out.rewindChanged = true;
        if (v.loaded && std::string(opt.group) == "Sonido") out.soundChanged = true;
    }
}


}  // namespace plumemu

namespace PLUM_APP_NAMESPACE {

// "Borrar ROM...": what goes is said in the dialog itself, and Cancelar is the item it opens on.
void Ui::drawDeleteRom(UiActions& out) {
    LibraryView& v = libraryView_;
    if (v.deleteAsk) {
        v.deleteAsk = false;
        v.deleteOpen = true;
        ImGui::OpenPopup("borrar_rom");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("borrar_rom", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        v.deleteOpen = false;
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
    ImGui::TextUnformatted(trf("¿Borrar %s del disco?", v.deleteTitle.c_str()).c_str());
    ImGui::TextDisabled("%s", v.deletePath.c_str());
    ImGui::Spacing();
    ImGui::TextUnformatted(tr("El archivo de la ROM se borra de verdad (no va a la papelera). "
                              "Sus partidas guardadas, estados, trucos, opciones y medios descargados "
                              "se conservan, salvo que elijas borrarlos también."));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    const char* labels[3] = {tr("Cancelar"), tr("Borrar solo la ROM"), tr("Borrar la ROM y sus datos")};
    int picked = v.deleteAction;
    v.deleteAction = -1;
    for (int i = 0; i < 3; ++i) {
        if (ImGui::Selectable(labels[i], v.deleteItem == i, ImGuiSelectableFlags_NoAutoClosePopups)) picked = i;
        if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x != 0) v.deleteItem = i;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) picked = 0;
    if (picked == 1 || picked == 2) {
        out.deleteRom = {v.deletePath, v.deleteStem, v.deleteSystem, picked == 2};
        notify(trf("%s, borrada", v.deleteTitle.c_str()));
        rescanLibrary();
    }
    if (picked >= 0) {
        v.deleteOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace PLUM_APP_NAMESPACE
