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
    static constexpr unsigned capacity=12, spanLength=Geometry::billboardCount;
    std::unique_ptr<Group[]> groups;
    struct Puff {
        Point center;
        float spin, previousAngle;
    };
    // The disc allows 100 particle groups with 100 trail samples each.
    static constexpr unsigned sampleLimit=100;
    struct Trail {
        Puff *samples;
        unsigned serial, style, age, count;
    };
    static constexpr unsigned trailLimit=100;
    std::unique_ptr<Trail[]> trails;
    std::unique_ptr<Puff[]> samples;
    unsigned period=1, trailCapacity=0;
    // Each camera has a dense list in blend order. Its screen constants
    // follow that order, while the world packet belongs to the span.
    struct Span { uint16_t first; uint8_t trail, count; ConstantPacket packet; };
    static constexpr unsigned spanLimit=(capacity*69+spanLength-1)/spanLength+
                                        trailLimit*((sampleLimit+spanLength-1)/spanLength);
    static_assert(trailLimit<256 && sampleLimit<=255 && spanLimit<=65535);
    struct List {
        Float4 *screen;
        unsigned count, bursts, rows;
        uint16_t indices[spanLimit];
    };
    struct Frame {
        const Spark *live[capacity*69];
        Span spans[spanLimit];
        List lists[4];
    };
    std::unique_ptr<Frame> frame;
    std::unique_ptr<Float4[]> screen;
    unsigned rowsPerView=0, viewCount=0;
    unsigned firstTrail=0, trailCount=0, serial=0, puffCount=0;
    TextureBinding smokeBinding, sparkBinding;
    void advanceSmoke(unsigned ticks);
    unsigned active=0;
    void update(Group &g);
public:
    static constexpr unsigned flightTicks=180;
    static constexpr const char *asset="textures/misc/explo_03c.qpm";
    static constexpr const char *smokeAsset="textures/misc/smoke01b.qpm";
    struct Stats {
        unsigned spawned, peak, replaced, submitted, batches, lights, billboardWords;
        unsigned smokeEmitted, smokePeak, smokeReplaced, smokeSubmitted;
        unsigned smokeCandidates, smokeCulled, worldPackets, worldReplays, depthAccepted;
        unsigned projected, projectedViews, sharedSpans, peakRows, storage;
    } stats{};
    bool open(const Textures &art,unsigned players);
    void explode(Point center, unsigned style, Random &random);
    void trail(Point center,unsigned kind,unsigned age,Random &random,
               unsigned &handle);
    void advance(unsigned ticks);
    void prepare(const Camera *cameras,const PlayerView *views,unsigned players,bool advance);
    void light(World &world);
    bool draw(Commands &out,const Camera &camera,unsigned slot);
    bool pending() const { return active!=0; }
};
}
