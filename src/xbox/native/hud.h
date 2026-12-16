#pragma once
#include "display.h"
#include <memory>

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
    struct Label {
        Float4 vertices[4*64];
        ConstantPacket packet{};
        unsigned count, font;
        int width;
        bool layout(const Hud &hud,const Textures &textures,unsigned index,const char *text);
    };
    struct Radar {
        struct Spot { float x,y; uint32_t color; };
        Spot spots[108];
        unsigned count;
    };
    struct Gameplay {
        Label rank,score,notice,paused,resume;
        Radar radar[4];
        struct Edge { float x,y; } ring[17];
    };
    std::unique_ptr<Gameplay> gameplay;
    unsigned frames=0, radarSources=0, radarDots=0, sharedLabels=0, labelReplays=0;
    bool ready=false;
    Status status[4]{};
    uint32_t atlas[4]{}, icons[15]{}, spot = Textures::None;
    unsigned views = 0, quads = 0, batches = 0, glyphs = 0, textWords = 0, materialCalls = 0;
    static const char *const assets[20];
    bool open(const Textures &textures);
    bool openGameplay(const Textures &textures);
    void prepare(Roster &roster);
    bool draw(Commands &out, const Camera &camera, unsigned slot, Roster &roster);
};
}
