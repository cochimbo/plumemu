#include "frontend/level_maps.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <filesystem>

#include "core/i18n.h"
#include "frontend/file_dialog.h"
#include "frontend/theme.h"
#include "imgui.h"
#include "render/gl.h"

namespace plumemu {

namespace gl = plum::gl;
using plum::LevelMap;

namespace {

// A texture this large works on every graphics card plumemu runs on; a larger map is
// shown shrunk (and exported whole).
constexpr int kMaxTexture = 8192;
constexpr int kThumbWidth = 160, kThumbHeight = 72;
// How often a growing scene's textures are made again, in milliseconds.
constexpr uint32_t kViewEvery = 200, kThumbEvery = 1000;

std::string withoutExtension(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

}  // namespace

LevelMapsWindow::~LevelMapsWindow() {
    for (std::future<void>& f : saving_) f.wait();
    dropTextures();
}

void LevelMapsWindow::dropTextures() {
    for (Texture& t : thumbs_)
        if (t.id) gl::DeleteTextures(1, &t.id);
    thumbs_.clear();
    if (view_.id) gl::DeleteTextures(1, &view_.id);
    view_ = Texture{};
    if (checker_) gl::DeleteTextures(1, &checker_);
    checker_ = 0;
    viewScene_ = -1;
}

void LevelMapsWindow::gameChanged(const std::string& romPath) {
    if (romPath == romPath_) return;
    romPath_ = romPath;
    map_.clear();
    dropTextures();
    selected_ = -1;
    fitPending_ = true;
    lastFrame_ = ~0ull;
    message_.clear();
    readLevel_.clear();
}

void LevelMapsWindow::frameDrawn(const plum::VideoFrame& f) {
    if (!extracting_ || f.frameNumber == lastFrame_) return;
    lastFrame_ = f.frameNumber;
    map_.addFrame(f);
}

void LevelMapsWindow::refresh(Texture& t, const LevelMap::Scene& s, int maxSide) {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    LevelMap::Look look = look_;
    look.scale = 1;
    if (!LevelMap::picture(s, look, pixels, &w, &h)) return;
    // Shrunk by whole steps to fit maxSide (nearest pixel: a thumbnail stays sharp).
    const uint32_t started = SDL_GetTicks();
    const int step = std::max(1, (std::max(w, h) + maxSide - 1) / maxSide);
    const int tw = std::max(1, w / step), th = std::max(1, h / step);
    if (step > 1) {
        std::vector<uint32_t> small(static_cast<size_t>(tw) * th);
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) small[static_cast<size_t>(y) * tw + x] = pixels[static_cast<size_t>(y * step) * w + x * step];
        pixels.swap(small);
    }
    if (!t.id) {
        gl::GenTextures(1, &t.id);
        gl::BindTexture(gl::TEXTURE_2D, t.id);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::LINEAR);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
    }
    gl::BindTexture(gl::TEXTURE_2D, t.id);
    gl::TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA8, tw, th, 0, gl::BGRA, gl::UNSIGNED_INT_8_8_8_8_REV, pixels.data());
    t.width = tw;
    t.height = th;
    t.version = s.version;
    t.uploaded = SDL_GetTicks();
    t.cost = t.uploaded - started;
}

std::string LevelMapsWindow::gameFolder() const {
    const std::string game = withoutExtension(baseName(romPath_));
    return folder_ + (game.empty() ? std::string("mapas") : game) + "/";
}

namespace {

bool writePng(const LevelMap::Scene& s, const LevelMap::Look& look, const std::string& path) {
    std::vector<uint8_t> png;
    if (!LevelMap::encodePng(s, look, png)) return false;
    std::FILE* f = nullptr;
#ifdef _WIN32
    f = _wfopen(std::filesystem::u8path(path).c_str(), L"wb");
#else
    f = std::fopen(path.c_str(), "wb");
#endif
    const bool ok = f && std::fwrite(png.data(), 1, png.size(), f) == png.size();
    if (f) std::fclose(f);
    return ok;
}

}  // namespace

