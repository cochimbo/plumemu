#include "core/level_map.h"

#include <algorithm>
#include <cstdlib>

#include "miniz.h"

namespace plum {

namespace {

// A frame with fewer features than this (a black screen, a fade) is not laid anywhere.
constexpr size_t kMinFeatures = 40;
// Most features compared per frame: enough to tell the shifts apart, few enough to be quick.
constexpr size_t kMaxFeatures = 3000;
// A shift is taken when at most this share of the features disagree (the rest: sprites
// in front are not in the planes, but animated tiles and a bar not yet found are).
constexpr double kMaxMismatch = 0.30;
// The shift near the last one is taken at once when this few disagree (animated tiles do).
constexpr double kGoodMismatch = 0.05;
// A row is a fixed bar when it stayed put in this share of the frames the camera moved...
constexpr double kFixedShare = 0.75;
// ...over at least these many.
constexpr int kFixedFrames = 8;
// How much the canvas grows past what a frame needs, so it is not copied every frame.
constexpr int kGrowth = 512;

}  // namespace

void LevelMap::clear() {
    scenes_.clear();
    active_ = -1;
    havePrev_ = false;
    misses_ = 0;
    width_ = height_ = 0;
    moving_.clear();
    still_.clear();
    hud_.clear();
}

void LevelMap::cut() {
    closeScene();
    havePrev_ = false;
    misses_ = 0;
}

void LevelMap::removeScene(int index) {
    if (index < 0 || index >= static_cast<int>(scenes_.size())) return;
    if (index == active_) {
        active_ = -1;
        havePrev_ = false;
    } else if (index < active_) {
        --active_;
    }
    scenes_.erase(scenes_.begin() + index);
}

int LevelMap::addScene(Scene s) {
    cut();
    for (size_t i = 0; i < scenes_.size(); ++i)
        if (scenes_[i].fromGame && scenes_[i].name == s.name && scenes_[i].background == s.background) {
            s.version = ++changes_;
            scenes_[i] = std::move(s);
            return static_cast<int>(i);
        }
    s.version = ++changes_;
    scenes_.push_back(std::move(s));
    return static_cast<int>(scenes_.size()) - 1;
}

LevelMap::Scene LevelMap::sceneOf(std::vector<uint32_t> pixels, int width, int height, uint32_t backdrop) {
    Scene s;
    s.width = s.screenWidth = width;
    s.height = s.screenHeight = height;
    s.front = std::move(pixels);
    s.back.assign(s.front.size(), 0);
    s.row.assign(s.front.size(), 0);
    // Painted: as far as something is (an act's layout has empty sky and ground around).
    s.minX = width, s.minY = height, s.maxX = -1, s.maxY = -1;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (s.front[static_cast<size_t>(y) * width + x]) {
                s.minX = std::min(s.minX, x), s.maxX = std::max(s.maxX, x);
                s.minY = std::min(s.minY, y), s.maxY = std::max(s.maxY, y);
            }
    if (s.maxX < 0) s.minX = s.minY = 0;
    s.backdrop = backdrop;
    s.frames = 1;
    return s;
}

void LevelMap::takePlanes(const VideoFrame& f) {
    // The playfield: a console with one background drew it in both planes (by priority);
    // one with two follows the front plane when it covers enough of the screen (the Mega
    // Drive's plane A, where the level is) and the back one when it is a few bits over it.
    const size_t n = static_cast<size_t>(width_) * height_;
    track_.assign(n, 0);
    size_t front = 0;
    if (!f.oneBackground)
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x) front += f.planeA[y * VideoFrame::kMaxWidth + x] != 0;
    // Chosen when a scene starts and kept through it: switching would look like a cut.
    if (active_ < 0 || !havePrev_) trackFront_ = f.oneBackground || front * 100 >= n * 15;
    for (int y = 0; y < height_; ++y)
        for (int x = 0; x < width_; ++x) {
            const int i = y * VideoFrame::kMaxWidth + x;
            uint32_t p;
            if (f.oneBackground) p = f.planeA[i] ? f.planeA[i] : f.planeB[i];
            else p = trackFront_ ? f.planeA[i] : f.planeB[i];
            track_[static_cast<size_t>(y) * width_ + x] = p;
        }
}

