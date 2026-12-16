// The programs' look: a 16-bit game's menu, in pixel art. Navy backdrops, hard black
// frames with a lit inner edge, square buttons with a bevel, a gold cursor, plumemu's red
// as the accent, VT323 for text and Press Start 2P for titles, on top of Dear ImGui's widgets.
#pragma once

#include "imgui.h"

#include <string>
#include <vector>

namespace theme {

// A look: how the pixel theme is recoloured and typeset. Every colour in the program is
// drawn for the default night palette (navy plates, red accent, gold cursor, cream text);
// a look moves them: the blues' hue, saturation and brightness, the red's hue, the gold's
// hue, and optionally the text's colour, so one set of numbers gives a whole palette.
// `font` and `titleFont` (TTF files) replace VT323 and Press Start 2P.
struct Look {
    std::string name = "Noche";
    float bgHue = 0;      // degrees added to the blues' hue
    float bgSat = 1;      // times the blues' saturation
    float bgVal = 1;      // times the blues' brightness
    float accentHue = 0;  // degrees added to the red's hue
    float goldHue = 0;    // degrees added to the gold's hue
    int text = -1;        // the text's colour 0xRRGGBB, or -1 for the cream
    bool stars = true;    // the animated sky's stars and moon
    std::string font, titleFont;
};
// The looks built in, then the ones found in the folder given to setLooksFolder (one
// .ini each: name, bg_hue, bg_sat, bg_val, accent_hue, gold_hue, text, stars, font, title_font).
const std::vector<Look>& looks();
void setLooksFolder(const std::string& folder);  // and (re)reads it
const std::string& looksFolder();
// The look in use (by name; the first one when unknown). Takes effect on the next apply().
void setLook(const std::string& name);
// A colour of the default palette as it would look under `look` (for the previews in the list).
ImU32 tintWith(const Look& look, ImU32 color);
const Look& look();
// A colour drawn for the default palette, as the look in use shows it.
ImU32 tint(ImU32 color);
ImVec4 tint(const ImVec4& color);

// The typefaces, VT323 and Press Start 2P (OFL, built into the executable). Null until addFonts.
struct Fonts {
    ImFont* body = nullptr;   // everything (VT323)
    ImFont* title = nullptr;  // Press Start 2P: window titles, a game's name, the main button
};
const Fonts& fonts();

// Add each font to the atlas at `size` pixels, the characters in `ranges`; the
// system's fonts for other scripts can be merged into it right after.
// The pixel fonts' sizes for a base size of `base` pixels (VT323 is small, Press Start 2P wide).
float bodySize(float base);
float titleSize(float base);
void addBodyFont(float size, const ImWchar* ranges);
void addTitleFont(float size, const ImWchar* ranges);

// The colours and shapes, after ImGui::CreateContext and again when the size changes:
// the style is made anew at `scale` times its size (1 is 100 %).
void apply(float scale = 1.0f);
// The interface's size last applied, and `pixels` at that size, for the sizes of windows.
float scale();
inline float px(float pixels) { return pixels * scale(); }

// Repaints the title bars of the windows drawn this frame (ribs, red line, chrome
// title). Between the last End and ImGui::Render.
void decorateWindows();

// A window that is a screen of its own: fills the program's window, no title bar to drag, B / Esc close it
// (unless a drop-down is open). Same return value as ImGui::Begin; call ImGui::End() always.
bool beginScreen(const char* name, bool* open, int extraFlags = 0);

// A floating window (About, an account, a list) that the pad can close: B / Esc close it, unless a drop-down
// is open. Same return value as ImGui::Begin; call ImGui::End() always.
bool beginWindow(const char* name, bool* open, int flags = 0);

// What the pad asks of a picture that the mouse drags and zooms (a map, the score): the right stick moves
// it, L2 / R2 zoom and Y asks to see it whole. Only while `focused` (the pad's cursor is on the picture)
// and with the pad on the windows; `seconds` is the frame's time. x and y in screen points (to move the
// picture by), zoom as a factor to multiply its zoom by.
struct PadMove {
    float x = 0, y = 0, zoom = 1;
    bool fit = false;
    bool any() const { return x != 0 || y != 0 || zoom != 1 || fit; }
};
PadMove padMove(bool focused, float seconds);

// ImGui::BeginChild, but the pad's cross passes into and out of it: a child window is a nav scope of its own
// otherwise, and the pad would have to press A on the frame to get inside. Call ImGui::EndChild() always.
bool beginChild(const char* name, ImVec2 size = ImVec2(0, 0), int childFlags = 0, int windowFlags = 0);
bool beginChild(const char* name, ImVec2 size, bool border, int windowFlags = 0);

// A night sky in big pixels behind everything: bands of blue, twinkling stars, a moon and
// three ranges of mountains that drift at their own speeds. `seconds` is the animation's
// clock. Drawn into `d` over the rectangle min..max.
void drawBackdrop(ImDrawList* d, ImVec2 min, ImVec2 max, double seconds);

// A game's stand-in cover while it has none: a little pixel-art scene (sky, mountains and a
// character) made from `seed` (the game's name), so each game gets its own. Fills min..max.
void drawPixelCover(ImDrawList* d, ImVec2 min, ImVec2 max, const char* seed);

// The one action a window is for ("Jugar"): a slanted red button, `width` wide
// (-1 for all the room left).
bool primaryButton(const char* label, float width = -1.0f);

// A two-way switch drawn as one plate: `on` lit red with `onLabel`, off dark with
// `offLabel`. Clicking it flips `*on` and returns true.
bool switchButton(const char* id, bool* on, const char* onLabel, const char* offLabel);

// One option of a menu page, drawn like the mock-up's: a dark plate with the label on the
// left and, on the right, a switch, a bar of blocks, the choices between arrows, or a line
// that does something. `selected` lights it with the gold frame. Returns what the mouse
// did: `step` -1 / +1 for an arrow, `toggled` for the switch, `fraction` (0..1, or -1) for the bar
// being pressed, `clicked` for the plate.
enum class RowKind { Choice, Toggle, Amount, Action };
struct RowResult {
    bool clicked = false, toggled = false;
    int step = 0;
    float fraction = -1;
    bool activated = false;  // Enter / A on it with the pad or keyboard focus
};
RowResult optionRow(const char* id, const char* label, const char* value, RowKind kind, float fraction, bool on, bool selected,
                    bool enabled);

// The marks every list and menu uses, so the pad's cursor reads the same everywhere:
// - focusFrame: the gold frame, 3 pixels inside a..b, on the one thing A / Enter acts on now.
//   Only one thing on screen has it.
// - What is chosen but is not under the cursor (the page or tab shown) is filled red, with no frame.
// - hoverFrame: a thin light frame on what the mouse is over.
void focusFrame(ImDrawList* d, ImVec2 a, ImVec2 b);
void hoverFrame(ImDrawList* d, ImVec2 a, ImVec2 b);

// A line of controls help ("A / Intro: jugar   B / Esc: cerrar"), dim, with the pad's
// buttons drawn as buttons. Several lines with '\n'.
void hint(const char* text);

}  // namespace theme
