#pragma once
#include "level.h"
#include "mapmaker.h"

namespace tsx {
// Storage has the same layout used by the fixed-level navigation system.
struct TileTransform {
    Point origin;
    unsigned rotation,tint;
    TileTransform(const MapMaker &map,unsigned index);
    Point direction(Point p) const;
    Point point(Point p) const;
    void bounds(Point &low,Point &high) const;
    bool place(Mesh &mesh,unsigned seals) const;
};
struct MapRoutes {
    std::unique_ptr<Waypoint[]> nodes;
    std::unique_ptr<Connection[]> arcs;
    uint16_t first[221]{},itemNode[2048]{};
    uint8_t seals[220]{};
    unsigned count=0,connections=0,joins=0,links=0,groups=0;

    bool build(const MapMaker &map);
    bool inspect(MapMaker &map) const;
};
}
