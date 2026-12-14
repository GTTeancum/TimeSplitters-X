// A registered draw can consume packed attributes before expansion.
// The snapshot belongs to one synchronous decode. It never contains a
// guest pointer. All VU readers outside the fast draw see canonical rows.
#pragma once
#include "vu1_native_xf.h"
#include "runtime/ps2_memory.h"
#if defined(PLATFORM_XBOX)
#include "runtime/gs/gs_frontend.h"
#endif

const ts_native_xf::Layout *vu1NativeDrawLayout(uint32_t pc);
bool vu1NativeConstantEntry(uint32_t pc, uint8_t *vuData, uint32_t top);

namespace ts_geometry
{
    // One live group, built during the only walk of its headers.
    struct StripPlan
    {
        static constexpr uint32_t mask = 0xf3ffc000u; // NREG, PRE, PRIM
        uint32_t tag;
        uint16_t vertices;
        uint8_t count;
        uint8_t oddStarts : 7 = 0; // count before applying the incoming winding
        uint8_t nonzeroQ : 1 = 0; // live rigid texture rows in this MSCAL only
        uint8_t codes[24]; // low 7 bits length, high bit parity of all preceding vertices
    };
    static_assert(sizeof(StripPlan) == 32);

    struct Plane
    {
        uint32_t cmd; // count is the live high-water mark (1..64), zero if clean
        unsigned count() const { return (cmd >> 16) & 255u; }
    };

    struct Bank
    {
        const ts_native_xf::Layout *layout;
        uint32_t top;
        Plane position, normal, color, bone;
        alignas(16) uint8_t xyz[64 * 12];
        alignas(16) uint8_t normals[64 * 12];
        alignas(16) uint8_t rgba[64 * 4];
        alignas(16) uint8_t indices[36 * 4];

        bool covers(unsigned vertices) const
        {
            return position.count() >= vertices && color.count() >= vertices &&
                   (!(layout->lit || layout->envMap) || normal.count() >= vertices) &&
                   (!layout->skinned || bone.count() >= vertices);
        }
    };

    struct Draw
    {
        const Bank *bank;
        void (*restore)(PS2Memory &);
        const StripPlan *plan = nullptr;
        bool emitted = false;
#if defined(PLATFORM_XBOX)
        GSMaterialSequence *sequence = nullptr;
        bool following = false;
#endif
    };

    // Only the registered program may consume a snapshot.
#if defined(PLATFORM_XBOX)
    extern const PS2Memory::Vu1NativeFn program;
    bool submit(uint32_t pc, uint32_t top, PS2Memory &memory, Draw &draw);
#endif
}
