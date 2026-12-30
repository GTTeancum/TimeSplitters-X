#pragma once
#include "collision.h"

namespace tsx {
class Display;
class Random;
struct ModelRequest {
    const char *name;
    unsigned room;
    bool separateParts=false;
};
struct ActorLighting {
    LightPair sources{};
    Point ambientPosition{};
    unsigned ambientRoom=0;
    Float4 ambientColor{},spawnColor{};
};
struct Placement {
    static constexpr unsigned roomLimit=10;
    Instance object;
    unsigned model;
    const uint16_t *rooms;
    unsigned roomCount;
    ActorLighting *lighting=nullptr;
};
struct AmbientStats {
    unsigned queries, nodes, triangles, hits, portalHits, misses;
};
struct DecalStats {
    unsigned contacts, missed, candidates, fragments, replaced, packets, replays, culled;
    unsigned paintSurfaces, paintGlass;
    unsigned glassAdded, glassFull, glassFaded, glassEvicted, glassMissed;
};

// All callers must retire the previous scene's GPU fence before changing
// residency. No model or texture I/O is allowed while traversing a view.
class World {
    struct Resident {
        void *allocation = nullptr; // Only the first mesh in each group owns it.
        Mesh *mesh = nullptr; // Writable during level linking, published as const.
        ~Resident();
    };
    struct Member {
        unsigned object, next;
        uint16_t views=15, slot=0;
    };
    struct RoomList {
        unsigned head, dynamic;
        unsigned first, firstBlock, blocks;
        uint8_t layerViews[2];
        unsigned firstGroup=0, groups=0;
    };
    // Spatial order is independent of the authored alpha and prop order.
    // Each node selects lanes in one ordered group of up to 32 placements.
    struct PropNode {
        Bounds box;
        uint32_t lanes;
        uint16_t after, count;
    };
    struct PropGroup {
        unsigned first, root, after;
        uint32_t live;
    };
    std::unique_ptr<PropNode[]> propNodes;
    std::unique_ptr<PropGroup[]> propGroups;
    unsigned authoredCount=0, authoredLinks=0, exteriorCount=0;
    uint32_t propFrame=0;
    bool indexPlacements(const Placement *items,unsigned count);
    unsigned visibleLanes(const PropGroup &group,unsigned views);
    // One ordered sequence per room. Each camera and pass addresses only
    // its own entries, without four copies of the object or command list.
    struct DrawBlock { uint32_t selected[2][4]; };
    unsigned blockLimit=0;
    std::unique_ptr<DrawBlock[]> blocks;
    std::unique_ptr<uint32_t[]> draws;
    std::unique_ptr<RoomList[]> lists;
    MeshArchive archive;
    Textures textures;
    MaterialBank materialBank;
    Rooms rooms;
    Collision surfaces;
    Scene scene;
    AmbientStats ambientStats{};
    static constexpr const char *decalArt[]={
        "textures/misc/Bullethole_stone01.qpm","textures/misc/Bullethole_stone03.qpm",
        "textures/misc/Burnmark01.qpm","textures/misc/Burnmark02.qpm","textures/misc/Burnmark03.qpm",
        "textures/misc/bullethole_glass01a.qpm","textures/misc/bullethole_glass02a.qpm",
        "textures/misc/bullethole_glass03.qpm","textures/misc/bullethole_glass04.qpm",
        "textures/misc/bullethole_glass05.qpm",
        "textures/misc/paintball_splat_white.qpm","textures/misc/paintball_splat_white2.qpm"};
    static constexpr unsigned glassArt=5, paintArt=10, decalTypes=sizeof(decalArt)/sizeof(decalArt[0]);
    bool paintball=false;
    MaterialKey decalMaterials[decalTypes];
    struct Decal {
        Geometry::SpriteVertex vertices[8];
        Float4 sphere;
        void bound();
        ConstantPacket packet;
        MaterialKey material;
        uint16_t *paneSlot;
        uint16_t room,previous,next;
        uint8_t count,alpha,life,fade;
        void updateAlpha();
    };
    struct DecalGroup { unsigned cursor; };
    std::unique_ptr<Decal[]> decals;
    std::unique_ptr<DecalGroup[]> decalGroups;
    std::unique_ptr<uint16_t[]> decalHeads;
    unsigned decalsPerGroup=0;
    DecalStats decalStats{};
    bool loadDecals(unsigned players,unsigned &budget);
    void unlinkDecal(unsigned index);
    Decal &newDecal(unsigned room);
    void fadeGroup(unsigned group);
    bool drawDecals(Commands &out,unsigned camera,unsigned room,Clip clip);
    bool sampleRoom(unsigned room, Point origin, Float4 &color);
    const Mesh *sky = nullptr;
    Point eyes[4]{};
    Clip windows[4]{};
    unsigned viewCount = 0;
    std::unique_ptr<Resident[]> assets;
    std::unique_ptr<MeshLayer[]> layers;
    struct Pane {
        static constexpr unsigned restoreTicks=60*60, fadeTicks=30;
        Point corners[4], low, high;
        GlassGroup *group;
        unsigned slot, timer=0;
        uint16_t room,marks[4]{};
        float damage=0;
    };
    void markGlass(Pane &pane,Point center,Point normal,Random &random,unsigned kind);
    void fadeGlass(Pane &pane,unsigned remaining);
    std::unique_ptr<Pane[]> panes;
    struct PaneBlock { SpatialBlock index; uint32_t broken=0, fadingMarks=0; };
    std::unique_ptr<PaneBlock[]> paneBlocks;
    unsigned paneQueries=0,paneCandidates=0;
    std::unique_ptr<GlassGroup[]> glass;
    uint64_t impactMask=0;
    unsigned glassGroups=0, paneCount=0, intact=0, shattered=0, crossings=0;
    bool loadGlass(unsigned &budget);
    std::unique_ptr<Instance[]> objects;
    std::unique_ptr<Prepared[]> prepared;
    std::unique_ptr<Joint[]> poses;
    std::unique_ptr<Member[]> members;
    const Placement *residentProps = nullptr;
    unsigned propCount = 0, propLinks = 0;
    unsigned relocations=0,changedLinks=0;
    bool insertPickup(unsigned slot);
    Scene::Animate animateProp = nullptr;
    void *propContext = nullptr;
    unsigned modelCount = 0, objectLimit = 0, poseLimit = 0, linkLimit = 0;
    unsigned geometryBytes = 0, packetBytes = 0, indexPayload = 0;
    unsigned linkBudget=0;
    std::unique_ptr<ActorStream[]> actorPasses;
    std::unique_ptr<uint32_t[]> actorCalls;
    unsigned actorSlots=0;
    std::unique_ptr<ScenerySpan[]> scenery;
    std::unique_ptr<uint32_t[]> sceneryCalls;
    unsigned sceneryCount=0;
    unsigned meshGroups = 0, meshSavings = 0, meshSplits = 0;
    MeshLayer::LinkStats streamStats{};
    bool loadMeshes(Display &display,const char *level, const ModelRequest *models, unsigned count,
                    const char *skyName, unsigned budget,const MapMaker *map,const MapRoutes *routes);
    unsigned sampled = 0;
    bool loaded = false, frameReady = false;
    void shadeRoom(Instance &object,unsigned id) const;
    bool prepareProp(unsigned member);
    bool prepareLists(unsigned memberships);
    bool drawSky(Commands &out, unsigned camera);
public:
    struct Limits {
        uint32_t geometryAndTextures, instances, joints, links;
    };
    bool loadAfterFence(Display &display,const char *level, const ModelRequest *models, unsigned count,
                        const char *const *effects, unsigned effectCount, Limits limits,
                        const char *skyName,unsigned players,bool paint,
                        const MapMaker *map=nullptr,const MapRoutes *routes=nullptr);
    unsigned markSurface(Point center,Point normal,unsigned kind,Random &random);
    const DecalStats &decalReport() const { return decalStats; }
    bool bindProps(const Placement *items, unsigned count, Scene::Animate animate, void *context);
    bool relocatePickup(unsigned slot,const uint16_t *previous,unsigned count);
    unsigned pickupMoves() const { return relocations; }
    unsigned pickupLinkChanges() const { return changedLinks; }
    bool linkScenery(Instance &object);
    bool linkPlacements(const Placement *items,unsigned count);
    bool reserveActors(unsigned count);
    bool prepare(const Camera *cameras, const RoomCamera *origins, unsigned players,
                 const Placement *items, unsigned count);
    const Joint *actorPose(unsigned slot) const {
        const unsigned n=rooms.size();
        return frameReady && slot<actorSlots && n+propCount+slot<objectLimit ?
               objects[n+propCount+slot].sampled : nullptr;
    }
    void beginSampling() { sampled = 0; }
    void shadeActor(Instance &object,ActorLighting &lighting,unsigned home);
    void shadeRigid(Instance &object,unsigned home);
    void clearLights() { scene.clearLights(); }
    void addLight(MovingLight light) { scene.addLight(light); }
    Joint *sample(const MotionPose &pose, const Mesh &mesh);
    bool draw(Commands &out, unsigned camera);
    uint64_t impactFamilies() const { return impactMask; }
    unsigned glassCount() const { return paneCount; }
    unsigned glassLeft() const { return intact; }
    unsigned glassBreaks() const { return shattered; }
    unsigned glassCrossings() const { return crossings; }
    unsigned glassQueries() const { return paneQueries; }
    unsigned glassCandidates() const { return paneCandidates; }
    void tickGlass(unsigned ticks,bool restore);
    struct GlassBreak { Point origin; unsigned cue; };
    unsigned hitGlass(Point from,Point to,float power,Random &random,GlassBreak (&events)[5],
                      bool crossing,unsigned kind,bool *touched=nullptr);
    Rooms &graph() { return rooms; }
    const Rooms &graph() const { return rooms; }
    const Collision &collision() const { return surfaces; }
    Collision &collision() { return surfaces; }
    const Mesh *model(unsigned id) const {
        return loaded && id<modelCount ? assets[rooms.size()+id].mesh : nullptr;
    }
    const MeshLayer *modelLayers(unsigned id) const {
        return loaded && id<modelCount ? layers.get()+2*(rooms.size()+id) : nullptr;
    }
    Ground groundAt(Point p, uint16_t mask) const;
    unsigned roomAt(Point feet, float height, uint16_t mask) const;
    Contact sweep(const Sweep &query) const;
    const Textures &art() const { return textures; }
    const MaterialBank &materials() const { return materialBank; }
    const SceneStats &stats() const { return scene.stats; }
    const AmbientStats &ambientReport() const { return ambientStats; }
    Float4 ambient(Point anchor, unsigned room);
    unsigned residentBytes() const {
        return geometryBytes + textures.residentBytes() + Collision::sceneryBytes(surfaces.solidProps());
    }
    unsigned residentPacketBytes() const { return packetBytes; }
    unsigned packetOverhead() const { return packetBytes-indexPayload; }
    unsigned meshAllocations() const { return meshGroups; }
    unsigned meshBytesSaved() const { return meshSavings; }
    unsigned meshAllocationSplits() const { return meshSplits; }
    const MeshLayer::LinkStats &streamLinks() const { return streamStats; }
};
}