void LevelMap::findFeatures() {
    // Pixels unlike the one to their right or below: a plain sky or wall agrees at every
    // shift, edges only at the right one.
    features_.clear();
    std::vector<Feature>& all = candidates_;
    all.clear();
    for (int y = 0; y + 1 < height_; ++y) {
        if (!hud_.empty() && hud_[y]) continue;
        for (int x = 0; x + 1 < width_; ++x) {
            const uint32_t p = track_[static_cast<size_t>(y) * width_ + x];
            if (!p) continue;
            if (p != track_[static_cast<size_t>(y) * width_ + x + 1] || p != track_[static_cast<size_t>(y + 1) * width_ + x])
                all.push_back({static_cast<int16_t>(x), static_cast<int16_t>(y), p});
        }
    }
    if (all.size() <= kMaxFeatures) {
        features_ = all;
        return;
    }
    // Spread evenly over the screen.
    const double step = static_cast<double>(all.size()) / kMaxFeatures;
    for (size_t i = 0; i < kMaxFeatures; ++i) features_.push_back(all[static_cast<size_t>(i * step)]);
}

LevelMap::Match LevelMap::match() const {
    // This frame's pixel (x, y) is the last frame's (x + dx, y + dy) when the camera moved
    // by (dx, dy). Looked for near the last move first, then everywhere within reach; of
    // shifts that agree as well, the nearest to the last move (a level of repeated tiles
    // agrees at many).
    Match best;
    size_t bestBad = 0, bestTotal = 1;
    int bestDistance = 1 << 30;
    auto score = [&](int dx, int dy) {
        size_t bad = 0, total = 0;
        // Past this many it cannot win (a little over the best's share, for the slack).
        const size_t limitBad =
            best.found ? bestBad * features_.size() / bestTotal + features_.size() / 100 + 1 : features_.size();
        for (const Feature& p : features_) {
            const int x = p.x + dx, y = p.y + dy;
            if (x < 0 || y < 0 || x >= width_ || y >= height_) continue;
            if (!hud_.empty() && hud_[y]) continue;
            ++total;
            if (prevTrack_[static_cast<size_t>(y) * width_ + x] != p.color && ++bad > limitBad) return;
        }
        if (total * 2 < features_.size()) return;  // too little of the screen in common
        const int distance = std::abs(dx - lastDx_) + std::abs(dy - lastDy_);
        // bad / total against bestBad / bestTotal, without dividing.
        const uint64_t mine = static_cast<uint64_t>(bad) * bestTotal, theirs = static_cast<uint64_t>(bestBad) * total;
        // Within half a percent counts as as good: the nearer wins.
        const uint64_t slack = static_cast<uint64_t>(total) * bestTotal / 200;
        if (!best.found || mine + slack < theirs || (mine <= theirs + slack && distance < bestDistance)) {
            best = {true, dx, dy};
            bestBad = bad;
            bestTotal = total;
            bestDistance = distance;
        }
    };
    for (int dy = -4; dy <= 4; ++dy)
        for (int dx = -4; dx <= 4; ++dx) score(lastDx_ + dx, lastDy_ + dy);
    if (!best.found || bestBad > bestTotal * kGoodMismatch)
        for (int dy = -kReach; dy <= kReach; ++dy)
            for (int dx = -kReach; dx <= kReach; ++dx)
                if (std::abs(dx - lastDx_) > 4 || std::abs(dy - lastDy_) > 4) score(dx, dy);
    if (best.found && bestBad > bestTotal * kMaxMismatch) best.found = false;
    return best;
}

