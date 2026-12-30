#pragma once
#include "world.h"
#include "camera.h"

namespace tsx {
class Audio;
struct ScanStats {
    uint32_t distinct, intervals, repeated, skipped, lost, untagged, heldRefreshes;
    uint32_t missedRefresh, over33ms, overTwoRefreshes, worstFrame, worstBlanks;
    uint64_t totalCycles, worstCycles;
    double fps() const;
    double averageMs() const;
    double worstMs() const;
};

struct SubmitStats {
    unsigned frames, blocks, words, rewinds, readerWaits, errors;
    uint64_t methods, spans, transferCycles;
    uint64_t draws, triangles, sharedPoses, joints, dynamicLit, actorDraws, paletteLoads, residentWords;
    uint64_t visibleRooms, roomRuns, compiledDraws, paletteReplays, palettePackets;
    uint64_t glassPackets, glassReplays, glassSkipped;
    uint64_t characterRuns, characterDraws, carriedPasses, carriedPlans;
    uint64_t actorStreams, actorCopies, actorRelinks, actorRetained;
    uint64_t memberships, passEntries, roomVisits, modelRuns, modelDraws, linkedWords;
    uint64_t scheduledObjects, drawBlocks, propOwners, duplicatePropRooms;
    uint64_t linkedPrograms, linkedAlphaChanges, materialCalls;
    uint64_t modelLoads, modelReuses, modelPackets, modelReplays, liveStateWords;
    uint64_t sceneryCalls, sceneryLightUpdates, sceneryLightReplays;
    uint64_t sceneryStreams, sceneryEntries, sceneryViews;
    uint64_t meshSequences, interiorRuns, breakableRuns;
    uint64_t residentProps, visibleProps, animatedProps;
    uint64_t propNodeTests, skippedLinks;
    uint64_t roomSections, sectionViews, skippedSections, skippedTriangles, roomSpans;
    uint64_t roomBranches, resolvedSections;
    uint64_t opaqueRooms, translucentRooms, depthGroups;
    uint64_t posedBounds, adjacentViews, poseChecks, posesSkipped, viewGroups;
    uint64_t ownershipCycles, prepareCycles, drawCycles, rewindCycles, presentCycles;
};

class Display {
    friend struct Commands;
    uint64_t lastWheel=0;
    unsigned wheelFrames=0;
    uint32_t *ringEnd = nullptr, *start = nullptr;
    uint32_t *storage = nullptr, *next = nullptr;
    bool submissionFailed = false;
    bool submitMethods();
    Commands commands{};
    void *corners = nullptr;
    const void *submittedPixels=nullptr;
    uint32_t generation = 1;
    bool active = false, installed = false, roomLighting = false;
    struct PendingClear {
        const void *target=nullptr;
        uint32_t color=0;
        int shift=0;
        uint64_t issued=0;
    } cleared;
    unsigned earlyClears=0,busyClears=0;
    uint64_t clearLead=0;
    unsigned scanIndex = 0, queued = 0, previous = 0, lastBlank = 0, lastSubmitted = 0;
    uint64_t lastCycles = 0;
    ScanStats scans{},gameplay{};
    // At most two prior frames are queued. Match tags by full frame ID.
    struct FrameCost {
        unsigned id,ticks;
        uint64_t simulation,prepare,draw,target,ring,present;
        unsigned smoke=0,explosions=0,decalFans=0,closeFans=0;
        unsigned spherePixels=0,impactBounds=0,sphereClips=0,ringPixels=0,starPixels=0;
        uint64_t worldCycles=0,effectsCycles=0,clearLead=0;
        unsigned linearWords=0,readerWaits=0,trailBounds=0,explosionPixels=0;
        uint64_t particleArea() const {
            return uint64_t(trailBounds)+explosionPixels+spherePixels+impactBounds+ringPixels+starPixels;
        }
    };
    FrameCost gameTags[8]{};
    struct DisplayGap {
        FrameCost cost;
        uint64_t cycles;
        unsigned tick,blanks,tail,ready;
        unsigned priorTail,priorReady,deferrals;
    };
    // Defer logging until the match ends. Bound storage on the 64 MiB console.
    static constexpr unsigned sampleLimit=8;
    DisplayGap worst{},misses[sampleLimit]{};
    FrameCost mostCloseFans{},mostParticles{};
    unsigned sampled=0,previousTail=0,previousReady=0;
    unsigned gameplayRuns=0,gameplaySubmitted=0;
    bool inMatch=false,previousPlaying=false;

