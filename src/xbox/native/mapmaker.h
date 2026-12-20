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
    } maps[10];
    struct Tile {
        int8_t x, y, z;
        uint8_t type, rotation, pulse, rate, reserved;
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
    enum Mode { Browse, Edit, Place, Options, Confirm } mode=Browse;
    enum Command { Resume, Undo, Clear, Save, Leave, Commands };
    unsigned option=0, slot=0, type=0, rotation=0;
    int cursorX=0, cursorZ=0, source=-1;
    bool moving=false, dirty=false, canUndo=false, occupied[10]{};
    const char *notice=nullptr;
    Tile ghost{};
    bool valid=false;
    static unsigned modes(const Layout &layout);
    unsigned cost(const Layout &layout) const;
    bool fits(const Layout &layout,const Tile &tile,int skip) const;
    int hit(int x,int y,int z) const;
    bool update(unsigned keys);
    bool save();
    bool readSlot(unsigned index,Layout &dest,unsigned &generation);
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
