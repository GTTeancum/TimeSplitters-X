#pragma once
#include "level.h"

namespace tsx {
class Effects {
    struct Spark {
        Point center;
        float delay, radius;
        uint32_t color;
    };
    struct Group {
        Point center;
        unsigned ticks, style, count;
        float energy;
        Spark sprites[69];
    };
    static constexpr unsigned capacity=12;
    std::unique_ptr<Group[]> groups;
    struct Puff {
        Point center;
        float spin, cosine, sine, opacity, age, previousAngle;
    };
    // The disc allows 100 particle groups with 100 trail samples each.
    struct Trail {
        Puff samples[100];
        unsigned serial, style, age, count;
    };
    static constexpr unsigned trailLimit=100;
    std::unique_ptr<Trail[]> trails;
    unsigned firstTrail=0, trailCount=0, serial=0, puffCount=0;
    uint32_t smokeTexture=Textures::None;
    void advanceSmoke(unsigned ticks);
    unsigned active=0;
    uint32_t texture=Textures::None;
    void update(Group &g);
public:
    static constexpr const char *asset="textures/misc/explo_03c.qpm";
    static constexpr const char *smokeAsset="textures/misc/smoke01b.qpm";
    struct Stats {
        unsigned spawned, peak, replaced, submitted, batches, lights;
        unsigned smokeEmitted, smokePeak, smokeReplaced, smokeDrawn;
    } stats{};
    bool open(const Textures &art);
    void explode(Point center, unsigned style, unsigned players, Random &random);
    void trail(Point center,unsigned kind,unsigned age,unsigned players,Random &random,
               unsigned &handle);
    void advance(unsigned ticks);
    void prepareSmoke();
    void light(World &world);
    bool draw(Commands &out, const Camera &camera, const Textures &art, float fov);
    bool pending() const { return active!=0; }
};
}
