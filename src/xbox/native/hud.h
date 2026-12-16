#pragma once
#include "display.h"

namespace tsx {
class Roster;
struct Hud;
struct Menu {
    const Textures *art;
    Hud *fonts;
    uint32_t logo[3];
    unsigned row, rows;
    char labels[10][48];
    const char *brief=nullptr;
    static bool paint(Commands &out, const Camera &camera, unsigned, void *context);
};
struct Hud {
    struct Glyph { uint8_t x,y,w,h; int8_t top,left,right,spacing; };
    struct Font { Glyph glyphs[96]; int8_t pairs[121]; };
    struct Status {
        float health = 1;
        unsigned scoreTicks = 0, damageTicks = 0;
        int score = 0;
    };
    Font fonts[4];
    Status status[4]{};
    uint32_t atlas[4]{}, icons[15]{}, spot = Textures::None;
    unsigned views = 0, quads = 0, batches = 0, glyphs = 0, textWords = 0;
    static const char *const assets[20];
    bool open(const Textures &textures);
    bool draw(Commands &out, const Camera &camera, unsigned slot, Roster &roster);
};
}
