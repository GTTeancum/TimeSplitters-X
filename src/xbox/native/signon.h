#pragma once
#include "controls.h"

namespace tsx {
struct Menu;

class SignOn {
    struct Profile {
        char name[16]{};
        uint8_t preset=0, invert=0, toggleAim=0, toggleCrouch=1;
    };
    struct Bank {
        uint32_t format=0x314e5354, generation=0;
        Profile entries[16]{};
        uint32_t checksum=0;
        uint32_t digest() const;
    } bank;
    enum Page { List, Edit, Remove, Ready, Settings };
    struct Seat {
        Page page=List;
        unsigned index=0, key=0;
        char name[16]{};
        const char *error=nullptr;
        Profile draft{};
    } seat[4];
    bool writable=false, dirty=false;
    bool taken(unsigned index) const;
    bool save();
    void input(Seat &s,unsigned buttons);
public:
    void load(bool mounted);
    void reset();
    bool tick(const Controllers &pads,const unsigned *ports,unsigned count,bool &cancel);
    void draw(Menu &menu,unsigned count) const;
    ControlProfile controls(unsigned player) const;
    unsigned preset(unsigned player) const;
    bool preferences(unsigned player,unsigned layout,bool invert,bool aim,bool crouch);
};
}
