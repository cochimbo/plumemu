#include "frontend/theme.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "imgui_internal.h"  // the windows' title bars
#include "press_start_2p_ttf.h"
#include "vt323_ttf.h"

namespace theme {
namespace {

Look gLook;  // the look in use

// The palette: night-blue panels, black frames lit on the inside, plumemu's red as the
// accent, cream text and a gold cursor.
constexpr ImU32 kInk = IM_COL32(0x00, 0x00, 0x00, 0xFF);
ImU32 kPanel = IM_COL32(0x06, 0x08, 0x1A, 0xFF);  // as the look in use shows it
ImU32 kPlate = IM_COL32(0x1A, 0x25, 0x52, 0xFF);  // as the look in use shows it
ImU32 kEdge = IM_COL32(0x3B, 0x4A, 0x8F, 0xFF);  // as the look in use shows it
ImU32 kCream = IM_COL32(0xF4, 0xE9, 0xC8, 0xFF);  // as the look in use shows it
ImU32 kMuted = IM_COL32(0x9F, 0xB0, 0xFF, 0xFF);  // as the look in use shows it
ImU32 kRed = IM_COL32(0xC2, 0x26, 0x1E, 0xFF);  // as the look in use shows it
ImU32 kRedLit = IM_COL32(0xFF, 0x8A, 0x80, 0xFF);  // as the look in use shows it
ImU32 kRedDark = IM_COL32(0x5A, 0x0C, 0x08, 0xFF);  // as the look in use shows it
ImU32 kGold = IM_COL32(0xFF, 0xD2, 0x3A, 0xFF);  // as the look in use shows it
ImU32 kChrome = kCream;

Fonts gFonts;

ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return tint(ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a)); }

ImFont* addFont(const unsigned char* data, size_t size, float px, const ImWchar* ranges) {
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;  // a static array
    cfg.OversampleH = cfg.OversampleV = 1;  // pixel fonts: crisp, never smoothed
    cfg.PixelSnapH = true;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(size), px, &cfg,
                                                      ranges);
}

// Text in the title font with a hard black drop shadow, the way a game's menu draws it.
void shadowText(ImDrawList* d, ImVec2 pos, float size, const char* begin, const char* end, ImU32 color = kCream,
                float alpha = 1.0f) {
    const float o = std::max(1.0f, std::floor(size / 8.0f));
    auto a = [alpha](ImU32 c) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(((c >> 24) & 0xFF) * alpha) << 24); };
    d->AddText(gFonts.title, size, ImVec2(pos.x + o, pos.y + o), a(kInk), begin, end);
    d->AddText(gFonts.title, size, pos, a(color), begin, end);
}

// A bevelled block: a black frame, `fill`, a light top-left edge and a dark bottom-right one.
void block(ImDrawList* d, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 light, ImU32 dark, float t) {
    d->AddRectFilled(a, b, kInk);
    d->AddRectFilled(ImVec2(a.x + t, a.y + t), ImVec2(b.x - t, b.y - t), fill);
    d->AddRectFilled(ImVec2(a.x + t, a.y + t), ImVec2(b.x - t, a.y + 2 * t), light);
    d->AddRectFilled(ImVec2(a.x + t, a.y + t), ImVec2(a.x + 2 * t, b.y - t), light);
    d->AddRectFilled(ImVec2(a.x + t, b.y - 2 * t), ImVec2(b.x - t, b.y - t), dark);
    d->AddRectFilled(ImVec2(b.x - 2 * t, a.y + t), ImVec2(b.x - t, b.y - t), dark);
}

// One of the pad's buttons: a square block for a letter, a wider one for L1, Start...
float padButton(ImDrawList* d, ImVec2 pos, float line, const char* label, size_t len) {
    const float h = std::floor(line * 1.1f);
    const float textSize = std::floor(line * 0.8f);
    const ImVec2 t = ImGui::GetFont()->CalcTextSizeA(textSize, 1e9f, 0.0f, label, label + len);
    const float w = len == 1 ? h : std::floor(t.x + h * 0.6f);
    const ImVec2 a(pos.x, pos.y + (line - h) * 0.5f), b(a.x + w, a.y + h);
    const float u = std::max(1.0f, std::floor(h / 10.0f));
    ImU32 fill = tint(IM_COL32(0x2A, 0x31, 0x70, 0xFF));
    if (len == 1) {
        switch (label[0]) {  // the Super Nintendo's coloured face buttons
            case 'A': fill = IM_COL32(0x2A, 0x8A, 0x3A, 0xFF); break;
            case 'B': fill = IM_COL32(0xB0, 0x28, 0x20, 0xFF); break;
            case 'X': fill = IM_COL32(0x2A, 0x50, 0xC0, 0xFF); break;
            case 'Y': fill = IM_COL32(0xC0, 0x9A, 0x14, 0xFF); break;
            default: break;
        }
    }
    block(d, a, b, fill, IM_COL32(255, 255, 255, 70), IM_COL32(0, 0, 0, 110), u);
    d->AddText(ImGui::GetFont(), textSize, ImVec2(std::floor(a.x + (w - t.x) * 0.5f), std::floor(a.y + (h - t.y) * 0.5f)),
               IM_COL32_WHITE, label, label + len);
    return w;
}

bool isPadButton(const char* s, size_t len) {
    static const char* const kNames[] = {"A", "B", "C", "X", "Y", "Z", "L", "R", "L1", "R1", "L2", "R2", "Start", "Select", "Mode"};
    for (const char* n : kNames)
        if (std::strlen(n) == len && std::strncmp(n, s, len) == 0) return true;
    return false;
}

}  // namespace

const Fonts& fonts() { return gFonts; }

float bodySize(float base) { return std::round(base * 1.35f); }
float titleSize(float base) { return std::max(8.0f, std::floor(base * 0.9f / 8.0f + 0.5f) * 8.0f); }

