// Source-only A/B experiment for the Xbox transform stream. The shader input
// mask, format, ring index units and flat-shaded record order are shared by the
// production path and the independent CPU/RAM fetch verification.
#pragma once
#include "runtime/gs/gs_backend.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gs_xf_compact
{
    struct CompactVertex { uint32_t xyz[3], aux[3], color; };
    static_assert(sizeof(CompactVertex) == 28u && offsetof(CompactVertex, aux) == 12u &&
                  offsetof(CompactVertex, color) == 24u);
    inline CompactVertex compactFromFull(bool env, const GSXfVertex &v)
    {
        CompactVertex o;
        std::memcpy(o.xyz, &v.x, 12u);
        std::memcpy(o.aux, env ? &v.nx : &v.s, 12u);
        o.color = v.color;
        return o;
    }
    inline void fullFromCompact(bool env, GSXfVertex &v, const CompactVertex &p)
    {
        v = {};
        v.q = 1.0f;
        std::memcpy(&v.x, p.xyz, 12u);
        std::memcpy(env ? &v.nx : &v.s, p.aux, 12u);
        v.color = p.color;
    }

    constexpr bool mode(uint32_t vertexMode)
    {
        return vertexMode == 1 + GSXfConstants::Plain || vertexMode == 1 + GSXfConstants::EnvMap;
    }
    constexpr uint32_t stride(bool compact) { return compact ? sizeof(CompactVertex) : sizeof(GSXfVertex); }
    constexpr uint32_t ceilIndex(bool compact, uint32_t offset)
    {
        return compact ? (offset + sizeof(CompactVertex) - 1) / sizeof(CompactVertex)
                       : (offset + sizeof(GSXfVertex) - 1) / sizeof(GSXfVertex);
    }
    constexpr uint32_t floorIndex(bool compact, uint32_t offset)
    {
        return compact ? offset / sizeof(CompactVertex) : offset / sizeof(GSXfVertex);
    }
    inline void emitFlat(uint8_t *out, const GSXfVertex *v, uint32_t n, bool env)
    {
        auto store = [&](const GSXfVertex &s) {
            const auto record = compactFromFull(env, s);
            std::memcpy(out, &record, sizeof(record)); out += sizeof(record);
        };
        for (uint32_t i = 2; i < n; ++i) { store(v[i]); store(v[i - 2]); store(v[i - 1]); }
    }
}
