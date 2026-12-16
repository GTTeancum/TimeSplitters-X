#pragma once
#include "material.h"
#include "motion.h"

namespace tsx {
struct Bounds { Float4 lower, upper; };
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
};

struct SceneStats {
    unsigned visibleObjects, sharedPoses, poseJoints, roomVisits, culled, draws, triangles;
};

// A single frame, including all four cameras. All backing arrays belong
// to the frame arena. The game supplies stable dense instance indices.
struct Prepared {
    const Joint *pose;
    uint8_t views;
};
struct Visit {
    const Instance *object;
    const Joint *pose;
    Clip clip;
    unsigned camera;
};

class Scene {
    const Camera *cameras;
    const Instance *objects;
    Prepared *ready;
    Joint *poses;
    unsigned cameraCount, objectCount, capacity;
    MaterialState materials;
    unsigned currentCamera = 4;
    const Joint *currentPose = nullptr;
    const Part *currentPart = nullptr;
public:
    void invalidateState() { materials = {}; currentCamera = 4; currentPose = nullptr; currentPart = nullptr; }
    SceneStats stats{};
    bool prepare(const Camera *views, unsigned count, const Instance *instances, unsigned size,
                 Prepared *scratch, Joint *storage, unsigned slots);
    // Room traversal supplies the union of potential player masks per
    // instance. Only visible instances need a pose. Intersect each portal
    // separately when submitting so a second clip never loses geometry.
    bool include(unsigned object, unsigned views);
    bool visit(unsigned camera, unsigned object, Clip portal, Visit &out);
    bool submit(Commands &commands, const Textures &textures, const Pass &pass,
                const Visit &visit, unsigned part, unsigned batch);
};
}
