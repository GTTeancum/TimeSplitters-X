#pragma once
#include "audio.h"
#include "match.h"

namespace tsx {
struct FrameTime {
    uint32_t level, elapsed, interfaceTicks;
};
struct SessionStats {
    unsigned updates, skippedTicks, lateUpdates, longestUpdate;
    unsigned taken, returned, carried, delivered, missedCues;
    AudioStats audio;
};
struct SessionSound {
    const uint16_t *cues;
    unsigned count, budget;
    float effects, music;
};

// One simulation clock and audio mix for every viewport. The caller advances
// player and bot state between begin and submit, using the same elapsed time.
class Session {
    Display &display;
    Audio &audio;
    Match match;
    Random random;
    SessionStats counters{};
    FrameTime time{};
    uint32_t lastBlank = 0;
    bool active = false, paused = false, resume = false, pending = false;
    bool measuringPause = false;
    float gain = 1;
    ItemNotify listener = nullptr;
    void *recipient = nullptr;
    static void event(const ItemEvent &item, void *context);
    void closeSegment();
public:
    Session(Display &video, Audio &mixer) : display(video), audio(mixer) {}
    ~Session() { end(); }
    bool start(const MatchSetup &setup, const SessionSound &sound, uint32_t seed,
               ItemNotify notify, void *context);
    void pause(bool enabled);
    void end();
    FrameTime begin();
    bool submit(const Collector *actors, unsigned actorCount, const Placement *objects,
                unsigned count, const Pass &solid, const Pass &transparent,
                uint32_t clearColor, Display::Overlay hud, void *context);
    Match &game() { return match; }
    Random &sequence() { return random; }
    const SessionStats &stats() const { return counters; }
};
}
