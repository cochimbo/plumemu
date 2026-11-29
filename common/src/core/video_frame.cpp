#include "video_frame.h"

namespace plum {

VideoFrame::VideoFrame() {
    rgba.fill(0);
    info.fill(Pixel{});
    planeB.fill(0);
    planeA.fill(0);
    sprites.fill(0);
    planeBInfo.fill(Pixel{});
    planeAInfo.fill(Pixel{});
    spriteInfo.fill(Pixel{});
    backdrop.fill(0);
    mars.fill(0);
    lines.fill(Line{});
}

}  // namespace plum
