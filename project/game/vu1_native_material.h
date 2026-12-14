// The native VU1 program's materials and transform constants
// (src/xbox/PUSH-BC-PLAN.md W0-C; section 6, I-3 and I-4; handed to B-GS's
// M4.1 for the material table): the render-state block of a draw batch
// decoded once into the GS front end's register writes and found again by
// its bytes (materialFor), and the renderer's transform constants copied
// from the VU1 constant rows only after one was written (transformConstants).
// Moved verbatim from vu1_native_ts.cpp; the vector maths and VU1 row loads
// the draw path and the constant entries share are here too.
#pragma once

#include "runtime/ps2_vu1_watch.h"
#include "runtime/gs/gs_frontend.h"
#include "ts_material.h" // the material table's ids (M4.1 phase 1)
#include "vu1_native_xf.h"

#if defined(PLATFORM_XBOX)
#include "../../src/xbox/gs_nv2a_backend.h" // status counters
#include "runtime/ps2_render_counters.h"
#define TS_NATIVE_STAT(expr) (expr)
// TS_NATIVE_DRAW_SELFCHECK 1: the first TS_NATIVE_DRAW_SELFCHECK_RUNS draw
// runs on the renderer's path (one in TS_NATIVE_DRAW_SELFCHECK_EVERY) also
// take the old one and compare what reaches the GS and the renderer: the
// render-state block processed again as a GIF packet over the applied one
// (it must change no register and no CLUT), the transform constants copied
// afresh from VU1 memory, the renderer's full texture lookup and constant
// rebuild, and its window clip (the run's GS scissor, which the run's state
// carries like every draw's, mapped afresh). Differences count in drawdiff=
// (status block), the first few are logged, and the old path's result is the
// one used. (The runs and the sampling: vu1_native_draw.h.)
#ifndef TS_NATIVE_DRAW_SELFCHECK
#define TS_NATIVE_DRAW_SELFCHECK 0
#endif
#include <iostream>
#else
#define TS_NATIVE_STAT(expr) ((void)0)
#undef TS_NATIVE_DRAW_SELFCHECK // (the renderer's path is the Xbox's)
#define TS_NATIVE_DRAW_SELFCHECK 0
#endif
// TS_XF_DIRTY_ROWS 1: after a write to the watched VU1 rows only the rows
// written are copied into the transform constants, and the renderer is told
// which (nv2aXfConstantsChanged); 0: every row is copied again, as before.
#ifndef TS_XF_DIRTY_ROWS
#define TS_XF_DIRTY_ROWS 1
#endif
#if defined(PLATFORM_XBOX)
#define TS_XF_ROWS_CHANGED(serial, rows) nv2aXfConstantsChanged(serial, rows, (rows) != ~0ull)
#else
#define TS_XF_ROWS_CHANGED(serial, rows) ((void)0)
#endif