std::string LevelMapsWindow::scenePath(int index) const {
    const LevelMap::Scene& s = map_.scenes()[static_cast<size_t>(index)];
    // A level read from the game by its name, one laid from frames by its number.
    std::string name;
    if (!s.name.empty()) {
        name = " - " + sceneName(index) + ".png";
        for (char& c : name)
            if (std::strchr("\\/:*?\"<>|", c)) c = '_';
    } else {
        char number[32];
        std::snprintf(number, sizeof number, " - %02d.png", index + 1);
        name = number;
    }
    return gameFolder() + withoutExtension(baseName(romPath_)) + name;
}

std::string LevelMapsWindow::exportScene(int index) {
    const LevelMap::Scene& s = map_.scenes()[static_cast<size_t>(index)];
    if (s.paintedWidth() <= 0) return {};
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(gameFolder()), ec);
    const std::string path = scenePath(index);
    return writePng(s, look_, path) ? path : std::string();
}

// A level read from the game is kept in the maps' folder, for the map viewer: saved
// aside, so the game does not stop while its PNG is made.
void LevelMapsWindow::keepScene(int index) {
    saving_.erase(std::remove_if(saving_.begin(), saving_.end(),
                                 [](std::future<void>& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }),
                  saving_.end());
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(gameFolder()), ec);
    LevelMap::Look look;  // the level alone, as the game draws it
    saving_.push_back(std::async(std::launch::async, [scene = map_.scenes()[static_cast<size_t>(index)], look,
                                                      path = scenePath(index)] { writePng(scene, look, path); }));
}

std::string LevelMapsWindow::sceneName(int index) const {
    const LevelMap::Scene& s = map_.scenes()[static_cast<size_t>(index)];
    if (s.name.empty()) return {};
    return s.background ? s.name + " " + tr("(fondo)") : s.name;
}

bool LevelMapsWindow::readFromGame() {
    std::vector<LevelMap::Scene> read;
    if (!reader_ || !reader_(read)) {
        message_ = tr("No hay ningún nivel que leer ahora: entra en uno (con el juego en marcha) y vuelve a pulsarlo.");
        return false;
    }
    int first = -1;
    readLevel_ = read.front().name;
    for (LevelMap::Scene& s : read) {
        const bool level = !s.background;
        const int at = map_.addScene(std::move(s));
        if (first < 0) first = at;
        if (level && !folder_.empty() && !romPath_.empty()) keepScene(at);
    }
    dropTextures();  // the scenes may have moved
    selected_ = first;
    fitPending_ = true;
    // In the map alone, on the player; in the whole window, the whole level.
    follow_ = zoomToCamera_ = mapOnly_;
    message_ = trf("Nivel leído del juego: %s", sceneName(first).c_str());
    return true;
}

int LevelMapsWindow::sceneNamed(const std::string& name) const {
    const std::vector<LevelMap::Scene>& scenes = map_.scenes();
    for (size_t i = 0; i < scenes.size(); ++i)
        if (scenes[i].fromGame && !scenes[i].background && scenes[i].name == name) return static_cast<int>(i);
    return -1;
}

// Over the game, the map goes with the player: into another level (the next act, a room
// under it), that level's map, read from the game the first time.
void LevelMapsWindow::followLevel() {
    if (!reader_ || !mapOnly_ || !haveCamera_ || readPending_ || now_.level == readLevel_) return;
    const int at = sceneNamed(now_.level);
    if (at < 0) {
        readPending_ = true;
        pendingFrames_ = 0;
        return;
    }
    readLevel_ = now_.level;
    selected_ = at;
    fitPending_ = true;
    follow_ = zoomToCamera_ = true;
}

