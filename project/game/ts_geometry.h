// A registered draw can consume packed attributes before expansion.
// The snapshot belongs to one synchronous replay. It never contains a
// guest pointer. All VU readers outside the fast draw see canonical rows.
#pragma once
#include "vu1_native_xf.h"
#include "runtime/ps2_memory.h"

const ts_native_xf::Layout *vu1NativeDrawLayout(uint32_t pc);

namespace ts_geometry
{
    struct Plane
    {
        uint32_t cmd; // count is the live high-water mark (1..64), zero if clean
        unsigned count() const { return (cmd >> 16) & 255u; }
    };

    struct Bank
    {
        const ts_native_xf::Layout *layout;
        uint32_t top;
        Plane position, normal, color;
        // The last SSE load may read the padding but never a guest byte
        // past the supplied span. Only the first three components survive.
        alignas(16) uint8_t xyz[64 * 12 + 16];
        alignas(16) uint8_t normals[64 * 12 + 16];
        alignas(16) uint8_t rgba[64 * 4];

        bool covers(unsigned vertices) const
        {
            return position.count() >= vertices && color.count() >= vertices &&
                   (!(layout->lit || layout->envMap) || normal.count() >= vertices);
        }
    };

    struct Draw
    {
        const Bank *bank;
        void (*restore)(PS2Memory &);
        bool emitted = false;
    };

    // Only the registered program may consume a snapshot.
#if defined(PLATFORM_XBOX)
    PS2Memory::Vu1NativeFn program();
    bool submit(uint32_t pc, uint32_t top, PS2Memory &memory, Draw &draw);
#endif
}
