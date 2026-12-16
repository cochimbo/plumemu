// The states menu (the pad's menu while a game runs) and its slots.
#include "frontend/ui.h"

#include "frontend/handheld.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

#include "imgui.h"
#include "imgui_internal.h"  // ImGui::TableSetColumnSortDirection
#include "frontend/game_options.h"
#include "frontend/languages.h"
#include "frontend/library_names.h"
#include "frontend/theme.h"
#include "core/app_info.h"
#include "core/i18n.h"
#include "core/system.h"
#include "net/udp.h"
#include "render/box_shelf.h"
#include "render/gl.h"

#include "stb_image.h"
#include "frontend/ui_helpers.h"

namespace PLUM_APP_NAMESPACE {

using namespace ui_helpers;

void Ui::toggleStateMenu(int tab) {
    stateMenu_.open = !stateMenu_.open;
    if (tab >= 0 && tab < StateMenu::kTabs) stateMenu_.tab = tab;
    stateMenu_.selected = settings_.stateSlot;
    stateMenu_.overwrite = -1;
    stateMenu_.scroll = true;
    stateMenu_.changes.clear();
    stateMenu_.held = 0;
    stateMenu_.tabChanged = true;  // it opens on the tab it was left on
}

// While the states menu is open it owns the pad and the keyboard: L1 and R1 (or Q and E)
// change tab. On the slots, up and down pick a slot, A (or Enter) loads it, Y (or Space)
// saves to it; on the tabs of options, up and down pick an option, left and right change
// it and A (or Enter) switches it. B (or Esc) closes the menu.
bool Ui::handleStateMenu(const SDL_Event& e) {
    if (e.type != SDL_KEYDOWN && e.type != SDL_CONTROLLERBUTTONDOWN && e.type != SDL_KEYUP &&
        e.type != SDL_CONTROLLERBUTTONUP && e.type != SDL_TEXTINPUT)
        return false;
    if (e.type == SDL_CONTROLLERBUTTONUP) {
        if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT || e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
            stateMenu_.held = 0;
        return true;
    }
    if (e.type != SDL_KEYDOWN && e.type != SDL_CONTROLLERBUTTONDOWN) return true;
    if (input_.hotkeyFor(e) == Hotkey::StateMenu) {
        stateMenu_.open = false;
        return true;
    }
    enum { None, Up, Down, Left, Right, Load, Save, Close, PrevTab, NextTab } action = None;
    if (e.type == SDL_KEYDOWN) {
        switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_UP: action = Up; break;
            case SDL_SCANCODE_DOWN: action = Down; break;
            case SDL_SCANCODE_LEFT: action = Left; break;
            case SDL_SCANCODE_RIGHT: action = Right; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: action = Load; break;
            case SDL_SCANCODE_SPACE: action = Save; break;
            case SDL_SCANCODE_ESCAPE: action = Close; break;
            case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: action = PrevTab; break;
            case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: action = NextTab; break;
            default: break;
        }
    } else {
        switch (e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: action = Up; break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: action = Down; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: action = Left; break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: action = Right; break;
            case SDL_CONTROLLER_BUTTON_A: action = Load; break;
            case SDL_CONTROLLER_BUTTON_Y: action = Save; break;
            case SDL_CONTROLLER_BUTTON_B: action = Close; break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: action = PrevTab; break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: action = NextTab; break;
            default: break;
        }
        // The pad does not repeat a held button as the keyboard does: drawStateMenu() does it.
        if (action == Left || action == Right) {
            stateMenu_.held = action == Left ? -1 : 1;
            stateMenu_.heldSince = SDL_GetTicks();
            stateMenu_.repeatAt = stateMenu_.heldSince + 400;
        }
    }
    constexpr int kTabs = StateMenu::kTabs;
    if (action == PrevTab || action == NextTab) {
        stateMenu_.tab = (stateMenu_.tab + (action == PrevTab ? kTabs - 1 : 1)) % kTabs;
        stateMenu_.tabChanged = true;
        stateMenu_.option = 0;
        stateMenu_.changes.clear();
        stateMenu_.scroll = true;
        return true;
    }
    if (action == Close) {
        stateMenu_.open = false;
        return true;
    }
    if (stateMenu_.tab != 0) {
        const int count = std::max(1, stateMenu_.options);
        switch (action) {
            case Up: stateMenu_.option = (stateMenu_.option + count - 1) % count; stateMenu_.scroll = true; break;
            case Down: stateMenu_.option = (stateMenu_.option + 1) % count; stateMenu_.scroll = true; break;
            case Left: stateMenu_.changes.push_back(-1); break;
            case Right: stateMenu_.changes.push_back(1); break;
            case Load: stateMenu_.changes.push_back(0); break;
            default: break;
        }
        return true;
    }
    const int count = std::max(1, stateMenu_.slots);
    const int slot = stateMenu_.selected;
    const bool full = slot >= 0 && slot < static_cast<int>(stateMenu_.used.size()) && stateMenu_.used[static_cast<size_t>(slot)];
    // A on an empty slot saves (there is nothing to load); Y on a full one asks once more
    // before it saves over the state that is there.
    if (action == Load && !full) action = Save;
    if (action == Save && full && stateMenu_.overwrite != slot) {
        stateMenu_.overwrite = slot;
        return true;
    }
    stateMenu_.overwrite = -1;
    switch (action) {
        case Up: stateMenu_.selected = (stateMenu_.selected + count - 1) % count; stateMenu_.scroll = true; break;
        case Down: stateMenu_.selected = (stateMenu_.selected + 1) % count; stateMenu_.scroll = true; break;
        case Load: stateMenu_.load = stateMenu_.selected; stateMenu_.open = false; break;
        case Save: stateMenu_.save = stateMenu_.selected; stateMenu_.open = false; break;
        default: break;
    }
    if (action == Load || action == Save) {
        settings_.stateSlot = stateMenu_.selected;
        pendingSave_ = true;
    }
    return true;
}

