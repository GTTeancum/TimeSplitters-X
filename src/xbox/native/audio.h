#pragma once
#include <cstdint>
#include <memory>

namespace tsx {
struct Point;
struct LocalPlayers;
struct SoundLevel {
    float left = 1, right = 1, pitch = 1;
    float reach = 1, pan = 0;
    bool ambient = false;
};
struct AudioStats {
    unsigned active, peak, stolen, rejected, missing, deviceErrors, sampleBytes;
    unsigned packets, starved, streamErrors, firstDryPacket, peakLeft, peakRight;
    unsigned completions, worstReadUs, statusChecks, retries, pressureChecks;
    unsigned services, peakServiceUs;
    unsigned pausedRetired, pausedPackets;
    unsigned linesQueued,linesPlayed,linesLate,linesDropped,lineReadErrors;
    unsigned events, duplicates, positioned, panned, beyondRange;
    unsigned meleeStarts, meleePanned;
    unsigned loops, loopUpdates, loopSilent, loopErrors;
    uint64_t eventCycles, peakEventCycles;
    uint64_t serviceCycles;
};

class Audio {
    struct Mixer;
    std::unique_ptr<Mixer> mixer;
    uint32_t playSample(unsigned cue,SoundLevel level,unsigned priority,unsigned char *samples);
    SoundLevel spatial(float gain,const LocalPlayers &players,const Point &source,
                       float range,bool ambient);
public:
    static constexpr unsigned sourceLimit=6;
    Audio();
    ~Audio();
    bool open();
    // Scene changes stop all effects. Budget covers aligned PCM storage.
    bool preload(const uint16_t *cues, unsigned count, unsigned budget);
    using Handle = uint32_t;
    bool openDialogue();
    void queueLine(unsigned cue,Point position,uint32_t tick);
    void advanceDialogue(uint32_t tick,float gain,const LocalPlayers &players);
    void beginFrame();
    bool event(unsigned cue,float gain,const LocalPlayers &players,const Point *source,float range=50);
    // A tracked position must live until the scene's next preload.
    bool ambience(unsigned cue,float gain,const LocalPlayers &players,const Point &source,float range,
                  const Point *tracked=nullptr);
    void listeners(const LocalPlayers &players);
    Handle play(unsigned cue, SoundLevel level, unsigned priority);
    bool update(Handle sound, SoundLevel level);
    void stop(Handle sound);
    bool menuCue(unsigned cue,float gain,bool throughLoad=false);
    bool prepareResult(unsigned cue);
    bool playResult(unsigned cue,float gain);
    bool selectionVoice(unsigned seat,unsigned cue,float gain);
    void pause(bool paused);
    bool music(unsigned track, float level);
    void musicLevel(float level);
    void stopMusic();
    AudioStats service();
};
}
