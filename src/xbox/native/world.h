#pragma once
#include "rooms.h"

namespace tsx {
struct ModelRequest { const char *name; unsigned room; };
struct Placement {
    Instance object;
    unsigned model;
    const uint16_t *rooms;
    unsigned roomCount;
};

// All callers must retire the previous scene's GPU fence before changing
// residency. No model or texture I/O is allowed while traversing a view.
class World {
    struct Resident {
        void *storage = nullptr;
        const Mesh *mesh = nullptr;
        ~Resident();
    };
    struct Member { unsigned object, next; };
    MeshArchive archive;
    Textures textures;
    Rooms rooms;
    Scene scene;
    std::unique_ptr<Resident[]> assets;
    std::unique_ptr<Instance[]> objects;
    std::unique_ptr<Prepared[]> prepared;
    std::unique_ptr<Joint[]> poses;
    std::unique_ptr<Member[]> members;
    std::unique_ptr<unsigned[]> heads;
    unsigned modelCount = 0, objectLimit = 0, poseLimit = 0, linkLimit = 0;
    unsigned geometryBytes = 0;
    bool loaded = false, frameReady = false;
    bool drawLayer(Commands &out, unsigned camera, unsigned id, unsigned layer, const Pass &pass);
public:
    struct Limits {
        uint32_t geometryAndTextures, instances, joints, links;
    };
    bool loadAfterFence(const char *level, const ModelRequest *models, unsigned count,
                        const char *const *effects, unsigned effectCount, Limits limits);
    bool prepare(const Camera *cameras, const RoomCamera *origins, unsigned players,
                 const Placement *items, unsigned count);
    bool draw(Commands &out, unsigned camera, const Pass &solid, const Pass &transparent);
    Rooms &graph() { return rooms; }
    const Textures &art() const { return textures; }
    const SceneStats &stats() const { return scene.stats; }
    unsigned residentBytes() const { return geometryBytes + textures.residentBytes(); }
};
}
