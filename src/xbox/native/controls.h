#pragma once
#include <cstdint>

struct _SDL_GameController;
namespace tsx {
enum Button : uint32_t {
    A=1, B=2, X=4, Y=8, White=16, Black=32, LeftTrigger=64, RightTrigger=128,
    LeftClick=256, RightClick=512, StartButton=1024, BackButton=2048,
    Up=4096, Down=8192, Left=16384, Right=32768
};
struct Pad {
    float lx, ly, rx, ry;
    uint32_t held, pressed, released;
    bool attached;
};
struct ControlProfile {
    unsigned port;
    uint32_t crouch = White, aim = LeftTrigger;
    bool invert = false, toggleAim = false, toggleCrouch = false;
    bool swapSticks = false, swapVertical = false, centre = false;
    uint32_t primary = RightTrigger, secondary = Black, reload = X;
    uint32_t previous = Left, next = Right;
    uint32_t interact = A;
};

class Controllers {
    _SDL_GameController *devices[4]{};
    Pad pads[4]{};
    bool initialized = false;
    bool resetRequested = false;
public:
    Controllers() = default;
    Controllers(const Controllers &) = delete;
    Controllers &operator=(const Controllers &) = delete;
    ~Controllers();
    bool open();
    void poll();
    bool dashboardRequested() const { return resetRequested; }
    const Pad &get(unsigned port) const { return pads[port]; }
};
}
