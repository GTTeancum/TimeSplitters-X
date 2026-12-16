#include "match.h"
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
namespace {
Bounds rotatedBounds(const LocalBounds &b, Point p, float c, float s)
{
    const float x = (b.minX+b.maxX)*0.5f, z = (b.minZ+b.maxZ)*0.5f;
    const float cx = p.x+c*x+s*z, cz = p.z-s*x+c*z;
    const float dx = (b.maxX-b.minX)*0.5f, dz = (b.maxZ-b.minZ)*0.5f;
    const float rx = std::abs(c)*dx+std::abs(s)*dz, rz = std::abs(s)*dx+std::abs(c)*dz;
    return {{cx-rx,p.y+b.minY,cz-rz,1},{cx+rx,p.y+b.maxY,cz+rz,1}};
}

Matrix objectLights(Matrix directions, float c, float s)
{
    const auto x = directions.rows[0], z = directions.rows[2];
    directions.rows[0] = {c*x.x-s*z.x,c*x.y-s*z.y,c*x.z-s*z.z,c*x.w-s*z.w};
    directions.rows[2] = {s*x.x+c*z.x,s*x.y+c*z.y,s*x.z+c*z.z,s*x.w+c*z.w};
    return directions;
}
}

bool Match::place(unsigned index, Matrix *pose, const MatchSetup &setup)
{
    auto &entry = props[index];
    const auto &source = *entry.source;
    auto &item = items[index];
    const Mesh *mesh = world.model(item.model);
    if (!mesh) return false;
    const auto p = source.position;
    const float angle = source.yaw*0.017453292519943295f;
    const float c = std::cos(angle), s = std::sin(angle);
    const Matrix root{{{c,0,-s,0},{0,1,0,0},{s,0,c,0},{p.x,p.y,p.z,1}}};
    entry.pose = pose;
    auto *lights = mesh->lighting ? pose+mesh->jointCount : nullptr;
    for (unsigned i=0; i<mesh->jointCount; ++i) {
        pose[i] = root;
        if (lights) lights[i] = objectLights(setup.lightDirections,c,s);
    }
    const Bounds b = rotatedBounds(mesh->bounds(),p,c,s);
    item.object = {mesh,b,pose,lights,setup.lightColors,mesh->jointCount,15};
    item.rooms = entry.rooms;
    item.roomCount = 0;
    const Rooms &rooms = world.graph();
    for (unsigned id=1; id<=rooms.size() && item.roomCount<10; ++id) {
        const auto &r = rooms.get(id);
        if (b.upper.x<r.lower.x || b.upper.y<r.lower.y || b.upper.z<r.lower.z ||
            b.lower.x>r.upper.x || b.lower.y>r.upper.y || b.lower.z>r.upper.z) continue;
        entry.rooms[item.roomCount++] = uint16_t(id);
    }
    if (!item.roomCount) {
        const unsigned room = world.roomAt(p,0.1f,0xffff);
        if (!room) return false;
        entry.rooms[item.roomCount++] = uint16_t(room);
    }
    return true;
}

bool Match::load(Display &display, const MatchSetup &setup, Random &rng)
{
    if (!setup.players || setup.players>4 || setup.modelCount>65535 ||
        (setup.modelCount && !setup.models)) return false;
    display.drain();
    players = {};
    props.reset();
    items.reset();
    transforms.reset();
    propCount = capacity = 0;
    if (!level.open(setup.number,setup.rules,setup.levelBudget)) return false;
    for (unsigned i=0; i<level.propCount(); ++i) if (level.prop(i)) ++propCount;
    World::Limits limits = setup.dynamic;
    if (propCount>6553 || limits.instances>65535-propCount ||
        limits.links>65535-10*propCount) return false;
    capacity = limits.instances;
    limits.instances += propCount;
    limits.links += 10*propCount;
    props.reset(new(std::nothrow) Prop[propCount]);
    items.reset(new(std::nothrow) Placement[limits.instances]);
    std::unique_ptr<ModelRequest[]> list(new(std::nothrow) ModelRequest[setup.modelCount+propCount]);
    if ((propCount && !props) || (limits.instances && !items) ||
        ((setup.modelCount || propCount) && !list)) return false;
    // Preserve roster model indices. Reuse the same GPU allocation for every
    // repeated placement, including models already selected by the roster.
    unsigned models = setup.modelCount;
    for (unsigned i=0; i<models; ++i) {
        if (!setup.models[i].name) return false;
        list[i] = {setup.models[i].name,setup.models[i].room};
    }
    unsigned slot = 0;
    for (unsigned i=0; i<level.propCount(); ++i) {
        const auto *p = level.prop(i);
        if (!p) continue;
        unsigned id = 0;
        while (id<models && (list[id].room || std::strcmp(list[id].name,p->asset))) ++id;
        if (id==models) list[models++] = {p->asset,0};
        ++list[id].placed;
        props[slot].source = p;
        items[slot++].model = id;
    }
    if (!world.loadAfterFence(level.background(),list.get(),models,setup.effects,
                              setup.effectCount,limits)) return false;
    list.reset();
    unsigned matrices = 0;
    for (unsigned i=0; i<propCount; ++i) {
        const Mesh *mesh = world.model(items[i].model);
        if (!mesh) return false;
        matrices += mesh->jointCount*(mesh->lighting ? 2u : 1u);
    }
    transforms.reset(new(std::nothrow) Matrix[matrices]);
    if (matrices && !transforms) return false;
    Matrix *pose = transforms.get();
    for (unsigned i=0; i<propCount; ++i) {
        if (!place(i,pose,setup)) return false;
        const auto &obj = items[i].object;
        pose += obj.jointCount*(obj.lightDirections ? 2u : 1u);
    }
    return level.startLocal(world,setup.local,setup.players,rng,players);
}

bool Match::render(Display &display, const Placement *dynamic, unsigned count,
                   const Pass &solid, const Pass &transparent, uint32_t clearColor,
                   uint32_t gameFrame, uint32_t tick, Display::Overlay overlay, void *context)
{
    if (!players.count || count>capacity || (count && !dynamic)) return false;
    for (unsigned i=0; i<count; ++i) items[propCount+i] = dynamic[i];
    return display.renderPlayers(world,players.views,players.count,items.get(),propCount+count,
                                 solid,transparent,clearColor,gameFrame,tick,overlay,context);
}
}
