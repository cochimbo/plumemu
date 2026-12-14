#include "frontend/theme.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "imgui_internal.h"  // the windows' title bars
#include "press_start_2p_ttf.h"
#include "vt323_ttf.h"

namespace theme {
namespace {

// The palette: night-blue panels, black frames lit on the inside, plumemu's red as the
// accent, cream text and a gold cursor.
constexpr ImU32 kInk = IM_COL32(0x00, 0x00, 0x00, 0xFF);
constexpr ImU32 kPanel = IM_COL32(0x06, 0x08, 0x1A, 0xFF);
constexpr ImU32 kPlate = IM_COL32(0x1A, 0x25, 0x52, 0xFF);
constexpr ImU32 kEdge = IM_COL32(0x3B, 0x4A, 0x8F, 0xFF);
constexpr ImU32 kCream = IM_COL32(0xF4, 0xE9, 0xC8, 0xFF);
constexpr ImU32 kMuted = IM_COL32(0x9F, 0xB0, 0xFF, 0xFF);
constexpr ImU32 kRed = IM_COL32(0xC2, 0x26, 0x1E, 0xFF);
constexpr ImU32 kRedLit = IM_COL32(0xFF, 0x8A, 0x80, 0xFF);
constexpr ImU32 kRedDark = IM_COL32(0x5A, 0x0C, 0x08, 0xFF);
constexpr ImU32 kGold = IM_COL32(0xFF, 0xD2, 0x3A, 0xFF);
constexpr ImU32 kChrome = kCream;

Fonts gFonts;

ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }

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
    ImU32 fill = IM_COL32(0x2A, 0x31, 0x70, 0xFF);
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

void addBodyFont(float size, const ImWchar* ranges) {
    size = bodySize(size);
    gFonts.body = addFont(kVT323, sizeof(kVT323), size, ranges);
}

void addTitleFont(float size, const ImWchar* ranges) {
    size = titleSize(size);
    gFonts.title = addFont(kPressStart2P, sizeof(kPressStart2P), size, ranges);
}

namespace {
float gScale = 1.0f;
}

float scale() { return gScale; }

void apply(float scale) {
    gScale = scale;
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
            const ImU32 edge = focused ? kEdge : IM_COL32(0x2A, 0x36, 0x6E, 0xFF);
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
                         focused ? IM_COL32(0x0F, 0x16, 0x40, 0xFF) : kPanel);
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
                             focused ? kEdge : IM_COL32(0x2A, 0x36, 0x6E, 0xFF));
        d->PopClipRect();
    }
}

bool primaryButton(const char* label, float width) {
    ImFont* font = gFonts.title ? gFonts.title : ImGui::GetFont();
    const float size = font->FontSize;
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 t = font->CalcTextSizeA(size, 1e9f, 0.0f, label, end);
    const float h = std::floor(size + ImGui::GetStyle().FramePadding.y * 3.0f);
    const float w = width < 0 ? ImGui::GetContentRegionAvail().x : width;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused(), held = ImGui::IsItemActive();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float u = std::max(2.0f, std::floor(h / 9.0f));
    block(d, a, ImVec2(a.x + w, a.y + h), held ? kRedDark : kRed, hovered ? IM_COL32(255, 255, 255, 140) : kRedLit,
          IM_COL32(0, 0, 0, 120), u);
    if (hovered) {
        const ImU32 gold = kGold;
        d->AddRect(ImVec2(a.x - u, a.y - u), ImVec2(a.x + w + u, a.y + h + u), gold, 0.0f, 0, u);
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
    if (*on) d->AddRectFilled(a, b, hovered ? IM_COL32(0xE0, 0x3A, 0x2E, 0xFF) : kRed);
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
            const char* name = e;
            while (name > s && (name[-1] == ':' || name[-1] == ',' || name[-1] == ';')) --name;
            if (isPadButton(s, static_cast<size_t>(name - s))) {
                x += padButton(d, ImVec2(x, start.y), line, s, static_cast<size_t>(name - s)) + 1;
                s = name;
            }
            if (s < e) {
                d->AddText(ImVec2(x, start.y), dim, s, e);
                x += ImGui::CalcTextSize(s, e).x;
            }
            s = e;
        }
        ImGui::Dummy(ImVec2(x - start.x, line + 2));
        p = *eol ? eol + 1 : eol;
    }
}

}  // namespace theme
