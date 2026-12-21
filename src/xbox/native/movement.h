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
    float vertical = 0, reticleX = 0, reticleY = 0;
    float desiredX=0, desiredY=0;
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
    unsigned contacts = 0, landings = 0;
    void start(const World &world, const PlayerView &view);
    unsigned zoomChoice=~0u;
    float savedZoom=60;
    Sweep plan(PlayerView &view,const Pad &pad,const ControlProfile &controls,float ticks,
               unsigned choice,const EquipmentRule &weapon);
    void settle(const World &world,PlayerView &view,float ticks,Point next,const Ground &ground);
    static void resolvePlayers(const World &world,LocalPlayers &players,Movement (&moves)[4],
                               BodyPool &bodies,unsigned count,float ticks,
                               const Sweep (&intent)[4],unsigned moving);
};
}
