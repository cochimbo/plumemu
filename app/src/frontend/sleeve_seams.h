#pragma once
// Whole sleeves (the back, the spine and the front side by side) as scanned put the seams a
// few pixels from game to game: a front's banner or frame runs over into the spine, a back's
// edge is already the spine's colour. The 3D boxes cut every sleeve at the same fractions,
// so here a sleeve is found its real seams (the two columns where the picture changes most
// abruptly, a spine's width apart and symmetric about the middle, as the two faces are as
// wide as each other) and redrawn with each part stretched to the width the boxes expect.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace plumemu {

// `pixels` are 0xAABBGGRR, `width` x `height`; `frontStart` is where the boxes expect the
// front to start (0 to 1, BoxShelf::coverFront); the spine is `spineLow` to `spineHigh` times
// the height wide. Returns false, leaving the image as it was, if the seams are not clear.
inline bool normaliseSleeve(std::vector<uint32_t>& pixels, int width, int height, float frontStart, float spineLow,
                            float spineHigh) {
    if (width < 64 || height < 32 || frontStart <= 0.3f || frontStart >= 0.9f) return false;
    const int w = width, h = height;
    // How much the picture changes between each column and the next, over the rows.
    std::vector<float> change(static_cast<size_t>(w), 0.0f);
    for (int y = 0; y < h; y += 2) {
        const uint32_t* row = &pixels[static_cast<size_t>(y) * static_cast<size_t>(w)];
        for (int x = 0; x + 1 < w; ++x) {
            const uint32_t a = row[x], b = row[x + 1];
            int d = 0;
            for (int k = 0; k < 24; k += 8) d += std::abs(static_cast<int>((a >> k) & 255) - static_cast<int>((b >> k) & 255));
            change[static_cast<size_t>(x)] += static_cast<float>(d);
        }
    }
    std::vector<float> g(static_cast<size_t>(w), 0.0f);
    double mean = 0;
    int counted = 0;
    for (int x = 1; x + 1 < w; ++x) {
        g[static_cast<size_t>(x)] = (change[static_cast<size_t>(x - 1)] + change[static_cast<size_t>(x)] + change[static_cast<size_t>(x + 1)]) / 3.0f;
        if (x > w / 10 && x < w * 9 / 10) mean += g[static_cast<size_t>(x)], ++counted;
    }
    mean = counted ? mean / counted : 0;
    if (mean <= 0) return false;
    auto at = [&](int x) {
        float m = 0;
        for (int k = -2; k <= 2; ++k) m = std::max(m, g[static_cast<size_t>(std::clamp(x + k, 1, w - 2))]);
        return m;
    };
    // The best pair of seams: a spine's width apart, about the middle.
    const int slack = std::max(1, static_cast<int>(0.015f * static_cast<float>(w)));
    float best = -1, bestMin = 0;
    int back = 0, front = 0;
    for (int s = static_cast<int>(spineLow * static_cast<float>(h)); s <= static_cast<int>(spineHigh * static_cast<float>(h)); ++s)
        for (int d = -slack; d <= slack; ++d) {
            const int b = w / 2 - s / 2 + d, f = b + s;
            if (b < 4 || f > w - 4) continue;
            const float gb = at(b), gf = at(f), score = gb + gf;
            if (score > best) best = score, bestMin = std::min(gb, gf), back = b, front = f;
        }
    // Both seams must stand out from the picture; else the sleeve stays as it was.
    if (best < 0 || bestMin < 1.5f * static_cast<float>(mean) || best < 3.0f * static_cast<float>(mean)) return false;
    // The boxes' layout: the faces are as wide as the front, the spine what is left.
    const int face = std::clamp(static_cast<int>(std::lround((1.0f - frontStart) * static_cast<float>(w))), 8, w / 2 - 4);
    const int dstBack = face, dstFront = w - face;
    std::vector<uint32_t> out(pixels.size());
    for (int x = 0; x < w; ++x) {
        float src;
        if (x < dstBack) src = static_cast<float>(x) * static_cast<float>(back) / static_cast<float>(dstBack);
        else if (x < dstFront)
            src = static_cast<float>(back) + static_cast<float>(x - dstBack) * static_cast<float>(front - back) / static_cast<float>(dstFront - dstBack);
        else
            src = static_cast<float>(front) + static_cast<float>(x - dstFront) * static_cast<float>(w - front) / static_cast<float>(w - dstFront);
        src = std::clamp(src - 0.5f + 0.5f * 0, 0.0f, static_cast<float>(w - 1));
        const int x0 = static_cast<int>(src), x1 = std::min(w - 1, x0 + 1);
        const float t = src - static_cast<float>(x0);
        for (int y = 0; y < h; ++y) {
            const uint32_t a = pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x0)];
            const uint32_t b = pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x1)];
            uint32_t p = 0;
            for (int k = 0; k < 32; k += 8) {
                const float v = static_cast<float>((a >> k) & 255) * (1 - t) + static_cast<float>((b >> k) & 255) * t;
                p |= static_cast<uint32_t>(std::lround(v)) << k;
            }
            out[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = p;
        }
    }
    pixels = std::move(out);
    return true;
}

}  // namespace plumemu
