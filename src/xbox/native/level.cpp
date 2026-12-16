#include "level.h"
#include <cstdio>
#include <cstring>
#include <new>

namespace tsx {
uint32_t Random::next()
{
    // The game rotates a 33-bit state, including carry from the seed.
    uint64_t rotated = (state>>1) | ((state&1)<<32);
    rotated ^= uint32_t(state)<<12;
    state = rotated ^ ((rotated>>20)&4095);
    ++calls;
    return uint32_t(state);
}

uint32_t Rules::creationMask() const
{
    if (mode==7) return difficulty<3 ? 64u<<difficulty : 0;
    return mode && mode<=6 ? 1u<<(mode-1) : 0;
}
uint32_t Rules::spawnMask() const
{
    return (flags&32) && challenge<2 ? 512 : creationMask();
}

bool Level::open(unsigned number, Rules settings, unsigned budget)
{
    static_assert(sizeof(Header)==60 && sizeof(Waypoint)==32 && sizeof(Connection)==8 &&
                  sizeof(Start)==12 && sizeof(PropLocation)==84 && sizeof(PickupLocation)==44);
    if (!number || number>28 || !settings.creationMask()) return false;
    const bool story = settings.mode==7 && number!=1;
    char path[64];
    std::snprintf(path,sizeof path,"D:\\levels\\%c%u.xlv",story?'s':'a',number);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
    if (!f || std::fseek(f.get(),0,SEEK_END)) return false;
    long size = std::ftell(f.get());
    if (size<long(sizeof(Header)) || unsigned(size)>budget || std::fseek(f.get(),0,SEEK_SET))
        return false;
    memory.reset();
    header = nullptr;
    located = false;
    bytes = 0;
    std::unique_ptr<uint8_t[]> data(new(std::nothrow) uint8_t[size]);
    if (!data || std::fread(data.get(),1,size,f.get())!=unsigned(size)) return false;
    auto *h = reinterpret_cast<Header *>(data.get());
    if (std::memcmp(h->magic,"XLV1",4) || h->level!=number || h->story!=story ||
        h->nodes>65535 || h->starts>256 ||
        sizeof(Header)+uint64_t(h->nodes)*sizeof(Waypoint)+uint64_t(h->arcs)*sizeof(Connection)+
        uint64_t(h->starts)*sizeof(Start)+uint64_t(h->props)*sizeof(PropLocation)+
        uint64_t(h->pickups)*sizeof(PickupLocation)!=unsigned(size)) return false;
    auto *points = reinterpret_cast<Waypoint *>(h+1);
    auto *links = reinterpret_cast<Connection *>(points+h->nodes);
    auto *places = reinterpret_cast<Start *>(links+h->arcs);
    auto *objects = reinterpret_cast<PropLocation *>(places+h->starts);
    auto *items = reinterpret_cast<PickupLocation *>(objects+h->props);
    for (unsigned i=0; i<h->nodes; ++i)
        if (points[i].first>h->arcs || points[i].neighbors>h->arcs-points[i].first) return false;
    for (unsigned i=0; i<h->arcs; ++i) if (links[i].to>=h->nodes) return false;
    for (unsigned i=0; i<h->starts; ++i) if (places[i].waypoint>=h->nodes) return false;
    for (unsigned i=0; i<h->props; ++i) if (objects[i].asset[47]) return false;
    for (unsigned i=0; i<h->pickups; ++i) if (items[i].waypoint>=h->nodes) return false;
    std::snprintf(geometry,sizeof geometry,"bg/level%u/level%u.raw",number,number);
    memory.swap(data);
    header=h;
    nodes=points;
    arcs=links;
    starts=places;
    props=objects;
    pickups=items;
    rules=settings;
    bytes=unsigned(size);
    return true;
}

bool Level::locate(const World &world)
{
    if (!header || !world.graph().size()) return false;
    if (located) return true;
    for (unsigned i=0; i<header->nodes; ++i) {
        Waypoint &w = nodes[i];
        if (!(w.flags&1)) continue;
        const auto surface = world.groundAt({w.position.x,w.position.y+1.25f,w.position.z},0xffff);
        if (surface.room) w.position.y = surface.height+0.01f;
    }
    located = true;
    return true;
}

int Level::lookup(unsigned reference) const
{
    for (unsigned i=0; i<waypointCount(); ++i)
        if (nodes[i].reference==reference) return int(i);
    return -1;
}

int Level::nearest(Point point, float exclusionRadius) const
{
    const float minimum = exclusionRadius>0 ? exclusionRadius*exclusionRadius+0.01f : 0;
    float best = FLT_MAX;
    int index = -1;
    for (unsigned i=0; i<waypointCount(); ++i) {
        const Point p = nodes[i].position;
        const float x=p.x-point.x, y=p.y-point.y, z=p.z-point.z;
        const float distance = x*x+y*y+z*z;
        if (distance>=minimum && distance<best) {
            best = distance;
            index = int(i);
        }
    }
    return index;
}

int Level::choose(const SpawnRequest &request, const int *occupied, unsigned count, Random &rng) const
{
    if (!located || !header->nodes || (count && !occupied)) return -1;
    if (!request.ai && rules.mode==7) {
        unsigned order = request.slot;
        for (unsigned i=0; i<header->starts; ++i)
            if ((starts[i].modes & rules.creationMask()) && order--==0)
                return int(starts[i].waypoint);
        return -1;
    }
    if (!request.ai && (rules.flags&32) && request.challengeRef>=0) {
        const int index = lookup(unsigned(request.challengeRef));
        if (index>=0) return index;
    }
    if (!header->starts) {
        const unsigned index = unsigned(float(header->nodes)*(float(rng.next())*0x1p-32f));
        return int(index<header->nodes ? index : header->nodes-1);
    }
    unsigned required = request.ai ? 1 : 2;
    if ((rules.flags&0x20001)==1) required |= 1u<<((request.team+1)&31);
    unsigned available = 0;
    uint16_t candidate[256];
    for (unsigned i=0; i<header->starts; ++i) {
        const Start &s = starts[i];
        if ((s.modes & rules.spawnMask()) && (s.roles & required)==required)
            candidate[available++] = uint16_t(s.waypoint);
    }
    if (!available) return int(rng.next()%header->nodes);
    const unsigned first = rng.next()%available;
    unsigned index = first;
    do {
        int spot = candidate[index];
        bool free = true;
        for (unsigned i=0; i<count; ++i)
            if (occupied[i]==spot) { free=false; break; }
        if (free) return spot;
        if (++index==available) index=0;
    } while (index!=first);
    return candidate[rng.next()%available];
}

bool Level::playerStart(const World &world, int index, float height, float eyeInset,
                        PlayerStart &out) const
{
    if (!located || unsigned(index)>=header->nodes || !(height>eyeInset)) return false;
    const Waypoint &w = nodes[index];
    PlayerView view{};
    view.feet = view.eye = w.position;
    view.eye.y += height-eyeInset;
    view.yaw = w.yaw;
    view.room = world.roomAt(view.feet,height,0xffff);
    if (!view.room) return false;
    out = {view,nearest(view.feet)};
    return true;
}

bool Level::startLocal(const World &world, const SpawnRequest *requests, unsigned number,
                       Random &rng, LocalPlayers &players)
{
    if (!requests || !number || number>4 || (rules.mode==7 && number>2) || !locate(world))
        return false;
    LocalPlayers result{};
    Random sequence = rng;
    for (unsigned slot=0; slot<number; ++slot) {
        const auto &request = requests[slot];
        if (request.slot!=slot || request.ai) return false;
        const int index = choose(request,result.occupied,slot,sequence);
        PlayerStart start;
        // All 80 character definitions have this standing height and eye inset.
        if (!playerStart(world,index,1.8f,0.1f,start)) return false;
        result.views[slot] = start.view;
        result.occupied[slot] = start.waypoint;
    }
    result.count = number;
    players = result;
    rng = sequence;
    return true;
}

const PropLocation *Level::prop(unsigned i) const
{
    return i<propCount() && (props[i].modes&rules.creationMask()) ? props+i : nullptr;
}
const PickupLocation *Level::pickup(unsigned i) const
{
    return i<pickupCount() && (pickups[i].modes&rules.creationMask()) ? pickups+i : nullptr;
}
}
