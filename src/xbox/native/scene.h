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

struct Instance {
    const Mesh *mesh;
    Bounds bounds;
    const Matrix *world;
    const Matrix *lightDirections; // One world-space set for motion, otherwise one per joint.
    Matrix lightColors;
    unsigned jointCount;
    uint8_t playerMask;
    const MotionPose *motion = nullptr;
    Joint *sampled = nullptr;
    ActorPalette *actor = nullptr;
    Clip *actorClips = nullptr;
};

struct SceneStats {
    unsigned visibleObjects, sharedPoses, poseJoints, roomVisits, culled, draws, triangles;
    unsigned dynamicLit, actorDraws, paletteLoads, residentWords, palettePackets, paletteReplays;
    unsigned visibleRooms, roomRuns, compiledDraws, characterRuns, characterDraws;
    unsigned residentProps, visibleProps, animatedProps;
    unsigned posedBounds, adjacentViews;
};

// The first draw sets camera-dependent state. The tail contains only
// material changes and calls into resident geometry, with no nested calls.
struct MeshRun {
    uint32_t first, offset, words, draws, triangles, packetWords;
    MaterialState finalState;
};
struct MeshLayer {
    std::unique_ptr<MeshRun[]> runs;
    std::unique_ptr<uint32_t[]> stream;
    unsigned count=0;
    bool link(const Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget);
};

// A single frame, including all four cameras. All backing arrays belong
// to the frame arena. The game supplies stable dense instance indices.
struct Prepared {
    const Joint *pose;
    uint8_t views;
    bool considered;
    uint16_t characterStream; // One-based, zero for unlinked objects.
};
struct Visit {
    const Instance *object;
    const Joint *pose;
    Clip clip;
    unsigned camera;
};

class Scene {
    const Camera *cameras;
    Instance *objects;
    MovingLight moving[32];
    unsigned movingCount = 0;
    bool nearestLight(Instance &object, Float4 &direction) const;
    Prepared *ready;
    Joint *poses;
    unsigned cameraCount, objectCount, capacity;
    MaterialState materials;
    unsigned currentCamera = 4;
    const Joint *currentPose = nullptr;
    const Part *currentPart = nullptr;
    const ActorPalette *currentActor = nullptr;
    Shader currentShader = Shader::Plain;
public:
    void invalidateState() {
        materials = {};
        currentCamera = 4;
        currentPose = nullptr;
        currentPart = nullptr;
        currentActor = nullptr;
    }
    SceneStats stats{};
    void clearLights() { movingCount=0; }
    void addLight(MovingLight light) { if (movingCount<32) moving[movingCount++]=light; }
    bool prepare(const Camera *views, unsigned count, Instance *instances, unsigned size,
                 Prepared *scratch, Joint *storage, unsigned slots);
    // Room traversal supplies the union of potential player masks per
    // instance. Only visible instances need a pose. Intersect each portal
    // separately when submitting so a second clip never loses geometry.
    using Animate = bool (*)(void *,unsigned);
    bool boundActor(unsigned id);
    bool include(unsigned object, unsigned views, Animate animate=nullptr,
                 void *context=nullptr, unsigned slot=0);
    bool visit(unsigned camera, unsigned object, Clip portal, Visit &out);
    bool replay(Commands &commands, const Textures &textures, const Pass &pass,
                const Visit &visit, const MeshLayer &layer);
    bool submit(Commands &commands, const Textures &textures, const Pass &pass,
                const Visit &visit, unsigned part, unsigned batch);
};
}
