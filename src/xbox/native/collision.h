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
    static constexpr float radius=.5f, height=1.8f;
    bool solid, local;
    uint8_t xCell, zCell;
};
// Character movement uses one live body set. Fold each horizontal axis
// into strips, then intersect the two slot masks before checking contacts.
class BodyPool {
public:
    static constexpr unsigned capacity=108;
    struct Stats {
        unsigned queries, candidates, peak, relocations;
    };
private:
    static constexpr unsigned strips=32, words=(capacity+31)/32;
    struct Mask { uint32_t bits[words]; };
    Mask horizontal[strips]{}, vertical[strips]{};
    Body slots[capacity]{};
    mutable Stats counters{};
    static unsigned cell(float coordinate);
    Mask nearby(const Sweep &query,float travel,unsigned self,unsigned count) const;
    friend struct Actors;
public:
    const Body &operator[](unsigned slot) const { return slots[slot]; }
    const Stats &stats() const { return counters; }
    void activate(unsigned slot,Point feet,bool local);
    void remove(unsigned slot);
    void move(unsigned slot,Point feet);
};
struct Actors {
    const BodyPool &bodies;
    unsigned count, self;
    void collide(const Sweep &query, Contact &best) const;
};
struct Barrier {
    uint16_t mask, flags;
    XZ a, b;
    float low, high;
};
struct PlayerSweepStats {
    unsigned ticks, players, sharedTicks, nodes, sharedNodes, panelGroups, panelHits;
    uint64_t cycles, peakCycles;
};
class Collision {
    struct Node {
        Point low, high;
        uint32_t escape, first;
        uint16_t room, size;
    };
    struct Tree { const Node *nodes; unsigned size; };
    Tree ground{}, barriers{}, scenery{};
    struct Solid {
        XZ corners[4];
        float bottom, top;
        unsigned prop;
        uint16_t room;
        bool active, defense;
        Barrier edge(unsigned i) const {
            return {0,0,corners[i],corners[(i+1)&3],bottom,top};
        }
    };
    std::unique_ptr<Solid[]> solids;
    std::unique_ptr<Node[]> solidNodes;
    unsigned solidCount=0, solidCapacity=0;
    mutable unsigned solidVisits=0;
    void branch(unsigned index,unsigned first,unsigned count);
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
    struct PanelBounds { Point low,high; } panelBounds[14]{};
    mutable PlayerSweepStats playerStats{};
    unsigned panelCount=0;
    const XZ *points = nullptr;
    unsigned bytes = 0;
public:
    bool load(MeshArchive &archive, const char *level, unsigned rooms, unsigned budget);
    static unsigned sceneryBytes(unsigned count) {
        return count ? count*sizeof(Solid)+(2*count-1)*sizeof(Node) : 0;
    }
    unsigned residentBytes() const { return bytes+sceneryBytes(solidCount); }
    bool allocateScenery(unsigned count);
    bool addSolid(unsigned prop,unsigned room,const LocalBounds &bounds,
                  const Matrix &pose,bool defense);
    void finishScenery();
    void removeSolid(unsigned prop);
    unsigned solidProps() const { return solidCount; }
    unsigned visitedProps() const { return solidVisits; }
    // Accumulate contacts across rooms in authored order, including moving props.
    void floorAt(Point p, uint16_t mask, Ground &best) const;
    void sweepWalls(const Sweep &query, Contact &best) const;
    void sweepPlayers(const Sweep (&intents)[4],Contact (&results)[4],unsigned mask) const;
    const PlayerSweepStats &playerSweeps() const { return playerStats; }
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
