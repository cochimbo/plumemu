#pragma once

// Juego > Mapas de niveles: plumemu lays the game's background into maps of its levels
// while it is played (core/level_map.h), and this window lists the scenes it made with
// their thumbnails, shows the chosen one to drag and zoom around, and exports them as PNG.
#include <cstdint>
#include <functional>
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
    void setReader(std::string game, Reader read) {
        readerGame_ = std::move(game);
        reader_ = std::move(read);
    }

    void draw();

private:
    struct Texture {
        unsigned int id = 0;
        int width = 0, height = 0;
        uint64_t version = ~0ull;  // of the scene it shows
        uint32_t uploaded = 0;     // SDL ticks when it was last made
    };
    // Makes `t` show scene `s` again, at most `maxSide` pixels on its longest side.
    void refresh(Texture& t, const plum::LevelMap::Scene& s, int maxSide);
    void dropTextures();
    void drawList();
    void drawViewer();
    void drawExport();
    std::string exportScene(int index);
    std::string gameFolder() const;

    plum::LevelMap map_;
    bool open_ = false;
    bool extracting_ = false;
    std::string folder_, romPath_;
    uint64_t lastFrame_ = ~0ull;

    std::vector<Texture> thumbs_;  // one per scene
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
    bool readPending_ = false;
    bool readFromGame();
    std::string sceneName(int index) const;
};

}  // namespace plumemu
