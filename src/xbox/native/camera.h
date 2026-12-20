#pragma once
#include "rooms.h"

namespace tsx {
// Logical edges are half-open in the game's 640 by 224 layout. Retain
// integer half-heights for the lower views and scale to display rows last.
struct GameWindow {
    int left, top, right, bottom;
    static GameWindow player(unsigned slot, unsigned players);
    static GameWindow menu(unsigned slot, unsigned players, bool header);
    Clip pixels() const;
    float aspect() const;
    static constexpr float sightRange=.8f;
    float screenY(float row) const;
};

struct PlayerView {
    Point feet{}, eye{};
    unsigned room = 0;
    float yaw = 0, pitch = 0, yawOffset = 0, pitchOffset = 0;
    float fov = 60, targetFov = 60;
    void advanceZoom(float gameTicks);
    Point direction() const;
    // Tangents at the limits of the movable sight in this viewport.
    struct SightPlane { float x,y; };
    SightPlane sightPlane(GameWindow window) const;
};

struct Lens {
    float verticalDegrees = 60, nearPlane = 0.15f, farPlane = 1000;
    bool project(Camera &out, GameWindow window, Point eye, Point target, Point up) const;
    static bool preview(Camera &out, unsigned slot, unsigned players, bool header,
                        Point eye, Point target, Point up);
private:
    bool projectWindow(Camera &out, GameWindow window, Clip clip, float aspect,
                       float verticalRadians, Point eye, Point target, Point up) const;
};

struct ViewSet {
    Camera cameras[4];
    RoomCamera origins[4];
    unsigned count = 0;
    bool prepare(const Rooms &rooms, const PlayerView *players, unsigned number);
};
}