namespace {
// A look's own typeface, read once from its file (kept: the atlas does not own it).
const std::vector<unsigned char>* readFont(const std::string& file) {
    static std::map<std::string, std::vector<unsigned char>> cache;
    if (file.empty()) return nullptr;
    auto it = cache.find(file);
    if (it == cache.end()) {
        std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
        it = cache.emplace(file, std::vector<unsigned char>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>())).first;
    }
    return it->second.size() > 1000 ? &it->second : nullptr;
}
}  // namespace

void addBodyFont(float size, const ImWchar* ranges) {
    if (const auto* own = readFont(gLook.font)) {
        gFonts.body = addFont(own->data(), own->size(), size, ranges);  // a normal typeface: the plain size
        return;
    }
    size = bodySize(size);
    gFonts.body = addFont(kVT323, sizeof(kVT323), size, ranges);
}

void addTitleFont(float size, const ImWchar* ranges) {
    if (const auto* own = readFont(gLook.titleFont)) {
        gFonts.title = addFont(own->data(), own->size(), std::floor(size * 1.1f), ranges);
        return;
    }
    size = titleSize(size);
    gFonts.title = addFont(kPressStart2P, sizeof(kPressStart2P), size, ranges);
}

namespace {

float wrapHue(float h) { return h - 360.0f * std::floor(h / 360.0f); }

void toHsv(float r, float g, float b, float& h, float& s, float& v) {
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    h = 0;
    if (d > 0) {
        if (mx == r) h = 60.0f * std::fmod((g - b) / d + 6.0f, 6.0f);
        else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
        else h = 60.0f * ((r - g) / d + 4.0f);
    }
}

void fromHsv(float h, float s, float v, float& r, float& g, float& b) {
    h = wrapHue(h) / 60.0f;
    const float c = v * s, x = c * (1 - std::fabs(std::fmod(h, 2.0f) - 1)), m = v - c;
    const int i = static_cast<int>(h);
    const float rr[] = {c, x, 0, 0, x, c}, gg[] = {x, c, c, x, 0, 0}, bb[] = {0, 0, x, c, c, x};
    r = rr[i % 6] + m;
    g = gg[i % 6] + m;
    b = bb[i % 6] + m;
}

}  // namespace

ImVec4 tint(const ImVec4& c) {
    const Look& l = gLook;
    if (l.bgHue == 0 && l.bgSat == 1 && l.bgVal == 1 && l.accentHue == 0 && l.goldHue == 0 && l.text < 0) return c;
    float h, s, v;
    toHsv(c.x, c.y, c.z, h, s, v);
    float r = c.x, g = c.y, b = c.z;
    if (s > 0.25f && h >= 200 && h <= 270) {  // the navy plates
        fromHsv(h + l.bgHue, std::min(1.0f, s * l.bgSat), std::min(1.0f, v * l.bgVal), r, g, b);
    } else if (s > 0.4f && (h <= 22 || h >= 340)) {  // the red accent
        fromHsv(h + l.accentHue, s, v, r, g, b);
    } else if (s > 0.5f && h >= 35 && h <= 60) {  // the gold
        fromHsv(h + l.goldHue, s, v, r, g, b);
    } else if (l.text >= 0 && s > 0.1f && s < 0.4f && v > 0.85f && h >= 35 && h <= 55) {  // the cream text
        r = static_cast<float>((l.text >> 16) & 0xFF) / 255.0f;
        g = static_cast<float>((l.text >> 8) & 0xFF) / 255.0f;
        b = static_cast<float>(l.text & 0xFF) / 255.0f;
    }
    return ImVec4(r, g, b, c.w);
}

ImU32 tint(ImU32 color) {
    const ImVec4 in = ImGui::ColorConvertU32ToFloat4(color);
    const ImVec4 out = tint(in);
    if (out.x == in.x && out.y == in.y && out.z == in.z) return color;
    return ImGui::ColorConvertFloat4ToU32(out);
}

ImU32 tintWith(const Look& look, ImU32 color) {
    const Look saved = gLook;
    gLook = look;
    const ImU32 out = tint(color);
    gLook = saved;
    return out;
}

namespace {

std::vector<Look> gBuiltIn, gAll;
std::string gLooksFolder;

Look make(const char* name, float bgHue, float bgSat, float bgVal, float accentHue, float goldHue, int text = -1, bool stars = true) {
    Look l;
    l.name = name;
    l.bgHue = bgHue;
    l.bgSat = bgSat;
    l.bgVal = bgVal;
    l.accentHue = accentHue;
    l.goldHue = goldHue;
    l.text = text;
    l.stars = stars;
    return l;
}

// The default palette again, as the look in use shows it.
void refreshPalette() {
    kPanel = tint(IM_COL32(0x06, 0x08, 0x1A, 0xFF));
    kPlate = tint(IM_COL32(0x1A, 0x25, 0x52, 0xFF));
    kEdge = tint(IM_COL32(0x3B, 0x4A, 0x8F, 0xFF));
    kCream = tint(IM_COL32(0xF4, 0xE9, 0xC8, 0xFF));
    kMuted = tint(IM_COL32(0x9F, 0xB0, 0xFF, 0xFF));
    kRed = tint(IM_COL32(0xC2, 0x26, 0x1E, 0xFF));
    kRedLit = tint(IM_COL32(0xFF, 0x8A, 0x80, 0xFF));
    kRedDark = tint(IM_COL32(0x5A, 0x0C, 0x08, 0xFF));
    kGold = tint(IM_COL32(0xFF, 0xD2, 0x3A, 0xFF));
    kChrome = kCream;
}

void readUserLooks() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (gLooksFolder.empty() || !fs::is_directory(fs::u8path(gLooksFolder), ec)) return;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(fs::u8path(gLooksFolder), ec))
        if (e.is_regular_file(ec) && e.path().extension() == ".ini") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        Look l;
        l.name = f.stem().u8string();
        std::ifstream in(f);
        std::string line;
        while (std::getline(in, line)) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || line[0] == '#' || line[0] == ';') continue;
            auto trim = [](std::string t) {
                const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
                return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
            };
            const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
            if (k == "name" && !v.empty()) l.name = v;
            else if (k == "bg_hue") l.bgHue = static_cast<float>(std::atof(v.c_str()));
            else if (k == "bg_sat") l.bgSat = static_cast<float>(std::atof(v.c_str()));
            else if (k == "bg_val") l.bgVal = static_cast<float>(std::atof(v.c_str()));
            else if (k == "accent_hue") l.accentHue = static_cast<float>(std::atof(v.c_str()));
            else if (k == "gold_hue") l.goldHue = static_cast<float>(std::atof(v.c_str()));
            else if (k == "text") l.text = v.empty() ? -1 : static_cast<int>(std::strtol(v.c_str() + (v[0] == '#'), nullptr, 16));
            else if (k == "stars") l.stars = v != "no" && v != "0" && v != "false";
            else if (k == "font" || k == "title_font") {
                fs::path p = fs::u8path(v);
                if (p.is_relative()) p = f.parent_path() / p;
                (k == "font" ? l.font : l.titleFont) = p.u8string();
            }
        }
        gAll.push_back(l);
    }
}

}  // namespace

