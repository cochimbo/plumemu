#pragma once

// Juego > Mapas de niveles: plumemu lays the game's background into maps of its levels
// while it is played (core/level_map.h), and this window lists the scenes it made with
// their thumbnails, shows the chosen one to drag and zoom around, and exports them as PNG.
#include <cstdint>
#include <functional>
#include <future>
#include <string>
#include <vector>

#include "core/level_map.h"
#include "core/video_frame.h"

namespace plumemu {

class LevelMapsWindow {
public:
    ~LevelMapsWindow();

    // Where the exported maps go (a folder per game is made inside), ending in a separator.
    void setFolder(std::string folder) { folder_ = std::move(folder); }
    // `extract`: and start taking the frames in. `read`: and read the level from the game
    // as soon as there is one (the game has a reader and is in a level).
    void open(bool extract = false, bool read = false) {
        open_ = true;
        if (extract) extracting_ = true;
        if (read) readPending_ = true;
    }
    bool isOpen() const { return open_; }
    // The window with only the map, on the player, reading the level from the game as soon
    // as there is one (when the game has a reader): in a window of its own unless it was
    // last brought back over the game.
    void openOverlay() {
        open_ = mapOnly_ = follow_ = zoomToCamera_ = true;
        detached_ = ownWindow_;
        readPending_ = true;
        // Made while played if the game has no reader: known once the game is running
        // (this is called before the game it opens is loaded).
        chooseSource_ = true;
        pendingFrames_ = 0;
    }
    bool overlayShown() const { return open_ && mapOnly_; }
    void closeOverlay() { open_ = false; }
    // The map alone in a window of the system's own (for another screen): drawn there by
    // drawDetached(), in that window's ImGui frame, and not in the program's.
    bool detached() const { return open_ && detached_; }
    void attach() { detached_ = false; }
    void detach() { detached_ = true; }
    void drawDetached();
    // Taking the frames into the maps (the window's Extraer).
    bool extracting() const { return extracting_; }

    // A frame the console drew: laid on the maps while extracting. Each frame once (a turn
    // that ran none hands the same one again, which is skipped).
    void frameDrawn(const plum::VideoFrame& f);
    // Another game was loaded (or none): its maps are another game's.
    void gameChanged(const std::string& romPath);
    // The game's level reader (Sonic...): its game's name and what reads the level being
    // played (false when there is none now). An empty name: the game has none.
    using Reader = std::function<bool(std::vector<plum::LevelMap::Scene>&)>;
    // Where the screen is in the level being played (the level's name, as its scenes are
    // named, and the screen's rectangle in its pixels): false when not in one.
    struct Camera {
        std::string level;
        int x = 0, y = 0, width = 0, height = 0;
    };
    using CameraReader = std::function<bool(Camera&)>;
    void setReader(std::string game, Reader read, CameraReader camera) {
        readerGame_ = std::move(game);
        reader_ = std::move(read);
        camera_ = std::move(camera);
    }

    void draw();

private:
    struct Texture {
        unsigned int id = 0;
        int width = 0, height = 0;
        uint64_t version = ~0ull;  // of the scene it shows
        uint32_t uploaded = 0;     // SDL ticks when it was last made
        uint32_t cost = 0;         // milliseconds it took to make
    };
    // Makes `t` show scene `s` again, at most `maxSide` pixels on its longest side.
    void refresh(Texture& t, const plum::LevelMap::Scene& s, int maxSide);
    void dropTextures();
    void drawList();
    void drawViewer();
    void update();
    void drawMapOnly(bool detached);
    void drawMapMenu();
    void drawExport();
    std::string exportScene(int index);
    std::string scenePath(int index) const;
    void keepScene(int index);
    std::vector<std::future<void>> saving_;  // levels read being saved for the viewer
    std::string gameFolder() const;

    plum::LevelMap map_;
    bool open_ = false;
    bool extracting_ = false;
    std::string folder_, romPath_;
    uint64_t lastFrame_ = ~0ull;

    std::vector<Texture> thumbs_;  // one per scene
    unsigned int checker_ = 0;     // the squares behind what was never seen
    Texture view_;                 // the chosen scene, as large as a texture can be
    int viewScene_ = -1;           // the scene in view_
    int selected_ = -1;            // the scene chosen in the list (-1: the one growing)
    // The viewer: the map's pixel at the view's centre, and screen pixels per map pixel.
    float centerX_ = 0, centerY_ = 0, zoom_ = 1;
    bool fitPending_ = true;   // fit the scene in the view on the next draw
    bool follow_ = true;       // keep the camera of the scene growing in view

    plum::LevelMap::Look look_;
    std::string message_;  // what the last export did
    std::string readerGame_;
    Reader reader_;
    CameraReader camera_;
    bool mapOnly_ = false;  // the window shows only the map, the rest in a menu
    bool zoomToCamera_ = false;  // on the next draw, zoom to a few screens around the camera
    float opacity_ = 1;  // of the window and the map in it, to play with it over the game
    bool detached_ = false;
    bool ownWindow_ = true;  // where the map alone opens: in its own window or over the game
    float opacity() const { return detached_ ? 1.0f : opacity_; }
    bool readPending_ = false;
    int pendingFrames_ = 0;  // draws in a level while a read is pending
    bool chooseSource_ = false;  // on the next draw, extract if the game has no reader
    std::string readLevel_;      // the level last read from the game (or chosen for it)
    Camera now_;                 // where the screen is now, read once per draw
    bool haveCamera_ = false;
    void followLevel();
    int sceneNamed(const std::string& name) const;
    bool readFromGame();
    std::string sceneName(int index) const;
};

}  // namespace plumemu
