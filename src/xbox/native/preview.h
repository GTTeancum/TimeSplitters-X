#pragma once
#include "camera.h"
#include "motion.h"

namespace tsx {
struct Menu;
class Previews {
    struct Model {
        Mesh *mesh=nullptr;
        uint16_t clips[3]{}, voice=0, loops=0;
        float scale=1;
    } models[80]{};
    uint8_t silhouette[80]{};
    struct Seat {
        unsigned id=80, started=0;
        bool ready=false;
        unsigned lastAction=0, firstExit=0;
    } seats[4];
    Mesh *stage=nullptr;
    Mesh *guns[23]{};
    Mesh *props[10]{};
    unsigned propViews[3]{};
    unsigned armedViews=0,pairedViews=0,flashes=0;
    Textures art;
    MotionBank motion;
    Joint joints[32];
    ActorPalette palette{};
public:
    ~Previews();
    bool load(const unsigned *ids,unsigned count);
    unsigned rosterIcon(unsigned id) const { return silhouette[id]; }
    unsigned voice(unsigned id) const { return id<80 ? models[id].voice : 0; }
    bool draw(Commands &out,const Menu &menu);
};
}