    SubmitStats submits{};
    struct SimulationCost {
        uint64_t total, worst;
        unsigned frames, worstFrame, overBudget;
    } simulation[5]{};
    void collect();
    void flush();
    bool acquire(unsigned words);
    bool clearTarget(uint32_t color,bool variableLight);
    bool begin(uint32_t clearColor,bool variableLight=false);
    bool finish(uint32_t gameFrame, uint32_t tick);
public:
    Display() = default;
    Display(const Display &) = delete;
    Display &operator=(const Display &) = delete;
    ~Display();
    bool open();
    // Call before replacing any asset memory referenced by submitted commands.
    void drain();
    struct GunSample {
        unsigned hand=0,choice=0;
        int x=0,y=0,left=0,top=0;
        float kick=0,pitch=0,slide=0;
    };
    static bool particleDiagnostics();
    static bool needsSpawnSample();
    static void targetSpawn(unsigned seat,unsigned style,unsigned age,int x,int y,Clip bounds);
    static bool needsGunSample(unsigned hand,bool pulse);
    void beginFlashCapture(bool harness);
    void observeFlash(unsigned hands,unsigned tick,const GunSample &sample);
    void saveFlashCapture();
    void observeRoute(unsigned tick);
    void saveRoute();
    bool captureLast(const char *path, Audio *audio=nullptr);
    bool lastWasGameplay() const {
        return inMatch && lastSubmitted && gameTags[lastSubmitted&7].id==lastSubmitted;
    }
    void recordParticles(unsigned smoke,unsigned explosions,unsigned sphere,unsigned impact,unsigned clips,
                         unsigned rings,unsigned stars,unsigned trails,unsigned blasts) {
        auto &tag=gameTags[nextFrame()&7];
        if (inMatch && tag.id==nextFrame()) {
            tag.smoke=smoke;
            tag.explosions=explosions;
            tag.spherePixels=sphere;
            tag.impactBounds=impact;
            tag.sphereClips=clips;
            tag.ringPixels=rings;
            tag.starPixels=stars;
            tag.trailBounds=trails;
            tag.explosionPixels=blasts;
        }
    }
    unsigned lastFrame() const { return lastSubmitted; }
    using Overlay = bool (*)(Commands &, const Camera &, unsigned view, void *context);
    struct GameOverlay {
        void (*prepare)(const Camera *,unsigned,void *);
        Overlay draw;
        void *context;
        bool (*effects)(Commands &,const Camera *,unsigned,void *) = nullptr;
    };
    bool loadingWheel(bool start=false);
    bool menu(Overlay paint, void *context, unsigned tick);
    bool renderPlayers(World &world, const PlayerView *players, unsigned number,
                       const Placement *items, unsigned count, uint32_t clearColor, uint32_t gameFrame,
                       uint32_t tick, GameOverlay overlay);
    bool render(World &world, const Camera *cameras, const RoomCamera *origins,
                unsigned players, const Placement *items, unsigned count,
                uint32_t clearColor,
                uint32_t gameFrame, uint32_t tick, GameOverlay overlay);
    ScanStats displayed() { collect(); return scans; }
    uint32_t nextFrame() const { return lastSubmitted==0xffffffffu ? 1u : lastSubmitted+1; }
    SubmitStats submission() const { return submits; }
    void resetMeasurements();
    void beginTrace();
    bool saveTrace();
    void beginMatch();
    bool prepareTarget(uint32_t color,bool variableLight);
    void endMatch(unsigned level,unsigned mode,unsigned players,const char *source);
    void recordSimulation(unsigned ticks,uint64_t elapsedCycles,bool playing);
    void report();
};
}
