#pragma once
#include "scene.h"
#include <memory>

namespace tsx {
struct Point { float x,y,z; };
struct Room {
    Point lower, upper;
    uint32_t first, links;
};
struct Portal {
    int32_t from, to;
    Point normal;
    uint32_t first;
    uint16_t count, flags;
    Point lower, upper;
};
static_assert(sizeof(Room) == 32 && sizeof(Portal) == 52);

struct RoomCamera {
    Point eye;
    unsigned room;
};
struct RoomView { Clip clip; int depth; };
struct LightPair {
    unsigned index[2]{~0u,~0u};
    Point center[2]{}, color[2]{};
    Point position{};
    float distanceSquared[2]{};
    bool located=false;
    Matrix directions{};
};
struct LightStats {
    unsigned queries, candidates, peak, empty, indexBytes;
    unsigned updates, stationary, palettes;
};
struct VisibilityStats {
    unsigned crossings, narrowed, rejected;
    unsigned frames, roots, linkSteps, sharedSteps, projections, apertureUses, peakProjections, bytes;
    uint64_t cycles;
};

class Random;
struct MapMaker;
struct MapRoutes;
class Rooms {
    struct Axis { int32_t first; uint32_t count; };
    struct Header {
        char magic[4];
        uint32_t rooms, links, portals, points, lights;
        Axis axes[3];
    };
    struct Light { Point center, normal; uint8_t red, green, blue, directional; };
    const Light *lights = nullptr;
    unsigned lightCount = 0, lightWords = 0;
    const Axis *axes = nullptr;
    const uint32_t *masks[3]{};
    mutable LightStats lighting{};
    struct Step { unsigned room, next, mask; };
    struct Window { uint16_t left,top,right,bottom; };
    struct Opening {
        Window bounds[4];
        uint8_t forward, backward;
        bool faced, projected;
        uint8_t crossing, pending;
    };
    struct RoomState {
        uint8_t visible, visiting;
        mutable uint8_t candidates;
    };
    struct Projection;
    VisibilityStats visibilityStats{};
    std::unique_ptr<uint8_t[]> storage;
    const Room *room = nullptr;
    const uint32_t *links = nullptr;
    Portal *portal = nullptr;
    const Point *points = nullptr;
    std::unique_ptr<Step[]> path;
    std::unique_ptr<RoomView[]> visible;
    std::unique_ptr<uint16_t[]> order;
    std::unique_ptr<RoomState[]> state;
    std::unique_ptr<Opening[]> openings;
    std::unique_ptr<uint16_t[]> tileStarts;
    unsigned tiles=0;
    struct Pulse {
        float phase;
        uint8_t effect, intensity;
    };
    std::unique_ptr<Pulse[]> pulses;
    unsigned changing=0;
    bool variableLight=false;
    unsigned count = 0, portals = 0, views = 0, lengths[4]{}, activeCount=0;
    bool install(std::unique_ptr<uint8_t[]> &block,unsigned bytes);
    void walk(const Projection &projection,unsigned origin,unsigned mask);
    void include(unsigned id,unsigned view,Clip clip,int depth);
public:
    bool load(MeshArchive &archive, const char *asset);
    bool assemble(MeshArchive &archive,const MapMaker &map,const MapRoutes &routes);
    bool usesRoomLight() const { return variableLight; }
    void advanceLights(Random &random);
    unsigned intensity(unsigned id) const {
        return pulses && id && id<=count ? pulses[id-1].intensity : 255;
    }
    unsigned tileCount() const { return tiles; }
    // Zero-based room offsets including an end sentinel.
    unsigned tileStart(unsigned i) const { return tileStarts[i]; }
    const Portal &opening(unsigned id,unsigned index) const {
        return portal[links[get(id).first+index]-1];
    }
    unsigned sources() const { return lightCount; }
    const LightStats &lightStats() const { return lighting; }
    const VisibilityStats &visibilityReport() const { return visibilityStats; }
    void trackLights(Point position, LightPair &pair, unsigned ticks) const;
    Matrix lightPalette(LightPair &pair) const;
    bool update(const Camera *cameras, const RoomCamera *origins, unsigned players);
    bool setOpen(unsigned id, bool open);
    bool connect(unsigned a, unsigned b, bool open);
    unsigned follow(unsigned start, Point origin, Point delta) const;
    unsigned size() const { return count; }
    const Room &get(unsigned id) const { return room[id-1]; }
    unsigned viewMask(unsigned id) const;
    unsigned actorCandidates(unsigned home) const;
    unsigned actorWindows(unsigned home,const Bounds &bounds,unsigned mask,
                          unsigned *owners,Clip *clips) const;
    unsigned visibleCount(unsigned view) const { return view < views ? lengths[view] : 0; }
    unsigned at(unsigned view, unsigned i) const { return order[view*count + i]; }
    unsigned activeRooms() const { return activeCount; }
    unsigned activeRoom(unsigned i) const { return order[4*count+i]; }
    const RoomView &visibility(unsigned view, unsigned id) const { return visible[view*count + id-1]; }
};
}
