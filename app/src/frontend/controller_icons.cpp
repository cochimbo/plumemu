#include "controller_icons.h"

#include <cmath>

namespace plumemu {

PadIcon padIcon(ConsoleSystem s) {
    switch (s) {
        case ConsoleSystem::MegaDrive:
        case ConsoleSystem::Mega32X:
        case ConsoleSystem::MegaCD: return PadIcon::MegaDrive6;
        case ConsoleSystem::MasterSystem: return PadIcon::MasterSystem;
        case ConsoleSystem::GameBoy:
        case ConsoleSystem::GameBoyColor: return PadIcon::GameBoy;
        case ConsoleSystem::Nes: return PadIcon::Nes;
        case ConsoleSystem::Snes: return PadIcon::Snes;
        case ConsoleSystem::PcEngine:
        case ConsoleSystem::PcEngineCd: return PadIcon::PcEngine;
        case ConsoleSystem::WonderSwan:
        case ConsoleSystem::WonderSwanColor: return PadIcon::WonderSwan;
        case ConsoleSystem::Atari2600:
        case ConsoleSystem::Atari7800:
        case ConsoleSystem::Msx:
        case ConsoleSystem::Msx2:
        case ConsoleSystem::Vectrex: return PadIcon::Joystick;
        case ConsoleSystem::Atari5200:
        case ConsoleSystem::ColecoVision: return PadIcon::Keypad;
        case ConsoleSystem::NeoGeo: return PadIcon::ArcadeStick;
        case ConsoleSystem::VirtualBoy: return PadIcon::Snes;
        default: return PadIcon::Landscape;  // Game Gear, Lynx, Game Boy Advance, Neo Geo Pocket
    }
}

PadIcon padIcon(Device d, ConsoleSystem s) {
    switch (d) {
        case Device::Pad6: return PadIcon::MegaDrive6;
        case Device::Pad3: return PadIcon::MegaDrive3;
        case Device::None: return PadIcon::Empty;
        case Device::Menacer:
        case Device::Justifier:
        case Device::LightPhaser:
        case Device::Zapper: return PadIcon::Pistol;
        case Device::SuperScope: return PadIcon::SuperScope;
        case Device::Paddle: return PadIcon::Paddle;
        case Device::SmsPad: return PadIcon::MasterSystem;
        case Device::Multitap: return PadIcon::Multitap;
        default: return padIcon(s);
    }
}

void drawPadIcon(ImDrawList* draw, ImVec2 pos, float h, PadIcon icon) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImU32 body = ImGui::GetColorU32(style.Colors[ImGuiCol_Text]);
    const ImU32 hole = ImGui::GetColorU32(style.Colors[ImGuiCol_WindowBg]);
    const ImU32 accent = ImGui::GetColorU32(style.Colors[ImGuiCol_CheckMark]);
    const ImU32 dim = ImGui::GetColorU32(style.Colors[ImGuiCol_TextDisabled]);
    // Places in a box 1.6 wide and 1 tall.
    auto P = [&](float x, float y) { return ImVec2(pos.x + x * h, pos.y + y * h); };
    auto rect = [&](float x0, float y0, float x1, float y1, ImU32 c, float r = 0) {
        draw->AddRectFilled(P(x0, y0), P(x1, y1), c, r * h);
    };
    auto circle = [&](float x, float y, float r, ImU32 c) { draw->AddCircleFilled(P(x, y), r * h, c, 20); };
    auto cross = [&](float x, float y, float size, ImU32 c) {
        const float t = size / 3;
        rect(x - size / 2, y - t / 2, x + size / 2, y + t / 2, c);
        rect(x - t / 2, y - size / 2, x + t / 2, y + size / 2, c);
    };
    auto pill = [&](float x, float y, ImU32 c) { rect(x - 0.06f, y - 0.025f, x + 0.06f, y + 0.025f, c, 0.025f); };
    // A handheld lying down: its body, the screen and the controls on each side.
    auto landscape = [&](bool wonderSwan) {
        rect(0.05f, 0.22f, 1.55f, 0.82f, body, 0.2f);
        rect(0.45f, 0.3f, 1.15f, 0.74f, hole, 0.04f);
        rect(0.5f, 0.35f, 1.1f, 0.69f, dim, 0.02f);
        cross(0.25f, 0.55f, 0.24f, hole);
        if (wonderSwan) {
            for (int i = 0; i < 4; ++i) circle(0.17f + 0.055f * static_cast<float>(i), 0.31f, 0.022f, hole);
        }
        circle(1.32f, 0.6f, 0.07f, accent);
        circle(1.45f, 0.48f, 0.07f, accent);
    };