const std::vector<Look>& looks() {
    if (gAll.empty()) {
        gAll = {make("Noche", 0, 1, 1, 0, 0),
                make("Atardecer", 80, 1, 1.05f, 22, -6),
                make("Bosque", -100, 0.9f, 0.95f, 140, 0),
                make("Océano", -30, 1, 1.1f, 190, 10),
                make("Rosa", 100, 0.9f, 1.1f, 0, 0),
                make("Fósforo", -120, 0.9f, 0.9f, 110, 0, 0xB6FFB0, true),
                make("Ceniza", 0, 0.12f, 1.0f, 0, 0, -1, false)};
        readUserLooks();
    }
    return gAll;
}

void setLooksFolder(const std::string& folder) {
    gLooksFolder = folder;
    gAll.clear();
    const std::string current = gLook.name;
    looks();
    setLook(current);
}

const std::string& looksFolder() { return gLooksFolder; }

void setLook(const std::string& name) {
    const std::vector<Look>& all = looks();
    gLook = all.front();
    for (const Look& l : all)
        if (l.name == name) gLook = l;
    refreshPalette();
}

const Look& look() { return gLook; }

namespace {
float gScale = 1.0f;
}

float scale() { return gScale; }

void apply(float scale) {
    gScale = scale;
    refreshPalette();
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = s.ChildRounding = s.FrameRounding = s.PopupRounding = 0.0f;
    s.ScrollbarRounding = s.GrabRounding = s.TabRounding = 0.0f;
    s.WindowBorderSize = s.PopupBorderSize = 4.0f;  // the black frame; decorateWindows lights its inside
    s.FrameBorderSize = 2.0f;
    s.ChildBorderSize = 2.0f;
    s.WindowPadding = ImVec2(14, 12);
    s.FramePadding = ImVec2(10, 4);
    s.ItemSpacing = ImVec2(8, 6);
    s.ItemInnerSpacing = ImVec2(6, 5);
    s.ScrollbarSize = 14.0f;
    s.GrabMinSize = 14.0f;
    s.TabBarBorderSize = 2.0f;
    s.TabBarOverlineSize = 4.0f;
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.SeparatorTextBorderSize = 2.0f;
    s.AntiAliasedLines = false;  // hard pixels
    s.AntiAliasedFill = false;

    ImVec4* c = s.Colors;
    const ImVec4 red = rgb(0xC2, 0x26, 0x1E), redLit = rgb(0xFF, 0x5A, 0x4A), gold = rgb(0xFF, 0xD2, 0x3A);
    c[ImGuiCol_Text] = rgb(0xF4, 0xE9, 0xC8);
    c[ImGuiCol_TextDisabled] = rgb(0x7F, 0x8F, 0xD8);
    c[ImGuiCol_WindowBg] = rgb(0x0B, 0x10, 0x30, 0.97f);
    c[ImGuiCol_ChildBg] = rgb(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = rgb(0x06, 0x08, 0x1A, 0.98f);
    c[ImGuiCol_Border] = rgb(0x00, 0x00, 0x00);
    c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = rgb(0x06, 0x08, 0x1A);
    c[ImGuiCol_FrameBgHovered] = rgb(0x1A, 0x25, 0x52);
    c[ImGuiCol_FrameBgActive] = rgb(0x2A, 0x3A, 0x8A);
    c[ImGuiCol_TitleBg] = rgb(0x06, 0x08, 0x1A);
    c[ImGuiCol_TitleBgActive] = rgb(0x0F, 0x16, 0x40);
    c[ImGuiCol_TitleBgCollapsed] = rgb(0x06, 0x08, 0x1A, 0.9f);
    c[ImGuiCol_MenuBarBg] = rgb(0x06, 0x08, 0x1A);
    c[ImGuiCol_ScrollbarBg] = rgb(0x06, 0x08, 0x1A, 0.8f);
    c[ImGuiCol_ScrollbarGrab] = rgb(0x3B, 0x4A, 0x8F);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(0x5A, 0x6C, 0xC0);
    c[ImGuiCol_ScrollbarGrabActive] = gold;
    c[ImGuiCol_CheckMark] = gold;
    c[ImGuiCol_SliderGrab] = red;
    c[ImGuiCol_SliderGrabActive] = redLit;
    c[ImGuiCol_Button] = rgb(0x2A, 0x31, 0x70);
    c[ImGuiCol_ButtonHovered] = rgb(0x3B, 0x4A, 0xA8);
    c[ImGuiCol_ButtonActive] = red;
    c[ImGuiCol_Header] = rgb(0x8A, 0x1E, 0x19);
    c[ImGuiCol_HeaderHovered] = rgb(0xC2, 0x26, 0x1E);
    c[ImGuiCol_HeaderActive] = rgb(0xE0, 0x3A, 0x2E);
    c[ImGuiCol_Separator] = rgb(0x3B, 0x4A, 0x8F);
    c[ImGuiCol_SeparatorHovered] = gold;
    c[ImGuiCol_SeparatorActive] = gold;
    c[ImGuiCol_ResizeGrip] = rgb(0x3B, 0x4A, 0x8F, 0.7f);
    c[ImGuiCol_ResizeGripHovered] = gold;
    c[ImGuiCol_ResizeGripActive] = redLit;
    c[ImGuiCol_Tab] = rgb(0x1A, 0x25, 0x52);
    c[ImGuiCol_TabHovered] = rgb(0xC2, 0x26, 0x1E);
    c[ImGuiCol_TabSelected] = rgb(0x8A, 0x1E, 0x19);
    c[ImGuiCol_TabSelectedOverline] = gold;
    c[ImGuiCol_TabDimmed] = rgb(0x10, 0x16, 0x3A);
    c[ImGuiCol_TabDimmedSelected] = rgb(0x5A, 0x1E, 0x1B);
    c[ImGuiCol_TabDimmedSelectedOverline] = rgb(0x8A, 0x1E, 0x19);
    c[ImGuiCol_PlotLines] = rgb(0xF4, 0xE9, 0xC8);
    c[ImGuiCol_PlotLinesHovered] = gold;
    c[ImGuiCol_PlotHistogram] = red;
    c[ImGuiCol_PlotHistogramHovered] = redLit;
    c[ImGuiCol_TableHeaderBg] = rgb(0x1A, 0x25, 0x52);
    c[ImGuiCol_TableBorderStrong] = rgb(0x3B, 0x4A, 0x8F);
    c[ImGuiCol_TableBorderLight] = rgb(0x1F, 0x2B, 0x66);
    c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = rgb(0xFF, 0xFF, 0xFF, 0.04f);
    c[ImGuiCol_TextLink] = rgb(0xFF, 0xD2, 0x3A);
    c[ImGuiCol_TextSelectedBg] = rgb(0xC2, 0x26, 0x1E, 0.5f);
    c[ImGuiCol_DragDropTarget] = gold;
    c[ImGuiCol_NavCursor] = gold;
    c[ImGuiCol_NavWindowingHighlight] = rgb(0xFF, 0xFF, 0xFF, 0.7f);
    c[ImGuiCol_NavWindowingDimBg] = rgb(0, 0, 0, 0.5f);
    c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.7f);
    if (scale != 1.0f) s.ScaleAllSizes(scale);
}