void LevelMap::learnFixedRows(int dx, int dy) {
    if (dx == 0 && dy == 0) return;
    bool changed = false;
    for (int y = 0; y < height_; ++y) {
        if (hud_[y]) continue;
        // Only rows with something to tell: edges, and pixels that would differ if shifted.
        const uint32_t* row = &track_[static_cast<size_t>(y) * width_];
        const uint32_t* prev = &prevTrack_[static_cast<size_t>(y) * width_];
        int edges = 0, same = 0, filled = 0;
        for (int x = 0; x + 1 < width_; ++x) {
            if (!row[x]) continue;
            ++filled;
            if (row[x] != row[x + 1]) ++edges;
            if (row[x] == prev[x]) ++same;
        }
        if (edges < 4) continue;
        ++moving_[y];
        if (same * 100 >= filled * 97) ++still_[y];
        if (moving_[y] >= kFixedFrames && still_[y] >= moving_[y] * kFixedShare) {
            hud_[y] = true;
            changed = true;
        }
    }
    if (!changed) return;
    // A bar's plain rows (no edges, never counted) and its border: the gaps between rows
    // found, and a row more on each side.
    std::vector<bool> grown = hud_;
    int last = -1;
    for (int y = 0; y < height_; ++y) {
        if (!hud_[y]) continue;
        if (last >= 0 && y - last <= 8)
            for (int g = last + 1; g < y; ++g) grown[g] = true;
        last = y;
    }
    for (int y = 0; y < height_; ++y)
        if (hud_[y]) {
            if (y > 0) grown[y - 1] = true;
            if (y + 1 < height_) grown[y + 1] = true;
        }
    // A bar at the top or the bottom reaches the screen's edge.
    for (int y = 0; y < height_ && y < 16; ++y)
        if (grown[y])
            for (int g = 0; g < y; ++g) grown[g] = true;
    for (int y = height_ - 1; y >= 0 && y >= height_ - 16; --y)
        if (grown[y])
            for (int g = y + 1; g < height_; ++g) grown[g] = true;
    hud_ = grown;
    for (Scene& s : scenes_)
        if (!s.fromGame) eraseFixedRows(s);
}

void LevelMap::eraseFixedRows(Scene& s) {
    for (size_t i = 0; i < s.front.size(); ++i) {
        if (s.row[i] < hud_.size() && hud_[s.row[i]]) s.front[i] = s.back[i] = 0, s.row[i] = Scene::kUnseen;
    }
    s.version = ++changes_;
}

void LevelMap::startScene(const VideoFrame& f) {
    scenes_.emplace_back();
    active_ = static_cast<int>(scenes_.size()) - 1;
    Scene& s = scenes_.back();
    s.twoPlanes = !f.oneBackground;
    s.trackedFront = trackFront_;
    s.screenWidth = width_;
    s.screenHeight = height_;
    camX_ = camY_ = 0;
    lastDx_ = lastDy_ = 0;
}

void LevelMap::closeScene() {
    if (active_ < 0) return;
    Scene& s = scenes_[static_cast<size_t>(active_)];
    // A fade's frames, and a screen with a few words on it (WORLD 1-1, a lives count).
    const bool small = s.paintedWidth() < s.screenWidth / 2 && s.paintedHeight() < s.screenHeight / 2;
    if (s.frames < kMinFrames || small) scenes_.erase(scenes_.begin() + active_);
    active_ = -1;
}

bool LevelMap::fit(Scene& s, int left, int top, int right, int bottom) {
    // In canvas coordinates; grows the canvas (and moves its origin) until they are inside.
    if (left >= 0 && top >= 0 && right <= s.width && bottom <= s.height) return true;
    const int addLeft = left < 0 ? -left + kGrowth : 0, addTop = top < 0 ? -top + kGrowth : 0;
    const int w = std::max(s.width + addLeft, right + addLeft + (right > s.width ? kGrowth : 0));
    const int h = std::max(s.height + addTop, bottom + addTop + (bottom > s.height ? kGrowth : 0));
    if (static_cast<int64_t>(w) * h > kMaxArea) return false;
    std::vector<uint32_t> front(static_cast<size_t>(w) * h, 0), back(front.size(), 0);
    std::vector<uint16_t> row(front.size(), Scene::kUnseen);
    for (int y = 0; y < s.height; ++y) {
        const size_t from = static_cast<size_t>(y) * s.width, to = static_cast<size_t>(y + addTop) * w + addLeft;
        std::copy_n(s.front.begin() + from, s.width, front.begin() + to);
        std::copy_n(s.back.begin() + from, s.width, back.begin() + to);
        std::copy_n(s.row.begin() + from, s.width, row.begin() + to);
    }
    s.front.swap(front);
    s.back.swap(back);
    s.row.swap(row);
    s.width = w;
    s.height = h;
    if (s.maxX >= s.minX) {
        s.minX += addLeft, s.maxX += addLeft;
        s.minY += addTop, s.maxY += addTop;
    }
    if (&s == &scenes_[static_cast<size_t>(active_)]) {
        camX_ += addLeft;
        camY_ += addTop;
    }
    return true;
}

