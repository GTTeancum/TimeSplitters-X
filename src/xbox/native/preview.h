#pragma once
#include "camera.h"
#include "motion.h"

namespace tsx {
struct Menu;
class Previews {
    struct Model {
        Mesh *mesh=nullptr;
        uint16_t clips[3]{};
        float scale=1;
    } models[80]{};
    struct Seat {
        unsigned id=80, changed=0, started=0;
        bool ready=false;
    } seats[4];
    Textures art;
    MotionBank motion;
    Joint joints[32];
    ActorPalette palette{};
public:
    ~Previews();
    bool load(const unsigned *ids,unsigned count);
    bool draw(Commands &out,const Menu &menu);
};
}