#include <cstddef>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ts_native_draw
{
    using ts_native_xf::kDataQwords;

    struct V4
    {
        float x, y, z, w;
    };
    struct Mat
    {
        V4 r[4];
    };

    // VU1 data rows (16 bytes each, wrapping at 1024) as vectors and matrices.
    inline V4 loadV(const uint8_t *d, uint32_t q)
    {
        V4 v;
        std::memcpy(&v, d + (q & (kDataQwords - 1u)) * 16u, 16);
        return v;
    }
    inline void loadI(const uint8_t *d, uint32_t q, uint32_t out[4]) { std::memcpy(out, d + (q & (kDataQwords - 1u)) * 16u, 16); }
    inline Mat loadM(const uint8_t *d, uint32_t q)
    {
        Mat m;
        for (uint32_t i = 0; i < 4; ++i)
            m.r[i] = loadV(d, q + i);
        return m;
    }
    // acc = r0*x + r1*y + r2*z + r3*w (the microprogram's mulax/madday/maddaz/maddw).
    inline V4 transform(const Mat &m, float x, float y, float z, float w)
    {
        V4 o;
        o.x = m.r[0].x * x + m.r[1].x * y + m.r[2].x * z + m.r[3].x * w;
        o.y = m.r[0].y * x + m.r[1].y * y + m.r[2].y * z + m.r[3].y * w;
        o.z = m.r[0].z * x + m.r[1].z * y + m.r[2].z * z + m.r[3].z * w;
        o.w = m.r[0].w * x + m.r[1].w * y + m.r[2].w * z + m.r[3].w * w;
        return o;
    }

#if TS_NATIVE_DRAW_SELFCHECK
    inline void noteDrawDiff(const char *what)
    {
        std::snprintf(g_nv2aTextureStats.drawDiffLast, sizeof(g_nv2aTextureStats.drawDiffLast), "%s", what);
        if (++g_nv2aTextureStats.drawDiffs <= 16u)
            std::cout << "[TS:drawcheck] run " << g_nv2aTextureStats.drawChecked << ": " << what << " differs" << std::endl;
    }
#endif

    // Render-state blocks (top+216: TEXFLUSH, TEX1, TEX0, MIPTBP1/2, CLAMP,
    // built once per texture by the game, emLoadTexture_0x2b7190) decoded
    // once into the GS front end's register writes, found again by their
    // bytes (two ways per set: a level has a few hundred). A run usually
    // repeats the block before it, else a texture seen before.
    constexpr uint32_t kMaterialSets = 128u;
    constexpr uint32_t kMaxMaterialBytes = (1u + GS::StateBlock::kMaxWrites) * 16u;
    struct Material
    {
        uint32_t size = 0; // block bytes (0: empty slot)
        uint8_t bytes[kMaxMaterialBytes];
        GS::StateBlock block;
    };

#if TS_GS_MATERIAL_TABLE
    // Raw packet cache. The bucket is only a hint. Recheck all live bytes
    // and the table generation even for a repeat of the previous draw.
    struct RecentMaterial
    {
        uint32_t size = 0, id = 0, insertedAt = 0;
        alignas(16) uint8_t bytes[kMaxMaterialBytes];
    };
    struct MaterialLookups
    {
        uint32_t repeat = 0, cached = 0, decoded = 0;
        uint32_t sets = 0, checks = 0, diffs = 0;
    };
    inline MaterialLookups g_materialLookups;
    // Each hint is just a table id. Neither the VU address nor the
    // texture base identifies a material. Check even the TEXFLUSH value
    // so that this agrees with the general material table's identity.
    inline const GSStateBlock *lookupTextureSet(GSMaterialTable &table, const uint8_t *packet, bool &found)
    {
        static uint32_t last = 0, hints[512][2]{};
        const uint64_t tex0 = gs_material::loadLE64(packet + 48);
        auto match = [&](uint32_t id) -> const GSStateBlock * {
            const auto *entry = table.entry(id);
            if (!entry || !entry->block.textureSet) return nullptr;
            const auto &b = entry->block;
            const auto *v = b.values;
            if (v[2] != tex0 || v[1] != gs_material::loadLE64(packet + 32) ||
                v[5] != gs_material::loadLE64(packet + 96) || v[0] != gs_material::loadLE64(packet + 16) ||
                v[3] != gs_material::loadLE64(packet + 64) || v[4] != gs_material::loadLE64(packet + 80))
                return nullptr;
            return &b;
        };

        found = true;
        const auto *hit = match(last);
        if (hit)
            ++g_materialLookups.repeat;
        else
        {
            const uint32_t hash = uint32_t(tex0) ^ std::rotl(uint32_t(tex0 >> 32), 13);
            auto &ways = hints[(hash * 2654435761u) >> 23];
            if (ways[0] != last) hit = match(ways[0]);
            if (!hit && ways[1] != last) hit = match(ways[1]);
            if (hit)
                ++g_materialLookups.cached;
            else
            {
                ++g_materialLookups.decoded;
                const uint32_t inserts = table.inserts();
                const auto *m = table.find(packet, 112);
                if (!m) return nullptr;
                hit = &m->block;
                found = inserts == table.inserts();
            }
            last = hit->serial;
            if (ways[0] != last)
            {
                ways[1] = ways[0];
                ways[0] = last;
            }
        }
#if TS_XBOX60_QA
        if ((++g_materialLookups.sets & 255u) == 1u)
        {
            ++g_materialLookups.checks;
            if (!table.check(hit->serial, packet, 112))
            {
                ++g_materialLookups.diffs;
                const auto *m = table.find(packet, 112);
                return m ? &m->block : nullptr;
            }
        }
#endif
        return hit;
    }

    inline const GSMaterial *matchMaterial(GSMaterialTable &table, const RecentMaterial &item,
                                           const uint8_t *bytes, uint32_t size)
    {
        // The slot generation has 23 bits. Expire the hint before an ID
        // can be reused, even across material-table resets.
        if (size != item.size || table.inserts() - item.insertedAt >= 0x7fffffu ||
            std::memcmp(item.bytes, bytes, size) != 0)
            return nullptr;
        return table.entry(item.id);
    }
#endif

    // The decoded block, or null when the block is not one GS::decodeStateBlock
    // takes (it then goes as a packet). `found`: it was decoded before.
    // (The table is this function's static: one for the program, whichever
    // translation unit calls.)
    inline const GS::StateBlock *materialFor(const uint8_t *block, uint32_t size, bool &found)
    {
#if TS_GS_MATERIAL_TABLE
        // M4.1 phase 1: the GS material table (runtime/gs/gs_material.h),
        // content-exact, shared with the GIF bulk path; the block's id is its
        // serial. The last block's bytes and id are kept to find a repeat
        // without decoding it (the id is checked still to be the entry's).
        // A material can alternate with another having the same texture
        // base or palette. Keep both candidates, evicting the older one.
        // Only uncommon layouts need the raw packet cache.
        static RecentMaterial recent[32][2];
        static uint8_t older[32];
        static RecentMaterial *last = nullptr;
        found = true;
        if (size > kMaxMaterialBytes || size < 32u)
            return nullptr;
        GSMaterialTable &table = gsMaterialTable();
        if (!g_materialLookups.diffs && gs_material::textureSetPacket(block, size))
            return lookupTextureSet(table, block, found);
        if (last)
            if (const GSMaterial *m = matchMaterial(table, *last, block, size))
            {
                ++g_materialLookups.repeat;
                return &m->block;
            }
        // Fold both halves of the A+D values, including texture base
        // and palette variations. All nonmatching blocks still go through
        // the normal GS decoder and its content-exact table.
        uint32_t hash = size;
        for (uint32_t i = 16; i + 8 <= size; i += 16)
        {
            uint32_t words[2];
            std::memcpy(words, block + i, sizeof(words));
            hash ^= words[0] ^ std::rotl(words[1], 13);
        }
        const unsigned set = (hash * 2654435761u) >> 27;
        for (unsigned way = 0; way < 2; ++way)
        {
            RecentMaterial &candidate = recent[set][way];
            if (&candidate != last)
                if (const GSMaterial *m = matchMaterial(table, candidate, block, size))
                {
                    ++g_materialLookups.cached;
                    last = &candidate;
                    older[set] = uint8_t(way ^ 1);
                    return &m->block;
                }
        }
        ++g_materialLookups.decoded;
        const uint32_t inserts = table.inserts();
        const GSMaterial *m = table.find(block, size);
        if (!m)
        {
            last = nullptr;
            return nullptr;
        }
        found = table.inserts() == inserts;
        RecentMaterial &item = recent[set][older[set]];
        older[set] ^= 1u;
        std::memcpy(item.bytes, block, size);
        item.size = size;
        item.id = m->id;
        item.insertedAt = table.inserts();
        last = &item;
        return &m->block;
#else
        static Material s_materials[kMaterialSets][2];
        static uint8_t s_older[kMaterialSets]; // the way to replace next
        static Material *s_last = nullptr;
        static uint32_t s_serial = 0;
        found = true;
        if (size > kMaxMaterialBytes)
            return nullptr;
        if (s_last && s_last->size == size && std::memcmp(s_last->bytes, block, size) == 0)
            return &s_last->block;
        uint32_t hash = 2166136261u;
        for (uint32_t i = 0; i < size; i += 4u)
        {
            uint32_t word;
            std::memcpy(&word, block + i, 4);
            hash = (hash ^ word) * 16777619u;
        }
        const uint32_t set = (hash ^ (hash >> 15)) % kMaterialSets;
        uint32_t way = 0;
        while (way < 2u && (s_materials[set][way].size != size || std::memcmp(s_materials[set][way].bytes, block, size) != 0))
            ++way;
        if (way == 2u)
        {
            found = false;
            GS::StateBlock decoded;
            if (!GS::decodeStateBlock(block, size, decoded))
                return nullptr;
            decoded.serial = ++s_serial ? s_serial : ++s_serial;
            way = s_older[set];
            Material &m = s_materials[set][way];
            m.size = size;
            std::memcpy(m.bytes, block, size);
            m.block = decoded;
        }
        s_older[set] = static_cast<uint8_t>(way ^ 1u);
        s_last = &s_materials[set][way];
        return &s_last->block;
#endif
    }

    inline void loadConstants(GSXfConstants &xc, const uint8_t *data)
    {
        std::memcpy(xc.mvp[0], data + 8u * 16u, 64);
        std::memcpy(xc.mvp[1], data + 12u * 16u, 64);
        std::memcpy(xc.mvp[2], data + 16u * 16u, 64);
        std::memcpy(xc.lightDir[0], data + 110u * 16u, 64);
        std::memcpy(xc.lightDir[1], data + 114u * 16u, 64);
        std::memcpy(xc.lightDir[2], data + 118u * 16u, 64);
        std::memcpy(xc.lightColour, data + 106u * 16u, 64);
        std::memcpy(xc.scale, data + 20u * 16u, 16);
        std::memcpy(xc.offset, data + 21u * 16u, 16);
        std::memcpy(xc.model, data + 4u * 16u, 48);
    }

#if TS_XF_DIRTY_ROWS
    // The VU1 row each transform-constant row is copied from (GSXfConstants
    // as 33 rows of four floats, in loadConstants' order: mvp, lightDir,
    // lightColour, scale, offset, model).
    constexpr uint8_t kXfSourceRow[33] = {8,   9,   10,  11,  12,  13,  14,  15,  16,  17,  18,  19,
                                          110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121,
                                          106, 107, 108, 109, 20,  21,  4,   5,   6};
    static_assert(offsetof(GSXfConstants, variant) == sizeof(kXfSourceRow) * 16u, "GSXfConstants rows");

    // Compare on the way into the retained image. A write of the same
    // bits (including negative zero and NaN payloads) needs no new serial.
    inline uint32_t replaceRow(uint8_t *out, const uint8_t *in)
    {
        if (__builtin_memcmp(out, in, 16) == 0)
            return 0;
        __builtin_memcpy(out, in, 16);
        return 1;
    }

    inline uint64_t constantRows(uint64_t dirty)
    {
        // The two native watches cover rows [4,22) and [106,122).
        // Reorder the five consecutive fields with shifts, omitting row 7.
        // Fall back to the generic map for a different registration order.
        const auto &w = g_vu1WatchedRows;
        if (w.ranges == 2 && w.first[0] == 4 && w.end[0] == 22 && w.first[1] == 106 && w.end[1] == 122)
        {
            return ((dirty >> 4) & 0xfffu) | (((dirty >> 22) & 0xfffu) << 12) |
                   (((dirty >> 18) & 15u) << 24) | (((dirty >> 16) & 3u) << 28) |
                   ((dirty & 7u) << 30);
        }
        uint64_t rows = 0;
        for (uint32_t r = 0; r < 33u; ++r)
            if (dirty & w.rowBit(kXfSourceRow[r])) rows |= 1ull << r;
        return rows;
    }

#if TS_XBOX60_QA
    struct SourceRows
    {
        uint32_t deferred = 0, overwritten = 0, resumed = 0, skipped = 0, audits = 0, diffs = 0;
    };
    inline SourceRows g_sourceRows{};
#endif

    // Both input and result use GSXfConstants row order. The result
    // records actual byte changes relative to the preceding serial.
    inline uint64_t loadDirtyConstants(GSXfConstants &xc, const uint8_t *data, uint64_t mask)
    {
        auto *out = reinterpret_cast<uint8_t *>(&xc);
        uint32_t low = 0, high = 0;
        uint32_t bits = uint32_t(mask) & 0x0fffffffu;
        while (bits)
        {
            const unsigned r = std::countr_zero(bits);
            const uint8_t *in = data + kXfSourceRow[r] * 16u;
            uint8_t *dst = out + r * 16u;
            // Four consecutive rows in both layouts for each matrix.
            if (!(r & 3u) && ((bits >> r) & 15u) == 15u)
            {
                uint32_t m = replaceRow(dst, in);
                m |= replaceRow(dst + 16, in + 16) << 1;
                m |= replaceRow(dst + 32, in + 32) << 2;
                m |= replaceRow(dst + 48, in + 48) << 3;
                low |= m << r;
                bits &= ~(15u << r);
            }
            else
            {
                low |= replaceRow(dst, in) << r;
                bits &= bits - 1;
            }
        }
        for (bits = uint32_t(mask >> 28); bits; bits &= bits - 1u)
        {
            const unsigned b = std::countr_zero(bits);
            const unsigned r = 28 + b;
            high |= replaceRow(out + r * 16u, data + kXfSourceRow[r] * 16u) << b;
        }
        return low | (uint64_t(high) << 28);
    }

#if TS_NATIVE_DRAW_SELFCHECK
    __attribute__((noinline)) inline uint64_t checkDirtyConstants(GSXfConstants &xc, const uint8_t *data,
                                                                  uint64_t dirty)
    {
        GSXfConstants fresh{};
        loadConstants(fresh, data);
        const auto *prior = reinterpret_cast<const uint8_t *>(&xc);
        const auto *current = reinterpret_cast<const uint8_t *>(&fresh);
        uint64_t expected = 0;
        for (unsigned r = 0; r < 33; ++r)
            if (std::memcmp(prior + r * 16u, current + r * 16u, 16) != 0)
                expected |= 1ull << r;
        const uint64_t changed = loadDirtyConstants(xc, data, dirty);
        if (expected == changed && std::memcmp(&fresh, &xc, offsetof(GSXfConstants, variant)) == 0)
            return changed;
#if TS_XBOX60_QA
        ++g_sourceRows.diffs;
#endif
        noteDrawDiff("transform constants (rows or change mask)");
        std::memcpy(&xc, &fresh, offsetof(GSXfConstants, variant));
        return ~0ull;
    }
#endif
#endif

    // Pending writes retain a mask, never a pointer. Resolve values from
    // live VU memory when the current shader first needs them. An intervening
    // store to an unused row replaces it without a comparison or new serial.
    inline GSXfConstants &transformConstants(const uint8_t *data, bool check, uint32_t variant)
    {
        static GSXfConstants s_xc{};
        static uint32_t s_writes = 0, s_serial = 0;
        static bool s_valid = false;
        auto &watch = g_vu1WatchedRows;
#if TS_XF_DIRTY_ROWS
        static uint64_t pending = 0;
        if (s_valid && !check && s_writes == watch.writes && (s_xc.variant == variant || !pending))
            return s_xc;

        const uint64_t dirty = watch.takeDirty();
        const uint64_t written = dirty ? constantRows(dirty) : 0;
        if (s_valid)
        {
            uint64_t needed = ~0ull;
#if defined(PLATFORM_XBOX) && !TS_DET
            // A sampled check and the deterministic recorder both need
            // the complete image. A detected mismatch also disables deferral.
            if (!check) needed = GSXfConstants::shaderRows(variant);
#if TS_XBOX60_QA
            if (g_sourceRows.diffs) needed = ~0ull;
#endif
#endif
#if TS_XBOX60_QA
            g_sourceRows.deferred += (written & ~needed) != 0;
            g_sourceRows.overwritten += (written & pending) != 0;
            g_sourceRows.resumed += !check && (pending & needed & ~written) != 0;
#if TS_NATIVE_DRAW_SELFCHECK
            g_sourceRows.audits += check;
#endif
#endif
            const uint64_t all = written | pending;
            const uint64_t rows = all & needed;
            pending = all & ~needed;
            s_writes = watch.writes;
            if (!rows && !check)
            {
#if TS_XBOX60_QA
                ++g_sourceRows.skipped;
#endif
                return s_xc;
            }
            const uint64_t changed =
#if TS_NATIVE_DRAW_SELFCHECK
                check ? checkDirtyConstants(s_xc, data, rows) :
#endif
                loadDirtyConstants(s_xc, data, rows);
            if (!changed) return s_xc;
            s_xc.serial = ++s_serial ? s_serial : ++s_serial;
            TS_XF_ROWS_CHANGED(s_xc.serial, changed);
            TS_NATIVE_STAT(++g_nv2aTextureStats.constRebuilds);
            return s_xc;
        }
#else
        (void)variant;
        if (s_valid && s_writes == watch.writes)
        {
            if (!check) return s_xc;
#if TS_NATIVE_DRAW_SELFCHECK
            GSXfConstants fresh{};
            loadConstants(fresh, data);
            if (std::memcmp(&fresh, &s_xc, offsetof(GSXfConstants, variant)) == 0)
                return s_xc;
            noteDrawDiff("transform constants (a VU1 row write was missed)");
#endif
        }
#endif
        loadConstants(s_xc, data);
        s_xc.serial = ++s_serial ? s_serial : ++s_serial;
        s_writes = g_vu1WatchedRows.writes;
        s_valid = true;
        TS_XF_ROWS_CHANGED(s_xc.serial, ~0ull);
        TS_NATIVE_STAT(++g_nv2aTextureStats.constRebuilds);
        return s_xc;
    }
}
