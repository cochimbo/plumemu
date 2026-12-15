// The programs' look: a 16-bit game's menu, in pixel art. Navy backdrops, hard black
// frames with a lit inner edge, square buttons with a bevel, a gold cursor, plumemu's red
// as the accent, VT323 for text and Press Start 2P for titles, on top of Dear ImGui's widgets.
#pragma once

#include "imgui.h"

namespace theme {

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

// A line of controls help ("A / Intro: jugar   B / Esc: cerrar"), dim, with the pad's
// buttons drawn as buttons. Several lines with '\n'.
void hint(const char* text);

}  // namespace theme
