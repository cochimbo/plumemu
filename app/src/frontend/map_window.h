#pragma once

// A window of the system's own for the level map, to have it on another screen: a second
// SDL window drawn with the program's OpenGL context and an ImGui context of its own
// (sharing the program's fonts), a frame of it each time the program draws one.
#include <SDL.h>

#include <functional>

struct ImGuiContext;

namespace plumemu {

class MapWindow {
public:
    MapWindow() = default;
    MapWindow(const MapWindow&) = delete;
    MapWindow& operator=(const MapWindow&) = delete;
    ~MapWindow() { close(); }

    // Opens it beside `main` (the program's window, whose OpenGL context is current).
    bool open(SDL_Window* main, const char* title);
    void close();
    bool isOpen() const { return window_ != nullptr; }
    // Its close button was pressed (it stays open until close()).
    bool closeAsked() const { return closeAsked_; }
    // An event: true if it was this window's (the program does not use it then). Its
    // keys are left to the program, so the game can be played from it.
    bool handleEvent(const SDL_Event& e);
    // Draws a frame of it: `content` in an ImGui window filling it. Called between the
    // program's ImGui frame's start and its end, which it leaves as they were.
    void frame(const std::function<void()>& content);

private:
    SDL_Window* window_ = nullptr;
    SDL_Window* main_ = nullptr;
    ImGuiContext* imgui_ = nullptr;
    bool closeAsked_ = false;
};

}  // namespace plumemu
