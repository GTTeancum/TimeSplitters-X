#pragma once
#include "level.h"

namespace tsx {
struct Route {
    // Store only the current hall's walk and the crossing to the next hall.
    uint16_t steps[250];
    unsigned remaining = 0, version = 0;
    int current = -1, target = -1;
};
struct RouteStats {
    unsigned requests, searches, expanded, failures, changes, peakFrontier, corrections;
};
struct Pursuit {
    Route route;
    int waypoint = -1;
    int next = -1;
    Point destination{};
};
class Navigation {
    struct Edge {
        float distance, cost, estimate;
        int next, parent;
        unsigned search;
        uint16_t from, to;
        bool enabled, closed;
    };
    const Level *level = nullptr;
    std::unique_ptr<Edge[]> edges;
    unsigned count = 0, revision = 0, generation = 0;
    RouteStats counters{};
    enum class Scope { Halls, Local, All };
    int search(unsigned start, unsigned goal, Scope scope);
    bool plan(unsigned start, unsigned goal, Route &route);
public:
    bool open(const Level &map, unsigned budget);
    unsigned residentBytes() const { return count*sizeof(Edge); }
    const RouteStats &stats() const { return counters; }
    bool setLink(unsigned referenceA, unsigned referenceB, bool enabled);
    bool enabled(const Connection &link) const {
        return link.link<count && edges[link.link].enabled;
    }
    // Nonnegative values are waypoint indices. -1 means arrived, -2 unreachable.
    int next(int current, int target, Route &route);
    int track(int current, Point feet) const;
    int correct(int current, int expected, Point feet, Point eye, const Collision &collision);
    int follow(Pursuit &state, Point feet, int target);
};
}
