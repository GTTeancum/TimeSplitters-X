#include "movement.h"
#include <algorithm>
#include <cmath>

namespace tsx {
namespace {
constexpr float radius = Body::radius, height = Body::height, step = 1.01f;
constexpr float readStick(const Pad &pad,StickAxis id)
{
    switch (id) {
        case StickAxis::LeftX: return pad.lx;
        case StickAxis::LeftY: return pad.ly;
        case StickAxis::RightX: return pad.rx;
        case StickAxis::RightY: return pad.ry;
    }
    return 0;
}

// playerTick samples the sight turn axis at 0x281444 before selecting
// the normal camera turn at 0x28197c. The former drives horizontal
// weapon motion at 0x281e18 and 0x281e54 when no target is tracked.
constexpr float hipSightX(const Pad &pad,const ControlProfile &controls)
{
    return stickAxis(readStick(pad,controls.sight.yaw))*.33f;
}
static_assert([] {
    ControlProfile profile{};
    Pad pad{};
    pad.lx=-1; pad.rx=1;
    for (auto turn:{StickAxis::LeftX,StickAxis::RightX})
        for (auto sight:{StickAxis::LeftX,StickAxis::RightX}) {
            profile.normal.yaw=turn;
            profile.sight.yaw=sight;
            if (hipSightX(pad,profile)!=(sight==StickAxis::LeftX ? -.33f : .33f)) return false;
        }
    pad.rx=.25f;
    return !hipSightX(pad,profile);
}());

// playerTick checks both filtered movement axes before acceleration.
constexpr float stanceHeight(bool crouch,bool idle)
{
    return !crouch ? 1.7f : idle ? .9f : 1.3f;
}
static_assert(stanceHeight(true,true)==.9f && stanceHeight(true,false)==1.3f &&
              stanceHeight(false,true)==1.7f && stickAxis(.25f)==0 && stickAxis(-.26f)<0);
static_assert(Movement::approachEye(1.7f,.9f,1)>1.59f &&
              Movement::approachEye(1.7f,.9f,1)<1.60f);
float approach(float value, float target, float amount)
{
    return value+std::clamp(target-value,-amount,amount);
}
constexpr bool action(const Pad &pad, unsigned button, bool toggle, bool active)
{
    return toggle ? active!=bool(pad.pressed&button) : bool(pad.held&button);
}

// playerTick enters aim on a new press. Crouch in hold mode instead
// follows the current button level. A held trigger carried through a
// respawn must not start a new sight session.
constexpr bool aimActive(const Pad &pad,unsigned button,bool toggle,bool active)
{
    if (pad.pressed&button) return !toggle || !active;
    // A menu can consume the release while simulation is paused.
    return active && (toggle || ((pad.held&button) && !(pad.released&button)));
}

using Lookahead=Movement::Lookahead;
// playerTick 0x282050..0x282294. Manual pitch while running locks out
// automatic centring until the longitudinal stick returns to neutral.
constexpr float advancePitch(Lookahead &state,float pitch,float input,float run,
                             float zoom,float ticks,bool enabled)
{
    if (state==Lookahead::Idle) {
        if (input!=0) {
            if (run!=0) state=Lookahead::Manual;
        } else if (run>.75f || run<-.75f) state=Lookahead::Returning;
    } else if (state==Lookahead::Manual) {
        if (run==0) state=Lookahead::Idle;
    } else if (input!=0) state=Lookahead::Manual;

    if (state==Lookahead::Returning && enabled) {
        pitch-=pitch*.05f*ticks;
        if (pitch>-.5f && pitch<.5f) state=Lookahead::Manual;
    } else pitch+=input*(100.f/60)*zoom*ticks;
    return std::clamp(pitch,-50.f,50.f);
}

static_assert([] {
    Pad pad{};
    pad.held=LeftTrigger;
    if (aimActive(pad,LeftTrigger,false,false) || !action(pad,LeftTrigger,false,false)) return false;
    pad.pressed=LeftTrigger;
    for (bool toggle:{false,true}) {
        if (!aimActive(pad,LeftTrigger,toggle,false)) return false;
        Pad repeat{};
        repeat.held=LeftTrigger;
        if (!aimActive(repeat,LeftTrigger,toggle,true)) return false;
        repeat.held=0;
        repeat.released=LeftTrigger;
        if (aimActive(repeat,LeftTrigger,toggle,true)!=toggle) return false;
        if (aimActive(pad,LeftTrigger,toggle,true)==toggle) return false;
    }
    return true;
}());
static_assert([] {
    for (float sign:{-1.f,1.f}) {
        Lookahead state=Lookahead::Idle;
        float pitch=20*sign;
        auto step=[&](float look,float run,bool enabled=true) {
            pitch=advancePitch(state,pitch,look,run,.6f,1,enabled);
        };
        step(0,.75f*sign);
        if (pitch!=20*sign || state!=Lookahead::Idle) return false;
        step(0,sign);
        if (pitch!=19*sign || state!=Lookahead::Returning) return false;
        step(0,0);
        if (state!=Lookahead::Returning || pitch*sign>=19) return false;
        step(sign,sign);
        const float chosen=pitch;
        for (unsigned i=0;i<60;++i) step(0,sign);
        if (pitch!=chosen || state!=Lookahead::Manual) return false;
        step(0,0);
        step(0,sign,false);
        if (pitch!=chosen) return false;
        for (unsigned i=0;i<120;++i) step(0,sign);
        if (state!=Lookahead::Manual || pitch*sign>=.5f || pitch*sign<.475f) return false;
        step(0,0);
        step(sign,sign);
        if (state!=Lookahead::Manual) return false;
    }
    return true;
}());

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

// moveTestDoSlide (0x27debc..0x27df54) tests the player's final
// horizontal displacement, including the separation from the wall.
// A third sweep uses a tighter cutoff unless two contact normals diverge.
constexpr float slideLimit(bool third,bool corner)
{
    return corner ? .0001f : third ? .000001f : .00001f;
}
constexpr bool differentWalls(XZ a,XZ b)
{
    return a.x*b.x+a.z*b.z<.9f;
}
static_assert(!differentWalls({1,0},{.9f,.43589f}) && differentWalls({1,0},{0,1}));
static_assert(.002f*.002f<slideLimit(false,false) && .002f*.002f>slideLimit(true,false) &&
              .008f*.008f<slideLimit(true,true) && .011f*.011f>slideLimit(false,true));

Point resolveSlide(const World &world, Sweep query,Contact hit,float ticks,unsigned &contacts,
                   Actors actors,SlidePath &path,PlayerMoves *players=nullptr,
                   Movement *player=nullptr)
{
    path.count=0;
    const Point start=query.feet;
    const XZ requested=query.delta;
    XZ firstNormal{};
    bool firstBlocked=false,third=false;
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
        if (!pass) {
            firstBlocked=hit.blocked();
            firstNormal=hit.impactNormal;
        }
        third=pass==2;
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
        if (!player) {
            if (delta.x*delta.x+delta.z*delta.z<.000001f) break;
            continue;
        }
        // Only follow a slide that advances along the requested direction.
        if (requested.x*delta.x+requested.z*delta.z<=0) break;
        if (pass==1) {
            const float length2=delta.x*delta.x+delta.z*delta.z;
            const float along=(start.x+requested.x-p.x)*delta.x+
                              (start.z+requested.z-p.z)*delta.z;
            if (along<=0 || length2<=0) break;
            const float scale=along/length2;
            delta={delta.x*scale,delta.z*scale};
        }
    }
    if (player) {
        const float dx=p.x-start.x,dz=p.z-start.z;
        const bool corner=firstBlocked && hit.blocked() && differentWalls(firstNormal,hit.impactNormal);
        if (dx*dx+dz*dz<slideLimit(third,corner)) {
            if (dx || dz) {
                ++player->smallMoves;
                player->cornerStops+=corner;
            }
            path.count=0;
            return start;
        }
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
    lastFeet=view.feet;
    floor = world.groundAt({view.feet.x,view.feet.y+step,view.feet.z},0xffff);
    fallStart=floor.height; // No previous floor at spawn means no landing pulse.
    falling = !floor.room;
}

static_assert([] {
    Movement::Sway s{};
    for (int i=0;i<600;++i) s.advance(0,1);
    if (s.amplitude>.5f || s.amplitude<.498f || s.rate!=1) return false;
    for (int i=0;i<600;++i) s.advance(.01f,1);
    if (s.amplitude<.999f || s.rate<2.999f) return false;
    s={359.5f,359.35f};
    s.advance(0,1);
    return s.horizontal==0 && s.vertical==360;
}());

void Movement::plan(PlayerView &view,const Pad &pad,const ControlProfile &controls,float ticks,
                     unsigned choice,const EquipmentRule &weapon)
{
    crouching = action(pad,controls.crouch,controls.toggleCrouch,crouching);
    const bool wasAiming=aiming;
    aiming = aimActive(pad,controls.aim,controls.toggleAim,aiming);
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
    const float moveX=readStick(pad,layout.strafe),moveY=readStick(pad,layout.forward);
    const float lookX=readStick(pad,layout.yaw),lookY=readStick(pad,layout.pitch)*(controls.invert ? -1.f : 1.f);
    const float speed = crouching ? 0.75f : 1.f;
    const float run=stickAxis(moveY),side=stickAxis(moveX);
    const float target = run*speed;
    idleCrouch=crouching && !run && !side;
    float yaw = -stickAxis(lookX), pitch = stickAxis(stickAxis(lookY),0.5f);
    float crossX = hipSightX(pad,controls), crossY = -stickAxis(lookY)*0.33f;
    if (aiming) {
        crossX = lookX*std::abs(lookX);
        crossY = -lookY*std::abs(lookY);
        yaw = -stickAxis(crossX,0.5f);
        pitch = -stickAxis(crossY,0.5f);
    }
    // playerTick 0x2821ac and 0x28226c use 200/60 and 100/60.
    // Scale only manual motion after the original dead zones. Keep
    // movement, automatic centring and the outer aim range intact.
    const float gain=controls.look.gain(aiming);
    yaw*=gain;
    pitch*=gain;
    if (aiming) {
        crossX*=gain+(1-gain)*std::abs(crossX);
        crossY*=gain+(1-gain)*std::abs(crossY);
    }
    desiredX=crossX;
    desiredY=crossY;
    reticleX += (crossX-reticleX)*0.2f*ticks;
    reticleY += (crossY-reticleY)*0.2f*ticks;
    const float zoom = view.fov/60.f;
    view.yaw += yaw*(200.f/60)*speed*ticks*zoom;
    if (view.yaw<0) view.yaw += 360;
    if (view.yaw>=360) view.yaw -= 360;
    view.pitch=advancePitch(lookahead,view.pitch,pitch,target,zoom,ticks,controls.centre);
    // playerTick samples the preceding resolved displacement, including falls.
    // Keep the base angles independent so neither motion nor aim accumulates drift.
    const float dx=view.feet.x-lastFeet.x,dy=view.feet.y-lastFeet.y,dz=view.feet.z-lastFeet.z;
    lastFeet=view.feet;
    sway.advance(dx*dx+dy*dy+dz*dz,ticks);
    constexpr float radians=3.14159265f/180;
    view.yawOffset=.5f*sway.amplitude*std::sin(sway.horizontal*radians);
    view.pitchOffset=sway.amplitude*std::sin(sway.vertical*radians);
    eyeHeight=approachEye(eyeHeight,stanceHeight(crouching,idleCrouch),ticks);

    forward = approach(forward,target,ticks*(5.f/60));
    strafe = approach(strafe,side*speed,ticks*(8.f/60));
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
}

// The original player update computes the new speed and heading once
// for the whole input record (0x282898..0x282924). Sweep that velocity
// one physics tick at a time so moving bodies still share a clock.
Sweep Movement::travel(const PlayerView &view,float ticks) const
{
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
                                      {bodies,count,i},m.path,&group,&m);
        // Publish the horizontal result immediately, including any slide.
        // Vertical resolution can wait until another player needs it.
        bodies.move(i,next);
        group.probes[i]={next.x,intent[i].feet.y+step,next.z};
        group.pending|=1u<<i;
    }
    group.finish(false);
}