// Where the screen is, the level to follow and read: once a frame, wherever the map is drawn.
void LevelMapsWindow::update() {
    if (romPath_.empty()) return;
    haveCamera_ = camera_ && camera_(now_);
    if (chooseSource_) {
        chooseSource_ = false;
        if (!reader_) extracting_ = true;  // a game it cannot read: made while played
    }
    followLevel();
    if (readPending_ && reader_) {
        // A second into the level, once the game has faded its palette in (and, if the
        // read fails, again a second later, not on every draw).
        pendingFrames_ = haveCamera_ ? pendingFrames_ + 1 : 0;
        if (pendingFrames_ >= 60) {
            if (readFromGame()) readPending_ = false;
            else pendingFrames_ = 0;
        }
    }
}

void LevelMapsWindow::drawDetached() {
    if (!open_ || !detached_) return;
    if (romPath_.empty()) {
        ImGui::TextWrapped("%s", tr("Abre un juego para ver aquí su mapa."));
        return;
    }
    mapOnly_ = true;
    drawMapOnly(true);
}

void LevelMapsWindow::draw() {
    if (!open_) return;
    update();
    if (detached_) return;  // in its own window
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(900.0f, display.x * 0.92f), std::min(560.0f, display.y * 0.85f)),
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (opacity_ < 1) ImGui::SetNextWindowBgAlpha(opacity_ * 0.6f);
    // Only the map: no title, no list, no buttons (they are in the menu of its corner).
    const bool mapOnly = mapOnly_ && !romPath_.empty();
    if (mapOnly) ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2, 2));
    ImGuiWindowFlags flags =
        mapOnly ? ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav
                : 0;  // (over the game, the pad stays the game's)
    if (!mapOnly) {
        // The manager is a screen of its own: it fills the program's window, closes with B / Esc.
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
        flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
            open_ = false;
    }
    const bool shown = ImGui::Begin(tr("Mapas de niveles"), &open_, flags);
    if (mapOnly) ImGui::PopStyleVar();
    if (!shown) {
        ImGui::End();
        return;
    }
    if (romPath_.empty()) {
        ImGui::TextWrapped("%s", tr("Abre un juego y pulsa Extraer: según juegas, plumemu va juntando el "
                                    "fondo de cada nivel en un mapa, sin el personaje ni los enemigos."));
        ImGui::End();
        return;
    }
    if (mapOnly) {
        drawMapOnly(false);
        ImGui::End();
        return;
    }
    const bool wasExtracting = extracting_;
    if (wasExtracting) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.2f, 0.2f, 1));
    if (ImGui::Button(extracting_ ? tr("Parar") : tr("Extraer"))) {
        extracting_ = !extracting_;
        if (!extracting_) map_.cut();
    }
    if (wasExtracting) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Mientras está en marcha, cada pantalla que ves se añade al mapa de su\n"
                                   "escena. Recorre el nivel: lo que no se ve en pantalla no sale."));
    ImGui::SameLine();
    if (ImGui::Button(tr("Nueva escena"))) map_.cut();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Lo que venga a partir de ahora va a una escena aparte (las escenas\n"
                                   "ya se separan solas en cada fundido o cambio de sala)."));
    ImGui::SameLine();
    if (ImGui::Button(tr("Borrar todo"))) {
        map_.clear();
        dropTextures();
        selected_ = -1;
        fitPending_ = true;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!reader_);
    if (ImGui::Button(tr("Leer el nivel del juego"))) readFromGame();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (reader_)
            ImGui::SetTooltip("%s", trf("plumemu sabe leer los niveles de %s: dibuja entero el nivel en el que\n"
                                        "estás con los datos del propio juego, sin tener que recorrerlo.\n"
                                        "Los objetos (anillos, enemigos, puentes, plataformas) no salen.\n"
                                        "Mientras juegas, el recuadro rojo marca lo que se ve en pantalla.",
                                        readerGame_.c_str()).c_str());
        else
            ImGui::SetTooltip("%s", tr("plumemu no sabe leer los niveles de este juego: usa Extraer y recórrelo.\n"
                                       "Por ahora los lee de Sonic 1, Sonic 2, Sonic 3, Sonic & Knuckles y Super Mario Bros."));
    }
    ImGui::SameLine();
    if (extracting_) ImGui::TextColored(ImVec4(1, 0.45f, 0.45f, 1), "%s", tr("Extrayendo..."));
    else ImGui::TextDisabled("%s", tr("Parado"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    float percent = opacity_ * 100;
    if (ImGui::SliderFloat(tr("Opacidad"), &percent, 20, 100, "%.0f%%")) opacity_ = percent / 100;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Con menos opacidad, la ventana y el mapa dejan ver el juego detrás:\n"
                                   "ponla encima de la partida para jugar con el mapa a la vista."));
    ImGui::SameLine();
    if (ImGui::Button(tr("Solo el mapa"))) mapOnly_ = follow_ = zoomToCamera_ = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Deja en la ventana solo el mapa, para tenerlo a la vista mientras juegas.\n"
                                   "El resto queda en el desplegable de su esquina."));
    ImGui::SameLine();
    if (ImGui::Button(tr("En otra ventana"))) mapOnly_ = detached_ = ownWindow_ = follow_ = zoomToCamera_ = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("El mapa en una ventana aparte, que puedes llevar a otra pantalla."));

    // The scenes, with their thumbnails, on the left; the chosen one on the right.
    const float bottom = ImGui::GetFrameHeightWithSpacing() * 2.5f;
    theme::beginChild("scenes", ImVec2(kThumbWidth + 28.0f, -bottom), true);
    drawList();
    ImGui::EndChild();
    ImGui::SameLine();
    theme::beginChild("view", ImVec2(0, -bottom), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawViewer();
    ImGui::EndChild();
    drawExport();
    ImGui::End();
}