// ImGui draws the title bar in Begin; this paints over it, up to the close button: the
// title in Press Start 2P with its shadow, a red block at its left, and the window's frame
// lit on its inside edge.
void decorateWindows() {
    ImGuiContext& g = *GImGui;
    if (!gFonts.title) return;
    const ImGuiStyle& style = g.Style;
    for (ImGuiWindow* w : g.Windows) {
        if (!w->Active || w->Hidden || (w->Flags & ImGuiWindowFlags_ChildWindow)) continue;
        const bool popup = (w->Flags & ImGuiWindowFlags_Popup) != 0;
        const bool focused = g.NavWindow && w->RootWindow == g.NavWindow->RootWindow;
        ImDrawList* d = w->DrawList;
        const float b = w->WindowBorderSize;
        // The lit inner edge of the frame, all around.
        if (b >= 2.0f && !(w->Flags & ImGuiWindowFlags_NoBackground)) {
            const ImVec2 lo(w->Pos.x + b, w->Pos.y + b), hi(w->Pos.x + w->Size.x - b, w->Pos.y + w->Size.y - b);
            const float t = std::max(1.0f, std::floor(b * 0.5f));
            const ImU32 edge = focused ? kEdge : tint(IM_COL32(0x2A, 0x36, 0x6E, 0xFF));
            d->AddRect(lo, hi, edge, 0.0f, 0, t);
        }
        if (popup || (w->Flags & ImGuiWindowFlags_NoTitleBar)) continue;
        const ImRect bar = w->TitleBarRect();
        const float font = w->FontWindowScale * g.FontBaseSize;
        const float size = gFonts.title->FontSize;
        float right = bar.Max.x - b;
        if (w->HasCloseButton) right -= style.FramePadding.x + font + style.ItemInnerSpacing.x;
        const float inner = b + std::max(1.0f, std::floor(b * 0.5f));
        d->PushClipRect(bar.Min, bar.Max, false);
        d->AddRectFilled(ImVec2(bar.Min.x + inner, bar.Min.y + inner), ImVec2(right, bar.Max.y),
                         focused ? tint(IM_COL32(0x0F, 0x16, 0x40, 0xFF)) : kPanel);
        const char* end = ImGui::FindRenderedTextEnd(w->Name);
        const ImVec2 text = gFonts.title->CalcTextSizeA(size, 1e9f, 0.0f, w->Name, end);
        const float block = std::floor(bar.GetHeight() * 0.5f);
        const ImVec2 at(std::floor(bar.Min.x + inner + block * 1.6f), std::floor(bar.Min.y + (bar.GetHeight() - text.y) * 0.5f));
        d->PushClipRect(bar.Min, ImVec2(right, bar.Max.y), true);
        // The red block before the title, like a menu's marker.
        const ImVec2 m(bar.Min.x + inner + block * 0.5f, bar.Min.y + (bar.GetHeight() - block) * 0.5f);
        d->AddRectFilled(m, ImVec2(m.x + block, m.y + block), focused ? kRed : kRedDark);
        d->AddRectFilled(m, ImVec2(m.x + block, m.y + std::max(1.0f, std::floor(block / 5))), focused ? kRedLit : kRed);
        shadowText(d, at, size, w->Name, end, focused ? kCream : kMuted);
        d->PopClipRect();
        if (!w->Collapsed)
            d->AddRectFilled(ImVec2(bar.Min.x + inner, bar.Max.y - 3), ImVec2(bar.Max.x - inner, bar.Max.y),
                             focused ? kEdge : tint(IM_COL32(0x2A, 0x36, 0x6E, 0xFF)));
        d->PopClipRect();
    }
}

