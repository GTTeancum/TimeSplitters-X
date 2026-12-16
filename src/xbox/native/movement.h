#pragma once
#include "controls.h"
#include "level.h"

namespace tsx {
Point slide(const World &world, Point p, XZ delta, float ticks, unsigned &contacts, Actors actors);
struct Movement {
    float forward = 0, strafe = 0, eyeHeight = 1.7f, eyeOffset = 0;
    float vertical = 0, reticleX = 0, reticleY = 0;
    XZ momentum{};
    Ground floor{};
    bool crouching = false, aiming = false, falling = false, centring = false;
    unsigned contacts = 0, landings = 0;
    void start(const World &world, const PlayerView &view);
    void update(const World &world, PlayerView &view, const Pad &pad,
                const ControlProfile &controls, float ticks, Actors actors);
};
}