    switch (icon) {
        case PadIcon::MegaDrive6:
        case PadIcon::MegaDrive3: {
            const bool six = icon == PadIcon::MegaDrive6;
            circle(0.42f, 0.55f, 0.4f, body);
            circle(1.18f, 0.55f, 0.4f, body);
            rect(0.42f, 0.2f, 1.18f, 0.82f, body);
            cross(0.42f, 0.55f, 0.36f, hole);
            pill(0.8f, 0.34f, hole);
            const float r = six ? 0.065f : 0.085f;
            for (int i = 0; i < 3; ++i) {
                const float x = 0.95f + 0.19f * static_cast<float>(i), y = 0.7f - 0.08f * static_cast<float>(i);
                circle(x, y, r, accent);
                if (six) circle(x, y - 0.18f, 0.05f, hole);
            }
            break;
        }
        case PadIcon::MasterSystem:
            rect(0.1f, 0.28f, 1.5f, 0.78f, body, 0.08f);
            cross(0.42f, 0.53f, 0.3f, hole);
            circle(1.05f, 0.56f, 0.08f, hole);
            circle(1.28f, 0.56f, 0.08f, hole);
            break;
        case PadIcon::Nes:
            rect(0.05f, 0.28f, 1.55f, 0.8f, body, 0.02f);
            rect(0.62f, 0.36f, 0.98f, 0.72f, dim, 0.02f);
            cross(0.33f, 0.55f, 0.28f, hole);
            pill(0.72f, 0.6f, hole);
            pill(0.88f, 0.6f, hole);
            circle(1.17f, 0.6f, 0.08f, accent);
            circle(1.38f, 0.6f, 0.08f, accent);
            break;
        case PadIcon::Snes:
            circle(0.4f, 0.55f, 0.32f, body);
            circle(1.2f, 0.55f, 0.32f, body);
            rect(0.4f, 0.3f, 1.2f, 0.8f, body);
            cross(0.4f, 0.55f, 0.3f, hole);
            pill(0.72f, 0.58f, hole);
            pill(0.88f, 0.58f, hole);
            circle(1.2f, 0.42f, 0.06f, hole);
            circle(1.2f, 0.68f, 0.06f, accent);
            circle(1.07f, 0.55f, 0.06f, hole);
            circle(1.33f, 0.55f, 0.06f, accent);
            break;
        case PadIcon::PcEngine:
            rect(0.08f, 0.26f, 1.52f, 0.8f, body, 0.12f);
            cross(0.36f, 0.55f, 0.28f, hole);
            pill(0.72f, 0.62f, hole);
            pill(0.88f, 0.62f, hole);
            rect(0.68f, 0.36f, 0.92f, 0.44f, dim, 0.02f);
            circle(1.16f, 0.6f, 0.085f, hole);
            circle(1.38f, 0.6f, 0.085f, hole);
            break;
        case PadIcon::Multitap:
            rect(0.15f, 0.3f, 1.45f, 0.78f, body, 0.06f);
            for (int i = 0; i < 5; ++i) {
                const float x = 0.3f + 0.25f * static_cast<float>(i);
                rect(x - 0.08f, 0.44f, x + 0.08f, 0.64f, hole, 0.03f);
            }
            rect(0.7f, 0.78f, 0.9f, 0.92f, body);  // its plug
            break;
        case PadIcon::GameBoy:
            rect(0.48f, 0.02f, 1.12f, 0.98f, body, 0.05f);
            rect(0.54f, 0.08f, 1.06f, 0.48f, hole, 0.03f);
            rect(0.6f, 0.13f, 1.0f, 0.43f, dim, 0.01f);
            cross(0.64f, 0.67f, 0.17f, hole);
            circle(0.92f, 0.7f, 0.045f, accent);
            circle(1.02f, 0.63f, 0.045f, accent);
            pill(0.73f, 0.86f, hole);
            pill(0.88f, 0.86f, hole);
            break;
        case PadIcon::Landscape:
        case PadIcon::WonderSwan: landscape(icon == PadIcon::WonderSwan); break;
        case PadIcon::Joystick:
            rect(0.45f, 0.5f, 1.15f, 0.95f, body, 0.06f);
            draw->AddLine(P(0.8f, 0.72f), P(0.8f, 0.2f), body, 0.09f * h);
            circle(0.8f, 0.16f, 0.09f, body);
            circle(0.6f, 0.62f, 0.07f, accent);
            break;
        case PadIcon::Keypad:
            rect(0.55f, 0.08f, 1.05f, 0.96f, body, 0.06f);
            circle(0.8f, 0.24f, 0.11f, hole);
            circle(0.8f, 0.24f, 0.06f, body);
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 3; ++col)
                    rect(0.63f + 0.12f * static_cast<float>(col), 0.46f + 0.12f * static_cast<float>(row),
                         0.71f + 0.12f * static_cast<float>(col), 0.53f + 0.12f * static_cast<float>(row), hole, 0.01f);
            rect(0.45f, 0.3f, 0.55f, 0.4f, accent, 0.02f);
            rect(1.05f, 0.3f, 1.15f, 0.4f, accent, 0.02f);
            break;
        case PadIcon::ArcadeStick: {
            rect(0.05f, 0.5f, 1.55f, 0.92f, body, 0.06f);
            draw->AddLine(P(0.35f, 0.66f), P(0.35f, 0.22f), body, 0.07f * h);
            circle(0.35f, 0.2f, 0.11f, accent);
            const ImU32 colors[4] = {IM_COL32(220, 60, 50, 255), IM_COL32(230, 190, 40, 255), IM_COL32(60, 170, 80, 255),
                                     IM_COL32(50, 110, 210, 255)};
            for (int i = 0; i < 4; ++i)
                circle(0.8f + 0.2f * static_cast<float>(i), 0.68f - (i == 0 ? 0.0f : 0.06f), 0.075f, colors[i]);
            break;
        }
        case PadIcon::Pistol: {
            rect(0.2f, 0.25f, 1.35f, 0.45f, body, 0.04f);    // the barrel
            rect(1.25f, 0.22f, 1.4f, 0.5f, body, 0.03f);     // the back of it
            const ImVec2 grip[4] = {P(0.95f, 0.45f), P(1.3f, 0.45f), P(1.42f, 0.92f), P(1.1f, 0.92f)};
            draw->AddConvexPolyFilled(grip, 4, body);
            draw->AddCircle(P(0.95f, 0.56f), 0.11f * h, body, 16, 0.04f * h);  // the trigger guard
            rect(0.9f, 0.45f, 0.95f, 0.6f, accent);
            break;
        }
        case PadIcon::SuperScope:
            rect(0.05f, 0.3f, 1.4f, 0.52f, body, 0.11f);
            circle(0.12f, 0.41f, 0.07f, hole);
            rect(0.5f, 0.16f, 0.8f, 0.3f, body, 0.04f);       // the sight
            rect(0.85f, 0.52f, 1.02f, 0.9f, body, 0.04f);     // the grip
            rect(1.2f, 0.52f, 1.32f, 0.78f, body, 0.04f);
            circle(1.0f, 0.36f, 0.04f, accent);
            break;
        case PadIcon::Paddle:
            rect(0.2f, 0.3f, 1.4f, 0.82f, body, 0.1f);
            circle(0.62f, 0.56f, 0.2f, hole);
            circle(0.62f, 0.56f, 0.15f, dim);
            circle(0.62f, 0.44f, 0.03f, body);
            circle(1.12f, 0.56f, 0.09f, accent);
            break;
        case PadIcon::Empty:
            draw->AddRect(P(0.55f, 0.35f), P(1.05f, 0.75f), dim, 0.05f * h, 0, 0.05f * h);
            draw->AddLine(P(0.5f, 0.85f), P(1.1f, 0.25f), dim, 0.05f * h);
            break;
    }
}

void padIconItem(PadIcon icon, float height) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(height * 1.6f, height));
    drawPadIcon(ImGui::GetWindowDrawList(), pos, height, icon);
}

}  // namespace plumemu
