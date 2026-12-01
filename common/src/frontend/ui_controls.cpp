// The controls window and a game's own controls and options.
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
#include "controller_icons.h"

namespace PLUM_APP_NAMESPACE {

using namespace ui_helpers;

bool Ui::drawBindings(InputConfig& c, bool game, int system, const ConsoleControls* names) {
    bool changed = false;
    ImGui::PushID(system);
    if (ImGui::BeginTable(game ? "game_bindings" : "bindings", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(tr("Acción"), ImGuiTableColumnFlags_WidthFixed, 170.0f);
        ImGui::TableSetupColumn(tr("Teclado (jugador 1)"));
        ImGui::TableSetupColumn(tr("Teclado (jugador 2)"));
        ImGui::TableSetupColumn(tr("Mando"));
        ImGui::TableHeadersRow();
        const bool hotkeys = !game && system < 0;
        for (int row = 0; row < (hotkeys ? kRows : InputConfig::kButtons); ++row) {
            // A console's own names, and only the buttons it has.
            const char* name = names ? names->buttons[static_cast<size_t>(row)] : kRowNames[row];
            if (!name) continue;
            ImGui::PushID(row);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(tr(name));
            for (int col = 0; col < 3; ++col) {
                const bool pad = col == 2;
                ImGui::TableNextColumn();
                if (col == 1 && row >= InputConfig::kButtons) continue;  // hotkeys: one keyboard list
                ImGui::PushID(col);
                std::string label;
                if (capture_.active && capture_.game == game && capture_.system == system && capture_.row == row &&
                    capture_.column == col) {
                    label = pad ? tr("Pulsa un botón...") : tr("Pulsa una tecla...");
                } else if (pad) {
                    for (auto b : padOf(c, row)) label += (label.empty() ? "" : ", ") + std::string(padButtonName(b));
                } else {
                    for (auto k : keysOf(c, row, col)) label += (label.empty() ? "" : ", ") + std::string(SDL_GetScancodeName(k));
                }
                if (label.empty()) label = "-";
                const float small = ImGui::GetFrameHeight() * 2 + ImGui::GetStyle().ItemSpacing.x * 2;
                if (ImGui::Button(label.c_str(), ImVec2(ImGui::GetContentRegionAvail().x - small, 0)))
                    capture_ = {true, row, col, false, game, system};
                ImGui::SameLine();
                if (ImGui::Button("+", ImVec2(ImGui::GetFrameHeight(), 0))) capture_ = {true, row, col, true, game, system};
                ImGui::SameLine();
                if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0))) {
                    if (pad) padOf(c, row).clear();
                    else keysOf(c, row, col).clear();
                    capture_.active = false;
                    changed = true;
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
    return changed;
}

bool Ui::drawPorts(ConsoleSystem s, PortDevices& ports, bool menu) {
    bool changed = false;
    const ConsoleControls& c = consoleControls(s);
    // Each thing that can go in a port with its picture beside it.
    const float icon = ImGui::GetFrameHeight();
    auto withIcon = [&](Device d, float height) {
        padIconItem(padIcon(d, s), height);
        ImGui::SameLine();
    };
    for (size_t port = 0; port < c.ports.size() && port < ports.size(); ++port) {
        const PortInfo& p = c.ports[port];
        ImGui::PushID(static_cast<int>(port));
        const std::string label = trf("Puerto %d", static_cast<int>(port) + 1);
        if (p.choices.size() <= 1) {
            // Nothing else goes in it: what is always there.
            const char* name = p.choices.empty() ? tr(p.fixed) : tr(deviceName(p.choices[0]));
            if (menu) {
                ImGui::SeparatorText(label.c_str());
                ImGui::MenuItem(name, nullptr, true, false);
            } else {
                if (p.choices.empty() || padIcon(p.choices[0], s) == padIcon(s)) padPictureItem(s, icon * 1.4f);
                else padIconItem(padIcon(p.choices[0], s), icon * 1.4f);
                ImGui::SameLine();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + icon * 0.2f);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%s: %s", label.c_str(), name);
            }
        } else if (menu) {
            ImGui::SeparatorText(label.c_str());
            for (Device d : p.choices) {
                withIcon(d, ImGui::GetTextLineHeight());
                if (ImGui::MenuItem(tr(deviceName(d)), nullptr, ports[port] == d) && ports[port] != d) {
                    ports[port] = d;
                    changed = true;
                }
                if (deviceTip(d, s) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", tr(deviceTip(d, s)));
            }
        } else {
            if (padIcon(ports[port], s) == padIcon(s)) padPictureItem(s, icon * 1.4f);
            else padIconItem(padIcon(ports[port], s), icon * 1.4f);
            ImGui::SameLine();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + icon * 0.2f);
            ImGui::SetNextItemWidth(theme::px(260));
            if (ImGui::BeginCombo(label.c_str(), tr(deviceName(ports[port])))) {
                for (Device d : p.choices) {
                    ImGui::PushID(static_cast<int>(d));
                    withIcon(d, icon);
                    if (ImGui::Selectable(tr(deviceName(d)), ports[port] == d, 0, ImVec2(0, icon)) && ports[port] != d) {
                        ports[port] = d;
                        changed = true;
                    }
                    if (deviceTip(d, s) && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr(deviceTip(d, s)));
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (deviceTip(ports[port], s) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", tr(deviceTip(ports[port], s)));
        }
        ImGui::PopID();
    }
    return changed;
}

void Ui::setConsoleButtonsFolder(std::string folder) {
    consoleButtonsFolder_ = std::move(folder);
    for (int s = 0; s < kSystemCount; ++s) {
        std::ifstream in(std::filesystem::u8path(consoleButtonsFolder_ + systemKey(static_cast<ConsoleSystem>(s)) + ".ini"));
        InputConfig c = input_.config();
        if (in && InputConfig::parse(in, c)) consoleButtons_[static_cast<size_t>(s)] = std::move(c);
    }
    ++consoleButtonsChanges_;
}

void Ui::consoleButtonsChanged(int system) {
    ++consoleButtonsChanges_;
    if (consoleButtonsFolder_.empty() || system < 0 || system >= kSystemCount) return;
    const ConsoleSystem s = static_cast<ConsoleSystem>(system);
    const std::filesystem::path path = std::filesystem::u8path(consoleButtonsFolder_ + systemKey(s) + ".ini");
    std::error_code ec;
    const std::optional<InputConfig>& own = consoleButtons_[static_cast<size_t>(system)];
    if (!own) {
        std::filesystem::remove(path, ec);
        return;
    }
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    out << "# " << appInfo().name << ": the buttons of every " << systemName(s) << " game, in place of the general\n"
        << "# ones (a game's own buttons go before these).\n\n";
    own->writeButtons(out);
}

void Ui::drawControls(const UiState& state, UiActions& out) {
    ImGui::SetNextWindowSize(ImVec2(theme::px(760), 0), ImGuiCond_Appearing);
    if (!ImGui::Begin(tr("Controles"), &showControls_)) {
        ImGui::End();
        return;
    }
    if (!showControls_ && !capture_.game) capture_.active = false;
    // The pads' pictures from ScreenScraper, those not downloaded yet (once a run).
    std::vector<ConsoleSystem> consoles(kSystemCount);
    for (int s = 0; s < kSystemCount; ++s) consoles[static_cast<size_t>(s)] = static_cast<ConsoleSystem>(s);
    scraper_.queuePadPictures(std::move(consoles));
    loadPadPictures();

    // Which console: the general buttons, or one console's ports and buttons.
    const char* all = tr("Todas (botones generales)");
    const int before = controlsSystem_;
    ImGui::SetNextItemWidth(theme::px(300));
    if (ImGui::BeginCombo(tr("Consola"), controlsSystem_ < 0 ? all : systemName(static_cast<ConsoleSystem>(controlsSystem_)),
                          ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable(all, controlsSystem_ < 0)) controlsSystem_ = -1;
        for (int f = 0; f < kFamilyCount; ++f) {
            ImGui::SeparatorText(familyName(static_cast<Family>(f)));
            for (int s = 0; s < kSystemCount; ++s) {
                if (familyOf(static_cast<ConsoleSystem>(s)) != static_cast<Family>(f)) continue;
                ImGui::PushID(s);
                padPictureItem(static_cast<ConsoleSystem>(s), ImGui::GetTextLineHeight());
                ImGui::SameLine();
                if (ImGui::Selectable(systemName(static_cast<ConsoleSystem>(s)), controlsSystem_ == s)) controlsSystem_ = s;
                ImGui::PopID();
            }
        }
        ImGui::EndCombo();
    }
    if (controlsSystem_ != before && !capture_.game) capture_.active = false;
    ImGui::Spacing();

    if (controlsSystem_ >= 0) {
        drawConsoleControls(state, out);
        ImGui::End();
        return;
    }

    ImGui::TextWrapped("%s", tr("Estos botones valen para todas las consolas. Elige una arriba para ver qué hay "
                                "enchufado en sus puertos, cómo se llaman sus botones o darle botones propios."));
    ImGui::TextWrapped("%s", tr("Pulsa una casilla y luego la tecla o el botón del mando. \"+\" añade otro, "
                                "\"x\" lo borra, Esc cancela."));
    if (input_.hasGameButtons())
        ImGui::TextDisabled("%s", tr("El juego abierto tiene sus propios botones (en Opciones de este juego); "
                                     "aquí cambias los generales."));
    else if (input_.hasConsoleButtons())
        ImGui::TextDisabled("%s", tr("La consola del juego abierto tiene sus propios botones; aquí cambias los generales."));
    InputConfig c = input_.config();
    bool changed = drawBindings(c, false);

    ImGui::Spacing();
    changed |= ImGui::Checkbox(tr("Usar el stick izquierdo como cruceta"), &c.stickAsDpad);
    ImGui::BeginDisabled(!c.stickAsDpad);
    int dead = c.stickDeadzone * 100 / 32767;
    if (ImGui::SliderInt(tr("Zona muerta del stick"), &dead, 0, 95, "%d%%")) {
        c.stickDeadzone = dead * 32767 / 100;
        changed = true;
    }
    ImGui::EndDisabled();

    const auto pads = input_.padNames();
    if (pads.empty()) {
        ImGui::TextDisabled("%s", tr("No hay mandos conectados."));
    } else {
        ImGui::Text("%s", tr("Mandos conectados:"));
        for (const auto& p : pads) ImGui::BulletText("%s", p.c_str());
    }

    ImGui::Spacing();
    if (ImGui::Button(tr("Restaurar predeterminados"))) {
        const InputConfig d = InputConfig::defaults();
        c.keys = d.keys;
        c.keys2 = d.keys2;
        c.pad = d.pad;
        c.hotkeyKeys = d.hotkeyKeys;
        c.hotkeyPad = d.hotkeyPad;
        c.stickAsDpad = d.stickAsDpad;
        c.stickDeadzone = d.stickDeadzone;
        capture_.active = false;
        changed = true;
    }
    if (changed) {
        input_.setConfig(std::move(c));
        out.settingsChanged = true;
    }
    ImGui::End();
}

// One console's page of the Controles window: its ports and what is plugged into them (for
// all its games), and its buttons, by its own names: the general ones or its own.
void Ui::drawConsoleControls(const UiState& state, UiActions& out) {
    const ConsoleSystem sys = static_cast<ConsoleSystem>(controlsSystem_);
    const ConsoleControls& cc = consoleControls(sys);
    const bool running = state.romLoaded && state.system == sys;

    // Its own pad, big, beside what it has.
    padPictureItem(sys, theme::px(72));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::PushFont(theme::fonts().title);
    ImGui::TextUnformatted(systemName(sys));
    ImGui::PopFont();
    ImGui::EndGroup();
    ImGui::SeparatorText(tr("Puertos"));
    if (cc.realPorts == 0) ImGui::TextWrapped("%s", tr("Es una portátil: sus botones van en la consola y no tiene puertos para mandos."));
    else if (cc.realPorts == 1) ImGui::TextWrapped("%s", tr("Tiene un puerto para mandos."));
    else ImGui::TextWrapped("%s", trf("Tiene %d puertos para mandos.", cc.realPorts).c_str());
    if (cc.note) ImGui::TextDisabled("%s", tr(cc.note));
    if (!cc.ports.empty()) {
        // A game with its own ports has them in Opciones de este juego; these are every other game's.
        const bool gameOwn = running && state.gameOwnPorts;
        if (gameOwn)
            ImGui::TextDisabled("%s", tr("El juego abierto tiene sus propios puertos: se cambian en Opciones de este juego."));
        ImGui::BeginDisabled(gameOwn || (running && state.netPlaying));
        if (drawPorts(sys, settings_.portsOf(sys), false)) {
            out.settingsChanged = true;
            if (running) out.consoleChanged = true;
        }
        ImGui::EndDisabled();
    }

    ImGui::SeparatorText(tr("Botones"));
    std::optional<InputConfig>& own = consoleButtons_[static_cast<size_t>(controlsSystem_)];
    bool mine = own.has_value();
    if (ImGui::Checkbox(trf("Botones propios de %s", systemName(sys)).c_str(), &mine)) {
        if (mine) own = input_.config();  // starting from the general ones
        else own.reset();
        if (capture_.system >= 0) capture_.active = false;
        consoleButtonsChanged(controlsSystem_);
    }
    if (mine) {
        ImGui::TextWrapped("%s", tr("Pulsa una casilla y luego la tecla o el botón del mando. \"+\" añade otro, "
                                    "\"x\" lo borra, Esc cancela."));
    } else {
        ImGui::TextWrapped("%s", tr("Usa los botones generales (Todas). Así se llaman en esta consola; para cambiarlos "
                                    "solo en ella, marca Botones propios."));
    }
    if (running && input_.hasGameButtons())
        ImGui::TextDisabled("%s", tr("El juego abierto tiene sus propios botones (en Opciones de este juego), que van antes que estos."));
    InputConfig c = mine ? *own : input_.config();
    ImGui::BeginDisabled(!mine);
    const bool changed = drawBindings(c, false, controlsSystem_, &cc);
    ImGui::EndDisabled();
    if (changed && mine) {
        *own = std::move(c);
        consoleButtonsChanged(controlsSystem_);
    }
}

// The game's own console buttons, which take the place of its console's (Opciones >
// Controles) while it is loaded. The hotkeys and the stick stay the general ones.
void Ui::drawGameControls(const GameOptionsView& v, UiActions& out) {
    std::set<std::string>& own = *v.own;
    bool mine = own.count(kGameControls) != 0;
    if (ImGui::Checkbox(tr("Botones propios de este juego"), &mine)) {
        if (mine) {
            own.insert(kGameControls);
            // Starting from its console's own, or else the general ones.
            const InputConfig* console = consoleButtons(optionsSystem_);
            v.controls->copyButtons(console ? *console : input_.config());
        } else {
            own.erase(kGameControls);
            if (capture_.game) capture_.active = false;
        }
        out.gameOptionsChanged = true;
    }
    if (!mine) {
        ImGui::TextDisabled("%s", trf("Usa los de %s en Opciones > Controles.", systemName(optionsSystem_)).c_str());
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Volver a los generales"))) {
        own.erase(kGameControls);
        if (capture_.game) capture_.active = false;
        out.gameOptionsChanged = true;
        return;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Deja de usar estos y vuelve a los de Opciones > Controles"));
    ImGui::TextWrapped("%s", tr("Pulsa una casilla y luego la tecla o el botón del mando. \"+\" añade otro, "
                                "\"x\" lo borra, Esc cancela."));
    // Only the buttons its console has, by their names there.
    if (drawBindings(*v.controls, true, -1, &consoleControls(optionsSystem_))) out.gameOptionsChanged = true;
}

// The options this game keeps a value of its own for, in two tabs: Ajustes and Controles.
void Ui::drawGameOptions(const UiState& state, UiActions& out) {
    ImGui::SetNextWindowSize(ImVec2(std::min(theme::px(700), ImGui::GetMainViewport()->Size.x - 20), 0), ImGuiCond_Appearing);
    if (!ImGui::Begin(tr("Opciones de este juego"), &showGameOptions_)) {
        ImGui::End();
        return;
    }
    if (!showGameOptions_ && capture_.game) capture_.active = false;
    const GameOptionsView& v = state.gameOptions;
    if (gameControls_ != v.controls && capture_.game) capture_.active = false;  // another game
    gameControls_ = v.controls;
    if (v.game.empty() || !v.values || !v.own || !v.general) {
        ImGui::TextDisabled("%s", tr("Abre un juego, o elige uno en la biblioteca con el botón derecho."));
        ImGui::End();
        return;
    }
    // The Neo Geo's BIOS only for its games (a set is told by its chips, so only when looked at
    // once), and the ports and buttons only of its console.
    if (neoGeoOptionsPath_ != v.path) {
        neoGeoOptionsPath_ = v.path;
        neoGeoOptionsGame_ = familyOf(v.path) == Family::NeoGeo && !isNeoGeoPocketGame(v.path);
        if (!v.loaded) optionsSystem_ = detectSystem(v.path);
    }
    if (v.loaded) optionsSystem_ = state.system;
    ImGui::TextWrapped(tr("Opciones propias de %s. Pon una opción en Propio para que este juego use su propio valor; "
                       "las que dejes en General siguen a las generales."), v.game.c_str());
    if (v.loaded && state.netPlaying) ImGui::TextDisabled("%s", tr("En una partida en red no se pueden cambiar."));
    ImGui::BeginDisabled(v.loaded && state.netPlaying);
    if (ImGui::BeginTabBar("opciones_juego")) {
        if (ImGui::BeginTabItem(tr("Ajustes"))) {
            drawGameSettings(state, out);
            ImGui::EndTabItem();
        }
        if (v.controls && ImGui::BeginTabItem(tr("Controles"), nullptr, gameControlsTab_ ? ImGuiTabItemFlags_SetSelected : 0)) {
            drawGameControls(v, out);
            ImGui::EndTabItem();
        }
        gameControlsTab_ = false;
        ImGui::EndTabBar();
    }
    ImGui::EndDisabled();
    ImGui::End();
}

}  // namespace PLUM_APP_NAMESPACE
