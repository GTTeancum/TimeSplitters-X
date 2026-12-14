// The four NV2A arrays share the same vertex indices and segment fences.
// Colour bytes are R,G,B,A here. The planar vertex programs compensate
// for UB_D3D's B,G,R,A fetch before applying any lighting.
// Only the GPU reads the live ring. QA can redirect a cursor to cached RAM.
#pragma once
#include <cstdint>

// A range begins at a physical vertex index. A high bit in the code
// means the interleaved writer stored the first vertex twice. When a
// planar group needs that duplicate on an odd start, the backend uses
// an explicit index stream for the batch instead of these range words.
struct GSXfRange
{
    uint32_t first, prefix, count;

    GSXfRange(uint32_t slot, uint8_t code)
        : first(slot), prefix(code >> 7), count((code & 127u) + prefix) {}

    // NV097_DRAW_ARRAYS uses the high byte for count minus one.
    uint32_t bridge() const { return ((1u - prefix) << 24) | (first - 1u); }
    uint32_t strip() const { return ((count - 1u) << 24) | first; }
};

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
