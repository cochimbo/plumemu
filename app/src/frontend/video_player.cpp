#include "frontend/video_player.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include <SDL.h>

#include "frontend/library.h"
#include "render/gl.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <string>
#include <wrl/client.h>
#endif

namespace plumemu {

#ifdef _WIN32

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kAudioRate = 44100;
constexpr int kAudioChannels = 2;
constexpr int kBytesPerSecond = kAudioRate * kAudioChannels * 2;
constexpr size_t kMaxFrames = 6;           // decoded frames kept waiting
constexpr int kMaxQueuedAudioMs = 600;     // sound queued ahead of what is heard

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(static_cast<size_t>(std::max(n - 1, 0)));
    return w;
}

// An MP4 starts with a "ftyp" box; anything else (an error page, a cut download) is not one.
std::string checkMp4(const std::string& path) {
    FILE* f = _wfopen(widen(path).c_str(), L"rb");
    if (!f) return "the video file cannot be read";
    unsigned char h[12] = {};
    const size_t n = std::fread(h, 1, sizeof h, f);
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fclose(f);
    if (size < 4096 || n < 12) return "the video file is empty or incomplete; download it again";
    if (std::memcmp(h + 4, "ftyp", 4) != 0) return "the file is not a valid video (it is not an MP4); download it again";
    return {};
}

}  // namespace

struct VideoPlayer::Impl {
    struct Frame {
        std::vector<uint32_t> pixels;  // R, G, B, A in memory
        double time = 0;               // seconds
    };

    ComPtr<IMFSourceReader> reader;
    bool comStarted = false, mfStarted = false;
    int width = 0, height = 0;
    LONG stride = 0;  // bytes; negative: the picture is upside down in memory
    bool hasAudio = false;
    DWORD videoIndex = 0xFFFFFFFF, audioIndex = 0xFFFFFFFF;  // real stream numbers: ReadSample reports these, not the FIRST_* aliases
    double durationSeconds = 0;

