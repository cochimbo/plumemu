#pragma once

// Maps of a game's levels, made while it is played: each frame's background planes (not
// its sprites, so neither the player nor the enemies) are laid where the camera was, and
// the level grows into one large picture as it is walked through. Nothing is read from
// the cartridge: what shows is what has been on screen.
//
// The camera is followed by matching each frame's playfield against the one before: the
// shift at which their pixels agree is how far it moved. Rows that stay put while the
// camera moves (a score bar, a status window) are found and left out. A cut the match
// cannot follow (a fade to black, another room, a menu) closes the scene and the next
// frame starts another one.
//
// Works with every console whose picture processor fills the frame's planes (VideoFrame);
// the Neo Geo's scenery is made of sprites, which a map leaves out.
#include <cstdint>
#include <string>
#include <vector>

#include "core/video_frame.h"

namespace plum {

class LevelMap {
public:
    // One scene: a level, or a stretch of it the camera followed without a cut.
    struct Scene {
        int width = 0, height = 0;  // of the canvas, larger than what was painted
        // The playfield (the front plane; both planes of a console with one background) and
        // the back plane, 0xAARRGGBB with 0 where nothing was seen. Row stride is width.
        std::vector<uint32_t> front, back;
        // The screen row each pixel was last seen on (to take out a score bar found later),
        // kUnseen where it never was on screen: there the picture shows nothing.
        std::vector<uint16_t> row;
        static constexpr uint16_t kUnseen = 0xFFFF;
        bool seen(size_t i) const { return row[i] != kUnseen; }
        int minX = 0, minY = 0, maxX = -1, maxY = -1;  // painted bounds, inclusive
        uint32_t backdrop = 0xFF000000;                 // the console's background colour
        uint32_t frames = 0;                            // frames laid on it
        uint64_t version = 0;                           // changes each time it does (never the same in two scenes)
        bool twoPlanes = false;                         // has a back plane apart from the playfield
        // Read from the game's own data (a level reader), not laid from frames: its name
        // (the level's), and whether it is that level's background plane.
        std::string name;
        bool fromGame = false, background = false;
        bool trackedFront = true;                       // the playfield is the front plane (else the back one)
        int screenWidth = 0, screenHeight = 0;          // of the frames laid on it
        int paintedWidth() const { return maxX >= minX ? maxX - minX + 1 : 0; }
        int paintedHeight() const { return maxY >= minY ? maxY - minY + 1 : 0; }
    };

    // How a scene is turned into a picture.
    struct Look {
        // The back plane behind the playfield. Off by default: a parallax one moves at other
        // speeds (line by line, often) and looks warped laid at the playfield's.
        bool backPlane = false;
        // What was seen with nothing on it: transparent, or the backdrop colour. What never
        // was on screen is always transparent (the viewer shows it as a checkerboard).
        bool transparent = false;
        int scale = 1;             // 1 to 4, each pixel as a block
    };

    // Lays one frame on the current scene (or starts another one).
    void addFrame(const VideoFrame& f);
    // Forgets every scene (a new game, or the player's Borrar).
    void clear();
    // Closes the current scene: the next frame starts another one.
    void cut();

    // The scenes kept, oldest first. The last one may still be growing.
    const std::vector<Scene>& scenes() const { return scenes_; }
    int current() const { return active_; }  // the scene growing, -1 for none
    void removeScene(int index);
    // A scene made elsewhere (a level read from the game), after the others; one of the same
    // name and kind is replaced. The scene growing, if any, is closed first.
    int addScene(Scene s);
    // A whole picture (0xAARRGGBB, alpha 0 where empty) as a scene seen everywhere.
    static Scene sceneOf(std::vector<uint32_t> pixels, int width, int height, uint32_t backdrop);
    // Rows of the screen found to be a fixed bar (a score, a status window).
    const std::vector<bool>& fixedRows() const { return hud_; }
    // Where the screen is on the growing scene's canvas, and its size; false with none.
    bool camera(int* x, int* y, int* width, int* height) const {
        if (active_ < 0) return false;
        *x = camX_, *y = camY_, *width = width_, *height = height_;
        return true;
    }

    // The painted part of a scene as one picture, 0xAARRGGBB (alpha 0 where nothing is or
    // nothing was seen).
    static bool picture(const Scene& s, const Look& look, std::vector<uint32_t>& out, int* width, int* height);
    // That picture as a PNG file's bytes.
    static bool encodePng(const Scene& s, const Look& look, std::vector<uint8_t>& png);

    // The scenes laid on for fewer frames than this are dropped when they close (the
    // frames of a fade, which each look like another scene).
    static constexpr uint32_t kMinFrames = 30;
    // A new scene this many frames old is looked for in the others.
    static constexpr uint32_t kRelocateAfter = 10;
    // Farthest the camera is looked for between two frames, in pixels.
    static constexpr int kReach = 32;
    // Frames in a row that match nothing before the scene is cut (fewer are skipped).
    static constexpr int kMisses = 3;
    // Largest canvas of a scene, in pixels; past it, another scene starts.
    static constexpr int64_t kMaxArea = 24 << 20;

private:
    struct Match {
        bool found = false;
        int dx = 0, dy = 0;
    };
    void takePlanes(const VideoFrame& f);
    void findFeatures();
    Match match() const;
    void learnFixedRows(int dx, int dy);
    void startScene(const VideoFrame& f);
    void closeScene();
    bool fit(Scene& s, int left, int top, int right, int bottom);
    void stamp(const VideoFrame& f);
    void eraseFixedRows(Scene& s);
    void relocate();

    std::vector<Scene> scenes_;
    uint64_t changes_ = 0;
    int active_ = -1;
    int camX_ = 0, camY_ = 0;        // the screen's top left corner on the current scene's canvas
    int lastDx_ = 0, lastDy_ = 0;    // the last move, where the next is looked for first
    int misses_ = 0;                 // frames in a row the camera was not found

    int width_ = 0, height_ = 0;  // of the frames being followed
    std::vector<uint32_t> track_, prevTrack_;  // the plane followed, this frame's and the last one's
    bool trackFront_ = true;                   // that plane is the front one (else the back one)
    bool havePrev_ = false;
    struct Feature {
        int16_t x, y;
        uint32_t color;
    };
    std::vector<Feature> features_, candidates_;

    // The fixed bars: per row, frames the camera moved and frames the row stayed put.
    std::vector<uint16_t> moving_, still_;
    std::vector<bool> hud_;
};

}  // namespace plum