void LevelMap::stamp(const VideoFrame& f) {
    Scene& s = scenes_[static_cast<size_t>(active_)];
    if (!fit(s, camX_, camY_, camX_ + width_, camY_ + height_)) {
        // Too large: what follows is another scene.
        closeScene();
        startScene(f);
        Scene& again = scenes_[static_cast<size_t>(active_)];
        if (!fit(again, 0, 0, width_, height_)) return;
        stamp(f);
        return;
    }
    const int left = camX_, top = camY_;
    // What the frame shows replaces what was there, empty included (a logo over the level
    // goes when the level is played), except at the screen's blank edges: the column the
    // NES and the Master System hide on the left, a border, which show nothing of it.
    auto blank = [&](int x0, int y0, int dx, int dy, int n) {
        for (int k = 0; k < n; ++k) {
            const int x = x0 + dx * k, y = y0 + dy * k;
            if (!hud_.empty() && hud_[y]) continue;
            const int i = y * VideoFrame::kMaxWidth + x;
            if (f.planeA[i] || f.planeB[i]) return false;
        }
        return true;
    };
    int x0 = 0, x1 = width_, y0 = 0, y1 = height_;
    while (x0 < x1 && blank(x0, 0, 0, 1, height_)) ++x0;
    while (x1 > x0 && blank(x1 - 1, 0, 0, 1, height_)) --x1;
    while (y0 < y1 && blank(0, y0, 1, 0, width_)) ++y0;
    while (y1 > y0 && blank(0, y1 - 1, 1, 0, width_)) --y1;
    for (int y = y0; y < y1; ++y) {
        if (!hud_.empty() && hud_[y]) continue;
        for (int x = x0; x < x1; ++x) {
            const int i = y * VideoFrame::kMaxWidth + x;
            const uint32_t play = track_[static_cast<size_t>(y) * width_ + x];
            const uint32_t other = f.oneBackground ? 0 : trackFront_ ? f.planeB[i] : f.planeA[i];
            const size_t o = static_cast<size_t>(top + y) * s.width + left + x;
            s.front[o] = play ? play | 0xFF000000u : 0;
            s.back[o] = other ? other | 0xFF000000u : 0;
            s.row[o] = static_cast<uint16_t>(y);
        }
    }
    if (x0 < x1 && y0 < y1) {
        if (s.maxX < s.minX) s.minX = s.maxX = left + x0, s.minY = s.maxY = top + y0;
        s.minX = std::min(s.minX, left + x0), s.maxX = std::max(s.maxX, left + x1 - 1);
        s.minY = std::min(s.minY, top + y0), s.maxY = std::max(s.maxY, top + y1 - 1);
    }
    s.backdrop = f.backdrop[static_cast<size_t>(height_ / 2)] | 0xFF000000u;
    ++s.frames;
    s.version = ++changes_;
}

void LevelMap::addFrame(const VideoFrame& f) {
    if (f.width <= 0 || f.height <= 0) return;
    if (f.width != width_ || f.height != height_) {
        // Another resolution: another screen, and the bars found no longer fit.
        closeScene();
        width_ = f.width;
        height_ = f.height;
        havePrev_ = false;
        moving_.assign(height_, 0);
        still_.assign(height_, 0);
        hud_.assign(height_, false);
    }
    takePlanes(f);
    findFeatures();
    if (features_.size() < kMinFeatures) return;  // a blank screen: kept out, the last frame stays
    if (active_ >= 0 && havePrev_) {
        const Match m = match();
        if (!m.found && ++misses_ < kMisses) return;  // one odd frame (a flash, a split): skipped
        misses_ = 0;
        if (m.found) {
            learnFixedRows(m.dx, m.dy);
            camX_ += m.dx;
            camY_ += m.dy;
            lastDx_ = m.dx;
            lastDy_ = m.dy;
        } else {
            closeScene();
        }
    } else if (active_ >= 0) {
        closeScene();
    }
    if (active_ < 0) startScene(f);
    // A scene a few frames old may be one seen before (the level again after losing a
    // life, a room come back to): it goes on where that one is.
    else if (scenes_[static_cast<size_t>(active_)].frames == kRelocateAfter) relocate();
    stamp(f);
    prevTrack_.swap(track_);
    havePrev_ = true;
}

