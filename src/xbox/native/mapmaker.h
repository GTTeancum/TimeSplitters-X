#pragma once
#include <stdint.h>

namespace tsx {
struct MapMaker {
    struct Shape {
        uint8_t width, depth, height, cells[243];
    } shapes[21][4];
    struct Header {
        char name[32], description[128];
        uint32_t modes;
        uint16_t theme, tune, count, items;
    } maps[10], pending{};
    char draft[128]{};
    unsigned key=0;
    bool lower=false;
    void editText(unsigned buttons);
    struct Tile {
        int8_t x, y, z;
        uint8_t type, rotation, pulse, phase, reserved;
        uint16_t start, count;
        uint32_t light;
    };
    struct Item { int16_t kind; uint16_t location; };
    struct Layout {
        Header info;
        Tile tiles[220];
        Item items[2048];
    } active{}, undo{}, scratch{};
    uint16_t costs[21];
    struct Marker { uint32_t ref; float x,y,z,yaw; } markers[2048];
    struct Points { const Marker *data; unsigned count; } points[5][21];
    struct ItemType { char name[24]; uint32_t group,color; int32_t model; } kinds[20];
    struct Tune { unsigned id; char name[24]; } tunes[24];
    char themes[5][24];
    unsigned limits[10];
    bool reached[220]{};
    unsigned reachedTiles=0,reachedItems=0;
    unsigned marker=0,kind=0,field=0,theme=0,tune=0,color=0;
    unsigned pulse=0,phase=0;
    const char *lightName() const;
    bool readItems();
    bool supports(const Layout &layout,unsigned theme) const;
    bool groupSpace(unsigned group,int exclude,const Tile *copy) const;
    int itemAt(const Tile &tile,unsigned ref) const;
    void editItem(unsigned keys);
    void settings(unsigned keys);
    void light(unsigned keys);
    enum Mode { Browse, Edit, Place, Options, Confirm, Items, Light, Settings, Text, Routes } mode=Browse;
    enum Command { Resume, Undo, Clear, Save, Configure, CheckRoutes, Leave, Commands };
    unsigned option=0, slot=0, type=0, rotation=0;
    int cursorX=0, cursorZ=0, source=-1;
    bool moving=false, dirty=false, canUndo=false, occupied[10]{};
    bool writable[10]{};
    unsigned generations[10]{};
    const char *notice=nullptr;
    Tile ghost{};
    bool valid=false,selecting=false;
    static unsigned modes(const Layout &layout);
    unsigned cost(const Layout &layout) const;
    bool fits(const Layout &layout,const Tile &tile,int skip) const;
    int hit(int x,int y,int z) const;
    bool update(unsigned keys);
    bool save();
    bool readSlot(unsigned index,Layout &dest,unsigned &generation,bool *canWrite=nullptr);
    bool validate(const Layout &layout) const;
    void bounds();
    void backup();
    void remove(unsigned index);
    void place();
    void preview();
    long offsets[10];
    unsigned selected=0;
    int floor=0, lowest=0, highest=0, left=0, right=0, top=0, bottom=0;

    bool open();
    bool load(unsigned index);
};
}
