#pragma once
#include "controls.h"
#include "level.h"

namespace tsx {
struct SlidePath {
    struct Segment { Point from,to; };
    Segment segments[3];
    unsigned count=0;
};
Point slide(const World &world, Point p, XZ delta, float ticks, unsigned &contacts, Actors actors,
            SlidePath &path);
struct Movement {
    SlidePath path{};
    float forward = 0, strafe = 0, eyeHeight = 1.7f, eyeOffset = 0;
    // playerTick keeps the stair correction independent of landing compression.
    float stepOffset=0,fallStart=0,landingStrength=0;
    unsigned stepChanges=0,landingImpulses=0;
    static constexpr float advanceStep(float offset,float base)
    {
        const float next=offset-offset*.25f;
        return base+next<.3f ? .3f-base : next;
    }
    static constexpr float landing(float drop)
    {
        return drop>=10 ? 1.f : drop>2 ? (drop-2)/12.f : 0.f;
    }
    float vertical = 0, reticleX = 0, reticleY = 0;
    float desiredX=0, desiredY=0;
    struct Sway {
        float horizontal=0, vertical=0, rate=1, pitchRate=1.3f, amplitude=1;
        constexpr void advance(float distanceSquared,float ticks) {
            horizontal+=rate*.5f*ticks;
            vertical+=pitchRate*.5f*ticks;
            if (horizontal>=360) horizontal=0;
            if (vertical>360) vertical=0;
            const float threshold=4*ticks/60;
            if (distanceSquared>threshold*threshold) {
                if (amplitude<1) amplitude+=.005f*ticks;
                if (rate<3) rate+=.005f*ticks;
            }
            if (amplitude>.5f) amplitude-=.001f*ticks;
            if (rate>1) rate-=.001f*ticks;
            pitchRate=rate*1.3f;
        }
    } sway{};
    Point lastFeet{};
    XZ momentum{};
    Ground floor{};
    bool crouching = false, aiming = false, falling = false;
    bool idleCrouch=false;
    static constexpr float approachEye(float height,float target,float ticks)
    {
        const float limit=ticks*(16.f/60);
        const float delta=target-height;
        return height+.4f*(delta>limit ? limit : delta<-limit ? -limit : delta);
    }
    enum class Lookahead : uint8_t { Idle, Manual, Returning };
    Lookahead lookahead=Lookahead::Idle;
    unsigned contacts = 0, landings = 0, smallMoves = 0, cornerStops = 0;
    void start(const World &world, const PlayerView &view);
    unsigned zoomChoice=~0u;
    float savedZoom=60;
    void plan(PlayerView &view,const Pad &pad,const ControlProfile &controls,float ticks,
               unsigned choice,const EquipmentRule &weapon);
    Sweep travel(const PlayerView &view,float ticks) const;
    void settle(const World &world,PlayerView &view,float ticks,Point next,const Ground &ground);
    static void resolvePlayers(const World &world,LocalPlayers &players,Movement (&moves)[4],
                               BodyPool &bodies,unsigned count,float ticks,
                               const Sweep (&intent)[4],unsigned moving);
};
}
