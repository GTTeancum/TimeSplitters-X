#pragma once
#include "geometry.h"
#include <memory>

namespace tsx {
struct BoneSample {
    float x,y,z;
    Float4 rotation;
};
struct MotionClip {
    uint32_t bones, keys, properties, sharedBytes;
    float rootLow, rootHigh, reach;
    struct Track { uint16_t position, rotation; };
    const Track *tracks() const { return reinterpret_cast<const Track *>(this+1); }
    const float *timeline() const { return reinterpret_cast<const float *>(tracks()+bones); }
    float duration() const { return timeline()[keys-1]; }
    bool valid(unsigned bytes) const;
    Float4 root(float seconds) const;
    bool rigid(float seconds,float scale,const Matrix &base,Matrix &world) const;
    void sample(float seconds, BoneSample *out) const;
};

class MotionBank {
    struct Entry { uint32_t id, offset, size; char name[52]; };
    std::unique_ptr<Entry[]> directory;
    std::unique_ptr<uint8_t[]> memory;
    std::unique_ptr<const MotionClip *[]> clips;
    unsigned count = 0, used = 0;
    std::FILE *file = nullptr;
    unsigned find(unsigned id) const;
public:
    ~MotionBank();
    bool open();
    int id(const char *name) const;
    bool select(const uint16_t *ids, unsigned number, unsigned budget);
    const MotionClip *get(unsigned id) const;
    unsigned residentBytes() const { return used; }
};

struct MotionLayer {
    const MotionClip *clip;
    float seconds;
    float scale = 1;
    // Wrap count allows the game to apply the correct root displacement.
    int advance(float elapsed, float speed, bool loop);
    Float4 travel(float elapsed, float speed, bool loop);
};

// The mesh supplies the rig and palette slots. All cameras share this pose.
struct MotionPose {
    MotionLayer current, incoming;
    float blend;
    Matrix base;
    bool consumeTravel = false;
    MotionLayer strike{};
    // Remaining 60 Hz steps including the current display step.
    static constexpr unsigned reactionLength=18;
    unsigned reactionTicks=0;
    bool evaluate(const Mesh &mesh, Joint *dst, unsigned capacity) const;
};
}
