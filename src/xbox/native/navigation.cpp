#include "navigation.h"
#include <algorithm>
#include <cmath>
#include <new>

namespace tsx {
namespace {
float distance(const Level &map, unsigned a, unsigned b)
{
    const auto x = map.waypoint(a).position, y = map.waypoint(b).position;
    const float dx=x.x-y.x, dy=x.y-y.y, dz=x.z-y.z;
    return std::sqrt(dx*dx+dy*dy+dz*dz);
}
}

bool Navigation::open(const Level &map, unsigned budget)
{
    level = nullptr;
    edges.reset();
    count = generation = 0;
    counters = {};
    ++revision;
    for (unsigned i=0; i<map.waypointCount(); ++i) {
        const auto *links = map.connections(i);
        for (unsigned j=0; j<map.waypoint(i).neighbors; ++j)
            count = std::max(count,unsigned(links[j].link)+1);
    }
    if (count>budget/sizeof(Edge)) return false;
    edges.reset(new(std::nothrow) Edge[count]{});
    if (count && !edges) return false;
    // Resolve lengths after floor placement. Reverse arcs share the same
    // enabled state and search record as their forward counterpart.
    for (unsigned i=0; i<map.waypointCount(); ++i) {
        const auto *links = map.connections(i);
        for (unsigned j=0; j<map.waypoint(i).neighbors; ++j) {
            const auto &link = links[j];
            auto &e = edges[link.link];
            e.distance = distance(map,i,link.to);
            e.enabled = (link.flags&1)!=0;
            if (!std::isfinite(e.distance)) return false;
        }
    }
    level = &map;
    return true;
}

bool Navigation::setLink(unsigned a, unsigned b, bool active)
{
    if (!level) return false;
    const int left = level->lookup(a), right = level->lookup(b);
    if (left<0 || right<0) return false;
    unsigned id = count;
    auto find = [&](unsigned from, unsigned to) {
        const auto *links = level->connections(from);
        for (unsigned j=0; j<level->waypoint(from).neighbors; ++j)
            if (links[j].to==to) id = std::min(id,unsigned(links[j].link));
    };
    find(left,right);
    find(right,left);
    if (id==count) return false;
    if (edges[id].enabled!=active) {
        edges[id].enabled = active;
        ++revision;
        ++counters.changes;
    }
    return true;
}

int Navigation::search(unsigned start, unsigned goal, Scope scope)
{
    ++counters.searches;
    if (!++generation) {
        for (unsigned i=0; i<count; ++i) edges[i].search = 0;
        ++generation;
    }
    const bool halls = scope==Scope::Halls;
    const int destination = level->waypoint(goal).group;
    int head = -1, parent = -1;
    unsigned at = start, size = 0;
    float cost = 0;
    for (;;) {
        const auto &p = level->waypoint(at);
        const auto *list = halls ? level->exits(at) : level->connections(at);
        const unsigned n = halls ? p.exits : p.neighbors;
        ++counters.expanded;
        for (unsigned j=0; j<n; ++j) {
            const auto &arc = list[j];
            if (!enabled(arc) || (scope==Scope::Local && level->waypoint(arc.to).group!=p.group))
                continue;
            auto &e = edges[arc.link];
            const float walk = halls ? distance(*level,at,arc.from) : 0.f;
            const float g = cost+walk+e.distance;
            const float f = g+distance(*level,arc.to,goal);
            if (e.search==generation) {
                if (e.closed || !(f<e.estimate)) continue;
                int *slot = &head;
                while (*slot>=0 && *slot!=arc.link) slot = &edges[*slot].next;
                if (*slot<0) return -1;
                *slot = e.next;
                --size;
            }
            // Strict comparison keeps equal-cost choices in authored order.
            int *slot = &head;
            while (*slot>=0 && !(f<edges[*slot].estimate)) slot = &edges[*slot].next;
            e.search = generation;
            e.closed = false;
            e.from = arc.from;
            e.to = arc.to;
            e.parent = parent;
            e.cost = g;
            e.estimate = f;
            e.next = *slot;
            *slot = arc.link;
            counters.peakFrontier = std::max(counters.peakFrontier,++size);
            if (!halls && arc.to==goal) return arc.link;
        }
        if (head<0) return -1;
        if (halls) {
            for (int id=head; id>=0; id=edges[id].next)
                if (level->waypoint(edges[id].to).group==destination) return id;
        }
        parent = head;
        auto &e = edges[parent];
        e.closed = true;
        head = e.next;
        --size;
        at = e.to;
        cost = e.cost;
    }
}

bool Navigation::plan(unsigned start, unsigned goal, Route &route)
{
    unsigned end = goal;
    if (level->waypoint(start).group!=level->waypoint(goal).group) {
        int gate = search(start,goal,Scope::Halls);
        if (gate<0) return false;
        while (edges[gate].parent>=0) gate = edges[gate].parent;
        route.steps[route.remaining++] = edges[gate].to;
        end = edges[gate].from;
    }
    if (end==start) return true;
    int link = search(start,end,Scope::Local);
    // A closed internal link can leave the nearest hall exit inaccessible.
    // In that case look for a connected walk through another exit.
    if (link<0) {
        route.remaining = 0;
        link = search(start,goal,Scope::All);
    }
    if (link<0) return false;
    while (link>=0) {
        if (route.remaining>=250) return false;
        route.steps[route.remaining++] = edges[link].to;
        link = edges[link].parent;
    }
    return true;
}

int Navigation::track(int current, Point feet) const
{
    if (!level) return -1;
    if (unsigned(current)>=level->waypointCount()) return level->nearest(feet);
    auto range = [&](unsigned id) {
        const Point p = level->waypoint(id).position;
        const float x=p.x-feet.x, y=p.y-feet.y, z=p.z-feet.z;
        return x*x+y*y+z*z;
    };
    int nearest = current;
    float best = range(current);
    unsigned used = 0;
    const auto *links = level->connections(current);
    for (unsigned j=0; j<level->waypoint(current).neighbors && used<19; ++j) {
        if (!enabled(links[j])) continue;
        ++used;
        const float d = range(links[j].to);
        if (d<best) { best=d; nearest=links[j].to; }
    }
    return nearest;
}

int Navigation::correct(int current, int expected, Point feet, Point eye, const Collision &collision)
{
    if (!level) return -1;
    const int nearest = level->nearest(feet);
    if (unsigned(current)>=level->waypointCount()) return nearest;
    if (nearest<=0 || nearest==current || nearest==expected) return current;
    auto range = [&](Point p) {
        const float x=p.x-feet.x, y=p.y-feet.y, z=p.z-feet.z;
        return std::sqrt(x*x+y*y+z*z);
    };
    const Point target = level->waypoint(nearest).position;
    if (range(level->waypoint(current).position)-range(target)<=2.f) return current;
    const Point end{eye.x+target.x-feet.x,eye.y+target.y-feet.y,eye.z+target.z-feet.z};
    if (collision.blocked(eye,end,56)) return current;
    ++counters.corrections;
    return nearest;
}

int Navigation::follow(Pursuit &state, Point feet, int target)
{
    if (!level) return -2;
    if (state.waypoint<0) state.waypoint = level->nearest(feet);
    state.next = next(state.waypoint,target,state.route);
    if (state.next<0) {
        state.destination = feet;
        return state.next;
    }
    const Point p = level->waypoint(state.next).position;
    state.destination = p;
    const float x = feet.x-p.x, y = feet.y-p.y, z = feet.z-p.z;
    // The game advances at most one link per update and still steers toward
    // the just-reached waypoint until the next simulation step.
    if (x*x+y*y+z*z<0.2025f) state.waypoint = state.next;
    return state.next;
}

int Navigation::next(int current, int target, Route &route)
{
    ++counters.requests;
    if (!level || unsigned(current)>=level->waypointCount() ||
        unsigned(target)>=level->waypointCount() || current==target) {
        route.remaining = 0;
        return current==target || target<0 ? -1 : -2;
    }
    if (route.version!=revision || route.target!=target) route.remaining = 0;
    if (route.remaining && current!=route.current) {
        if (route.steps[route.remaining-1]==current) --route.remaining;
        else route.remaining = 0;
    }
    route.current = current;
    route.target = target;
    route.version = revision;
    if (!route.remaining && !plan(current,target,route)) {
        route.remaining = 0;
        ++counters.failures;
        return -2;
    }
    return route.steps[route.remaining-1];
}
}