void LevelMapsWindow::drawMapOnly(bool detached) {
    theme::beginChild("view", ImVec2(0, 0), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    drawViewer();
    // The menu, in the top right corner (the top left one has the map's size), over the map.
    const float side = ImGui::GetFrameHeight();
    ImGui::SetCursorScreenPos(ImVec2(start.x + width - side - 2, start.y + 2));
    if (ImGui::ArrowButton("menu", ImGuiDir_Down)) ImGui::OpenPopup("map menu");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Opciones del mapa"));
    ImVec2 move(0, 0);
    if (!detached) {
    // Beside it, a handle to move the window, which has no title bar to drag.
    ImGui::SetCursorScreenPos(ImVec2(start.x + width - side * 2 - 6, start.y + 2));
    ImGui::InvisibleButton("move", ImVec2(side, side));
    {
        const ImVec2 a = ImGui::GetItemRectMin();
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(a, ImVec2(a.x + side, a.y + side), ImGui::GetColorU32(hot ? ImGuiCol_ButtonHovered : ImGuiCol_Button),
                            ImGui::GetStyle().FrameRounding);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                draw->AddCircleFilled(ImVec2(a.x + side * (x + 1) / 4, a.y + side * (y + 1) / 4), 1.5f, IM_COL32(230, 230, 230, 230));
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) move = ImGui::GetIO().MouseDelta;
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) ImGui::SetTooltip("%s", tr("Arrastra para mover la ventana"));
    }
    drawMapMenu();
    ImGui::EndChild();
    if (move.x != 0 || move.y != 0) {
        const ImVec2 at = ImGui::GetWindowPos();
        ImGui::SetWindowPos(ImVec2(at.x + move.x, at.y + move.y));
    }
}

