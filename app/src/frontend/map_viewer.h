#pragma once

// Juego > Visor de mapas: the maps saved in the maps' folder (a folder per game, the
// levels read from the game kept there by themselves, and what was saved from Mapas de
// niveles), to look at and export without playing.
#include <string>
#include <vector>

namespace plumemu {

class MapViewerWindow {
public:
    ~MapViewerWindow();

    // The maps' folder, ending in a separator.
    void setFolder(std::string folder) { folder_ = std::move(folder); }
    // Opens it, looking at what the folder has now.
    void open();
    bool isOpen() const { return open_; }
    void draw();

private:
    struct Map {
        std::string game, name, path;
        unsigned int thumb = 0;  // made when first shown in the list
        int thumbWidth = 0, thumbHeight = 0;
        bool thumbTried = false;
    };
    void scan();
    void dropTextures();
    void choose(int index);
    void drawList();
    void drawViewer();
    void drawExport();

    bool open_ = false;
    std::string folder_;
    std::vector<Map> maps_;
    int selected_ = -1;
    char filter_[64] = {};
    // The chosen map: its texture (shrunk to fit a texture if it is larger) and its size.
    unsigned int view_ = 0;
    int width_ = 0, height_ = 0;
    unsigned int checker_ = 0;
    float centerX_ = 0, centerY_ = 0, zoom_ = 1;
    bool fitPending_ = true;
    int scale_ = 2;  // of the enlarged copy
    std::string message_;
};

}  // namespace plumemu