// The game's menu (L3, or Esc), over the dimmed game: its title, the pages in a vertical list on
// the left (L1 / R1 and the mouse change the one chosen) and the chosen page on the right.
void Ui::drawStateMenu(const UiState& state, UiActions& out) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float top = vp->Pos.y + static_cast<float>(menuHeight_);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, vp->Size.y - static_cast<float>(menuHeight_)), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin(tr("Estados"), &stateMenu_.open, flags);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    d->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(0, 0, 0, 175));  // the game, dimmed
    // The pad's left or right held down repeats, faster than the keyboard's.
    if (stateMenu_.held && stateMenu_.tab != 0 && SDL_GetTicks() >= stateMenu_.repeatAt) {
        stateMenu_.changes.push_back(stateMenu_.held);
        stateMenu_.repeatAt = SDL_GetTicks() + 70;
    }
    static const char* const kTabNames[StateMenu::kTabs] = {N_("Estados"), N_("Imagen"), "3D", N_("Sonido"),
                                                            N_("Velocidad"), N_("Sistema")};
    // A narrow window (a phone held upright): the pages go in rows across the top, the page below.
    const bool narrow = size.x < 640.0f;
    const float pad = narrow ? theme::px(12.0f) : theme::px(28.0f);
    const float menuW = std::min(theme::px(330.0f), size.x * 0.32f);
    ImFont* title = theme::fonts().title;
    const float big = narrow ? title->FontSize : title->FontSize * 2.0f;
    // PAUSA, in big letters with its shadow.
    {
        const char* word = tr("Pausa");
        const ImVec2 at(origin.x + pad, origin.y + pad);
        const float o = narrow ? 1.0f : 3.0f;
        d->AddText(title, big, ImVec2(at.x + 2 * o, at.y + 2 * o), theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)), word);
        d->AddText(title, big, ImVec2(at.x + o, at.y + o), IM_COL32(0, 0, 0, 255), word);
        d->AddText(title, big, at, theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), word);
    }
    // The pages, one under another (in rows when narrow).
    const float rowH = std::floor(ImGui::GetTextLineHeight() * (narrow ? 1.6f : 2.5f));
    float y = origin.y + (narrow ? pad * 1.3f : pad * 1.6f) + big + theme::px(14.0f);
    float rowX = origin.x + pad;
    for (int t = 0; t < StateMenu::kTabs; ++t) {
        const char* name = tr(kTabNames[t]);
        const float w = narrow ? ImGui::CalcTextSize(name).x + rowH * 1.3f : menuW;
        if (narrow && rowX + w > origin.x + size.x - pad && rowX > origin.x + pad) {
            rowX = origin.x + pad;
            y += rowH + theme::px(6.0f);
        }
        const ImVec2 a(narrow ? rowX : origin.x + pad, y), b(a.x + w, a.y + rowH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(t);
        if (ImGui::InvisibleButton("##pagina", ImVec2(w, rowH)) && stateMenu_.tab != t) {
            stateMenu_.tab = t;
            stateMenu_.option = 0;
            stateMenu_.changes.clear();
            stateMenu_.scroll = true;
        }
        // The tab shown is red; the gold frame is on the page, where A acts (L1 / R1 change the tab).
        const bool chosen = stateMenu_.tab == t, hover = ImGui::IsItemHovered();
        d->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
        d->AddRectFilled(ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3),
                         chosen ? theme::tint(IM_COL32(0xC2, 0x26, 0x1E, 255)) : hover ? theme::tint(IM_COL32(0x2A, 0x3A, 0x8A, 255)) : theme::tint(IM_COL32(0x1A, 0x25, 0x52, 255)));
        if (hover) theme::hoverFrame(d, ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3));
        if (chosen) {
            if (!narrow) {
                const float s = rowH * 0.3f;
                d->AddTriangleFilled(ImVec2(a.x + 12, a.y + rowH * 0.5f - s * 0.6f), ImVec2(a.x + 12, a.y + rowH * 0.5f + s * 0.6f),
                                     ImVec2(a.x + 12 + s, a.y + rowH * 0.5f), theme::tint(IM_COL32(0xFF, 0xD2, 0x3A, 255)));
            }
        }
        // The page's icon (8x8 pixels), its name and, under it, what it is set to.
        {
            static const unsigned char kIcons[StateMenu::kTabs][8] = {
                {0x7E, 0x81, 0xBD, 0xA5, 0xBD, 0x81, 0x7E, 0x00},  // the slots: a floppy
                {0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x7E, 0x18, 0x3C},  // the picture: a screen on its stand
                {0x18, 0x3C, 0x7E, 0xFF, 0x7E, 0x3C, 0x18, 0x00},  // 3D: a gem
                {0x08, 0x1C, 0xF8, 0xF8, 0xF8, 0x1C, 0x08, 0x00},  // the sound: a speaker
                {0x00, 0xCC, 0x66, 0x33, 0x66, 0xCC, 0x00, 0x00},  // the speed: double arrow
                {0x18, 0xDB, 0x7E, 0x66, 0x66, 0x7E, 0xDB, 0x18},  // the system: a gear
            };
            const float u = std::max(2.0f, std::floor(rowH * 0.5f / 8.0f));
            const float ix = a.x + 14.0f + (chosen ? rowH * 0.3f : 0.0f);
            const ImVec2 ip(ix, a.y + (rowH - u * 8) * 0.5f);
            if (!narrow)
                for (int ry = 0; ry < 8; ++ry)
                    for (int rx = 0; rx < 8; ++rx)
                        if (kIcons[t][ry] & (0x80 >> rx))
                            d->AddRectFilled(ImVec2(ip.x + rx * u, ip.y + ry * u), ImVec2(ip.x + (rx + 1) * u, ip.y + (ry + 1) * u),
                                             theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)));
            char summary[64] = "";
            switch (t) {
                case 0: std::snprintf(summary, sizeof summary, "%s %d", tr("Ranura"), settings_.stateSlot); break;
                case 1: std::snprintf(summary, sizeof summary, "%s", settings_.view.c_str()); break;
                case 2: std::snprintf(summary, sizeof summary, "%s", settings_.render.pseudo3d ? tr("activado") : tr("desactivado")); break;
                case 3: std::snprintf(summary, sizeof summary, "%s %d %%", tr("Volumen"), settings_.volume); break;
                case 4:
                    std::snprintf(summary, sizeof summary, "%s x%d · %s %d %%", tr("rápido"), settings_.fastForward, tr("lento"), settings_.slowMotion);
                    break;
                default: break;
            }
            const float tx = narrow ? a.x + rowH * 0.65f : ix + u * 8 + 12.0f;
            const float lh = ImGui::GetTextLineHeight();
            const bool two = !narrow && summary[0];
            const float ty = a.y + (two ? (rowH - lh * 2.0f) * 0.5f : (rowH - lh) * 0.5f);
            d->AddText(ImVec2(tx, ty), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), name);
            if (two) d->AddText(ImVec2(tx, ty + lh), theme::tint(IM_COL32(0x9F, 0xB0, 0xFF, 255)), summary);
        }
        ImGui::PopID();
        if (narrow) rowX += w + theme::px(6.0f);
        else y += rowH + theme::px(8.0f);
    }
    if (narrow) y += rowH + theme::px(10.0f);
    // Two ways out, for the mouse (the pad closes with B, and System has Stop): back to the game, or to the library.
    if (!narrow) {
        auto exitRow = [&](const char* id, const char* label, ImU32 fill) {
            const ImVec2 a(origin.x + pad, y), b(a.x + menuW, a.y + rowH * 0.7f);
            ImGui::SetCursorScreenPos(a);
            const bool pressed = ImGui::InvisibleButton(id, ImVec2(menuW, rowH * 0.7f));
            const bool hot = ImGui::IsItemHovered();
            d->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
            d->AddRectFilled(ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3), hot ? theme::tint(IM_COL32(0x2A, 0x3A, 0x8A, 255)) : fill);
            d->AddText(ImVec2(a.x + 14.0f, a.y + (rowH * 0.7f - ImGui::GetTextLineHeight()) * 0.5f), theme::tint(IM_COL32(0xF4, 0xE9, 0xC8, 255)), label);
            y += rowH * 0.7f + theme::px(8.0f);
            return pressed;
        };
        y += theme::px(10.0f);
        if (exitRow("##continuar", tr("Continuar"), theme::tint(IM_COL32(0x1A, 0x25, 0x52, 255)))) stateMenu_.open = false;
        if (state.romLoaded && !state.netPlaying &&
            exitRow("##salir", tr("Salir a la biblioteca"), theme::tint(IM_COL32(0x1A, 0x25, 0x52, 255)))) {
            out.stop = true;
            stateMenu_.open = false;
            if (!showLibrary_) toggleLibrary();
        }
    }
    stateMenu_.tabChanged = false;
    // The chosen page.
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
    ImFont* titleFont = theme::fonts().title;
    ImGui::PushFont(titleFont);
    ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.23f, 1.0f), "%s", tr(kTabNames[stateMenu_.tab]));
    ImGui::PopFont();
    ImGui::Spacing();
    if (stateMenu_.tab == 0) drawStateSlots(state);
    else drawStateOptions(stateMenu_.tab, state, out);
    ImGui::EndChild();
    // The foot.
    d->AddRectFilled(ImVec2(origin.x, origin.y + size.y - footH), ImVec2(origin.x + size.x, origin.y + size.y), theme::tint(IM_COL32(0x06, 0x08, 0x1A, 0xF2)));
    d->AddRectFilled(ImVec2(origin.x, origin.y + size.y - footH), ImVec2(origin.x + size.x, origin.y + size.y - footH + 4), theme::tint(IM_COL32(0x3B, 0x4A, 0x8F, 255)));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + size.y - footH + theme::px(14.0f)));
    theme::hint(tr("L1 / R1 (o RePág / AvPág): cambiar de pestaña   B / Esc: cerrar"));
    ImGui::End();
}

