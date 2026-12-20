#pragma once
#include <stdint.h>

namespace tsx {
struct MapMaker {
    struct Shape {
        uint8_t width, depth, height, cells[243];
    } shapes[21][4];
    struct Header {
        char name[32], description[128];
        uint32_t cost;
        uint16_t theme, tune, count, items;
    } maps[10];
    struct Tile {
        int8_t x, y, z;
        uint8_t type, rotation, pulse, rate, reserved;
        uint16_t start, count;
        uint32_t light;
    } tiles[220];
    struct Item { int16_t kind; uint16_t location; } items[2048];
    long offsets[10];
    unsigned selected=0;
    int floor=0, lowest=0, highest=0, left=0, right=0, top=0, bottom=0;

    bool open();
    bool load(unsigned index);
};
}
