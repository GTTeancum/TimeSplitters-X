#pragma once
#include "mesh.h"

namespace tsx {
struct Float4 { float x,y,z,w; };
struct Matrix { Float4 rows[4]; };
struct ActorPalette {
    Float4 columns[54];
    Matrix directions;
    uint32_t call, generation;
    bool shared;
};
struct Joint {
    Matrix world;
    Matrix lightDirections;
};
struct View {
    Matrix projectionView;
    Float4 scale, bias;
};

// Reserve only between draws. A draw and its associated state changes
// must reach the hardware in the same committed span.
struct Commands {
    uint32_t *cursor, *end;
    class Display *owner = nullptr;
    uint32_t generation = 0;
    bool fits(unsigned words) const { return end - cursor >= words; }
    bool reserve(unsigned words);
};

struct Geometry {
    struct SpriteVertex { float x,y,z; uint32_t color; float u,v,q; };
    static bool overlay(Commands &out);
    static bool sprites(Commands &out, const SpriteVertex *vertices, unsigned count);
    static bool install(Commands &out);
    static bool linkDraws(Mesh &mesh);
    static bool setView(Commands &out, const View &view);
    static constexpr unsigned actorWords = 54*4 + 7*3 + 2*19;
    static bool setActor(Commands &out,ActorPalette &actor,const Matrix &colors);
    static bool setPose(Commands &out, Shader shader, const View &view, const Joint *pose,
                        unsigned joints, const Part &part, const Matrix &lightColors);
    // The caller binds material, viewport and clip state in scene order.
    static bool draw(Commands &out, const Mesh &mesh, const Draw &draw);
};
}