    SDL_AudioDeviceID audio = 0;
    std::atomic<uint64_t> audioQueued{0};  // bytes ever queued
    std::atomic<int> volumePercent{100};

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Frame> frames;
    std::thread worker;
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};  // the decoder reached the end
    std::atomic<bool> pausedFlag{false};
    std::atomic<bool> restartAsked{false};

    // Main thread.
    unsigned tex = 0;
    bool shownAny = false;
    bool ended = false;
    double shown = 0;                    // the time of the frame on screen
    double clockBase = 0;                // wall clock fallback, seconds
    std::chrono::steady_clock::time_point clockStart{};
    double clockAtPause = 0;
    bool open = false;

    double clock() const {
        if (audio) {
            const uint64_t queued = audioQueued.load();
            const uint64_t waiting = SDL_GetQueuedAudioSize(audio);
            const uint64_t played = queued > waiting ? queued - waiting : 0;
            return clockBase + static_cast<double>(played) / kBytesPerSecond;
        }
        if (pausedFlag) return clockAtPause;
        return clockBase + std::chrono::duration<double>(std::chrono::steady_clock::now() - clockStart).count();
    }

    bool start(const std::string& path, std::string* error) {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        comStarted = SUCCEEDED(co);
        if (FAILED(MFStartup(MF_VERSION))) {
            if (error) *error = "Media Foundation is not available";
            return false;
        }
        mfStarted = true;
        ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 2);
        // The two processing flags exclude each other: setting both is E_INVALIDARG (0x80070057).
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        std::string problem = checkMp4(path);
        if (!problem.empty()) {
            if (error) *error = problem;
            return false;
        }
        // From a byte stream: no URL parsing of the path (slashes, accents, "~").
        std::wstring wide = widen(path);
        std::replace(wide.begin(), wide.end(), L'/', L'\\');
        ComPtr<IMFByteStream> stream;
        HRESULT hr = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, wide.c_str(), &stream);
        if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromByteStream(stream.Get(), attrs.Get(), &reader);
        if (FAILED(hr)) {
            if (error) *error = "the video cannot be opened or is damaged; download it again (0x" + hex(hr) + ")";
            return false;
        }
        // The picture as 32-bit RGB, the sound as 16-bit stereo PCM.
        ComPtr<IMFMediaType> vt;
        MFCreateMediaType(&vt);
        vt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        vt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, vt.Get());
        if (FAILED(hr)) {
            if (error) *error = "the video's format cannot be decoded (0x" + hex(hr) + ")";
            return false;
        }
        ComPtr<IMFMediaType> cur;
        reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &cur);
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &w, &h);
        if (!w || !h) {
            if (error) *error = "the video has no picture";
            return false;
        }
        width = static_cast<int>(w);
        height = static_cast<int>(h);
        UINT32 st = 0;
        if (SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &st))) stride = static_cast<LONG>(static_cast<INT32>(st));
        else stride = -static_cast<LONG>(w) * 4;  // RGB32 is bottom-up unless it says otherwise
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE);

        ComPtr<IMFMediaType> at;
        MFCreateMediaType(&at);
        at->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        at->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        at->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kAudioChannels);
        at->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        at->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        at->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kAudioChannels * 2);
        at->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kBytesPerSecond);
        hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, at.Get());
        if (SUCCEEDED(hr)) {
            reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
            SDL_AudioSpec want{}, got{};
            want.freq = kAudioRate;
            want.format = AUDIO_S16SYS;
            want.channels = kAudioChannels;
            want.samples = 2048;
            if (!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO);
            audio = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
            if (audio && (got.freq != kAudioRate || got.channels != kAudioChannels || got.format != AUDIO_S16SYS)) {
                SDL_CloseAudioDevice(audio);
                audio = 0;
            }
            hasAudio = audio != 0;
            if (!hasAudio) reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), FALSE);
        } else {
            reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), FALSE);
        }
        // ReadSample says which stream a sample is from by its real number, not by the FIRST_* aliases.
        for (DWORD i = 0; i < 16; ++i) {
            ComPtr<IMFMediaType> t;
            if (FAILED(reader->GetCurrentMediaType(i, &t))) break;
            GUID major{};
            if (FAILED(t->GetGUID(MF_MT_MAJOR_TYPE, &major))) continue;
            if (major == MFMediaType_Video && videoIndex == 0xFFFFFFFF) videoIndex = i;
            if (major == MFMediaType_Audio && audioIndex == 0xFFFFFFFF) audioIndex = i;
        }
        PROPVARIANT var;
        PropVariantInit(&var);
        if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var)) &&
            var.vt == VT_UI8)
            durationSeconds = static_cast<double>(var.uhVal.QuadPart) / 1e7;
        PropVariantClear(&var);

        clockStart = std::chrono::steady_clock::now();
        open = true;
        worker = std::thread([this] { run(); });
        if (audio) SDL_PauseAudioDevice(audio, 0);
        return true;
    }

    static std::string hex(HRESULT hr) {
        char b[16];
        std::snprintf(b, sizeof b, "%08lX", static_cast<unsigned long>(hr));
        return b;
    }

    void pushFrame(IMFSample* sample, LONGLONG time) {
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return;
        BYTE* data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return;
        Frame f;
        f.time = static_cast<double>(time) / 1e7;
        f.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
        const LONG absStride = stride < 0 ? -stride : stride;
        if (static_cast<size_t>(absStride) * static_cast<size_t>(height) <= length) {
            for (int y = 0; y < height; ++y) {
                // Bottom-up: the first row in memory is the last on screen.
                const BYTE* row = data + static_cast<ptrdiff_t>(stride < 0 ? height - 1 - y : y) * absStride;
                uint32_t* out = f.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
                for (int x = 0; x < width; ++x) {
                    const BYTE* p = row + x * 4;  // B, G, R, X
                    out[x] = 0xFF000000u | (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
                }
            }
        }
        buffer->Unlock();
        std::unique_lock<std::mutex> lock(mutex);
        wake.wait(lock, [&] { return stop || restartAsked || frames.size() < kMaxFrames; });
        if (stop || restartAsked) return;
        frames.push_back(std::move(f));
    }

    void pushAudio(IMFSample* sample) {
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return;
        BYTE* data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return;
        const int volume = volumePercent.load();
        std::vector<int16_t> pcm(length / 2);
        std::copy_n(reinterpret_cast<const int16_t*>(data), pcm.size(), pcm.data());
        buffer->Unlock();
        if (volume < 100)
            for (int16_t& s : pcm) s = static_cast<int16_t>(s * volume / 100);
        // Not too far ahead of what is heard, or the picture would wait for it.
        while (!stop && !restartAsked) {
            const uint64_t ahead = SDL_GetQueuedAudioSize(audio);
            if (ahead < static_cast<uint64_t>(kBytesPerSecond) * kMaxQueuedAudioMs / 1000) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (stop || restartAsked) return;
        SDL_QueueAudio(audio, pcm.data(), static_cast<Uint32>(pcm.size() * 2));
        audioQueued += pcm.size() * 2;
    }

    void run() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        while (!stop) {
            if (restartAsked) {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    frames.clear();
                }
                PROPVARIANT pos;
                PropVariantInit(&pos);
                pos.vt = VT_I8;
                pos.hVal.QuadPart = 0;
                reader->SetCurrentPosition(GUID_NULL, pos);
                PropVariantClear(&pos);
                if (audio) {
                    SDL_ClearQueuedAudio(audio);
                    audioQueued = 0;
                }
                finished = false;
                restartAsked = false;
                continue;
            }
            if (finished) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            if (pausedFlag) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            DWORD stream = 0, flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            const HRESULT hr = reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_ANY_STREAM), 0, &stream, &flags, &time, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) || (flags & MF_SOURCE_READERF_ERROR)) {
                finished = true;
                continue;
            }
            if (!sample) continue;
            if (hasAudio && stream == audioIndex) pushAudio(sample.Get());
            else if (stream == videoIndex) pushFrame(sample.Get(), time);
        }
        CoUninitialize();
    }

    void shutdown() {
        stop = true;
        wake.notify_all();
        if (worker.joinable()) worker.join();
        if (audio) {
            SDL_CloseAudioDevice(audio);
            audio = 0;
        }
        reader.Reset();
        if (mfStarted) MFShutdown();
        if (comStarted) CoUninitialize();
        mfStarted = comStarted = false;
        if (tex) {
            gl::DeleteTextures(1, &tex);
            tex = 0;
        }
        open = false;
    }
};