static_assert([] {
    float offset=Movement::advanceStep(-.5f,1.7f);
    if (offset!=-.375f || Movement::advanceStep(offset,1.7f)!=-.28125f) return false;
    if (Movement::advanceStep(.5f,1.7f)!=.375f || Movement::advanceStep(-1,.8f)!=.3f-.8f) return false;
    return Movement::landing(-1)==0 && Movement::landing(2)==0 && Movement::landing(5)==.25f &&
           Movement::landing(9.99f)<.67f && Movement::landing(10)==1 && Movement::landing(15)==1;
}());

void Movement::settle(const World &world,PlayerView &view,float ticks,Point next,const Ground &ground)
{
    const Point old=view.feet;
    const bool airborne=falling;
    if (falling) vertical = std::max(-0.6f,vertical-0.01f*ticks);
    next.y += (falling ? vertical : -0.02f)*ticks;
    if (ground.room && (ground.height>=next.y ||
        (!falling && floor.room && std::abs(floor.height-ground.height)<=step))) {
        if (falling) {
            ++landings;
            landingStrength=landing(fallStart-ground.height);
            if (landingStrength>0) ++landingImpulses;
        } else if (floor.room && floor.height!=ground.height) {
            stepOffset+=floor.height-ground.height;
            ++stepChanges;
        }
        next.y = ground.height;
        view.room = ground.room;
        falling = false;
    } else {
        view.room = world.graph().follow(view.room,old,{next.x-old.x,next.y-old.y,next.z-old.z});
        if (!falling) {
            fallStart=floor.height;
            vertical=0;
        }
        falling = true;
    }
    floor = ground;
    // The landing frame still uses the airborne update. Compression
    // starts on the next grounded tick with the retained fall velocity.
    if (airborne || falling) eyeOffset *= 0.8f;
    else if (vertical<0 || eyeOffset<0) {
        vertical = std::max(-0.3f,vertical)+0.03f*ticks;
        eyeOffset = std::clamp(eyeOffset+vertical*ticks,0.3f-eyeHeight,0.f);
        if (!eyeOffset && vertical>0) vertical = 0;
    } else {
        eyeOffset = std::max(0.f,eyeOffset-0.03f*ticks);
        vertical = 0;
    }
    view.feet = next;
    stepOffset=advanceStep(stepOffset,eyeHeight+eyeOffset);
    view.eye = {next.x,next.y+eyeHeight+eyeOffset+stepOffset,next.z};
}
}
