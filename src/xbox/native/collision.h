#pragma once
#include "rooms.h"
#include <cfloat>

namespace tsx {
struct XZ { float x, z; };
struct SegmentHit { float fraction=1; Point normal{}; bool roomSurface=false; };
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
// Each block indexes 32 consecutive source slots. A moving body occupies
// one cell per axis, while static surfaces occupy their complete extent.
struct SpatialBlock {
    static constexpr unsigned strips=32;
    struct Range { unsigned first,length; };
    struct Region {
        Range x,z;
        Region(Point from,Point to,float radius=0);
    };
    uint32_t horizontal[strips]{},vertical[strips]{};
    static unsigned cell(float coordinate);
    void insert(const Region &region,uint32_t bit);
    uint32_t query(const Region &region) const;
};
// Movement and world events share the live body set. Queries snapshot
// slot bits so removals during an event do not change traversal order.
class BodyPool {
public:
    static constexpr unsigned capacity=108;
    static constexpr unsigned words=(capacity+31)/32;
    struct Candidates {
        uint32_t bits[words]{};
        unsigned word=0;
        unsigned next() {
            while (word<words && !bits[word]) ++word;
            if (word==words) return capacity;
            const unsigned slot=32*word+__builtin_ctz(bits[word]);
            bits[word]&=bits[word]-1;
            return slot;
        }
    };
    struct Stats {
        unsigned queries, candidates, peak, relocations;
    };
private:
    SpatialBlock index[words]{};
    Body slots[capacity]{};
    mutable Stats counters{};
    friend struct Actors;
public:
    const Body &operator[](unsigned slot) const { return slots[slot]; }
    const Stats &stats() const { return counters; }
    Candidates query(Point start,Point end,float radius,unsigned count) const;
    void activate(unsigned slot,Point feet,bool local);
    void remove(unsigned slot);
    void move(unsigned slot,Point feet);
};
struct Actors {
    const BodyPool &bodies;
    unsigned count, self;
    BodyPool::Candidates candidates(const Sweep &query,float travel) const;
    void collide(const Sweep &query,Contact &best,float travel,BodyPool::Candidates nearby) const;
};
struct Barrier {
    uint16_t mask, flags;
    XZ a, b;
    float low, high;
};
struct PlayerSweepStats {
    unsigned ticks, players, sharedTicks, nodes, sharedNodes, panelGroups, panelHits;
    uint64_t cycles, peakCycles;
    unsigned floorGroups, sharedFloors, floorPlayers, floorBarriers, floorNodes, sharedFloorNodes;
    uint64_t floorCycles, peakFloorCycles;
};
class Collision {
    struct Header { char magic[4]; uint32_t rooms, floors, walls, points, groundNodes, wallNodes; };
    bool install(std::unique_ptr<uint8_t[]> &block,unsigned size,unsigned rooms);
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
    template<class Overlap,class Visit>
    void walkPlayers(Tree tree,Overlap overlap,Visit visit,unsigned &nodes,unsigned &shared) const;
    void considerFloor(Point p,uint16_t mask,unsigned room,unsigned i,Ground &best) const;
    void considerSolid(Point p,unsigned room,unsigned i,Ground &best) const;
    struct Floor {
        uint32_t first;
        uint16_t count, mask, flags, padding;
        Point normal;
        float constant;
    };
    std::unique_ptr<uint8_t[]> storage;
    const Floor *floors = nullptr;
    const Barrier *walls = nullptr;
    // Fixed slots keep contact IDs stable as panels start and stop moving.
    Solid panels[14]{};
    struct PanelBlock {
        float lx[4],ly[4],lz[4],hx[4],hy[4],hz[4];
    } panelBlocks[4]{};
    unsigned panelCandidates(Point low,Point high) const;
    void sweepPanel(unsigned slot,const Sweep &query,Contact &best) const;
    mutable unsigned panelQueries=0,panelVisits=0;
    mutable PlayerSweepStats playerStats{};
    unsigned panelCount=0;
    const XZ *points = nullptr;
    unsigned bytes = 0;
public:
    bool load(MeshArchive &archive, const char *level, unsigned rooms, unsigned budget);
    bool assemble(MeshArchive &archive,const MapMaker &map,const MapRoutes &routes,
                  const Rooms &rooms,unsigned budget);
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
    void playerFloors(const Point (&probes)[4],Ground (&hits)[4],unsigned mask,bool barrier) const;
    float spawnClearance(Point feet,unsigned room) const;
    void sweepWalls(const Sweep &query, Contact &best) const;
    void sweepPlayers(const Sweep (&intents)[4],Contact (&results)[4],unsigned mask) const;
    const PlayerSweepStats &playerSweeps() const { return playerStats; }
    unsigned traversals() const { return queries; }
    unsigned visitedSurfaces() const { return candidates; }
    unsigned peakSurfaces() const { return peak; }
    bool blocked(Point from, Point to, uint16_t mask, SegmentHit *closest=nullptr) const;
    void clearPanels() { panelCount=panelQueries=panelVisits=0; }
    void positionPanel(unsigned slot,Point center,Point extent,float cosine,float sine);
    unsigned singlePanelQueries() const { return panelQueries; }
    unsigned singlePanelVisits() const { return panelVisits; }
    void sweepPanels(const Sweep &query, Contact &best) const;
    static void collide(const Barrier &wall, unsigned room, unsigned id,
                        const Sweep &query, Contact &best);
};
}
