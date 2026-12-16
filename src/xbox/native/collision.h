#pragma once
#include "rooms.h"
#include <cfloat>

namespace tsx {
struct XZ { float x, z; };
struct SegmentHit { float fraction=1; Point normal{}; };
struct Ground {
    float height = -FLT_MAX;
    unsigned room = 0, polygon = 0;
    uint16_t flags = 0;
    Point normal{0,1,0};
};
struct Sweep {
    Point feet;
    XZ delta;
    float radius, height;
    uint16_t mask;
};
struct Contact {
    float fraction = 1, distanceSquared = FLT_MAX;
    XZ impactNormal{}, nearestNormal{};
    unsigned impactRoom = 0, nearestRoom = 0;
    unsigned impactWall = 0, nearestWall = 0;
    unsigned impactActor = ~0u, nearestActor = ~0u;
    bool blocked() const { return impactRoom || impactActor!=~0u; }
    bool overlapping() const { return nearestRoom || nearestActor!=~0u; }
};
struct Body {
    Point feet;
    float radius, height;
    bool solid, local;
};
struct Actors {
    const Body *bodies;
    unsigned count, self;
    void collide(const Sweep &query, Contact &best) const;
};
struct Barrier {
    uint16_t mask, flags;
    XZ a, b;
    float low, high;
};
class Collision {
    struct Node {
        Point low, high;
        uint32_t escape, first;
        uint16_t room, size;
    };
    struct Tree { const Node *nodes; unsigned size; };
    Tree ground{}, barriers{};
    mutable unsigned queries=0, candidates=0, peak=0;
    template<class Visit>
    bool walk(Tree tree, Point low, Point high, Visit visit) const;
    struct Floor {
        uint32_t first;
        uint16_t count, mask, flags, padding;
        Point normal;
        float constant;
    };
    std::unique_ptr<uint8_t[]> storage;
    const Floor *floors = nullptr;
    const Barrier *walls = nullptr;
    Barrier panels[14*4]{};
    unsigned panelCount=0;
    const XZ *points = nullptr;
    unsigned bytes = 0;
public:
    bool load(MeshArchive &archive, const char *level, unsigned rooms, unsigned budget);
    unsigned residentBytes() const { return bytes; }
    // Accumulate contacts across rooms in authored order, including moving props.
    void floorAt(Point p, uint16_t mask, Ground &best) const;
    void sweepWalls(const Sweep &query, Contact &best) const;
    unsigned traversals() const { return queries; }
    unsigned visitedSurfaces() const { return candidates; }
    unsigned peakSurfaces() const { return peak; }
    bool blocked(Point from, Point to, uint16_t mask, SegmentHit *closest=nullptr) const;
    void clearPanels() { panelCount=0; }
    void panel(Point center, Point extent, float cosine, float sine);
    void sweepPanels(const Sweep &query, Contact &best) const;
    static void collide(const Barrier &wall, unsigned room, unsigned id,
                        const Sweep &query, Contact &best);
};
}
