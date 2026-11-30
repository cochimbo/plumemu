#include "frontend/map_window.h"

#include <algorithm>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl2.h"
#include "render/gl.h"

namespace plumemu {

namespace gl = plum::gl;

bool MapWindow::open(SDL_Window* main, const char* title) {
    if (window_) return true;
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    if (!context) return false;
    // Beside the program's window, on the same screen, as large as half of it.
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(main, &x, &y);
    SDL_GetWindowSize(main, &w, &h);
    window_ = SDL_CreateWindow(title, x + w / 4 + 40, y + h / 4 + 40, std::max(320, w / 2), std::max(240, h / 2),
                               SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window_) return false;
    main_ = main;
    closeAsked_ = false;
    ImGuiContext* program = ImGui::GetCurrentContext();
    ImFontAtlas* fonts = ImGui::GetIO().Fonts;
    imgui_ = ImGui::CreateContext(fonts);
    ImGui::SetCurrentContext(imgui_);
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplSDL2_InitForOpenGL(window_, context);
    ImGui_ImplOpenGL3_Init("#version 330 core");
    ImGui::SetCurrentContext(program);
    return true;
}

void MapWindow::close() {
    if (!window_) return;
    ImGuiContext* program = ImGui::GetCurrentContext();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    ImGui::SetCurrentContext(imgui_);
    // Its backend takes the fonts' texture away with it: the program's goes back.
    ImFontAtlas* fonts = ImGui::GetIO().Fonts;
    const ImTextureID texture = fonts->TexID;
    SDL_GL_MakeCurrent(window_, context);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    fonts->SetTexID(texture);
    ImGui::DestroyContext(imgui_);
    imgui_ = nullptr;
    ImGui::SetCurrentContext(program);
    SDL_GL_MakeCurrent(main_, context);
    SDL_DestroyWindow(window_);
    window_ = nullptr;
}

bool MapWindow::handleEvent(const SDL_Event& e) {
    if (!window_) return false;
    const Uint32 id = SDL_GetWindowID(window_);
    Uint32 of = 0;
    switch (e.type) {
        case SDL_MOUSEMOTION: of = e.motion.windowID; break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: of = e.button.windowID; break;
        case SDL_MOUSEWHEEL: of = e.wheel.windowID; break;
        case SDL_TEXTINPUT: of = e.text.windowID; break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            // Its ImGui gets them (for the menu), the program too (for the game).
            if (e.key.windowID == id) {
                ImGuiContext* program = ImGui::GetCurrentContext();
                ImGui::SetCurrentContext(imgui_);
                ImGui_ImplSDL2_ProcessEvent(&e);
                ImGui::SetCurrentContext(program);
            }
            return false;
        case SDL_WINDOWEVENT:
            // With two windows, closing the program's does not quit by itself.
            if (e.window.event == SDL_WINDOWEVENT_CLOSE && e.window.windowID == SDL_GetWindowID(main_)) {
                SDL_Event quit{};
                quit.type = SDL_QUIT;
                SDL_PushEvent(&quit);
                return true;
            }
            of = e.window.windowID;
            if (of == id && e.window.event == SDL_WINDOWEVENT_CLOSE) closeAsked_ = true;
            break;
        default: return false;
    }
    if (of != id) return false;
    ImGuiContext* program = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(imgui_);
    ImGui_ImplSDL2_ProcessEvent(&e);
    ImGui::SetCurrentContext(program);
    return true;
}

void MapWindow::frame(const std::function<void()>& content) {
    if (!window_) return;
    ImGuiContext* program = ImGui::GetCurrentContext();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    // The program's look: its fonts (the atlas is shared: its texture is the program's
    // one, which this backend would take for its own the first time) and its style.
    const ImGuiIO& io = ImGui::GetIO();
    ImFont* font = io.FontDefault;
    const float fontScale = io.FontGlobalScale;
    const ImTextureID fontTexture = io.Fonts->TexID;
    const ImGuiStyle style = ImGui::GetStyle();

    SDL_GL_MakeCurrent(window_, context);
    SDL_GL_SetSwapInterval(0);  // the program paces itself, this window too
    ImGui::SetCurrentContext(imgui_);
    ImGuiIO& own = ImGui::GetIO();
    own.FontDefault = font;
    own.FontGlobalScale = fontScale;
    ImGui::GetStyle() = style;
    ImGui_ImplOpenGL3_NewFrame();
    own.Fonts->SetTexID(fontTexture);
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(own.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##map window", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(3);
    content();
    ImGui::End();
    ImGui::Render();
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window_, &w, &h);
    gl::Viewport(0, 0, w, h);
    gl::ClearColor(0.08f, 0.08f, 0.09f, 1);
    gl::Clear(gl::COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    SDL_GL_SwapWindow(window_);

    ImGui::SetCurrentContext(program);
    SDL_GL_MakeCurrent(main_, context);
}

}  // namespace plumemu