void LevelMapsWindow::drawMapMenu() {
    if (!ImGui::BeginPopup("map menu")) return;
    if (ImGui::MenuItem(tr("Ver la ventana entera"))) mapOnly_ = detached_ = false;
    if (detached_) {
        if (ImGui::MenuItem(tr("Volver a la ventana del juego"))) detached_ = ownWindow_ = false;
    } else if (ImGui::MenuItem(tr("En otra ventana"))) {
        detached_ = ownWindow_ = true;
    }
    if (ImGui::IsItemHovered() && !detached_)
        ImGui::SetTooltip("%s", tr("El mapa en una ventana aparte, que puedes llevar a otra pantalla."));
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Extraer"), nullptr, extracting_)) {
        extracting_ = !extracting_;
        if (!extracting_) map_.cut();
    }
    if (ImGui::MenuItem(tr("Leer el nivel del juego"), nullptr, false, static_cast<bool>(reader_))) readFromGame();
    if (ImGui::MenuItem(tr("Seguir la pantalla"), nullptr, follow_)) follow_ = !follow_;
    if (ImGui::MenuItem(tr("Ver el mapa entero"))) fitPending_ = true;
    // Also with the wheel over the map.
    if (ImGui::MenuItem(tr("Acercar"))) zoom_ = std::min(zoom_ * 1.5f, 16.0f);
    if (ImGui::MenuItem(tr("Alejar"))) zoom_ = std::max(zoom_ / 1.5f, 0.01f);
    const std::vector<LevelMap::Scene>& scenes = map_.scenes();
    if (!scenes.empty() && ImGui::BeginMenu(tr("Escena"))) {
        for (int i = 0; i < static_cast<int>(scenes.size()); ++i) {
            const bool chosen = selected_ == i || (selected_ < 0 && i == map_.current());
            if (ImGui::MenuItem(sceneName(i).c_str(), nullptr, chosen)) {
                selected_ = i;
                fitPending_ = true;
            }
        }
        ImGui::EndMenu();
    }
    if (!detached_) {
        ImGui::SetNextItemWidth(140);
        float percent = opacity_ * 100;
        if (ImGui::SliderFloat(tr("Opacidad"), &percent, 20, 100, "%.0f%%")) opacity_ = percent / 100;
    }
    ImGui::EndPopup();
}

void LevelMapsWindow::drawList() {
    const std::vector<LevelMap::Scene>& scenes = map_.scenes();
    while (thumbs_.size() > scenes.size()) {
        if (thumbs_.back().id) gl::DeleteTextures(1, &thumbs_.back().id);
        thumbs_.pop_back();
    }
    thumbs_.resize(scenes.size());
    if (scenes.empty()) {
        ImGui::TextWrapped("%s", extracting_ ? tr("Muévete por el nivel...") : tr("Sin escenas todavía."));
        return;
    }
    const uint32_t now = SDL_GetTicks();
    int remove = -1;
    for (int i = 0; i < static_cast<int>(scenes.size()); ++i) {
        const LevelMap::Scene& s = scenes[static_cast<size_t>(i)];
        Texture& t = thumbs_[static_cast<size_t>(i)];
        if (t.version != s.version && (t.id == 0 || now - t.uploaded >= std::max(kThumbEvery, t.cost * 10))) refresh(t, s, kThumbWidth * 4);
        ImGui::PushID(i);
        const bool chosen = selected_ == i || (selected_ < 0 && i == map_.current());
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##scene", chosen, 0, ImVec2(kThumbWidth, kThumbHeight + ImGui::GetTextLineHeightWithSpacing()))) {
            selected_ = i;
            fitPending_ = true;
            follow_ = i == map_.current();
        }
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::MenuItem(tr("Quitar esta escena"))) remove = i;
            ImGui::EndPopup();
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (t.id && t.width > 0 && t.height > 0) {
            // Fitted in the thumbnail's box, keeping its shape.
            const float scale = std::min(static_cast<float>(kThumbWidth) / t.width, static_cast<float>(kThumbHeight) / t.height);
            const float w = t.width * scale, h = t.height * scale;
            const ImVec2 p(at.x + (kThumbWidth - w) / 2, at.y + (kThumbHeight - h) / 2);
            draw->AddImage(static_cast<ImTextureID>(t.id), p, ImVec2(p.x + w, p.y + h));
        }
        char label[160];
        if (s.name.empty()) std::snprintf(label, sizeof label, "%d - %dx%d", i + 1, s.paintedWidth(), s.paintedHeight());
        else std::snprintf(label, sizeof label, "%d - %s", i + 1, sceneName(i).c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", (s.fromGame ? trf("Leído del juego, %dx%d", s.paintedWidth(), s.paintedHeight())
                                                : trf("Capturado jugando, %dx%d", s.paintedWidth(), s.paintedHeight()))
                                        .c_str());
        const bool growing = i == map_.current() && extracting_;
        draw->AddText(ImVec2(at.x, at.y + kThumbHeight + 2),
                      growing ? IM_COL32(255, 115, 115, 255) : ImGui::GetColorU32(ImGuiCol_Text), label);
        ImGui::PopID();
    }
    if (remove >= 0) {
        map_.removeScene(remove);
        dropTextures();
        selected_ = -1;
        fitPending_ = true;
    }
}

