#pragma once
#include "material.h"
#include "motion.h"

namespace tsx {
struct Bounds { Float4 lower, upper; };
struct MovingLight { Float4 position, color; bool burst=false; };
struct Camera {
    View view;
    Clip viewport;
    Float4 planes[6]; // inward facing world-space planes
};

inline void carriedTransform(Matrix &world,const Matrix &socket,bool left,bool bag)
{
    const auto &hand=socket.rows;
    auto &r=world.rows;
    if (bag) {
        // propAttachUpdate type 0x40, ZXY rotation (X=90, Y=-74).
        constexpr float c=.27580516f,s=-.96121356f;
        auto rotated=[&](float x,float z) {
            return Float4{x*hand[0].x+z*hand[2].x,x*hand[0].y+z*hand[2].y,
                          x*hand[0].z+z*hand[2].z,0};
        };
        r[0]=rotated(c,-s);
        r[1]=rotated(s,c);
        r[2]={-hand[1].x,-hand[1].y,-hand[1].z,0};
    } else {
        r[0]=hand[2];
        r[1]={-hand[1].x,-hand[1].y,-hand[1].z,0};
        r[2]=hand[0];
    }
    const float side=left ? -.00251f : .00251f;
    auto origin=[&](float x,float y,float z,float w) {
        return bag ? w+.148f*x-.02415f*y-.026f*z : w+.115f*x-.0431f*y+side*z;
    };
    r[3]={origin(hand[0].x,hand[1].x,hand[2].x,hand[3].x),
          origin(hand[0].y,hand[1].y,hand[2].y,hand[3].y),
          origin(hand[0].z,hand[1].z,hand[2].z,hand[3].z),1};
}

inline void carriedLighting(Joint &joint,const Matrix &directions)
{
    const auto &l=directions.rows;
    auto &rows=joint.lightDirections.rows;
    for (unsigned axis=0;axis<3;++axis) {
        const auto &v=joint.world.rows[axis];
        rows[axis]={v.x*l[0].x+v.y*l[1].x+v.z*l[2].x,
                    v.x*l[0].y+v.y*l[1].y+v.z*l[2].y,
                    v.x*l[0].z+v.y*l[1].z+v.z*l[2].z,0};
    }
    rows[3]=l[3];
}

void packActor(ActorPalette &palette,const Mesh &mesh,const Joint *pose,
               const Matrix &lights,Float4 direction,bool dynamic);

struct Carried;
struct Instance {
    static constexpr unsigned rootOnly=~0u;
    const Mesh *mesh;
    Bounds bounds;
    RigidPose *rigid;
    const Matrix *lightDirections; // World-space lighting for a skeletal pose.
    Matrix lightColors;
    unsigned jointCount;
    uint8_t playerMask;
    const MotionPose *motion = nullptr;
    Joint *sampled = nullptr;
    ActorPalette *actor = nullptr;
    Clip *actorClips = nullptr;
    unsigned part=0; // Zero selects the entire mesh. Damage states select one child.
    Carried *carried=nullptr;
    uint32_t sceneryCall=0;
    uint16_t appearance=0;
    ColumnColors *column=nullptr;
};

struct SceneStats {
    unsigned decalFans, closeFans;
    unsigned visibleObjects, sharedPoses, poseJoints, roomVisits, culled, draws, triangles;
    unsigned dynamicLit, actorDraws, paletteLoads, residentWords, palettePackets, paletteReplays;
    unsigned visibleRooms, roomRuns, compiledDraws, characterRuns, characterDraws, carriedPasses;
    unsigned carriedPlans;
    unsigned actorStreams, actorCopies, actorRelinks, actorRetained;
    unsigned glassPackets, glassReplays, glassSkipped;
    unsigned memberships, passEntries, modelRuns, modelDraws, linkedWords;
    unsigned scheduledObjects, drawBlocks, propOwners, duplicatePropRooms;
    unsigned linkedPrograms, linkedAlphaChanges, materialCalls;
    unsigned modelLoads, modelReuses, modelPackets, modelReplays, liveStateWords;
    unsigned sceneryCalls, sceneryLightUpdates, sceneryLightReplays;
    unsigned sceneryStreams, sceneryEntries, sceneryViews;
    unsigned meshSequences, interiorRuns, breakableRuns;
    unsigned residentProps, visibleProps, animatedProps;
    unsigned propNodeTests, skippedLinks;
    unsigned roomSections, sectionViews, skippedSections, skippedTriangles, roomSpans;
    unsigned roomBranches, resolvedSections;
    unsigned opaqueRooms, translucentRooms, depthGroups;
    unsigned posedBounds, adjacentViews, poseChecks, posesSkipped, viewGroups;
};

// Only the first draw needs live camera and pose state. The GPU follows
// material changes and geometry in the mesh allocation up to one return.
struct MeshRun {
    uint32_t first, draws, triangles, packetWords, linkedWords;
    MaterialKey initial, last;
};
static_assert(sizeof(MeshRun)==28);
struct MeshLayer {
    struct Range {
        unsigned count=0, programChanges=0, alphaChanges=0;
        // Whole mesh and selectable parts share one flat call array. A
        // part starts after the preceding part's material transition.
        const uint32_t *calls=nullptr;
        unsigned words=0;
        MeshRun summary{};
        bool lit=false;
    };
    // A boundary separates the preceding section's final mesh call from
    // the next one's first call. Between them are material changes that
    // only apply when both sections are submitted together.
    struct Boundary {
        const uint32_t *begin=nullptr, *end=nullptr;
        MaterialKey initial{}, last{};
        uint16_t next[4]{};
        // Cumulative totals before this boundary, for any visible interval.
        unsigned heads=0, draws=0, triangles=0, packetWords=0, linkedWords=0;
        unsigned programs=0, alpha=0;
    };
    enum class Partition { Whole, ModelParts, RoomSections };
    struct LinkStats { unsigned linearLinks=0, sharedBases=0, staticRuns=0, callWords=0; };
    std::unique_ptr<uint32_t[]> calls;
    struct GlassPlan {
        GlassGroup *active=nullptr;
        unsigned partial=0, hidden=0, missing=0, displacedWords=0;
        uint32_t generation=0;
        bool ready=false;
        void update(GlassGroup &group,unsigned slot,unsigned ticks);
        bool emit(Commands &out,const Mesh &mesh,const Range &span,SceneStats &stats);
    };
    std::unique_ptr<GlassPlan> panes;
    std::unique_ptr<Range[]> parts;
    std::unique_ptr<Boundary[]> boundaries;
    GlassGroup *glass=nullptr;
    Range whole;
    const MaterialBank *bank=nullptr;
    uint32_t raster=0;
    const Range &range(unsigned part) const {
        return part ? parts[part==Instance::rootOnly ? 0 : part] : whole;
    }
    bool link(Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget,
              bool sky,Partition partition,LinkStats &stats,MaterialBank &materials,MaterialIndex &index);
};

// A level owns the call storage and mesh ranges. Only the three pose
// references expire each frame or when the GPU push buffer rewinds.
struct ActorStream {
    const MeshLayer::Range *parts[3];
    uint32_t *calls, initial, last, generation;
    unsigned capacity, words, slot[3], lit;
    bool ready;
    struct Totals {
        unsigned programs, alpha, materials, linked, triangles, resident;
        unsigned bodyRuns, bodyDraws, modelRuns, modelDraws;
        void add(SceneStats &stats,unsigned views) const;
    } totals;
};

// Camera-independent inputs for a room, model, actor or attachment.
// Ranges point into the resident mesh. Poses live through all four views.
struct DrawSource {
    const Mesh *mesh;
    const Joint *pose;
    const Matrix *colors;
    ActorPalette *actor;
    ConstantPacket *packet;
    unsigned jointCount;
    const MeshLayer *layers;
    const MeshLayer::Range *ranges[2];
    uint32_t sceneryCall=0;
    uint16_t appearance=0;
    bool movingLight=false;
    ColumnColors *column=nullptr;
    bool select(unsigned part);
};
struct Carried {
    const Mesh *mesh[2];
    const MeshLayer *layers[2];
    unsigned count, flashes, first;
    bool bag; // Last attachment occupies the left hand.
    RigidPose hands[2];
    DrawSource sources[2];
};
struct Prepared {
    DrawSource source;
    uint32_t propFrame=0;
    uint8_t views;
    bool fading;
    uint8_t passes[2]; // Body, first hand, second hand, fading opaque span.
    bool plan(const Instance &object,SceneStats &stats);
};
struct Visit {
    const DrawSource *object;
    Clip clip;
    unsigned camera;
};

// Authored placement order is also the ordering within every room.
// A draw lane names the first and last consecutive visible placements.
struct ScenerySpan {
    static constexpr unsigned marker=0x80000000u, lit=0x40000000u, firstMask=0x3fffu;
    struct Pass {
        uint32_t *call;
        uint32_t generation;
        uint16_t through, transitions;
    } passes[2];
    void reset(const DrawSource &source);
    void account(const DrawSource &source,unsigned mask,bool joined,SceneStats &stats) const;
};

class Scene {
    const Camera *cameras;
    struct PlaneGroup { float x[4],y[4],z[4],w[4]; } frustum[6];
    Instance *objects;
    MovingLight moving[32];
    unsigned movingCount = 0;
    bool nearestLight(Instance &object, Float4 &direction) const;
    Prepared *ready;
    Joint *poses;
    unsigned cameraCount, objectCount, capacity;
    ResidentState materials;
    unsigned currentCamera = 4;
    const Joint *currentJoint = nullptr;
    bool modelLit = false;
public:
    void invalidateState() {
        materials = {};
        currentCamera = 4;
        currentJoint = nullptr;
        modelLit = false;
    }
    SceneStats stats{};
    unsigned visibleViews(const Bounds &box,unsigned mask);
    unsigned selectRoom(const Mesh &mesh,MeshLayer &layer,const Clip *clips,unsigned views);
    const View &view(unsigned camera) const { return cameras[camera].view; }
    void clearLights() { movingCount=0; }
    void addLight(MovingLight light) { if (movingCount<32) moving[movingCount++]=light; }
    bool prepare(const Camera *views, unsigned count, Instance *instances, unsigned size,
                 Prepared *scratch, Joint *storage, unsigned slots);
    // Room traversal supplies the union of potential player masks per
    // instance. Only visible instances need a pose. Prop owners and actor
    // windows determine the final per-camera clip before submission.
    using Animate = bool (*)(void *,unsigned);
    bool boundDynamic(unsigned id,unsigned &views);
    bool include(unsigned object, unsigned views, Animate animate=nullptr,
                 void *context=nullptr, unsigned slot=0);
    bool replay(Commands &commands,const Visit &visit,unsigned pass,bool fading=false);
    bool replayActor(Commands &commands,const Visit &visit,const Carried *held,
                     unsigned pass,unsigned mask);
    bool replayScenery(Commands &commands,ScenerySpan *spans,unsigned base,unsigned entry,
                       Clip clip,unsigned camera,unsigned pass);
private:
    bool replayRoom(Commands &commands,const Visit &visit,const MeshLayer &layer);
    bool beginStream(Commands &commands,const MaterialBank &bank,Clip clip,
                     unsigned camera,unsigned pass,MaterialKey initial);
    bool submit(Commands &commands,const MeshLayer &layer,const Visit &visit,
                const MeshLayer::Range &sequence);
};
}
