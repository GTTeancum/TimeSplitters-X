#include "movement.h"
#include <algorithm>
#include <cmath>

namespace tsx {
namespace {
constexpr float radius = Body::radius, height = Body::height, step = 1.01f;
float axis(float v, float zone = 0.25f)
{
    if (v>zone) return (v-zone)/(1-zone);
    if (v<-zone) return (v+zone)/(1-zone);
    return 0;
}
float approach(float value, float target, float amount)
{
    return value+std::clamp(target-value,-amount,amount);
}
bool action(const Pad &pad, unsigned button, bool toggle, bool active)
{
    return toggle ? active!=bool(pad.pressed&button) : bool(pad.held&button);
}

struct PlayerMoves {
    const World &world;
    LocalPlayers &players;
    Movement (&moves)[4];
    BodyPool &bodies;
    float ticks;
    Point probes[4]{};
    unsigned pending=0;

    void finish(bool barrier)
    {
        if (!pending) return;
        Ground hits[4]{};
        world.collision().playerFloors(probes,hits,pending,barrier);
        for (;pending;pending&=pending-1) {
            const unsigned i=__builtin_ctz(pending);
            auto &view=players.views[i];
            moves[i].settle(world,view,ticks,bodies[i].feet,hits[i]);
            bodies.move(i,view.feet);
        }
    }
};

Point resolveSlide(const World &world, Sweep query,Contact hit,float ticks,unsigned &contacts,
                   Actors actors,SlidePath &path,PlayerMoves *players=nullptr)
{
    path.count=0;
    Point &p=query.feet;
    XZ &delta=query.delta;
    for (unsigned pass=0; pass<3; ++pass) {
        if (pass) hit=world.sweep(query);
        const float travel=std::sqrt(delta.x*delta.x+delta.z*delta.z);
        const auto nearby=actors.candidates(query,travel);
        // The body grid uses X and Z only. Settling an earlier slot
        // changes its height but cannot invalidate this candidate set.
        if (players && (nearby.bits[0]&players->pending)) players->finish(true);
        actors.collide(query,hit,travel,nearby);
        if (hit.overlapping()) {
            const float push = 0.005f+(1-std::sqrt(hit.distanceSquared)/radius)*ticks*(4.f/60);
            p.x += hit.nearestNormal.x*push;
            p.z += hit.nearestNormal.z*push;
            const float inward = delta.x*hit.nearestNormal.x+delta.z*hit.nearestNormal.z;
            if (inward<0) {
                delta.x -= inward*hit.nearestNormal.x;
                delta.z -= inward*hit.nearestNormal.z;
            }
        }
        const Point from=p;
        p.x += delta.x*hit.fraction;
        p.z += delta.z*hit.fraction;
        if (world.glassLeft() && (from.x!=p.x || from.z!=p.z))
            path.segments[path.count++]={from,p};
        if (!hit.blocked()) break;
        ++contacts;
        const XZ normal = hit.impactNormal;
        p.x += normal.x*0.001f;
        p.z += normal.z*0.001f;
        const float inward = delta.x*normal.x+delta.z*normal.z;
        delta.x = (delta.x-normal.x*inward)*(1-hit.fraction);
        delta.z = (delta.z-normal.z*inward)*(1-hit.fraction);
        if (delta.x*delta.x+delta.z*delta.z<0.000001f) break;
    }
    return p;
}
}

Point slide(const World &world, Point p, XZ delta, float ticks, unsigned &contacts, Actors actors,
            SlidePath &path)
{
    const Sweep query{p,delta,radius,height,0xffff};
    return resolveSlide(world,query,world.sweep(query),ticks,contacts,actors,path);
}

void Movement::start(const World &world, const PlayerView &view)
{
    *this = {};
    floor = world.groundAt({view.feet.x,view.feet.y+step,view.feet.z},0xffff);
    falling = !floor.room;
}

Sweep Movement::plan(PlayerView &view,const Pad &pad,const ControlProfile &controls,float ticks,
                     unsigned choice,const EquipmentRule &weapon)
{
    crouching = action(pad,controls.crouch,controls.toggleCrouch,crouching);
    const bool wasAiming=aiming;
    aiming = action(pad,controls.aim,controls.toggleAim,aiming);
    const bool changed=zoomChoice!=choice;
    if (changed) {
        zoomChoice=choice;
        savedZoom=weapon.zoom;
    } else if (wasAiming && !aiming) savedZoom=view.targetFov;
    if (!aiming) view.targetFov=60;
    else {
        if (!wasAiming || changed) view.targetFov=savedZoom;
        const int step=int(bool(pad.held&controls.zoomOut))-int(bool(pad.held&controls.zoomIn));
        view.targetFov=std::clamp(view.targetFov+step*ticks,weapon.minFov,60.f);
    }
    view.advanceZoom(ticks);
    const auto &layout=aiming ? controls.sight : controls.normal;
    auto read=[&](StickAxis id) {
        switch (id) {
            case StickAxis::LeftX: return pad.lx;
            case StickAxis::LeftY: return pad.ly;
            case StickAxis::RightX: return pad.rx;
            case StickAxis::RightY: return pad.ry;
        }
        return 0.f;
    };
    const float moveX=read(layout.strafe),moveY=read(layout.forward);
    const float lookX=read(layout.yaw),lookY=read(layout.pitch)*(controls.invert ? -1.f : 1.f);
    const float speed = crouching ? 0.75f : 1.f;
    const float target = axis(moveY)*speed;
    float yaw = -axis(lookX), pitch = axis(axis(lookY),0.5f);
    float crossX = -yaw*0.33f, crossY = -axis(lookY)*0.33f;
    if (aiming) {
        crossX = lookX*std::abs(lookX);
        crossY = -lookY*std::abs(lookY);
        yaw = -axis(crossX,0.5f);
        pitch = -axis(crossY,0.5f);
    }
    desiredX=crossX;
    desiredY=crossY;
    reticleX += (crossX-reticleX)*0.2f*ticks;
    reticleY += (crossY-reticleY)*0.2f*ticks;
    const float zoom = view.fov/60.f;
    view.yaw += yaw*(200.f/60)*speed*ticks*zoom;
    if (view.yaw<0) view.yaw += 360;
    if (view.yaw>=360) view.yaw -= 360;
    if (pitch!=0 || !target || !controls.centre) centring = false;
    else if (std::abs(target)>0.75f) centring = true;
    if (centring) view.pitch *= 1-0.05f*ticks;
    else view.pitch = std::clamp(view.pitch+pitch*(100.f/60)*ticks*zoom,-50.f,50.f);
    eyeHeight += 0.4f*std::clamp((crouching ? 1.3f : 1.7f)-eyeHeight,
                                 -ticks*(16.f/60),ticks*(16.f/60));

    forward = approach(forward,target,ticks*(5.f/60));
    strafe = approach(strafe,axis(moveX)*speed,ticks*(8.f/60));
    const float angle = view.yaw*0.017453292519943295f;
    const float s = std::sin(angle), c = std::cos(angle);
    if (!falling) {
        const float f = forward*(8.f/60), r = strafe*(7.f/60);
        momentum = {s*f-c*r,c*f+s*r};
        if (floor.flags&2) {
            const auto n = floor.normal;
            const float len = std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
            if (len>0 && n.y<0.85f*len)
                momentum = {n.x*(8.f/60)/len,n.z*(8.f/60)/len};
        }
    }
    return {view.feet,{momentum.x*ticks,momentum.z*ticks},radius,height,0xffff};
}

void Movement::resolvePlayers(const World &world,LocalPlayers &players,Movement (&moves)[4],
                              BodyPool &bodies,unsigned count,float ticks,
                              const Sweep (&intent)[4],unsigned moving)
{
    Contact terrain[4]{};
    world.collision().sweepPlayers(intent,terrain,moving);
    PlayerMoves group{world,players,moves,bodies,ticks};
    for (unsigned bits=moving;bits;bits&=bits-1) {
        const unsigned i=__builtin_ctz(bits);
        auto &m=moves[i];
        const Point next=resolveSlide(world,intent[i],terrain[i],ticks,m.contacts,
                                      {bodies,count,i},m.path,&group);
        // Publish the horizontal result immediately, including any slide.
        // Vertical resolution can wait until another player needs it.
        bodies.move(i,next);
        group.probes[i]={next.x,intent[i].feet.y+step,next.z};
        group.pending|=1u<<i;
    }
    group.finish(false);
}

void Movement::settle(const World &world,PlayerView &view,float ticks,Point next,const Ground &ground)
{
    const Point old=view.feet;
    if (falling) vertical = std::max(-0.6f,vertical-0.01f*ticks);
    next.y += (falling ? vertical : -0.02f)*ticks;
    if (ground.room && (ground.height>=next.y ||
        (!falling && floor.room && std::abs(floor.height-ground.height)<=step))) {
        if (falling) ++landings;
        else eyeOffset += old.y-ground.height;
        next.y = ground.height;
        view.room = ground.room;
        falling = false;
    } else {
        view.room = world.graph().follow(view.room,old,{next.x-old.x,next.y-old.y,next.z-old.z});
        if (!falling) vertical = 0;
        falling = true;
    }
    floor = ground;
    if (falling) eyeOffset *= 0.8f;
    else if (vertical<0 || eyeOffset<0) {
        vertical = std::max(-0.3f,vertical)+0.03f*ticks;
        eyeOffset = std::clamp(eyeOffset+vertical*ticks,0.3f-eyeHeight,0.f);
        if (!eyeOffset && vertical>0) vertical = 0;
    } else {
        eyeOffset = std::max(0.f,eyeOffset-0.03f*ticks);
        vertical = 0;
    }
    view.feet = next;
    view.eye = {next.x,next.y+eyeHeight+eyeOffset,next.z};
}
}