void LevelMapsWindow::drawViewer() {
    const std::vector<LevelMap::Scene>& scenes = map_.scenes();
    int index = selected_ >= 0 && selected_ < static_cast<int>(scenes.size()) ? selected_ : map_.current();
    if (index < 0 && !scenes.empty()) index = static_cast<int>(scenes.size()) - 1;
    if (index < 0) {
        ImGui::TextDisabled("%s", tr("Aquí se verá el mapa: arrástralo para moverte y usa la rueda para acercarte."));
        return;
    }
    const LevelMap::Scene& s = scenes[static_cast<size_t>(index)];
    if (viewScene_ != index) {
        viewScene_ = index;
        view_.version = ~0ull;
        fitPending_ = true;
    }
    // A large map takes a while to make: not again before ten times that has passed.
    if (view_.version != s.version && (view_.id == 0 || SDL_GetTicks() - view_.uploaded >= std::max(kViewEvery, view_.cost * 10)))
        refresh(view_, s, kMaxTexture);
    const int w = s.paintedWidth(), h = s.paintedHeight();
    if (!view_.id || w == 0 || h == 0) return;

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 8 || size.y < 8) return;
    const float fitZoom = std::min(size.x / w, size.y / h);
    if (fitPending_) {
        zoom_ = fitZoom;
        centerX_ = w / 2.0f;
        centerY_ = h / 2.0f;
        fitPending_ = false;
    }
    if (mapOnly_) ImGui::SetNextItemAllowOverlap();  // the menu and the handle go over it
    ImGui::InvisibleButton("map", size);
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        const ImVec2 d = ImGui::GetIO().MouseDelta;
        centerX_ -= d.x / zoom_;
        centerY_ -= d.y / zoom_;
        follow_ = false;
    }
    // The pad's cursor on the map: right stick moves, L2 / R2 zoom, Y shows it whole.
    const theme::PadMove pad = theme::padMove(ImGui::IsItemFocused() && !mapOnly_, ImGui::GetIO().DeltaTime);
    if (pad.any()) {
        centerX_ += pad.x / zoom_;
        centerY_ += pad.y / zoom_;
        zoom_ = std::clamp(zoom_ * pad.zoom, std::min(fitZoom, 1.0f) / 2, 16.0f);
        follow_ = false;
        if (pad.fit) fitPending_ = true;
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) fitPending_ = true;
    if (hovered && ImGui::GetIO().MouseWheel != 0) {
        // Zoomed about the pointer: the map's pixel under it stays under it.
        const ImVec2 m = ImGui::GetIO().MousePos;
        const float mx = centerX_ + (m.x - origin.x - size.x / 2) / zoom_, my = centerY_ + (m.y - origin.y - size.y / 2) / zoom_;
        zoom_ = std::clamp(zoom_ * std::pow(1.25f, ImGui::GetIO().MouseWheel), std::min(fitZoom, 1.0f) / 2, 16.0f);
        centerX_ = mx - (m.x - origin.x - size.x / 2) / zoom_;
        centerY_ = my - (m.y - origin.y - size.y / 2) / zoom_;
    }
    // The screen on the scene growing, framed, and followed unless the map was dragged.
    int camX = 0, camY = 0, camW = 0, camH = 0;
    bool live = index == map_.current() && map_.camera(&camX, &camY, &camW, &camH);
    // A level read from the game: where the screen is in it now, read from the game too.
    const Camera& game = now_;
    const bool inRead = !live && s.fromGame && !s.background && haveCamera_ && game.level == s.name;
    if (inRead) camX = game.x, camY = game.y, camW = game.width, camH = game.height;
    live = live || inRead;
    if (live) {
        camX -= s.minX;
        camY -= s.minY;
        if (mapOnly_ && zoomToCamera_) {
            // A few screens around the player, not the whole level.
            zoom_ = std::clamp(std::min(size.x / (camW * 3.0f), size.y / (camH * 3.0f)), std::min(fitZoom, 1.0f) / 2, 16.0f);
            zoomToCamera_ = false;
        }
        if (follow_ && mapOnly_) {
            // Always in the middle, whatever the window's size and shape.
            centerX_ = camX + camW / 2.0f;
            centerY_ = camY + camH / 2.0f;
        } else if (follow_ && (extracting_ || inRead)) {
            // Only when the screen goes near the view's edge, so the map does not shake.
            const float halfW = size.x / 2 / zoom_, halfH = size.y / 2 / zoom_;
            const float cx = camX + camW / 2.0f, cy = camY + camH / 2.0f;
            if (std::abs(cx - centerX_) > halfW * 0.5f) centerX_ = cx;
            if (std::abs(cy - centerY_) > halfH * 0.5f) centerY_ = cy;
        }
    }
    auto toScreen = [&](float x, float y) {
        return ImVec2(origin.x + size.x / 2 + (x - centerX_) * zoom_, origin.y + size.y / 2 + (y - centerY_) * zoom_);
    };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    // What was never on screen is transparent in the map: a checkerboard behind tells it
    // from what was seen empty.
    {
        const ImVec2 a = toScreen(0, 0), b = toScreen(static_cast<float>(w), static_cast<float>(h));
        const float x0 = std::max(a.x, origin.x), y0 = std::max(a.y, origin.y);
        const float x1 = std::min(b.x, origin.x + size.x), y1 = std::min(b.y, origin.y + size.y);
        constexpr float kSquare = 12;
        const int alpha = static_cast<int>(255 * opacity());
        // One quad over a 2x2 texture repeated, not a rectangle per square (thousands on a
        // large window, every frame).
        if (!checker_) {
            const uint32_t dark = 0xFF46464C, light = 0xFF64646C;  // BGRA
            const uint32_t texels[4] = {dark, light, light, dark};
            gl::GenTextures(1, &checker_);
            gl::BindTexture(gl::TEXTURE_2D, checker_);
            gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::NEAREST);
            gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
            gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::REPEAT);
            gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::REPEAT);
            gl::TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA8, 2, 2, 0, gl::BGRA, gl::UNSIGNED_INT_8_8_8_8_REV, texels);
        }
        if (x1 > x0 && y1 > y0)
            draw->AddImage(static_cast<ImTextureID>(checker_), ImVec2(x0, y0), ImVec2(x1, y1),
                           ImVec2((x0 - a.x) / (2 * kSquare), (y0 - a.y) / (2 * kSquare)),
                           ImVec2((x1 - a.x) / (2 * kSquare), (y1 - a.y) / (2 * kSquare)), IM_COL32(255, 255, 255, alpha));
    }
    draw->AddImage(static_cast<ImTextureID>(view_.id), toScreen(0, 0), toScreen(static_cast<float>(w), static_cast<float>(h)),
                   ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, static_cast<int>(255 * opacity())));
    if (live) draw->AddRect(toScreen(static_cast<float>(camX), static_cast<float>(camY)),
                            toScreen(static_cast<float>(camX + camW), static_cast<float>(camY + camH)),
                            IM_COL32(255, 80, 80, 220), 0, 0, 2);
    draw->PopClipRect();
    if (ImGui::IsItemFocused() && !mapOnly_) theme::focusFrame(draw, ImVec2(origin.x + 1, origin.y + 1), ImVec2(origin.x + size.x - 1, origin.y + size.y - 1));
    char info[96];
    std::snprintf(info, sizeof info, "%dx%d  %.0f%%", w, h, zoom_ * 100);
    const ImVec2 infoSize = ImGui::CalcTextSize(info);
    draw->AddRectFilled(ImVec2(origin.x + 2, origin.y + 2), ImVec2(origin.x + 10 + infoSize.x, origin.y + 6 + infoSize.y),
                        IM_COL32(0, 0, 0, 160), 3);
    draw->AddText(ImVec2(origin.x + 6, origin.y + 4), IM_COL32(255, 255, 255, 230), info);
    if (hovered && !mapOnly_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        ImGui::SetTooltip("%s", tr("Arrastra para moverte, rueda para acercar o alejar,\ndoble clic para verlo entero.\nCon el mando: stick derecho para moverte, L2 / R2 para acercar o alejar, Y para verlo entero."));
}

