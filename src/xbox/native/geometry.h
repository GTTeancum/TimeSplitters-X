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

// The frame owns this span of the NV2A push buffer. A failed reservation
// leaves the cursor unchanged so the caller can submit and start a new span.
struct Commands {
    uint32_t *cursor, *end;
    bool fits(unsigned words) const { return end - cursor >= words; }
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
