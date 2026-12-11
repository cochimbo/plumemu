#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace plumemu {

// Plays a downloaded video (ScreenScraper's are .mp4) inside plumemu, for the media
// window's play button. On Windows it decodes with Media Foundation (video and sound, no
// codecs to bring along); elsewhere supported() is false and the caller opens the file
// with the system's program instead.
//
// A decoding thread keeps a few frames ahead and queues the sound on an SDL audio device
// of its own; update() (main thread, once a frame) uploads the frame that is due, taking
// the sound's position as the clock.
class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&) = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    static bool supported();

    // Starts the video at `path` (UTF-8); false with *error if it cannot be played.
    bool open(const std::string& path, std::string* error);
    void close();
    bool isOpen() const;

    // Main thread, once a frame: uploads the frame that is due.
    void update();
    unsigned texture() const;
    int width() const;
    int height() const;

    bool paused() const;
    void setPaused(bool paused);
    bool ended() const;
    void restart();
    void setVolume(int percent);  // 0-100
    int volume() const;
    double position() const;  // seconds
    double duration() const;  // seconds, 0 if unknown

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace plumemu