bool VideoPlayer::supported() { return true; }

VideoPlayer::VideoPlayer() : impl_(new Impl) {}
VideoPlayer::~VideoPlayer() { close(); }

bool VideoPlayer::open(const std::string& path, std::string* error) {
    close();
    impl_.reset(new Impl);
    if (!impl_->start(path, error)) {
        impl_->shutdown();
        return false;
    }
    return true;
}

void VideoPlayer::close() {
    if (impl_ && (impl_->open || impl_->mfStarted)) impl_->shutdown();
    impl_.reset(new Impl);
}

bool VideoPlayer::isOpen() const { return impl_->open; }

void VideoPlayer::update() {
    Impl& d = *impl_;
    if (!d.open) return;
    double now = d.clock();
    // Once everything is decoded and heard, what is left is shown.
    if (d.finished && d.audio && SDL_GetQueuedAudioSize(d.audio) == 0) now = 1e18;
    bool took = false;
    Impl::Frame latest;
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        // The newest frame whose time has come; the ones before it are skipped.
        while (!d.frames.empty() && (!d.shownAny || d.frames.front().time <= now)) {
            latest = std::move(d.frames.front());
            d.frames.pop_front();
            took = true;
            if (!d.shownAny) break;
        }
        if (d.frames.empty() && d.finished && !d.restartAsked) {
            if (!d.ended) {
                d.ended = true;
                if (d.audio) SDL_PauseAudioDevice(d.audio, 1);
            }
        }
    }
    if (took) {
        d.tex = Library::uploadTexture(d.tex, latest.pixels, d.width, d.height);
        d.shownAny = true;
        d.shown = latest.time;
        d.wake.notify_all();
    }
}

unsigned VideoPlayer::texture() const { return impl_->tex; }
int VideoPlayer::width() const { return impl_->width; }
int VideoPlayer::height() const { return impl_->height; }
bool VideoPlayer::paused() const { return impl_->pausedFlag; }

void VideoPlayer::setPaused(bool paused) {
    Impl& d = *impl_;
    if (!d.open || d.pausedFlag == paused) return;
    if (!d.audio) {
        if (paused) {
            d.clockAtPause = d.clock();
        } else {
            d.clockBase = d.clockAtPause;
            d.clockStart = std::chrono::steady_clock::now();
        }
    }
    d.pausedFlag = paused;
    if (d.audio && !d.ended) SDL_PauseAudioDevice(d.audio, paused ? 1 : 0);
}

bool VideoPlayer::ended() const { return impl_->ended; }

void VideoPlayer::restart() {
    Impl& d = *impl_;
    if (!d.open) return;
    d.restartAsked = true;
    d.wake.notify_all();
    d.ended = false;
    d.shownAny = false;
    d.clockBase = 0;
    d.clockStart = std::chrono::steady_clock::now();
    d.clockAtPause = 0;
    d.pausedFlag = false;
    if (d.audio) SDL_PauseAudioDevice(d.audio, 0);
}

void VideoPlayer::setVolume(int percent) { impl_->volumePercent = std::clamp(percent, 0, 100); }
int VideoPlayer::volume() const { return impl_->volumePercent; }
double VideoPlayer::position() const { return impl_->open ? std::min(impl_->shown, impl_->durationSeconds > 0 ? impl_->durationSeconds : impl_->shown) : 0; }
double VideoPlayer::duration() const { return impl_->durationSeconds; }

#else  // not Windows: nothing decodes here, the caller opens the file with the system

struct VideoPlayer::Impl {};

VideoPlayer::VideoPlayer() : impl_(new Impl) {}
VideoPlayer::~VideoPlayer() = default;
bool VideoPlayer::supported() { return false; }
bool VideoPlayer::open(const std::string&, std::string* error) {
    if (error) *error = "this system's video player is not built in";
    return false;
}
void VideoPlayer::close() {}
bool VideoPlayer::isOpen() const { return false; }
void VideoPlayer::update() {}
unsigned VideoPlayer::texture() const { return 0; }
int VideoPlayer::width() const { return 0; }
int VideoPlayer::height() const { return 0; }
bool VideoPlayer::paused() const { return false; }
void VideoPlayer::setPaused(bool) {}
bool VideoPlayer::ended() const { return false; }
void VideoPlayer::restart() {}
void VideoPlayer::setVolume(int) {}
int VideoPlayer::volume() const { return 0; }
double VideoPlayer::position() const { return 0; }
double VideoPlayer::duration() const { return 0; }

#endif

}  // namespace plumemu