void LevelMap::relocate() {
    if (features_.size() < kMinFeatures * 4) return;
    // A few features spread over the screen rule most places out at once.
    std::vector<Feature> quick;
    for (size_t i = 0; i < 32; ++i) quick.push_back(features_[i * features_.size() / 32]);
    auto disagree = [&](const Scene& s, const std::vector<Feature>& list, int x0, int y0, size_t* known) {
        size_t bad = 0;
        *known = 0;
        for (const Feature& p : list) {
            const int x = x0 + p.x, y = y0 + p.y;
            if (x < 0 || y < 0 || x >= s.width || y >= s.height) continue;
            const uint32_t q = s.front[static_cast<size_t>(y) * s.width + x];
            if (!q) continue;
            ++*known;
            if (q != (p.color | 0xFF000000u)) ++bad;
        }
        return bad;
    };
    for (int i = 0; i < static_cast<int>(scenes_.size()); ++i) {
        if (i == active_) continue;
        const Scene& s = scenes_[static_cast<size_t>(i)];
        if (s.fromGame || s.trackedFront != trackFront_ || s.screenWidth != width_ || s.screenHeight != height_) continue;
        for (int y = s.minY - height_ / 2; y <= s.maxY - height_ / 2; ++y)
            for (int x = s.minX - width_ / 2; x <= s.maxX - width_ / 2; ++x) {
                size_t known = 0;
                const size_t qb = disagree(s, quick, x, y, &known);
                if (qb > 2 || known < 16) continue;
                const size_t bad = disagree(s, features_, x, y, &known);
                if (known * 2 < features_.size() || bad * 8 > known) continue;  // animated tiles differ
                // Found: this scene goes on there, and the few frames of the new one go.
                const int fresh = active_;
                scenes_.erase(scenes_.begin() + fresh);
                active_ = i < fresh ? i : i - 1;
                camX_ = x;
                camY_ = y;
                return;
            }
    }
}

bool LevelMap::picture(const Scene& s, const Look& look, std::vector<uint32_t>& out, int* width, int* height) {
    const int w = s.paintedWidth(), h = s.paintedHeight();
    if (w == 0 || h == 0) return false;
    const int scale = std::max(1, std::min(4, look.scale));
    *width = w * scale;
    *height = h * scale;
    out.assign(static_cast<size_t>(*width) * *height, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(s.minY + y) * s.width + s.minX + x;
            uint32_t p = s.front[i];
            if (!p && look.backPlane) p = s.back[i];
            if (!p && !look.transparent && s.seen(i)) p = s.backdrop;
            for (int sy = 0; sy < scale; ++sy)
                std::fill_n(out.begin() + static_cast<size_t>(y * scale + sy) * *width + static_cast<size_t>(x) * scale, scale, p);
        }
    return true;
}

bool LevelMap::encodePng(const Scene& s, const Look& look, std::vector<uint8_t>& png) {
    std::vector<uint32_t> argb;
    int w = 0, h = 0;
    if (!picture(s, look, argb, &w, &h)) return false;
    std::vector<uint8_t> rgba(argb.size() * 4);
    for (size_t i = 0; i < argb.size(); ++i) {
        const uint32_t p = argb[i];
        rgba[i * 4] = static_cast<uint8_t>(p >> 16);
        rgba[i * 4 + 1] = static_cast<uint8_t>(p >> 8);
        rgba[i * 4 + 2] = static_cast<uint8_t>(p);
        rgba[i * 4 + 3] = static_cast<uint8_t>(p >> 24);
    }
    size_t size = 0;
    void* data = tdefl_write_image_to_png_file_in_memory(rgba.data(), w, h, 4, &size);
    if (!data) return false;
    png.assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    mz_free(data);
    return true;
}

}  // namespace plum
