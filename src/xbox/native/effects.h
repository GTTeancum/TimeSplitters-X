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
    unsigned active=0;
    uint32_t texture=Textures::None;
    void update(Group &g);
public:
    static constexpr const char *asset="textures/misc/explo_03c.qpm";
    struct Stats { unsigned spawned, peak, replaced, submitted, batches, lights; } stats{};
    bool open(const Textures &art);
    void explode(Point center, unsigned style, unsigned players, Random &random);
    void advance(unsigned ticks);
    void light(World &world);
    bool draw(Commands &out, const Camera &camera, const Textures &art, float fov);
    bool pending() const { return active!=0; }
};
}