void drawBackdrop(ImDrawList* d, ImVec2 min, ImVec2 max, double seconds) {
    const float w = max.x - min.x, h = max.y - min.y;
    if (w <= 0 || h <= 0) return;
    const float u = std::max(4.0f, std::floor(h / 90.0f));  // one "pixel"
    const int cols = static_cast<int>(w / u) + 1, rows = static_cast<int>(h / u) + 1;
    const ImU32 sky[] = {tint(IM_COL32(0x0B, 0x10, 0x30, 255)), tint(IM_COL32(0x10, 0x1A, 0x4A, 255)), tint(IM_COL32(0x16, 0x26, 0x6A, 255)),
                         tint(IM_COL32(0x1F, 0x3A, 0x8A, 255)), tint(IM_COL32(0x2D, 0x57, 0xB0, 255)), tint(IM_COL32(0x4A, 0x7C, 0xD0, 255))};
    const int bands = static_cast<int>(sizeof sky / sizeof sky[0]);
    const int rowsPerBand = std::max(1, rows / bands + 1);
    for (int b = 0; b < bands; ++b) {
        const float y0 = min.y + b * rowsPerBand * u;
        if (y0 >= max.y) break;
        d->AddRectFilled(ImVec2(min.x, y0), ImVec2(max.x, std::min(max.y, y0 + rowsPerBand * u)), sky[b]);
    }
    // Stars: a fixed scatter, each blinking on its own beat.
    const int tick = static_cast<int>(seconds * 3.0);
    for (int i = 0; gLook.stars && i < cols * rows / 60; ++i) {
        const unsigned hsh = static_cast<unsigned>(i) * 2654435761u;
        const int cx = static_cast<int>(hsh % static_cast<unsigned>(cols)), cy = static_cast<int>((hsh >> 12) % static_cast<unsigned>(rows * 6 / 10));
        if ((tick + i) % 3 == 0) continue;
        const float x = min.x + cx * u, y = min.y + cy * u;
        d->AddRectFilled(ImVec2(x, y), ImVec2(x + u, y + u), IM_COL32(255, 255, 255, 255));
    }
    // The moon.
    const float mx = min.x + std::floor(cols * 0.8f) * u, my = min.y + std::floor(rows * 0.12f) * u;
    if (gLook.stars) {
        d->AddRectFilled(ImVec2(mx, my), ImVec2(mx + 8 * u, my + 8 * u), tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)));
        d->AddRectFilled(ImVec2(mx + u, my + u), ImVec2(mx + 7 * u, my + 7 * u), tint(IM_COL32(0xFF, 0xF3, 0xA0, 255)));
    }
    // Mountains: triangular waves, each layer drifting at its own speed.
    struct Layer { ImU32 color; float base, slope, speed; int period; };
    const Layer layers[] = {{tint(IM_COL32(0x2A, 0x2A, 0x6A, 255)), 0.62f, 0.35f, 0.4f, 70},
                            {tint(IM_COL32(0x1C, 0x1C, 0x52, 255)), 0.72f, 0.5f, 1.0f, 46},
                            {tint(IM_COL32(0x10, 0x10, 0x36, 255)), 0.82f, 0.4f, 2.4f, 30}};
    for (const Layer& l : layers) {
        const int shift = static_cast<int>(seconds * l.speed);
        for (int c = 0; c < cols; ++c) {
            const int k = (c + shift) % l.period;
            const float tri = std::abs(static_cast<float>(k) - l.period * 0.5f);
            const int top = static_cast<int>(rows * l.base - tri * l.slope);
            const float y = min.y + top * u;
            if (y >= max.y) continue;
            d->AddRectFilled(ImVec2(min.x + c * u, y), ImVec2(min.x + (c + 1) * u, max.y), l.color);
        }
    }
    // A scanline veil, every other row of pixels.
    for (float y = min.y; y < max.y; y += u * 2)
        d->AddRectFilled(ImVec2(min.x, y + u), ImVec2(max.x, y + u * 2 > max.y ? max.y : y + u * 2), IM_COL32(0, 0, 0, 26));
}

