#include "frontend/theme.h"
#include "frontend/map_viewer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/i18n.h"
#include "core/level_map.h"
#include "frontend/file_dialog.h"
#include "imgui.h"
#include "render/gl.h"
#include "stb_image.h"

namespace plumemu {

namespace gl = plum::gl;
namespace fs = std::filesystem;
using plum::LevelMap;

namespace {

constexpr int kMaxTexture = 8192;
constexpr int kThumbWidth = 210, kThumbHeight = 64;

// A PNG's pixels, 0xAARRGGBB (0: transparent), as the maps have them.
bool loadPng(const std::string& path, std::vector<uint32_t>& pixels, int* w, int* h) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    const std::vector<unsigned char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (file.empty()) return false;
    int n = 0;
    stbi_uc* rgba = stbi_load_from_memory(file.data(), static_cast<int>(file.size()), w, h, &n, 4);
    if (!rgba) return false;
    pixels.resize(static_cast<size_t>(*w) * *h);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const stbi_uc* p = rgba + i * 4;
        pixels[i] = p[3] < 128 ? 0 : 0xFF000000u | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
    }
    stbi_image_free(rgba);
    return true;
}

// A texture of the pixels, shrunk by whole steps to at most maxSide on its longest side.
unsigned int texture(const std::vector<uint32_t>& pixels, int w, int h, int maxSide, int* tw, int* th) {
    const int step = std::max(1, (std::max(w, h) + maxSide - 1) / maxSide);
    *tw = std::max(1, w / step);
    *th = std::max(1, h / step);
    std::vector<uint32_t> small;
    const uint32_t* data = pixels.data();
    if (step > 1) {
        small.resize(static_cast<size_t>(*tw) * *th);
        for (int y = 0; y < *th; ++y)
            for (int x = 0; x < *tw; ++x) small[static_cast<size_t>(y) * *tw + x] = pixels[static_cast<size_t>(y * step) * w + x * step];
        data = small.data();
    }
    unsigned int id = 0;
    gl::GenTextures(1, &id);
    gl::BindTexture(gl::TEXTURE_2D, id);
    gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::LINEAR);
    gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
    gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::CLAMP_TO_EDGE);
    gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::CLAMP_TO_EDGE);
    gl::TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA8, *tw, *th, 0, gl::BGRA, gl::UNSIGNED_INT_8_8_8_8_REV, data);
    return id;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

MapViewerWindow::~MapViewerWindow() { dropTextures(); }

void MapViewerWindow::dropTextures() {
    for (Map& m : maps_) {
        if (m.thumb) gl::DeleteTextures(1, &m.thumb);
        m.thumb = 0;
        m.thumbTried = false;
    }
    if (view_) gl::DeleteTextures(1, &view_);
    view_ = 0;
    if (checker_) gl::DeleteTextures(1, &checker_);
    checker_ = 0;
}

void MapViewerWindow::open() {
    open_ = true;
    scan();
    if (selected_ < 0 && !maps_.empty()) choose(0);  // something to see at once
}

void MapViewerWindow::scan() {
    const std::string chosen = selected_ >= 0 ? maps_[static_cast<size_t>(selected_)].path : std::string();
    dropTextures();
    maps_.clear();
    selected_ = -1;
    std::error_code ec;
    for (fs::directory_iterator games(fs::u8path(folder_), ec), end; !ec && games != end; games.increment(ec)) {
        if (!games->is_directory(ec)) continue;
        const std::string game = games->path().filename().u8string();
        for (fs::directory_iterator files(games->path(), ec), fend; !ec && files != fend; files.increment(ec)) {
            if (!files->is_regular_file(ec) || lower(files->path().extension().u8string()) != ".png") continue;
            Map m;
            m.game = game;
            m.path = files->path().u8string();
            m.name = files->path().stem().u8string();
            // "<game> - World 1-1": the level, without the game's name again.
            const std::string prefix = game + " - ";
            if (m.name.size() > prefix.size() && m.name.compare(0, prefix.size(), prefix) == 0) m.name = m.name.substr(prefix.size());
            maps_.push_back(std::move(m));
        }
        ec.clear();
    }
    std::sort(maps_.begin(), maps_.end(), [](const Map& a, const Map& b) {
        return a.game != b.game ? lower(a.game) < lower(b.game) : lower(a.name) < lower(b.name);
    });
    for (size_t i = 0; i < maps_.size(); ++i)
        if (maps_[i].path == chosen) choose(static_cast<int>(i));
}

void MapViewerWindow::choose(int index) {
    if (view_) gl::DeleteTextures(1, &view_);
    view_ = 0;
    width_ = height_ = 0;
    selected_ = index;
    fitPending_ = true;
    message_.clear();
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    if (!loadPng(maps_[static_cast<size_t>(index)].path, pixels, &w, &h)) {
        message_ = tr("No se pudo abrir el PNG.");
        return;
    }
    int tw = 0, th = 0;
    view_ = texture(pixels, w, h, kMaxTexture, &tw, &th);
    width_ = w;
    height_ = h;
}

