#pragma once
#include <cstdint>
#include <memory>

namespace tsx {
struct SoundLevel {
    float left = 1, right = 1, pitch = 1;
};
struct AudioStats {
    unsigned active, peak, stolen, rejected, missing, deviceErrors, sampleBytes;
    unsigned packets, starved, streamErrors;
    unsigned completions, worstReadUs, statusChecks, retries, pressureChecks;
    unsigned services, peakServiceUs;
    uint64_t serviceCycles;
};

class Audio {
    struct Mixer;
    std::unique_ptr<Mixer> mixer;
public:
    Audio();
    ~Audio();
    bool open();
    // Scene changes stop all effects. Budget covers aligned PCM storage.
    bool preload(const uint16_t *cues, unsigned count, unsigned budget);
    using Handle = uint32_t;
    Handle play(unsigned cue, SoundLevel level, unsigned priority);
    bool update(Handle sound, SoundLevel level);
    void stop(Handle sound);
    void pause(bool paused);
    bool music(unsigned track, float level);
    void musicLevel(float level);
    void stopMusic();
    AudioStats service();
};
}