void drawPixelCover(ImDrawList* d, ImVec2 min, ImVec2 max, const char* seed) {
    unsigned h = 2166136261u;
    for (const char* c = seed; *c; ++c) h = (h ^ static_cast<unsigned char>(*c)) * 16777619u;
    auto rnd = [&h]() {
        h = h * 1103515245u + 12345u;
        return (h >> 16) & 0x7FFF;
    };
    const float hue = static_cast<float>(h % 360) / 360.0f;
    auto col = [](float hh, float sat, float val) {
        float r, g, b;
        ImGui::ColorConvertHSVtoRGB(hh - std::floor(hh), sat, val, r, g, b);
        return IM_COL32(static_cast<int>(r * 255), static_cast<int>(g * 255), static_cast<int>(b * 255), 255);
    };
    const float w = max.x - min.x, hgt = max.y - min.y;
    const int cols = 16, rows = std::max(8, static_cast<int>(std::round(cols * hgt / w)));
    const float cw = w / cols, ch = hgt / rows;
    auto cell = [&](int x, int y, int nx, int ny, ImU32 c) {
        d->AddRectFilled(ImVec2(std::floor(min.x + x * cw), std::floor(min.y + y * ch)),
                         ImVec2(std::floor(min.x + (x + nx) * cw), std::floor(min.y + (y + ny) * ch)), c);
    };
    for (int b = 0; b < 6; ++b)  // the sky, dark at the top
        cell(0, b * rows / 6, cols, (b + 1) * rows / 6 - b * rows / 6, col(hue, 0.75f - b * 0.07f, 0.22f + b * 0.11f));
    const int sun = static_cast<int>(rnd() % 8) + 3;
    cell(sun, rows / 10, 3, 3, col(hue + 0.12f, 0.5f, 1.0f));
    const int phase = static_cast<int>(rnd() % 9);
    for (int x = 0; x < cols; ++x) {  // mountains
        const int top = rows * 62 / 100 - std::abs(((x + phase) % 8) - 4) * rows / 40 - static_cast<int>(rnd() % 2);
        cell(x, top, 1, rows - top, col(hue, 0.7f, 0.18f));
    }
    // A character in the middle: 4x7 cells, mirrored, with its black outline.
    bool bits[7][4];
    for (auto& row : bits) for (bool& v : row) v = rnd() % 100 < 58;
    const int ox = (cols - 8) / 2, oy = rows * 28 / 100;
    for (int pass = 0; pass < 2; ++pass)
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 8; ++x) {
                if (!bits[y][x < 4 ? x : 7 - x]) continue;
                if (pass == 0) cell(ox + x - 0, oy + y - 0, 1, 1, IM_COL32(0, 0, 0, 255));
                else cell(ox + x, oy + y, 1, 1, y < 2 ? col(hue + 0.5f, 0.35f, 1.0f) : y < 5 ? col(hue + 0.45f, 0.8f, 0.95f) : col(hue + 0.1f, 0.9f, 0.9f));
            }
    cell(ox + 2, oy + 2, 1, 1, IM_COL32(255, 255, 255, 255));
    cell(ox + 5, oy + 2, 1, 1, IM_COL32(255, 255, 255, 255));
    d->AddRect(min, max, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.0f);
}

bool primaryButton(const char* label, float width) {
    ImFont* font = gFonts.title ? gFonts.title : ImGui::GetFont();
    float size = font->FontSize;
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float h = std::floor(size * 2.5f + ImGui::GetStyle().FramePadding.y);
    const float w = width < 0 ? ImGui::GetContentRegionAvail().x : width;
    const char* const id = label;
    // A label longer than the button never spills: it shrinks a little first (down to 70%),
    // and what still does not fit is cut with "..." (at a character boundary).
    const float room = std::max(1.0f, w - std::floor(h / 9.0f) * 10.0f);
    ImVec2 t = font->CalcTextSizeA(size, 1e9f, 0.0f, label, end);
    std::string cut;
    if (t.x > room) {
        size = std::max(size * 0.7f, std::min(size, size * room / t.x));
        t = font->CalcTextSizeA(size, 1e9f, 0.0f, label, end);
        if (t.x > room) {
            std::string text(label, end);
            while (!text.empty()) {
                size_t n = text.size() - 1;
                while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;  // back to a UTF-8 start byte
                text.resize(n);
                while (!text.empty() && text.back() == ' ') text.pop_back();
                const std::string tryText = text + "...";
                if (font->CalcTextSizeA(size, 1e9f, 0.0f, tryText.c_str()).x <= room) {
                    text = tryText;
                    break;
                }
            }
            cut = text.empty() ? std::string("...") : text;
            label = cut.c_str();
            end = label + cut.size();
            t = font->CalcTextSizeA(size, 1e9f, 0.0f, label, end);
        }
    }
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused(), held = ImGui::IsItemActive();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float u = std::max(2.0f, std::floor(h / 9.0f));
    block(d, a, ImVec2(a.x + w, a.y + h), held ? kRedDark : kRed, hovered ? IM_COL32(255, 255, 255, 140) : kRedLit,
          IM_COL32(0, 0, 0, 120), u);
    if (hovered) {  // the gold cursor frame, inside so no window's clip cuts it
        d->AddRect(ImVec2(a.x + u, a.y + u), ImVec2(a.x + w - u, a.y + h - u), kGold, 0.0f, 0, u);
        const float s2 = h * 0.28f;  // and a pointer in the left margin
        const ImVec2 c(a.x + u * 3 + s2 * 0.5f, a.y + h * 0.5f);
        d->AddTriangleFilled(ImVec2(c.x - s2 * 0.4f, c.y - s2 * 0.5f), ImVec2(c.x - s2 * 0.4f, c.y + s2 * 0.5f), ImVec2(c.x + s2 * 0.5f, c.y), kGold);
    }
    shadowText(d, ImVec2(std::floor(a.x + (w - t.x) * 0.5f), std::floor(a.y + (h - t.y) * 0.5f + (held ? u : 0))), size, label, end,
               IM_COL32_WHITE);
    return pressed;
}

bool switchButton(const char* id, bool* on, const char* onLabel, const char* offLabel) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float w = std::max(ImGui::CalcTextSize(onLabel).x, ImGui::CalcTextSize(offLabel).x) + style.FramePadding.x * 2;
    ImGui::AlignTextToFramePadding();  // text after it on the line sits as next to a frame
    const ImVec2 a = ImGui::GetCursorScreenPos(), size(w, ImGui::GetFrameHeight());
    const bool pressed = ImGui::InvisibleButton(id, size);
    if (pressed) *on = !*on;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 b(a.x + size.x, a.y + size.y);
    if (*on) d->AddRectFilled(a, b, hovered ? tint(IM_COL32(0xE0, 0x3A, 0x2E, 0xFF)) : kRed);
    else d->AddRectFilled(a, b, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg));
    d->AddRect(a, b, kInk, 0.0f, 0, 2.0f);
    const char* label = *on ? onLabel : offLabel;
    const ImVec2 t = ImGui::CalcTextSize(label);
    d->AddText(ImVec2(a.x + (size.x - t.x) * 0.5f, a.y + (size.y - t.y) * 0.5f),
               *on ? IM_COL32_WHITE : ImGui::GetColorU32(ImGuiCol_TextDisabled), label);
    return pressed;
}

