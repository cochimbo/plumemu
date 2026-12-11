// Sacar canciones for the consoles whose games play their music from an interrupt (the
// screen's or a timer's) with a sound program of their own: the PC Engine, the WonderSwan,
// the Lynx, the Atari 7800. No two games ask for a song the same way, so the game runs
// for a while, its Start pressed now and then, while the hunt watches what its main
// program does: the routines it calls with a number in a register, and the bytes of RAM
// it writes that the interrupts then read. Each of those is tried from a moment before the
// game first used it, with a few numbers and only the interrupts running; the one that
// makes the most different sounds is how the game asks. A routine that queues the request
// (writes a byte the sound program takes and clears) is also tried with its other
// registers as the game set them, since it may take what to do in one register ("play")
// and the song in another. Then every number is asked for in
// turn: what sounds is recorded until the sound program's memory repeats (its loop) or the
// sound ends; the short sounds and what repeats an earlier song are left out.
//
// Each console gives the hunt its machine (SongHuntMachine): how to run it, save and load
// it, call a routine, and record its sound chip to a VGM. The machine tells the hunt what
// the processor does through SongHuntEvents.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace plum {

// What the machine tells the hunt, as it happens.
class SongHuntEvents {
public:
    virtual ~SongHuntEvents() = default;
    // A call (JSR, CALL...) to `address` (where the routine is in the console's memory,
    // whatever is mapped), with `context` what the machine needs to call it again (its
    // banks), and its byte registers (up to 8: A X Y, or AL BL CL DL AH BH CH DH).
    virtual void called(uint32_t address, uint64_t context, const uint8_t* regs, int count) = 0;
    // An interrupt taken (by its vector or level), and a return from one.
    virtual void interrupted(uint32_t vector) = 0;
    virtual void returned() = 0;
    // A read or write of the console's RAM, by its offset in ram().
    virtual void ram(uint32_t offset, uint8_t value, bool write) = 0;
    // A write to the sound chip; `steady` unless it is one of a stream of samples (PCM
    // played by a timer), which says nothing of the song's place.
    virtual void sound(bool steady) = 0;
};

class SongHuntMachine {
public:
    virtual ~SongHuntMachine() = default;
    virtual void setEvents(SongHuntEvents* events) = 0;
    virtual double fps() const = 0;
    // The RAM the sound program keeps its state in, and the bytes of it that are not its
    // state (the stack).
    virtual uint8_t* ram() = 0;
    virtual uint32_t ramSize() const = 0;
    virtual bool stackByte(uint32_t offset) const = 0;
    // Its whole state (with how deep in interrupts the processor is), and back.
    virtual void save(std::vector<uint8_t>* state) = 0;
    virtual bool load(const std::vector<uint8_t>& state) = 0;
    // One frame, Start held or not; the loudest sample it made.
    virtual int runFrame(bool start) = 0;
    // Out of the interrupts, the processor waits (the game's own program stopped).
    virtual void setInterruptsOnly(bool on) = 0;
    // Calls the routine seen by called() with `regs` in its first registers (as called()
    // numbers them; -1: left as it is), until it returns (or a while passes), the processor
    // as it was afterwards.
    virtual void call(uint32_t address, uint64_t context, const int* regs) = 0;
    // The registers' names, as called() numbers them, between spaces ("A X Y"): for the
    // report.
    virtual const char* registers() const = 0;
    // The sound chip's clock now, in its own units, and how many of them a second.
    virtual uint64_t soundClock() const = 0;
    virtual double soundClockHz() const = 0;

    // Recording: from now (the chip as it is, then its writes).
    virtual void beginRecording() = 0;
    virtual void stopRecording() = 0;
    // The writes since begin (not the chip's state written at the start): their clock and
    // what they wrote (register and value, as one number).
    virtual size_t events() const = 0;
    virtual uint64_t eventClock(size_t i) const = 0;
    virtual uint32_t eventKey(size_t i) const = 0;
    // Whether it is a steady write (see SongHuntEvents::sound()).
    virtual bool eventSteady(size_t i) const = 0;
    virtual uint64_t recordingStart() const = 0;
    // How many of the chip's channels were turned on with a volume since begin.
    virtual int voices() const = 0;
    // The recording as a .vgz, up to the clock `end`, looping back to `loop` (0: none).
    virtual std::vector<uint8_t> finish(const std::string& title, const std::string& game, const std::string& notes,
                                        uint64_t end, uint64_t loop) = 0;
};

class SongHunt {
public:
    struct Song {
        int number = 0;  // what the game was asked for
        std::vector<uint8_t> vgz;
        double seconds = 0, loopSeconds = 0;  // loopSeconds 0: it ends
    };
    // For a thread of its own: how far it is, read from another, and a way to stop it.
    struct Progress {
        std::atomic<int> step{0}, steps{1};
        std::atomic<int> found{0};
        std::atomic<bool> cancel{false};
    };
    struct Options {
        double watchSeconds = 40;  // how long the game runs while it is watched
        double probeSeconds = 3;   // how long a number may stay quiet before it is left
        double minSeconds = 6;     // what sounds for less is an effect, not a song
        double maxSeconds = 300;   // the longest a song is recorded, without a loop
        int quiet = 300;           // the loudest sample of a frame that still counts as quiet
        int first = 0, last = 255; // the numbers asked for
        std::string game;          // its name, for the files' tags
        // Each line of the report as it is written (the report is also returned whole).
        std::function<void(const std::string&)> onReport;
    };

    // False, with the reason in Spanish, if no song was found. `report` says what it found
    // and how, for the curious.
    static bool run(SongHuntMachine& machine, const Options& options, Progress* progress, std::vector<Song>* songs,
                    std::string* error, std::string* report = nullptr);
    // Fades the last `seconds` of interleaved stereo at `rate` out to silence (a looping
    // song's MP3 ends so).
    static void fadeOut(std::vector<int16_t>* pcm, int rate, double seconds);
};

}  // namespace plum