void MapViewerWindow::draw() {
    if (!open_) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(960.0f, display.x * 0.92f), std::min(600.0f, display.y * 0.85f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (!theme::beginScreen(tr("Visor de mapas"), &open_)) {
        ImGui::End();
        return;
    }
    if (!open_) {
        // Closed: its textures go (they can be large).
        dropTextures();
        ImGui::End();
        return;
    }
    const float bottom = ImGui::GetFrameHeightWithSpacing() * 2.5f;
    theme::beginChild("maps", ImVec2(kThumbWidth + 28.0f, -bottom), true);
    drawList();
    ImGui::EndChild();
    ImGui::SameLine();
    theme::beginChild("view", ImVec2(0, -bottom), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawViewer();
    ImGui::EndChild();
    drawExport();
    ImGui::End();
}

void MapViewerWindow::drawList() {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", tr("Buscar"), filter_, sizeof filter_);
    if (maps_.empty()) {
        ImGui::TextWrapped("%s", tr("Aún no hay mapas guardados. Los niveles que plumemu lee del juego se guardan "
                                    "solos; los que sacas jugando, con Guardar en Mapas de niveles."));
        return;
    }
    const std::string filter = lower(filter_);
    bool madeThumb = false;  // one a frame: the list opens at once even with many maps
    std::string game;
    bool gameOpen = false;
    for (int i = 0; i < static_cast<int>(maps_.size()); ++i) {
        Map& m = maps_[static_cast<size_t>(i)];
        if (!filter.empty() && lower(m.game + " " + m.name).find(filter) == std::string::npos) continue;
        if (m.game != game) {
            game = m.game;
            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            gameOpen = ImGui::CollapsingHeader(game.c_str());
        }
        if (!gameOpen) continue;
        ImGui::PushID(i);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##map", selected_ == i, 0, ImVec2(kThumbWidth, kThumbHeight + ImGui::GetTextLineHeightWithSpacing())))
            choose(i);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m.path.c_str());
        if (ImGui::IsItemVisible() && !m.thumbTried && !madeThumb) {
            m.thumbTried = madeThumb = true;
            std::vector<uint32_t> pixels;
            int w = 0, h = 0;
            if (loadPng(m.path, pixels, &w, &h)) m.thumb = texture(pixels, w, h, kThumbWidth * 4, &m.thumbWidth, &m.thumbHeight);
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (m.thumb) {
            const float scale = std::min(static_cast<float>(kThumbWidth) / m.thumbWidth, static_cast<float>(kThumbHeight) / m.thumbHeight);
            const float w = m.thumbWidth * scale, h = m.thumbHeight * scale;
            const ImVec2 p(at.x + (kThumbWidth - w) / 2, at.y + (kThumbHeight - h) / 2);
            draw->AddImage(static_cast<ImTextureID>(m.thumb), p, ImVec2(p.x + w, p.y + h));
        }
        draw->PushClipRect(at, ImVec2(at.x + kThumbWidth, at.y + kThumbHeight + ImGui::GetTextLineHeightWithSpacing()), true);
        draw->AddText(ImVec2(at.x, at.y + kThumbHeight + 2), ImGui::GetColorU32(ImGuiCol_Text), m.name.c_str());
        draw->PopClipRect();
        ImGui::PopID();
    }
}

void MapViewerWindow::drawViewer() {
    if (!view_ || width_ <= 0 || height_ <= 0) {
        ImGui::TextDisabled("%s", maps_.empty() ? "" : tr("Elige un mapa de la lista: arrástralo para moverte y usa la rueda para acercarte."));
        return;
    }
    const float w = static_cast<float>(width_), h = static_cast<float>(height_);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 8 || size.y < 8) return;
    const float fitZoom = std::min(size.x / w, size.y / h);
    if (fitPending_) {
        zoom_ = fitZoom;
        centerX_ = w / 2;
        centerY_ = h / 2;
        fitPending_ = false;
    }
    ImGui::InvisibleButton("map", size);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        centerX_ -= io.MouseDelta.x / zoom_;
        centerY_ -= io.MouseDelta.y / zoom_;
    }
    // The pad's cursor on the map: right stick moves, L2 / R2 zoom, Y shows it whole.
    const theme::PadMove pad = theme::padMove(ImGui::IsItemFocused(), io.DeltaTime);
    if (pad.any()) {
        centerX_ += pad.x / zoom_;
        centerY_ += pad.y / zoom_;
        zoom_ = std::clamp(zoom_ * pad.zoom, std::min(fitZoom, 1.0f) / 2, 16.0f);
        if (pad.fit) fitPending_ = true;
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) fitPending_ = true;
    if (hovered && io.MouseWheel != 0) {
        const ImVec2 m = io.MousePos;
        const float mx = centerX_ + (m.x - origin.x - size.x / 2) / zoom_, my = centerY_ + (m.y - origin.y - size.y / 2) / zoom_;
        zoom_ = std::clamp(zoom_ * std::pow(1.25f, io.MouseWheel), std::min(fitZoom, 1.0f) / 2, 16.0f);
        centerX_ = mx - (m.x - origin.x - size.x / 2) / zoom_;
        centerY_ = my - (m.y - origin.y - size.y / 2) / zoom_;
    }
    auto toScreen = [&](float x, float y) {
        return ImVec2(origin.x + size.x / 2 + (x - centerX_) * zoom_, origin.y + size.y / 2 + (y - centerY_) * zoom_);
    };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    // Squares behind what the map leaves transparent (never seen): one quad, a 2x2
    // texture repeated.
    const ImVec2 a = toScreen(0, 0), b = toScreen(w, h);
    const float x0 = std::max(a.x, origin.x), y0 = std::max(a.y, origin.y);
    const float x1 = std::min(b.x, origin.x + size.x), y1 = std::min(b.y, origin.y + size.y);
    if (!checker_) {
        const uint32_t dark = 0xFF46464C, light = 0xFF64646C;
        const uint32_t texels[4] = {dark, light, light, dark};
        gl::GenTextures(1, &checker_);
        gl::BindTexture(gl::TEXTURE_2D, checker_);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::NEAREST);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::REPEAT);
        gl::TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::REPEAT);
        gl::TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA8, 2, 2, 0, gl::BGRA, gl::UNSIGNED_INT_8_8_8_8_REV, texels);
    }
    constexpr float kSquare = 12;
    if (x1 > x0 && y1 > y0)
        draw->AddImage(static_cast<ImTextureID>(checker_), ImVec2(x0, y0), ImVec2(x1, y1),
                       ImVec2((x0 - a.x) / (2 * kSquare), (y0 - a.y) / (2 * kSquare)),
                       ImVec2((x1 - a.x) / (2 * kSquare), (y1 - a.y) / (2 * kSquare)));
    draw->AddImage(static_cast<ImTextureID>(view_), a, b);
    draw->PopClipRect();
    if (ImGui::IsItemFocused()) theme::focusFrame(draw, ImVec2(origin.x + 1, origin.y + 1), ImVec2(origin.x + size.x - 1, origin.y + size.y - 1));
    char info[96];
    std::snprintf(info, sizeof info, "%dx%d  %.0f%%", width_, height_, zoom_ * 100);
    const ImVec2 infoSize = ImGui::CalcTextSize(info);
    draw->AddRectFilled(ImVec2(origin.x + 2, origin.y + 2), ImVec2(origin.x + 10 + infoSize.x, origin.y + 6 + infoSize.y), IM_COL32(0, 0, 0, 160), 3);
    draw->AddText(ImVec2(origin.x + 6, origin.y + 4), IM_COL32(255, 255, 255, 230), info);
    if (hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        ImGui::SetTooltip("%s", tr("Arrastra para moverte, rueda para acercar o alejar,\ndoble clic para verlo entero.\nCon el mando: stick derecho para moverte, L2 / R2 para acercar o alejar, Y para verlo entero."));
}