void hint(const char* text) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float line = ImGui::GetTextLineHeight();
    const float space = ImGui::CalcTextSize(" ").x;
    const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const char* p = text;
    while (*p) {
        const char* eol = std::strchr(p, '\n');
        if (!eol) eol = p + std::strlen(p);
        ImVec2 start = ImGui::GetCursorScreenPos();
        start.y += ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;  // after SameLine by a button
        float x = start.x;
        float y = start.y;
        // The right edge: the window's, less a margin; a word that would cross it starts a new row.
        const float maxX = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - 8.0f;
        // Word by word: a pad button's name (A, L1, Start...) on its own, before any ':'
        // or ',', is drawn as the button.
        for (const char* s = p; s < eol;) {
            if (*s == ' ') {
                x += space;
                ++s;
                continue;
            }
            const char* e = s;
            while (e < eol && *e != ' ') ++e;
            if (x > start.x && x + ImGui::CalcTextSize(s, e).x + line > maxX) {
                x = start.x;
                y += line + 2;
            }
            const char* name = e;
            while (name > s && (name[-1] == ':' || name[-1] == ',' || name[-1] == ';')) --name;
            if (isPadButton(s, static_cast<size_t>(name - s))) {
                x += padButton(d, ImVec2(x, y), line, s, static_cast<size_t>(name - s)) + 1;
                s = name;
            }
            if (s < e) {
                d->AddText(ImVec2(x, y), dim, s, e);
                x += ImGui::CalcTextSize(s, e).x;
            }
            s = e;
        }
        ImGui::Dummy(ImVec2(maxX - start.x, y - start.y + line + 2));
        p = *eol ? eol + 1 : eol;
    }
}

}  // namespace theme

