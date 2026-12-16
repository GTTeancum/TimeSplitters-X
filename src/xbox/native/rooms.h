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
    Matrix directions{};
};
struct LightStats {
    unsigned queries, candidates, peak, empty, indexBytes;
};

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
    struct Step { unsigned room, next; };
    std::unique_ptr<uint8_t[]> storage;
    const Room *room = nullptr;
    const uint32_t *links = nullptr;
    Portal *portal = nullptr;
    const Point *points = nullptr;
    std::unique_ptr<Step[]> path;
    std::unique_ptr<RoomView[]> visible;
    std::unique_ptr<unsigned[]> order;
    std::unique_ptr<uint8_t[]> visiting;
    unsigned count = 0, portals = 0, views = 0, lengths[4]{};
    void walk(const Camera &camera, RoomCamera origin, RoomView *results, unsigned *sorted, unsigned &n);
public:
    bool load(MeshArchive &archive, const char *asset);
    unsigned sources() const { return lightCount; }
    const LightStats &lightStats() const { return lighting; }
    Matrix illuminate(Point position, LightPair &pair, unsigned ticks) const;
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
    const RoomView &visibility(unsigned view, unsigned id) const { return visible[view*count + id-1]; }
};
}
