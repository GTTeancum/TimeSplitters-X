#pragma once
#include "level.h"

namespace tsx {
struct Flight;
class Effects {
public:
    static constexpr unsigned flightLimit=50;
private:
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
        float driftX,driftZ;
        void drift(unsigned ticks)
        {
            const float seconds=float(ticks)/60;
            center.x+=driftX*seconds;
            center.y-=1.15f*seconds;
            center.z+=driftZ*seconds;
        }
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
    uint8_t order[trailLimit]{}, vacant[trailLimit]{};
    unsigned trailCount=0, serial=0, puffCount=0;
    static constexpr unsigned ember=5;
    void emitTrail(Point center,unsigned style,Random &random,unsigned &handle);
    const MaterialBank *materials=nullptr;
    MaterialKey smokeBinding, sparkBinding, starBinding;
    MaterialKey streakBindings[4];
    // Screen-space corners use logical 640 by 224 coordinates. Only
    // elongated streaks require separate endpoint depths and divisors.
    struct Quad { int16_t x[4],y[4]; uint16_t z,style; };
    struct Ends { float q0,q1; uint16_t z; };
    struct StreakView {
        Quad quads[flightLimit*20];
        Ends ends[flightLimit];
        unsigned count,lines;
    };
    std::unique_ptr<StreakView[]> streaks;
    bool drawStreaks(Commands &out,const Camera &camera,unsigned slot);
    void advanceSmoke(unsigned ticks);
    unsigned active=0;
    void update(Group &g);
public:
    static constexpr unsigned flightTicks=180;
    static constexpr const char *asset="textures/misc/explo_03c.qpm";
    static constexpr const char *smokeAsset="textures/misc/smoke01b.qpm";
    static constexpr const char *starAsset="textures/misc/star.qpm";
    static constexpr const char *streakAssets[]={
        "textures/misc/beam_soft_col1_128x64c.qpm","textures/misc/glow_redc.qpm",
        "textures/misc/plasma_001b.qpm","textures/misc/glow_004b.qpm"};
    struct Stats {
        unsigned spawned, peak, replaced, submitted, batches, lights, billboardWords;
        unsigned smokeEmitted, smokePeak, smokeReplaced, smokeSubmitted;
        unsigned smokeCandidates, smokeCulled, worldPackets, worldReplays, depthAccepted;
        unsigned projected, projectedViews, sharedSpans, peakRows, storage;
        unsigned movingSegments, streakQuads, pulseQuads, streakBatches, materialCalls;
        unsigned embers;
    } stats{};
    bool open(const World &world,unsigned players);
    void explode(Point center, unsigned style, Random &random);
    void trail(Point center,unsigned kind,unsigned age,Random &random,
               unsigned &handle);
    void timedTrail(Point center,unsigned age,Random &random,unsigned &smoke,unsigned &stars,bool moving);
    void advance(unsigned ticks);
    void prepare(const Camera *cameras,const PlayerView *views,unsigned players,bool advance);
    void prepareStreaks(const Camera *cameras,const PlayerView *views,const Flight *flights,
                        unsigned count,unsigned tick);
    void light(World &world);
    bool draw(Commands &out,const Camera &camera,unsigned slot);
    bool pending() const { return active!=0; }
};
}
