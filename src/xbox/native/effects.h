#pragma once
#include "level.h"

namespace tsx {
struct Flight;
class Session;
class Collision;
class Effects {
public:
    static constexpr unsigned flightLimit=50;
    static float wave(float radians);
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
        union { float spin; float speedY; };
        union { float previousAngle=0; float angularSpeed; unsigned born; uint32_t tint; };
        union { float driftX; float baseHeight; };
        float driftZ;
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
        unsigned lastSample=0;
        Point origin{};
    };
    static constexpr unsigned trailLimit=100;
    std::unique_ptr<Trail[]> trails;
    std::unique_ptr<Puff[]> samples;
    unsigned period=1, trailCapacity=0;
    // Each camera selects shared draws in blend order.
    struct Span { uint16_t first; uint8_t trail, count; ConstantPacket packet; };
    static constexpr unsigned effectLimit=56; // specialfxGfx group limit
    static constexpr unsigned spanLimit=effectLimit+capacity*((69+spanLength-1)/spanLength)+
                                        trailLimit*((sampleLimit+spanLength-1)/spanLength);
    static_assert(trailLimit+1<256 && sampleLimit<=255 && spanLimit<=65535);
    struct List {
        float zoom;
        unsigned count, transparent, explosions;
        uint16_t indices[spanLimit];
    };
    struct Charge {
        struct Quad { Geometry::SpriteVertex corners[4]; ConstantPacket packet; };
        const ActorPalette *actor;
        unsigned electric,total;
        Quad quads[9];
    };
    std::unique_ptr<Charge[]> charges;
    unsigned chargeCount=0,chargeLimit=0;
    struct Frame {
        struct Hand { Point position; float width,opacity; const ActorPalette *actor; } hands[effectLimit*2];
        const Spark *live[capacity*69];
        Span spans[spanLimit];
        List lists[4];
    };
    std::unique_ptr<Frame> frame;
    unsigned viewCount=0;
    uint8_t order[trailLimit]{}, vacant[trailLimit]{};
    unsigned trailCount=0, serial=0, puffCount=0;
    static constexpr unsigned ember=5, impact=6, ventSmoke=8, planet=9, sphere=10, ring=11, stars=12, pickupStars=13, handGlow=14, handStar=15;
    static constexpr unsigned barrelBurst=16, baseBurst=17, gunCloud=18;
    MaterialKey barrelBinding;
    struct Vent {
        Point origin;
        float target;
        unsigned age, handle, credit;
    } vents[2]{};
    unsigned ventCount=0;
    void arrivalCloud(Point origin,unsigned style,unsigned color,bool reverse,Random &random);
    Trail &newTrail(unsigned style);
    void emitTrail(Point center,unsigned style,unsigned rate,Random &random,unsigned &handle);
    const MaterialBank *materials=nullptr;
    MaterialKey smokeBinding, sparkBinding, starBinding;
    MaterialKey streakBindings[4], gunBinding, handBinding, electricBinding, baseStarBinding, radiusBinding;
    unsigned handCount=0;
    // updateFuse emits twice per three ticks. Twelve groups span its
    // 18-tick lifetime, with one spare for a gun spark during a change.
    struct GunGroup {
        Float4 rows[12]{}; // origin/alpha, endpoint times/gravity, velocities
        unsigned age=0,count=0;
    };
    struct GunList {
        GunGroup groups[13];
        unsigned first=0,count=0;
        GunGroup &at(unsigned i) { return groups[(first+i)%13]; }
    };
    std::unique_ptr<GunList[]> guns;
    Random variation{};
    // All views reference the same ordered set of world-space segments.
    std::unique_ptr<Geometry::Streak[]> segments;
    ConstantPacket particleCode{},explosionCode{},pulseCode{},worldCode{},lineCode{};
    struct StreakView {
        struct Entry { uint8_t style,index; bool personal; } entries[flightLimit];
        unsigned count,pulseCount,runs;
    };
    std::unique_ptr<StreakView[]> streaks;
    bool drawRun(Commands &out,const Camera &camera,unsigned slot,unsigned &cursor,
                 bool pulse,ConstantPacket *program);
    bool drawParticles(Commands &out,const Camera &camera,unsigned slot,bool explosions);
    void advanceSmoke(unsigned ticks);
    unsigned active=0;
    void update(Group &g);
public:
    static constexpr unsigned flightTicks=180;
    static constexpr const char *asset="textures/misc/explo_03c.qpm";
    static constexpr const char *smokeAsset="textures/misc/smoke01b.qpm";
    static constexpr const char *gunAsset="textures/misc/ellipse2_col_128x64c.qpm";
    static constexpr const char *starAsset="textures/misc/star.qpm";
    static constexpr const char *streakAssets[]={
        "textures/misc/beam_soft_col1_128x64c.qpm","textures/misc/glow_redc.qpm",
        "textures/misc/plasma_001b.qpm","textures/misc/glow_004b.qpm"};
    struct Stats {
        unsigned spawned, peak, replaced, submitted, batches, lights, billboardWords;
        unsigned ventSites,ventChecks,ventContinuations,ventBursts,ventPuffs,ventViews;
        unsigned smokeEmitted, smokePeak, smokeReplaced, smokeSubmitted;
        unsigned hiddenCloudViews, hiddenExplosionViews, explosionViews;
        unsigned smokeCandidates, smokeCulled, worldPackets, worldReplays, sparkCulled;
        unsigned uniqueSprites, sharedSpans, peakSpans, storage;
        unsigned movingSegments, streakQuads, pulseQuads, streakBatches, materialCalls;
        unsigned pulseRuns, pulseCopies, peakPulses, pulseCulled, pulsePackets;
        unsigned linePackets, lineCopies, lineCulled, streakWords, personalShots, carriedShots;
        unsigned embers, impacts, impactSprites, impactViews;
        unsigned planetGroups,planetSprites,planetViews;
        unsigned debrisGroups,debrisSprites,debrisViews,debrisBounces;
        unsigned chargeEmitted,chargeViews,handViews,radiusViews,trailViews,gunCloudViews;
        unsigned returnGroups,returnViews;
        unsigned ringGroups,sphereGroups,ringViews,sphereViews;
        unsigned gunGroups,gunDraws,gunQuads,gunMask;
        unsigned activeViews,particleLoads,streakLoads,worldRestores;
    } stats{};
    unsigned trailBounds=0,explosionPixels=0;
    unsigned spherePixels=0,impactBounds=0,sphereClips=0,ringPixels=0,starPixels=0;
    static constexpr const char *handAsset="textures/misc/tsblast.qpm";
    static constexpr const char *electricAsset="textures/misc/tselec.qpm";
    bool open(const World &world,unsigned players,unsigned splitters,bool defense);
    void startVents(const Level &map);
    void tickVents(Session &session);
    void beginHands() { handCount=chargeCount=0; }
    static constexpr const char *baseStarAsset="textures/misc/star2.qpm";
    static constexpr const char *radiusAsset="textures/misc/glow_128.qpm";
    bool emitHands(unsigned tick,bool radius) const {
        const unsigned rate=(radius ? 20u : 40u)/period;
        return tick<=60 && tick && tick*rate/60!=(tick-1)*rate/60;
    }
    void handParticle(unsigned &handle,Point center,bool radius,Random &random);
    void charge(const ActorPalette &actor,float seconds,Point feet,const Point *hands);
    void explode(Point center, unsigned style, Random &random);
    void gunSparks(unsigned slot,Point center,Point movement);
    void planetCloud(Point origin,bool reverse,Random &random) {
        arrivalCloud(origin,planet,0,reverse,random);
    }
    void pickupCloud(Point origin,unsigned color,Random &random) {
        arrivalCloud(origin,pickupStars,color,false,random);
    }
    void ringClouds(Point origin,unsigned color,Random &random) {
        arrivalCloud(origin,ring,color,true,random);
        arrivalCloud(origin,stars,color,false,random);
    }
    void sphereCloud(Point origin,unsigned color,Random &random) {
        arrivalCloud(origin,sphere,color,true,random);
    }
    static constexpr const char *barrelAsset="textures/misc/explo_02b.qpm";
    void gunSmoke(Point center,Random &random);
    void debris(Point center,float floor,bool blue,Random &random);
    void impactSmoke(Point center,Random &random);
    void trail(Point center,unsigned kind,unsigned age,Random &random,
               unsigned &handle);
    void timedTrail(Point center,unsigned age,Random &random,unsigned &smoke,unsigned &stars,bool moving);
    void advance(unsigned ticks);
    void prepare(const Camera *cameras,const PlayerView *views,unsigned players,bool advance,const Rooms &rooms,const Collision &collision);
    void prepareStreaks(const Camera *cameras,const Flight *flights,
                        unsigned count,unsigned tick);
    void light(World &world);
    bool drawViews(Commands &out,const Camera *cameras,unsigned players);
    bool pending() const { return active!=0; }
};
}
