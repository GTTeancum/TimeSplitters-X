// The four NV2A arrays share the same vertex indices and segment fences.
// Colour bytes are R,G,B,A here. The planar vertex programs compensate
// for UB_D3D's B,G,R,A fetch before applying any lighting.
// Only the GPU reads the live ring. QA can redirect a cursor to cached RAM.
#pragma once
#include <cstdint>

struct GSXfPlanes
{
    static constexpr uint32_t xyzOffset = 0, normalOffset = 12, texOffset = 24, colorOffset = 40, bytes = 44;
    uint8_t *xyz = nullptr, *normal = nullptr, *tex = nullptr, *color = nullptr;
    uint32_t written = 0;

    void bind(uint8_t *base, uint32_t capacity, uint32_t first)
    {
        xyz = base + 12u * first;
        normal = base + normalOffset * capacity + 12u * first;
        tex = base + texOffset * capacity + 16u * first;
        color = base + colorOffset * capacity + 4u * first;
        written = 0;
    }
};