namespace theme {

bool beginScreen(const char* name, bool* open, int extraFlags) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoSavedSettings | static_cast<ImGuiWindowFlags>(extraFlags);
    if (open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        *open = false;
    return ImGui::Begin(name, open, flags);
}


bool beginWindow(const char* name, bool* open, int flags) {
    const bool shown = ImGui::Begin(name, open, static_cast<ImGuiWindowFlags>(flags));
    if (open && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
        *open = false;
    return shown;
}

PadMove padMove(bool focused, float seconds) {
    PadMove m;
    if (!focused || !(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad)) return m;
    auto analog = [](ImGuiKey key) { return ImGui::GetKeyData(key)->AnalogValue; };
    // Quadratic, so a light push is a slow, exact move and a full one crosses the screen in a second or two.
    auto curve = [](float v) { return v * std::abs(v); };
    const float speed = px(900.0f) * seconds;
    m.x = curve(analog(ImGuiKey_GamepadRStickRight) - analog(ImGuiKey_GamepadRStickLeft)) * speed;
    m.y = curve(analog(ImGuiKey_GamepadRStickDown) - analog(ImGuiKey_GamepadRStickUp)) * speed;
    m.zoom = std::pow(2.5f, (analog(ImGuiKey_GamepadR2) - analog(ImGuiKey_GamepadL2)) * seconds);
    m.fit = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false);
    return m;
}

bool beginChild(const char* name, ImVec2 size, int childFlags, int windowFlags) {
    return ImGui::BeginChild(name, size, static_cast<ImGuiChildFlags>(childFlags) | ImGuiChildFlags_NavFlattened,
                             static_cast<ImGuiWindowFlags>(windowFlags));
}

bool beginChild(const char* name, ImVec2 size, bool border, int windowFlags) {
    return beginChild(name, size, border ? static_cast<int>(ImGuiChildFlags_Borders) : 0, windowFlags);
}

void focusFrame(ImDrawList* d, ImVec2 a, ImVec2 b) { d->AddRect(a, b, kGold, 0.0f, 0, 3.0f); }

void hoverFrame(ImDrawList* d, ImVec2 a, ImVec2 b) { d->AddRect(a, b, IM_COL32(255, 255, 255, 170), 0.0f, 0, 2.0f); }

RowResult optionRow(const char* id, const char* label, const char* value, RowKind kind, float fraction, bool on, bool selected,
                    bool enabled) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float h = std::floor(ImGui::GetTextLineHeight() * 1.9f);
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    const float line = ImGui::GetTextLineHeight();
    RowResult r;
    ImGui::PushID(id);
    // The plate: black frame, dark fill; the chosen one has the gold frame and a lighter fill.
    r.activated = ImGui::InvisibleButton("##fila", ImVec2(w, h), ImGuiButtonFlags_AllowOverlap);
    const bool hovered = ImGui::IsItemHovered();
    r.clicked = ImGui::IsItemClicked();
    // The pad's or keyboard's focus lights the row (one frame late) and Left / Right step it.
    ImGuiStorage* focusStore = ImGui::GetStateStorage();
    const ImGuiID focusId = ImGui::GetID("##foco");
    const bool focused = ImGui::IsItemFocused();
    selected = selected || focusStore->GetBool(focusId);
    focusStore->SetBool(focusId, focused);
    if (focused && enabled && !r.activated) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft)) r.step = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight)) r.step = 1;
    }
    d->AddRectFilled(a, b, kInk);
    d->AddRectFilled(ImVec2(a.x + 2, a.y + 2), ImVec2(b.x - 2, b.y - 2), selected ? kPlate : hovered ? tint(IM_COL32(0x10, 0x18, 0x44, 0xFF)) : kPanel);
    if (selected) focusFrame(d, ImVec2(a.x + 2, a.y + 2), ImVec2(b.x - 2, b.y - 2));
    else if (hovered) hoverFrame(d, ImVec2(a.x + 2, a.y + 2), ImVec2(b.x - 2, b.y - 2));
    const ImU32 text = enabled ? kCream : (kCream & 0x00FFFFFF) | (0x70u << 24);
    const ImU32 muted = enabled ? kMuted : (kMuted & 0x00FFFFFF) | (0x70u << 24);
    const float ty = a.y + (h - line) * 0.5f;
    const char* labelEnd = label + std::min(std::strlen(label), std::strcspn(label, "#"));
    d->AddText(ImVec2(a.x + h * 0.4f, ty), text, label, labelEnd);
    // The control, in the right 44 % of the plate.
    const float zoneW = std::max(w * 0.44f, h * 4.0f);
    const float zx = b.x - zoneW - h * 0.3f;
    ImGuiStorage* st = ImGui::GetStateStorage();
    (void)st;
    if (kind == RowKind::Toggle) {
        const float sw = h * 1.5f, sh = h * 0.6f;
        const ImVec2 sa(b.x - h * 0.4f - sw, a.y + (h - sh) * 0.5f), sb(sa.x + sw, sa.y + sh);
        ImGui::SetCursorScreenPos(sa);
        if (ImGui::InvisibleButton("##sw", ImVec2(sw, sh))) r.toggled = true;
        d->AddRectFilled(sa, sb, kInk);
        d->AddRectFilled(ImVec2(sa.x + 2, sa.y + 2), ImVec2(sb.x - 2, sb.y - 2), on && enabled ? tint(IM_COL32(0x2A, 0x8A, 0x3A, 0xFF)) : tint(IM_COL32(0x2A, 0x31, 0x70, 0xFF)));
        const float k = sh - 6;  // the knob
        const float kx = on ? sb.x - 3 - k : sa.x + 3;
        d->AddRectFilled(ImVec2(kx, sa.y + 3), ImVec2(kx + k, sa.y + 3 + k), kCream);
    } else if (kind == RowKind::Amount) {
        const float vw = ImGui::CalcTextSize(value).x;
        const float bw = std::max(h * 2.0f, zoneW - vw - h * 0.5f), bh = h * 0.5f;
        const ImVec2 ba(zx, a.y + (h - bh) * 0.5f), bb(ba.x + bw, ba.y + bh);
        ImGui::SetCursorScreenPos(ba);
        ImGui::InvisibleButton("##barra", ImVec2(bw, bh));
        if (ImGui::IsItemActive() && enabled) r.fraction = std::clamp((ImGui::GetIO().MousePos.x - ba.x - 3) / (bw - 6), 0.0f, 1.0f);
        d->AddRectFilled(ba, bb, kInk);
        d->AddRectFilled(ImVec2(ba.x + 2, ba.y + 2), ImVec2(bb.x - 2, bb.y - 2), kPanel);
        // Blocks, every four points: the filled ones in red.
        const float inner = bw - 8, block = std::max(3.0f, std::floor(h * 0.18f)), gap = 1.0f;
        const int blocks = std::max(1, static_cast<int>(inner / (block + gap)));
        const int lit = static_cast<int>(std::round(std::clamp(fraction, 0.0f, 1.0f) * blocks));
        for (int i = 0; i < blocks; ++i) {
            const float x = ba.x + 4 + i * (block + gap);
            d->AddRectFilled(ImVec2(x, ba.y + 4), ImVec2(x + block, bb.y - 4), i < lit ? (enabled ? kRed : muted) : tint(IM_COL32(0x1A, 0x25, 0x52, 0xFF)));
        }
        d->AddText(ImVec2(bb.x + h * 0.25f, ty), muted, value);
    } else if (kind == RowKind::Choice) {
        const float ax = b.x - h * 0.4f - h * 0.5f;  // the right arrow's centre
        const float lx = zx + h * 0.3f;               // the left one's
        const float cy = a.y + h * 0.5f, t = h * 0.2f;
        auto arrow = [&](float cx, int dir, const char* name) {
            ImGui::SetCursorScreenPos(ImVec2(cx - h * 0.4f, a.y));
            if (ImGui::InvisibleButton(name, ImVec2(h * 0.8f, h))) r.step = dir;
            const ImU32 c = ImGui::IsItemHovered() ? kGold : muted;
            d->AddTriangleFilled(ImVec2(cx + dir * t, cy), ImVec2(cx - dir * t, cy - t * 1.1f), ImVec2(cx - dir * t, cy + t * 1.1f), c);
        };
        arrow(lx, -1, "##menos");
        arrow(ax, 1, "##mas");
        const float vw = ImGui::CalcTextSize(value).x, mid = (lx + ax) * 0.5f;
        d->AddText(ImVec2(mid - vw * 0.5f, ty), text, value);
    } else {  // Action
        const float vw = ImGui::CalcTextSize(value).x;
        d->AddText(ImVec2(b.x - h * 0.4f - vw - h * 0.5f, ty), muted, value);
        const float cx = b.x - h * 0.4f - h * 0.2f, cy = a.y + h * 0.5f, t = h * 0.18f;
        d->AddTriangleFilled(ImVec2(cx + t, cy), ImVec2(cx - t, cy - t * 1.1f), ImVec2(cx - t, cy + t * 1.1f), selected ? kGold : muted);
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + 4));
    ImGui::Dummy(ImVec2(w, 0));
    ImGui::PopID();
    return r;
}

}  // namespace theme