void MapViewerWindow::drawExport() {
    ImGui::SeparatorText(tr("Exportar"));
    const bool chosen = selected_ >= 0 && selected_ < static_cast<int>(maps_.size());
    ImGui::SetNextItemWidth(70);
    const char* scales[] = {"x2", "x3", "x4"};
    int scale = scale_ - 2;
    if (ImGui::Combo(tr("Escala"), &scale, scales, 3)) scale_ = scale + 2;
    ImGui::SameLine();
    ImGui::BeginDisabled(!chosen);
    if (ImGui::Button(tr("Guardar ampliado"))) {
        const Map& m = maps_[static_cast<size_t>(selected_)];
        std::vector<uint32_t> pixels;
        int w = 0, h = 0;
        std::vector<uint8_t> png;
        bool ok = loadPng(m.path, pixels, &w, &h);
        if (ok) {
            LevelMap::Look look;
            look.transparent = true;
            look.scale = scale_;
            ok = LevelMap::encodePng(LevelMap::sceneOf(std::move(pixels), w, h, 0), look, png);
        }
        const fs::path source = fs::u8path(m.path);
        const std::string path = (source.parent_path() / source.stem()).u8string() + " x" + std::to_string(scale_) + ".png";
        if (ok) {
            std::ofstream out(fs::u8path(path), std::ios::binary);
            out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
            ok = static_cast<bool>(out);
        }
        message_ = ok ? trf("Guardado en %s", path.c_str()) : std::string(tr("No se pudo guardar el PNG."));
        if (ok) scan();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tr("Una copia del mapa con cada píxel hecho un bloque, a su lado en la carpeta\n"
                                   "(para imprimirlo o verlo nítido en pantallas grandes)."));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Abrir la carpeta"))) {
        const std::string where = chosen ? fs::u8path(maps_[static_cast<size_t>(selected_)].path).parent_path().u8string() : folder_;
        std::error_code ec;
        fs::create_directories(fs::u8path(where), ec);
        plum::openInSystem(where);
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Actualizar"))) scan();
    if (!message_.empty()) ImGui::TextDisabled("%s", message_.c_str());
}

}  // namespace plumemu