void LevelMapsWindow::drawExport() {
    ImGui::SeparatorText(tr("Exportar"));
    bool changed = ImGui::Checkbox(tr("Plano de fondo"), &look_.backPlane);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("El plano de detrás del escenario. Si el juego lo mueve más despacio\n"
                                   "(parallax), en el mapa sale descolocado: quítalo para ver solo el nivel."));
    ImGui::SameLine();
    changed |= ImGui::Checkbox(tr("Fondo transparente"), &look_.transparent);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    const char* scales[] = {"x1", "x2", "x3", "x4"};
    int scale = look_.scale - 1;
    if (ImGui::Combo(tr("Escala"), &scale, scales, 4)) look_.scale = scale + 1;
    if (changed) {
        // The textures show the map as it will be saved.
        for (Texture& t : thumbs_) t.version = ~0ull, t.uploaded = 0;
        view_.version = ~0ull;
        view_.uploaded = 0;
    }
    const std::vector<LevelMap::Scene>& scenes = map_.scenes();
    int index = selected_ >= 0 && selected_ < static_cast<int>(scenes.size()) ? selected_ : map_.current();
    if (index < 0 && !scenes.empty()) index = static_cast<int>(scenes.size()) - 1;
    ImGui::SameLine();
    ImGui::BeginDisabled(index < 0);
    if (ImGui::Button(tr("Guardar esta escena"))) {
        const std::string path = exportScene(index);
        message_ = path.empty() ? std::string(tr("No se pudo guardar el PNG.")) : trf("Guardado en %s", path.c_str());
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(scenes.empty());
    if (ImGui::Button(tr("Guardar todas"))) {
        int saved = 0;
        for (int i = 0; i < static_cast<int>(scenes.size()); ++i) saved += !exportScene(i).empty();
        message_ = saved == static_cast<int>(scenes.size()) ? trf("%d escenas guardadas en %s", saved, gameFolder().c_str())
                                                            : std::string(tr("No se pudieron guardar todos los PNG."));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Abrir la carpeta"))) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(gameFolder()), ec);
        plum::openInSystem(gameFolder());
    }
    if (!message_.empty()) ImGui::TextDisabled("%s", message_.c_str());
}

}  // namespace plumemu