void Ui::drawStateSlots(const UiState& state) {
    if (!state.romLoaded) ImGui::TextDisabled("%s", tr("Abre una ROM para guardar estados."));
    // What A and Y do on the slot chosen: an empty one has only saving.
    const int sel = stateMenu_.selected;
    const bool full = sel >= 0 && sel < static_cast<int>(state.slots.size()) && state.slots[static_cast<size_t>(sel)].used;
    if (stateMenu_.overwrite >= 0 && stateMenu_.overwrite == sel)
        theme::hint(tr("Y / Espacio otra vez: guardar encima   B / Esc: cancelar"));
    else theme::hint(full ? tr("A / Intro: cargar   Y / Espacio: guardar encima") : tr("A / Intro: guardar aquí"));
    ImGui::Separator();
    theme::beginChild("ranuras");
    const float thumbH = theme::px(112.0f);  // big enough to recognise the moment
    for (int i = 0; i < static_cast<int>(state.slots.size()); ++i) {
        const SlotInfo& info = state.slots[static_cast<size_t>(i)];
        ImGui::PushID(i);
        const bool selected = i == stateMenu_.selected;
        const ImVec2 start = ImGui::GetCursorPos();
        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
        // The whole row is clickable with the mouse too: a click selects, a double click loads.
        if (ImGui::Selectable("##fila", selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, thumbH))) {
            if (stateMenu_.selected != i) stateMenu_.overwrite = -1;
            stateMenu_.selected = i;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && info.used && state.romLoaded) {
                stateMenu_.load = i;
                stateMenu_.open = false;
                settings_.stateSlot = i;
                pendingSave_ = true;
            }
        }
        const ImVec2 rowMax = ImGui::GetItemRectMax();
        if (selected && stateMenu_.scroll) {
            ImGui::SetScrollHereY(0.5f);
            stateMenu_.scroll = false;
        }
        ImGui::SetCursorPos(start);
        const float thumbW = info.height ? thumbH * static_cast<float>(info.width) / static_cast<float>(info.height) : thumbH * 1.43f;
        if (info.texture) ImGui::Image(static_cast<ImTextureID>(info.texture), ImVec2(thumbW, thumbH));
        else {
            // An empty slot: a dark frame the size of a picture, so the list keeps its rhythm.
            const ImVec2 a = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(a, ImVec2(a.x + thumbW, a.y + thumbH), theme::tint(IM_COL32(0x0B, 0x10, 0x30, 255)));
            dl->AddRect(a, ImVec2(a.x + thumbW, a.y + thumbH), theme::tint(IM_COL32(0x3B, 0x4A, 0x8F, 255)), 0.0f, 0, 2.0f);
            ImGui::Dummy(ImVec2(thumbW, thumbH));
        }
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Dummy(ImVec2(0, thumbH * 0.5f - ImGui::GetTextLineHeight() * 1.1f));  // the text, centred beside the picture
        ImGui::Text(i == settings_.stateSlot ? tr("Ranura %d  (actual)") : tr("Ranura %d"), i);
        if (info.used) ImGui::TextUnformatted(info.when.c_str());
        else ImGui::TextDisabled("%s", tr("vacía"));
        if (selected && stateMenu_.overwrite == i)
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.23f, 1.0f), "%s", tr("¿Guardar encima? Pulsa Y otra vez"));
        ImGui::EndGroup();
        // The slot chosen has the gold frame, as the cursor does everywhere (over the picture too).
        if (selected) theme::focusFrame(ImGui::GetWindowDrawList(), ImVec2(rowMin.x + 3, rowMin.y + 2), ImVec2(rowMax.x - 3, rowMax.y - 2));
        ImGui::PopID();
    }
    ImGui::EndChild();
}

}  // namespace PLUM_APP_NAMESPACE
