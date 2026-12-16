#pragma once
#include "mesh.h"

namespace tsx {
struct Float4 { float x,y,z,w; };
struct Matrix { Float4 rows[4]; };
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
    bool fits(unsigned words) const { return end - cursor >= words; }
    bool reserve(unsigned words);
};

struct Geometry {
    static bool install(Commands &out);
    static bool setView(Commands &out, const View &view);
    static bool setPose(Commands &out, const View &view, const Joint *pose,
                        unsigned joints, const Part &part, const Matrix &lightColors);
    // The caller binds material, viewport and clip state in scene order.
    static bool draw(Commands &out, const Mesh &mesh, const Draw &draw);
};
}
