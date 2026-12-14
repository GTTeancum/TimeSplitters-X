// The native VU1 program's draw path (src/xbox/PUSH-BC-PLAN.md W0-C; section
// 6, I-3; owned by C-XF after Week 0) as a template over where the batch's
// rows come from and where the output goes:
//   template <class Source, class Sink>
//   bool runDrawT(const Layout &, Source &, uint32_t top, PS2Memory *, GS &, Sink &);
// with VuSource (the batch in VU1 data memory: today's runDraw, moved here
// verbatim) and ProductionSink (the GS front end and the renderer's
// transform ring, through the PS2Memory and GS the caller passes), and one
// shared scratch (g_drawScratch, vu1_native_ts.cpp) in place of runDraw's
// function-local statics, so instantiations do not duplicate them. A
// records engine adds a GuestSource (the batch read from guest memory, R2)
// and a LogSink (the record self-check) without touching this body.
//
// A Source gives
//   vuData()                         VU1 data memory: the constant rows
//                                    (4-21, 106-121), always read from it
//   row(q, out)                      the 16 bytes of row q (wrapping at 1024)
//   rows(q)                          rows q.. contiguous (the state block;
//                                    the caller checked q + count <= 1024)
//   writeJoinedStrip(kind, cursor, vi, n), decodeStrip(kind, vi, n, out)
//                                    the strip at qword vi for the renderer
//                                    (vu1_native_xf.h on VU1 memory)
//   decodeReference(L, vi, v, out)   the ring self-check's reference vertex
// and a Sink (each call also gets the PS2Memory and GS of the run)
//   gpuTransform()                   the renderer transforms (NV2A vertex
//                                    programs; not on the VIF1 worker)
//   directStrips()                   decoded vertices may go to the GS
//                                    without a packet (not on the worker)
//   submitPacket(m, gs, data, bytes) a GIF packet on PATH1
//   othersQueued(m) / drainOthers(m) packets queued behind other paths (the
//                                    GIF arbiter's order)
//   applyStateBlock(gs, block), checkStateBlock(gs, bytes, size)
//   submitStrip(gs, prim, v, n)
//   primNoDraw(gs, prim)             a strip that draws nothing (the texture
//                                    kick; its run had no vertex): statistics
//   beginXfRun(gs, prim, xc, cursor), growXfCursor(gs, cursor, n),
//   emitXfStrip(gs, v, n), endXfRun(gs, cursor)
//
// Also declared here: vu1NativeReadWindow and the constant-entry functions
// vu1_native_ts.cpp exports (section 6, I-3).
#pragma once

#include "runtime/ps2_memory.h"
#include "runtime/ps2_vu1_watch.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/gs/ps2_gif_arbiter.h"
#include "vu1_native_material.h"
#include "vu1_native_xf.h"
#include "ts_geometry.h"

#if defined(PLATFORM_XBOX)
// TS_NATIVE_DRAW_SELFCHECK (vu1_native_material.h): the runs checked.
#ifndef TS_NATIVE_DRAW_SELFCHECK_RUNS
#define TS_NATIVE_DRAW_SELFCHECK_RUNS 0xFFFFFFFFu // validation run: the whole session
#endif
#ifndef TS_NATIVE_DRAW_SELFCHECK_EVERY
#define TS_NATIVE_DRAW_SELFCHECK_EVERY 32u
#endif
// TS_NATIVE_RING_SELFCHECK 1: on one draw run in TS_NATIVE_RING_SELFCHECK_EVERY
// (the whole session) every strip the renderer transforms is also decoded
// the way the pipeline first did it (into a cached array, vu1_native_xf.h),
// and compared bit for bit with a second decode by the per-layout decoder
// (decodeXfStrip) that the ring writer uses. The range path also checks
// physical prefix placement and parity in a shadow buffer. This does not
// cover segment moves or GPU fetch. Differences count in ringdiff=
// (status block; must stay 0), the first few are logged.
#ifndef TS_NATIVE_RING_SELFCHECK
#define TS_NATIVE_RING_SELFCHECK 0
#endif
#ifndef TS_NATIVE_RING_SELFCHECK_EVERY
#define TS_NATIVE_RING_SELFCHECK_EVERY 32u
#endif
// TS_NATIVE_RUN_LEAN 1 (rewrite plan M1.4): run() without the costs around
// the program. The draw entries' CPU-path vertex array (3 KB) lives in the
// CPU path's own frame: in run()'s it made that frame 6.5 KB (3.5 KB
// without it, under the 4 KB page), and every call, the constant entries'
// too, paid a stack probe (__chkstk); now only a strip taken on the CPU
// path does. The cycle count (kcyc native= in the status block) is off
// unless TS_NATIVE_KCYC (vu1_native_ts.cpp), and then kept without a 64-bit
// division a call. 0: as before (the count always on, the array in run()'s
// frame).
#ifndef TS_NATIVE_RUN_LEAN
#define TS_NATIVE_RUN_LEAN 1
#endif
// TS_NATIVE_TEXKICK_SHORTCUT 1 (src/xbox/PUSH-BC-PLAN.md section 3.2 item
// 7, C-XF): a texture kick (dlSelectTextureKick: the 8-qword texture
// packet as the batch's state block and the static 6-qword template at
// 0x3805B0, which draws one strip of three vertices all at the origin) is
// recognised by its header and its three zero position rows; the state
// block is applied as before and the renderer's run is opened and closed
// with no vertex in it: the strip, which covers no pixel (zero area on the
// GS, zero area on the NV2A), is neither decoded nor drawn. Everything
// else the run does stays (PRIM written, the frame and batch handling, the
// constants), and when the renderer declines the run (an off-screen
// target) the strip takes the CPU path exactly as before, which also
// leaves the GS's current ST and RGBAQ as the packet sets them. Exact by
// construction. 0: the strip goes through the renderer as any other.
#ifndef TS_NATIVE_TEXKICK_SHORTCUT
#define TS_NATIVE_TEXKICK_SHORTCUT 1
#endif
#else
#undef TS_NATIVE_RING_SELFCHECK
#define TS_NATIVE_RING_SELFCHECK 0
#define TS_NATIVE_RUN_LEAN 0
#define TS_NATIVE_TEXKICK_SHORTCUT 0
#ifndef TS_RENDER_COUNT
#define TS_RENDER_COUNT(expr) ((void)0)
#endif
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#if TS_NATIVE_RING_SELFCHECK
#include <iostream>
#endif

namespace ts_native_draw
{
#if TS_NATIVE_RING_SELFCHECK
    inline uint64_t g_stripCycles = 0;
    struct StripTotals
    {
        uint32_t batches = 0, fallback = 0, checked = 0, bytes = 0;
        uint32_t uniform = 0, streamed = 0, fused = 0, fusedRepeat = 0, planChecks = 0;
        uint64_t setup = 0, begin = 0;
        uint32_t prefixes = 0, texVec = 0, colorCopy = 0, texBulk = 0;
    };
    inline StripTotals g_stripTotals;
#endif
    using ts_native_xf::Layout;
    constexpr float kLitClamp = 127.0f; // minii in the lit entries
    constexpr float kGuardBand = 4.0f;  // |x|,|y| <= 4w keeps 12.4 screen coordinates in range

    // A vertex in clip space with its untransformed attributes.
    struct ClipVertex
    {
        V4 p;
        V4 st;      // the ST array entry (s, t, 1, 1 typically); the output is st * q
        float c[4]; // final colour (integers as floats, so clipping can interpolate)
    };

    // The CPU path's GIF packet (the state block as a packet, strips as
    // PACKED ST/RGBAQ/XYZF2 vertices), handed to the sink when full or done.
    template <class Sink>
    struct Packet
    {
        uint8_t *buf;
        uint32_t size, used, lastTag;
        PS2Memory *memory;
        GS *gs;
        Sink *sink;

        void submit()
        {
            if (used == 0)
                return;
            buf[lastTag + 1] |= 0x80; // EOP (bit 15 of word 0) on the final tag
            sink->submitPacket(memory, *gs, buf, used);
            used = 0;
        }
        void ensure(uint32_t bytes)
        {
            if (used + bytes > size)
                submit();
        }
        uint8_t *tag(const uint32_t words[4])
        {
            lastTag = used;
            std::memcpy(buf + used, words, 16);
            buf[used + 1] &= 0x7F; // EOP only when the packet ends (submit)
            used += 16;
            return buf + lastTag;
        }
        void vertex(const ClipVertex &v, const V4 &scale, const V4 &offset)
        {
            const float q = 1.0f / v.p.w;
            float *st = reinterpret_cast<float *>(buf + used);
            st[0] = v.st.x * q;
            st[1] = v.st.y * q;
            st[2] = v.st.z * q;
            st[3] = v.st.w * q;
            uint32_t *rgba = reinterpret_cast<uint32_t *>(buf + used + 16);
            for (int i = 0; i < 4; ++i)
                rgba[i] = static_cast<uint32_t>(static_cast<int32_t>(v.c[i]));
            int32_t *xyz = reinterpret_cast<int32_t *>(buf + used + 32);
            // (p * q) * scale + offset, then ftoi4.
            xyz[0] = static_cast<int32_t>((v.p.x * q * scale.x + offset.x) * 16.0f);
            xyz[1] = static_cast<int32_t>((v.p.y * q * scale.y + offset.y) * 16.0f);
            xyz[2] = static_cast<int32_t>((v.p.z * q * scale.z + offset.z) * 16.0f);
            xyz[3] = 0;
            used += 48;
        }
    };

    // Signed distance to the six clip planes (inside when >= 0).
    inline float planeDistance(const V4 &p, int plane)
    {
        switch (plane)
        {
        case 0: return p.w + p.z;                 // near
        case 1: return p.w - p.z;                 // far
        case 2: return p.w * kGuardBand + p.x;
        case 3: return p.w * kGuardBand - p.x;
        case 4: return p.w * kGuardBand + p.y;
        default: return p.w * kGuardBand - p.y;
        }
    }
    inline bool inside(const V4 &p)
    {
        return p.w > 0.0f && p.w + p.z >= 0.0f && p.w - p.z >= 0.0f && std::fabs(p.x) <= p.w * kGuardBand &&
               std::fabs(p.y) <= p.w * kGuardBand;
    }
    inline ClipVertex lerp(const ClipVertex &a, const ClipVertex &b, float t)
    {
        ClipVertex o;
        o.p = {a.p.x + (b.p.x - a.p.x) * t, a.p.y + (b.p.y - a.p.y) * t, a.p.z + (b.p.z - a.p.z) * t,
               a.p.w + (b.p.w - a.p.w) * t};
        o.st = {a.st.x + (b.st.x - a.st.x) * t, a.st.y + (b.st.y - a.st.y) * t, a.st.z + (b.st.z - a.st.z) * t,
                a.st.w + (b.st.w - a.st.w) * t};
        for (int i = 0; i < 4; ++i)
            o.c[i] = a.c[i] + (b.c[i] - a.c[i]) * t;
        return o;
    }

    // Sutherland-Hodgman against the six planes; returns the polygon size.
    inline int clipTriangle(const ClipVertex &a, const ClipVertex &b, const ClipVertex &c, ClipVertex out[12])
    {
        ClipVertex buf[12];
        ClipVertex *in = out, *next = buf;
        in[0] = a;
        in[1] = b;
        in[2] = c;
        int n = 3;
        for (int plane = 0; plane < 6 && n > 0; ++plane)
        {
            int m = 0;
            for (int i = 0; i < n; ++i)
            {
                const ClipVertex &cur = in[i], &prev = in[(i + n - 1) % n];
                const float dc = planeDistance(cur.p, plane), dp = planeDistance(prev.p, plane);
                if ((dc >= 0.0f) != (dp >= 0.0f))
                    next[m++] = lerp(prev, cur, dp / (dp - dc));
                if (dc >= 0.0f)
                    next[m++] = cur;
                if (m >= 11)
                    break;
            }
            std::swap(in, next);
            n = m;
        }
        if (in != out)
            std::memcpy(out, in, sizeof(ClipVertex) * size_t(n));
        return n;
    }

    // A strip of the batch: its GIF tag, vertex count and first vertex qword.
    struct Strip
    {
        uint32_t tag[4];
        uint32_t n, vi;
    };

    using ts_geometry::StripPlan;

#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
    inline const StripPlan *planFor(StripPlan &p, const uint8_t *data, uint32_t top, const Layout &L)
    {
        // top + 216 is already known to be inside VU memory. Only those
        // bits that affect the GPU group are significant. The CPU and
        // texture kick paths still get all four original tag words.
        const uint8_t *headers = data + top * 16u;
        auto word = [&](uint32_t offset) {
            uint32_t v;
            std::memcpy(&v, headers + offset, 4);
            return v;
        };
        constexpr uint32_t mask = StripPlan::mask;
        const uint32_t tag = word(4) & mask;
        if ((tag & 0xf0004000u) != 0x30004000u ||
            (!L.lit && !L.envMap && (word(0) & 65535u) == 0x8003u))
            return nullptr;
        const uint32_t available = kDataQwords - top - L.vertexBase - (L.lit ? 144u : 128u);
        unsigned total = 0, oddStarts = 0;
        for (unsigned i = 0; i < sizeof(p.codes); ++i)
        {
            const uint32_t header = word(i * 16u);
            const uint32_t n = header & 0x7fffu;
            if (n < 3 || n > 64 || (word(i * 16u + 4) & mask) != tag || total + n > available)
                return nullptr;
            oddStarts += total & 1u;
            p.codes[i] = uint8_t(n | ((total & 1u) << 7));
            total += n;
            if (header & 0x8000u)
            {
                p.tag = tag;
                p.vertices = uint16_t(total);
                p.count = uint8_t(i + 1);
                p.oddStarts = oddStarts;
                return &p;
            }
        }
        return nullptr;
    }
#endif

    // The scratch every runDrawT instantiation shares (the draw path is not
    // re-entered): the CPU path's packet and the batch's strip headers.
    struct DrawScratch
    {
        uint8_t packetBuffer[48u * 1024u];
        Strip strips[64];
    };
    extern DrawScratch g_drawScratch; // vu1_native_ts.cpp

    // The batch in VU1 data memory: the microprogram's own view of it.
    struct VuSource
    {
        uint8_t *data; // VU1 data memory (kDataQwords rows)
        ts_geometry::Draw *packed = nullptr;

        const uint8_t *vuData() const { return data; }
        void row(uint32_t q, void *out) const { std::memcpy(out, data + (q & (kDataQwords - 1u)) * 16u, 16); }
        const uint8_t *rows(uint32_t q) const { return data + q * 16u; }
        void writeJoinedStrip(uint32_t kind, GSXfCursor &cursor, uint32_t vi, uint32_t n) const
        {
#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && !TS_DET
            // The range command references the previous vertex on the GPU.
            // Only legacy joins and the deterministic stream need its CPU copy.
            if (cursor.ranges)
                return ts_native_xf::writeJoinedStrip<false>(kind, cursor, data, vi, n);
#endif
            ts_native_xf::writeJoinedStrip(kind, cursor, data, vi, n);
        }
        void decodeStrip(uint32_t kind, uint32_t vi, uint32_t n, GSXfVertex *out) const
        {
            ts_native_xf::decodeXfStrip(kind, data, vi, n, out);
        }
        void decodeReference(const Layout &L, uint32_t vi, uint32_t v, GSXfVertex &out) const
        {
            ts_native_xf::decodeXfVertexReference(L, data, vi, v, out);
        }
    };

#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
    // Emit one array at a time so each write-combining line fills
    // before moving to the next array. A span boundary duplicates its
    // last record at the start of the following span for odd winding.
    struct PlaneSpans
    {
        uint8_t ends[25]; // one per strip plus the end of the group
        unsigned count = 0;

        template<class Emit>
        inline void each(Emit emit) const
        {
            unsigned first = 0;
            for (unsigned k = 0; k < count; ++k)
            {
                const unsigned end = ends[k];
                emit(first, end, k);
                first = end - 1u;
            }
        }
    };

    // Three words for positions/normals, one for RGBA. A span includes
    // its own winding prefix. Never read a vector beyond its final word.
    template<unsigned stride>
    inline void copyPlaneWords(uint8_t *out, const uint8_t *in, const PlaneSpans &runs)
    {
        runs.each([&](unsigned first, unsigned end, unsigned repeats) {
            auto *dst = reinterpret_cast<float *>(out + (first + repeats) * stride * 4u);
            const auto *src = reinterpret_cast<const float *>(in + first * stride * 4u);
            unsigned words = stride * (end - first);
            // A winding prefix can shift this span by a word even if
            // the bank and ring both started aligned. Peel at most three
            // words once. All long writes then stay inside a cache line.
            if (words >= 16 && !(uintptr_t(dst) & 3u))
            {
                const unsigned head = unsigned((-uintptr_t(dst) & 15u) >> 2);
                if (head & 1u)
                {
                    std::memcpy(dst, src, 4);
                    ++src;
                    ++dst;
                }
                if (head & 2u)
                {
                    _mm_storel_pi(reinterpret_cast<__m64 *>(dst),
                                  _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64 *>(src)));
                    src += 2;
                    dst += 2;
                }
                words -= head;
                do
                {
                    const auto a = _mm_loadu_ps(src), b = _mm_loadu_ps(src + 4);
                    const auto c = _mm_loadu_ps(src + 8);
                    _mm_store_ps(dst, a);
                    _mm_store_ps(dst + 4, b);
                    _mm_store_ps(dst + 8, c);
                    src += 12;
                    dst += 12;
                    words -= 12;
                } while (words >= 12);
                for (; words >= 4; words -= 4, src += 4, dst += 4)
                    _mm_store_ps(dst, _mm_loadu_ps(src));
            }
            for (; words >= 4; words -= 4, src += 4, dst += 4)
                _mm_storeu_ps(dst, _mm_loadu_ps(src));
            if (words & 2u)
            {
                _mm_storel_pi(reinterpret_cast<__m64 *>(dst),
                              _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64 *>(src)));
                dst += 2;
                src += 2;
            }
            if (words & 1u) std::memcpy(dst, src, 4);
        });
    }

    // Commands outside a registered chain already have canonical
    // 16-byte VU rows. Drop W while copying four rows into three blocks.
    inline void copyVuTriples(uint8_t *out, const uint8_t *in, const PlaneSpans &runs)
    {
        runs.each([&](unsigned first, unsigned end, unsigned repeats) {
            auto *dst = reinterpret_cast<float *>(out + (first + repeats) * 12);
            const auto *src = reinterpret_cast<const float *>(in + first * 16);
            for (; first + 4 <= end; first += 4, src += 16, dst += 12)
            {
                const auto a = _mm_loadu_ps(src), b = _mm_loadu_ps(src + 4);
                const auto c = _mm_loadu_ps(src + 8), d = _mm_loadu_ps(src + 12);
                const auto ab = _mm_shuffle_ps(a, b, _MM_SHUFFLE(0, 0, 2, 2));
                const auto cd = _mm_shuffle_ps(c, d, _MM_SHUFFLE(0, 0, 2, 2));
                _mm_storeu_ps(dst, _mm_shuffle_ps(a, ab, _MM_SHUFFLE(2, 0, 1, 0)));
                _mm_storeu_ps(dst + 4, _mm_shuffle_ps(b, c, _MM_SHUFFLE(1, 0, 2, 1)));
                _mm_storeu_ps(dst + 8, _mm_shuffle_ps(cd, d, _MM_SHUFFLE(2, 1, 2, 0)));
            }
            for (; first < end; ++first, src += 4, dst += 3) std::memcpy(dst, src, 12);
        });
    }

    // Only the current part's aligned, rigid STQ rows can carry the
    // nonzero proof. Plain fetches three components. Lit also fetches
    // the fourth, so leave the original zero bone slot in that stream.
    template<bool lit>
    inline void copyRigidRows(uint8_t *out, const uint8_t *in, const PlaneSpans &runs)
    {
        alignas(16) static constexpr uint32_t xyzMask[4] = {~0u, ~0u, ~0u, 0u};
        __m128 xyz;
        std::memcpy(&xyz, xyzMask, sizeof(xyz));
        runs.each([&](unsigned first, unsigned end, unsigned repeats) {
            const auto *src = reinterpret_cast<const float *>(in + first * 16);
            auto *dst = reinterpret_cast<float *>(out + (first + repeats) * 16);
            auto store = [&](unsigned offset) {
                auto row = _mm_load_ps(src + offset);
                if constexpr (lit) row = _mm_and_ps(row, xyz);
                _mm_store_ps(dst + offset, row);
            };
            for (; first + 4 <= end; first += 4, src += 16, dst += 16)
            {
                store(0);
                store(4);
                store(8);
                store(12);
            }
            for (; first < end; ++first, src += 4, dst += 4)
                store(0);
        });
    }

    // Both arrays have a 16-byte stride. Replace W in the register so
    // each write-combined row is written exactly once. The integer test
    // preserves every nonzero Q bit pattern, including subnormal values.
    template<bool aligned, bool skinned>
    inline void copyTextureRows(uint8_t *out, const uint8_t *in, const PlaneSpans &runs,
                                const ts_geometry::Bank *bank, const uint8_t *bones)
    {
        alignas(16) static constexpr float offsets[3][4] = {
            {0, 0, 0, 0}, {0, 0, 0, 4}, {0, 0, 0, 8}
        };
        alignas(16) static constexpr uint32_t xyzMask[4] = {~0u, ~0u, ~0u, 0u};
        __m128 xyz;
        std::memcpy(&xyz, xyzMask, sizeof(xyz));
        runs.each([&](unsigned first, unsigned end, unsigned repeats) {
            const auto *src = reinterpret_cast<const float *>(in + first * 16);
            auto *dst = reinterpret_cast<float *>(out + (first + repeats) * 16);
            for (unsigned i = first; i < end; ++i, src += 4, dst += 4)
            {
                uint32_t q;
                std::memcpy(&q, src + 2, 4);
                auto row = aligned ? _mm_load_ps(src) : _mm_loadu_ps(src);
                row = (q & 0x7fffffffu) ? _mm_and_ps(row, xyz) : _mm_movelh_ps(row, _mm_set_ss(1.0f));
                if constexpr (skinned)
                {
                    uint16_t index;
                    if (bank) index = bank->indices[i * 4];
                    else std::memcpy(&index, bones + i * 16, 2);
                    row = _mm_or_ps(row, _mm_load_ps(offsets[std::min<unsigned>(index, 2u)]));
                }
                if constexpr (aligned) _mm_store_ps(dst, row);
                else _mm_storeu_ps(dst, row);
            }
        });
    }

    template <uint32_t kind>
    inline void writePlanes(GSXfCursor &c, const ts_geometry::Bank *bank,
                            const uint8_t *data, const StripPlan &plan, unsigned base)
    {
        constexpr auto L = ts_native_xf::kLayouts[kind];
        auto &dst = c.planes;
        PlaneSpans runs;
        unsigned vertex = 0;
        const unsigned flip = c.odd ? 0x80u : 0u;
        for (unsigned k = 0; k < plan.count; ++k)
        {
            const unsigned code = plan.codes[k] ^ flip;
            c.ranges[k] = uint8_t(code);
            // Write the next possible boundary without a branch on
            // winding. An even start leaves it for the next strip or
            // the final sentinel to overwrite.
            runs.ends[runs.count] = uint8_t(vertex + 1u);
            runs.count += code >> 7;
            vertex += code & 127u;
        }
        dst.written = vertex + runs.count;
        runs.ends[runs.count++] = uint8_t(vertex);

        const auto *rows = data + base * 16;
        if (bank)
        {
            copyPlaneWords<3>(dst.xyz, bank->xyz, runs);
            if constexpr (L.lit || L.envMap) copyPlaneWords<3>(dst.normal, bank->normals, runs);
            copyPlaneWords<1>(dst.color, bank->rgba, runs);
        }
        else
        {
            copyVuTriples(dst.xyz, rows + L.pos * 16, runs);
            if constexpr (L.lit || L.envMap) copyVuTriples(dst.normal, rows + L.normal * 16, runs);
            runs.each([&](unsigned first, unsigned end, unsigned repeats) {
                for (unsigned i = first; i < end; ++i)
                {
                    const uint8_t *rgba = rows + 16 * (L.rgba + i);
                    const uint32_t abgr = uint32_t(rgba[0]) | (uint32_t(rgba[4]) << 8) |
                                          (uint32_t(rgba[8]) << 16) | (uint32_t(rgba[12]) << 24);
                    std::memcpy(dst.color + 4 * (i + repeats), &abgr, 4);
                }
            });
        }
        if constexpr (!L.envMap)
        {
            const uint8_t *tex = rows + L.st * 16;
            const uint8_t *bones = rows + L.boneIndex * 16;
            if (((uintptr_t(tex) | uintptr_t(dst.tex)) & 15u) == 0)
            {
                if (!L.skinned && plan.nonzeroQ)
                    copyRigidRows<L.lit>(dst.tex, tex, runs);
                else
                    copyTextureRows<true, L.skinned>(dst.tex, tex, runs, bank, bones);
            }
            else
                copyTextureRows<false, L.skinned>(dst.tex, tex, runs, bank, bones);
        }
        // A pre-counted group never enters the staging buffer.
        if (!c.group.reserved)
        {
            if constexpr (L.lit) c.next += dst.written;
            else c.compactNext += dst.written * sizeof(ts_native_xf::CompactVertex);
        }
        c.join = true;
        c.odd ^= (vertex & 1u) != 0;
        c.strips = plan.count;
        c.vertices = vertex;
    }

    // A packed group starts at vertex zero in the owned bank. The plan
    // already knows each strip's parity relative to that first vertex.
    // Fold in the incoming winding once. A repeated vertex is decoded
    // once and stored twice, without reading write-combined memory.
    template <uint32_t kind>
    inline void writePackedGroup(GSXfCursor &c, const ts_geometry::Bank &bank,
                                 const uint8_t *data, const StripPlan &plan, unsigned base)
    {
        using namespace ts_native_xf;
        constexpr Layout L = kLayouts[kind];
        constexpr unsigned stride = L.lit ? sizeof(GSXfVertex) : sizeof(CompactVertex);
        uint8_t *out = L.lit ? reinterpret_cast<uint8_t *>(c.next) : c.compactNext;
        const uint8_t *tex = data + (base + L.st) * 16;
        auto pair = [](const uint8_t *in) {
            return _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64 *>(in));
        };
        auto lane = [](const uint8_t *in) {
            return _mm_load_ss(reinterpret_cast<const float *>(in));
        };
        auto emit = [&](unsigned i, bool twice) __attribute__((always_inline)) {
            // Only XYZ is guaranteed for the last packed position and normal.
            const uint8_t *xyz = bank.xyz + 12 * i;
            const __m128 xy = pair(xyz), z = lane(xyz + 8);
            __m128 nxny, nz, st;
            if constexpr (L.lit || L.envMap)
            {
                const uint8_t *normal = bank.normals + 12 * i;
                nxny = pair(normal);
                nz = lane(normal + 8);
            }
            uint32_t rgba;
            std::memcpy(&rgba, bank.rgba + 4 * i, 4);
            const uint32_t reversed = __builtin_bswap32(rgba);
            const uint32_t argb = (reversed >> 8) | (reversed << 24);
            uint32_t q, bone = 0;
            if constexpr (!L.envMap)
            {
                st = pair(tex + 16 * i);
                std::memcpy(&q, tex + 16 * i + 8, 4);
                if (!(q & 0x7fffffffu)) q = 0x3f800000u;
            }
            if constexpr (L.skinned)
            {
                const uint8_t index = bank.indices[4 * i];
                bone = index == 0 ? 0 : index == 1 ? 0x40800000u : 0x41000000u;
            }
            auto store = [&](uint8_t *dst) __attribute__((always_inline)) {
                _mm_storel_pi(reinterpret_cast<__m64 *>(dst), xy);
                _mm_store_ss(reinterpret_cast<float *>(dst + 8), z);
                if constexpr (L.lit || L.envMap)
                {
                    _mm_storel_pi(reinterpret_cast<__m64 *>(dst + 12), nxny);
                    _mm_store_ss(reinterpret_cast<float *>(dst + 20), nz);
                }
                if constexpr (L.lit) std::memcpy(dst + 24, &argb, 4);
                if constexpr (!L.envMap)
                {
                    constexpr unsigned off = L.lit ? 28 : 12;
                    _mm_storel_pi(reinterpret_cast<__m64 *>(dst + off), st);
                    std::memcpy(dst + off + 8, &q, 4);
                }
                if constexpr (!L.lit) std::memcpy(dst + 24, &argb, 4);
                else std::memcpy(dst + 40, &bone, 4);
            };
            store(out);
            if (twice) store(out + stride);
            out += twice ? 2 * stride : stride;
        };

        const uint8_t flip = c.odd ? 0x80u : 0u;
        uint8_t *codes = c.ranges + c.strips;
        unsigned vertex = 0, limit = 0, k = 0;
        for (;;)
        {
            // Combine strips with no physical prefix into a single run.
            unsigned stop = plan.vertices;
            while (k < plan.count)
            {
                const unsigned code = plan.codes[k] ^ flip;
                codes[k++] = uint8_t(code);
                const unsigned first = limit;
                limit += code & 127u;
                if (code & 128u)
                {
                    stop = first;
                    break;
                }
            }
            for (; vertex < stop; ++vertex) emit(vertex, false);
            if (stop == plan.vertices) break;
            emit(vertex++, true);
        }
        if constexpr (L.lit) c.next = reinterpret_cast<GSXfVertex *>(out);
        else c.compactNext = out;
        c.join = true;
        c.odd ^= (plan.vertices & 1u) != 0;
        c.strips += plan.count;
        c.vertices += plan.vertices;
    }

    // Each strip takes its own range code, but adjacent vertex arrays
    // need only split at an odd join. Include the next first vertex
    // in the preceding span as the required duplicate, then restart on it.
    template <uint32_t kind>
    inline void writeRanges(GSXfCursor &c, const uint8_t *data, const Strip *first, uint32_t count,
                            const StripPlan *plan, uint32_t base, const ts_geometry::Bank *packed)
    {
        if (plan && c.planes.xyz && !c.strips && !c.vertices)
            return writePlanes<kind>(c, packed, data, *plan, base);
        if (packed && plan)
            return writePackedGroup<kind>(c, *packed, data, *plan, base);
        uint32_t start = base;
        auto emit = [&](uint32_t limit) {
            if constexpr (kind == ts_native_xf::Plain || kind == ts_native_xf::EnvMap)
                c.compactNext = ts_native_xf::decodeCompactSpan<kind == ts_native_xf::EnvMap>(
                    c.compactNext, data, start, limit - start);
            else
            {
                ts_native_xf::decodeXfStripKind<kind>(data, start, limit - start, c.next);
                c.next += limit - start;
            }
        };
        bool odd = c.odd;
        uint8_t *codes = c.ranges + c.strips;
        uint32_t limit = base;
        for (uint32_t k = 0; k < count; ++k)
        {
            const uint32_t n = plan ? plan->codes[k] & 127u : first[k].n;
            *codes++ = uint8_t(n | (unsigned(odd) << 7));
            if (odd)
            {
                emit(limit + 1);
                start = limit;
            }
            odd ^= (n & 1u) != 0;
            limit += n;
        }
        emit(limit);
        c.join = true;
        c.odd = odd;
        c.strips += count;
        c.vertices += limit - base;
    }

    inline void writeGroup(uint32_t kind, GSXfCursor &c, const uint8_t *data, const Strip *first, uint32_t count,
                           const StripPlan *plan, uint32_t base, const ts_geometry::Bank *packed)
    {
        using namespace ts_native_xf;
        switch (kind)
        {
        case Plain: return writeRanges<Plain>(c, data, first, count, plan, base, packed);
        case EnvMap: return writeRanges<EnvMap>(c, data, first, count, plan, base, packed);
        case Lit: return writeRanges<Lit>(c, data, first, count, plan, base, packed);
        default: return writeRanges<Skinned>(c, data, first, count, plan, base, packed);
        }
    }
#endif

    // The GS front end and the renderer, through the PS2Memory (null: no
    // runtime, as in the VU replay tool) and GS of the run.
    struct ProductionSink
    {
        static bool gpuTransform()
        {
#if defined(PLATFORM_XBOX)
            return !PS2Memory::onVif1Worker(); // the NV2A renderer's vertex programs
#else
            return false; // no PC renderer takes raw vertices
#endif
        }
        static bool directStrips() { return !PS2Memory::onVif1Worker(); }
        static void submitPacket(PS2Memory *memory, GS &gs, const uint8_t *data, uint32_t bytes)
        {
            if (memory)
                memory->submitGifPacket(GifPathId::Path1, data, bytes);
            else
                gs.processGIFPacket(data, bytes, GifPathId::Path1);
        }
        // Packets queued behind other paths keep the GIF arbiter's order.
        static bool othersQueued(PS2Memory *memory) { return memory && memory->gifArbiter() && !memory->gifArbiter()->empty(); }
        static void drainOthers(PS2Memory *memory)
        {
            if (othersQueued(memory))
                memory->gifArbiter()->drain();
        }
        static GS::StateBlockResult applyStateBlock(GS &gs, const GS::StateBlock &block) { return gs.applyStateBlock(block); }
        static bool checkStateBlock(GS &gs, const uint8_t *block, uint32_t bytes) { return gs.checkStateBlock(block, bytes); }
        static void submitStrip(GS &gs, uint32_t prim, const GSVertex *vertices, uint32_t n) { gs.submitStrip(prim, vertices, n); }
        // A strip the run recognised as drawing nothing (the texture kick),
        // for the GS front end's statistics.
        static void primNoDraw(GS &gs, uint32_t prim) { gs.notePrimNoDraw(prim); }
        static bool beginXfRun(GS &gs, uint32_t prim, const GSXfConstants &xc, GSXfCursor &cursor)
        {
            return gs.beginXfRun(prim, xc, cursor);
        }
        static void growXfCursor(GS &gs, GSXfCursor &cursor, uint32_t count) { gs.growXfCursor(cursor, count); }
        static void emitXfStrip(GS &gs, const GSXfVertex *vertices, uint32_t n) { gs.emitXfStrip(vertices, n); }
        static void endXfRun(GS &gs, GSXfCursor &cursor) { gs.endXfRun(cursor); }
        // Inside an open run: strips the renderer fetches in place (M8,
        // runtime/gs/gs_xf_inplace.h); cursor.inPlaceTaken says how many.
        static void xfInPlace(GS &gs, GSXfCursor &cursor, const GSXfInPlaceStrip *strips, uint32_t n)
        {
            gs.xfInPlace(cursor, strips, n);
        }
    };

#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
    inline bool groupFits(const GSXfCursor &cursor, uint32_t first, uint32_t limit, uint32_t count)
    {
        // One possible prefix per strip plus the old writer's
        // one extra slot. Never change when a segment grows.
        const uint32_t need = limit - first + count + 1;
        return cursor.compact
            ? limit + 128u <= kDataQwords &&
              uint32_t(cursor.compactEnd - cursor.compactNext) >= need * sizeof(ts_native_xf::CompactVertex)
            : uint32_t(cursor.end - cursor.next) >= need;
    }

    inline void emitGroup(uint32_t kind, GSXfCursor &cursor, const uint8_t *data, const Strip *first,
                          uint32_t count, const StripPlan *plan, uint32_t firstVi, ts_geometry::Draw *packed)
    {
#if TS_NATIVE_RING_SELFCHECK
        const auto *begin = cursor.group.reserved ? nullptr :
            (cursor.compact ? cursor.compactNext : reinterpret_cast<uint8_t *>(cursor.next));
#endif
        writeGroup(kind, cursor, data, first, count, plan, firstVi,
                   packed ? packed->bank : nullptr);
        if (packed) packed->emitted = true;
#if TS_NATIVE_RING_SELFCHECK
        const auto *end = cursor.group.reserved ? nullptr :
            (cursor.compact ? cursor.compactNext : reinterpret_cast<uint8_t *>(cursor.next));
        const uint32_t stride = cursor.compact ? sizeof(ts_native_xf::CompactVertex) : sizeof(GSXfVertex);
        const uint32_t bytes = cursor.group.reserved ? cursor.planes.written * stride : uint32_t(end - begin);
        // Count the real output only, excluding the QA shadow.
        if (plan && cursor.planes.tex && kind != ts_native_xf::EnvMap &&
            ((uintptr_t(data) | uintptr_t(cursor.planes.tex)) & 15u) == 0)
        {
            g_stripTotals.texVec += cursor.planes.written;
            if (plan->nonzeroQ) g_stripTotals.texBulk += cursor.planes.written;
        }
        // Plain uses a four-float texture stride in the planar ring.
        g_stripTotals.bytes += bytes + (kind == ts_native_xf::Plain ? cursor.planes.written * 4u : 0u);
        if (packed && plan)
        {
            const unsigned records = bytes / stride;
            g_stripTotals.prefixes += records - plan->vertices;
            if (cursor.planes.color) g_stripTotals.colorCopy += cursor.planes.written;
        }
        ++g_stripTotals.batches;
#endif
    }
#endif

    struct DrawSetup
    {
        const uint8_t *stateBlock;
        uint32_t stateBytes;
        const GS::StateBlock *material;
        GSXfConstants *constants;
        const StripPlan *plan;
        ts_geometry::Draw *packed;
        bool gpuTransform, materialFound, check;
#if TS_NATIVE_RING_SELFCHECK
        bool ringCheck;
        uint64_t setupStart;
#endif
        bool consumed = false, opened = false;
        GSXfCursor cursor{};
    };

    template <class Source, class Sink>
#if defined(PLATFORM_XBOX)
    __attribute__((noinline))
#endif
    bool runDrawGeneral(const Layout &L, Source &src, uint32_t top, PS2Memory *memory, GS &gs, Sink &sink,
                        DrawSetup &prepared)
    {
        DrawScratch &scratch = g_drawScratch;
        Packet<Sink> packet{scratch.packetBuffer, sizeof(scratch.packetBuffer), 0, 0, memory, &gs, &sink};
        const uint8_t *const data = src.vuData();
        const uint8_t *const stateBlock = prepared.stateBlock;
        const uint32_t stateBytes = prepared.stateBytes;
        const auto *material = prepared.material;
        [[maybe_unused]] const bool materialFound = prepared.materialFound;
        const bool gpuTransform = prepared.gpuTransform;
        [[maybe_unused]] const bool check = prepared.check;
        GSXfConstants *const xc = prepared.constants;
        const StripPlan *plan = prepared.plan;
        ts_geometry::Draw *packed = prepared.packed;
#if TS_NATIVE_RING_SELFCHECK
        const bool ringCheck = prepared.ringCheck;
#endif
        // The block goes ahead of the run's first strip, as the microprogram
        // kicks it: applied directly, else as the start of the run's packet.
        bool stateSent = prepared.consumed;
        auto sendState = [&]() {
            if (stateSent)
                return;
            stateSent = true;
#if TS_NATIVE_DRAW_SELFCHECK
            if (check)
                ++g_nv2aTextureStats.drawChecked;
#endif
            // Packets queued behind other paths keep the GIF arbiter's order:
            // this block then goes as a packet too.
            if (material && !sink.othersQueued(memory))
            {
                const GS::StateBlockResult applied = sink.applyStateBlock(gs, *material);
                if (applied != GS::StateBlockResult::NotApplied)
                {
                    TS_NATIVE_STAT(applied == GS::StateBlockResult::Repeated ? ++g_nv2aTextureStats.materialRepeats
                                   : materialFound                           ? ++g_nv2aTextureStats.materialHits
                                                                             : ++g_nv2aTextureStats.materialMisses);
#if TS_NATIVE_DRAW_SELFCHECK
                    if (check && material->idempotent && !sink.checkStateBlock(gs, stateBlock, stateBytes))
                        noteDrawDiff(applied == GS::StateBlockResult::Repeated ? "GS state (repeated block)"
                                                                               : "GS state (applied block)");
#endif
                    return;
                }
            }
            std::memcpy(packet.buf, stateBlock, stateBytes);
            packet.used = stateBytes;
            packet.lastTag = 0; // (an EOP on the state block only matters if nothing follows)
        };

        // The CPU path's matrices, read when it is first taken (on the
        // renderer's path most runs never take it).
        Mat mvp[3], lightDir[3], lightColour, model;
        V4 scale, offset;
        bool cpuConstants = false;
        auto loadCpuConstants = [&]() {
            if (cpuConstants)
                return;
            cpuConstants = true;
            mvp[0] = loadM(data, 8);
            lightDir[0] = loadM(data, 110);
            if (L.skinned)
            {
                mvp[1] = loadM(data, 12);
                mvp[2] = loadM(data, 16);
                lightDir[1] = loadM(data, 114);
                lightDir[2] = loadM(data, 118);
            }
            lightColour = loadM(data, 106);
            model = loadM(data, 4); // environment map: the normal's rotation
            scale = loadV(data, 20);
            offset = loadV(data, 21);
        };

#if !TS_NATIVE_RUN_LEAN
        ClipVertex verts[64];
#endif

        // A batch row (the vertex arrays) through the source.
        auto rowV = [&](uint32_t q) {
            V4 v;
            src.row(q, &v);
            return v;
        };

        // The CPU path for one strip: transform, light and clip here, then
        // to the GS as decoded vertices or as a packet.
        auto cpuStrip = [&](const uint32_t *tag, uint32_t n, uint32_t vi) {
#if TS_NATIVE_RUN_LEAN
            ClipVertex verts[64]; // (in this path's frame, not every run's)
#endif
            TS_RENDER_COUNT(++g_renderCounters.cpuStrips);
            loadCpuConstants();
            bool allInside = true;
            for (uint32_t v = 0; v < n; ++v)
            {
                ClipVertex &cv = verts[v];
                const V4 pos = rowV(vi + L.pos + v);
                uint32_t bone = 0;
                if (L.skinned)
                {
                    uint32_t index[4];
                    src.row(vi + L.boneIndex + v, index);
                    bone = std::min<uint32_t>(index[0] & 0xFFFFu, 2u);
                }
                cv.p = transform(mvp[bone], pos.x, pos.y, pos.z, 1.0f);
                if (L.envMap)
                {
                    // n' = model rows 4..6 * n; s = (n'.x + 1) / 2, t = (n'.z + 1) / 2.
                    const V4 nrm = rowV(vi + L.normal + v);
                    const float rx = model.r[0].x * nrm.x + model.r[1].x * nrm.y + model.r[2].x * nrm.z;
                    const float rz = model.r[0].z * nrm.x + model.r[1].z * nrm.y + model.r[2].z * nrm.z;
                    cv.st = {(rx + 1.0f) * 0.5f, (rz + 1.0f) * 0.5f, 1.0f, 0.0f};
                }
                else
                    cv.st = rowV(vi + L.st + v);
                uint32_t rgba[4];
                src.row(vi + L.rgba + v, rgba);
                for (int i = 0; i < 4; ++i)
                    cv.c[i] = static_cast<float>(static_cast<int32_t>(rgba[i]));
                if (L.lit)
                {
                    const V4 nrm = rowV(vi + L.normal + v);
                    V4 inten = transform(lightDir[bone], nrm.x, nrm.y, nrm.z, 1.0f);
                    inten.x = std::max(inten.x, 0.0f);
                    inten.y = std::max(inten.y, 0.0f);
                    inten.z = std::max(inten.z, 0.0f);
                    inten.w = std::max(inten.w, 0.0f);
                    const V4 col = transform(lightColour, inten.x, inten.y, inten.z, inten.w);
                    // itof0 of the vertex colour, times the light, clamped, ftoi0 (truncation).
                    cv.c[0] = static_cast<float>(static_cast<int32_t>(std::min(cv.c[0] * col.x, kLitClamp)));
                    cv.c[1] = static_cast<float>(static_cast<int32_t>(std::min(cv.c[1] * col.y, kLitClamp)));
                    cv.c[2] = static_cast<float>(static_cast<int32_t>(std::min(cv.c[2] * col.z, kLitClamp)));
                }
                allInside = allInside && inside(cv.p);
            }

            if (allInside && (tag[1] & (1u << 14)) != 0u && sink.directStrips())
            {
                // Straight to the GS as decoded vertices (no packet): the
                // values a PACKED ST/RGBAQ/XYZF2 packet would have produced.
                packet.submit(); // the state block and anything before go first
                sink.drainOthers(memory); // packets queued behind other paths, in order
                GSVertex out[64];
                for (uint32_t v = 0; v < n; ++v)
                {
                    const ClipVertex &cv = verts[v];
                    GSVertex &o = out[v];
                    const float q = 1.0f / cv.p.w;
                    o.s = cv.st.x * q;
                    o.t = cv.st.y * q;
                    o.q = cv.st.z * q;
                    if (o.q == 0.0f)
                        o.q = 1.0f;
                    o.r = static_cast<uint8_t>(static_cast<int32_t>(cv.c[0]));
                    o.g = static_cast<uint8_t>(static_cast<int32_t>(cv.c[1]));
                    o.b = static_cast<uint8_t>(static_cast<int32_t>(cv.c[2]));
                    o.a = static_cast<uint8_t>(static_cast<int32_t>(cv.c[3]));
                    const int32_t x = static_cast<int32_t>((cv.p.x * q * scale.x + offset.x) * 16.0f);
                    const int32_t y = static_cast<int32_t>((cv.p.y * q * scale.y + offset.y) * 16.0f);
                    const int32_t z = static_cast<int32_t>((cv.p.z * q * scale.z + offset.z) * 16.0f);
                    o.x = static_cast<float>(static_cast<uint32_t>(x) & 0xFFFFu) / 16.0f;
                    o.y = static_cast<float>(static_cast<uint32_t>(y) & 0xFFFFu) / 16.0f;
                    o.z = static_cast<double>((static_cast<uint32_t>(z) >> 4) & 0xFFFFFFu);
                    o.u = o.v = 0;
                    o.fog = 0;
                }
                sink.submitStrip(gs, (tag[1] >> 15) & 0x7FFu, out, n);
            }
            else if (allInside)
            {
                packet.ensure(16u + 48u * n);
                packet.tag(tag);
                for (uint32_t v = 0; v < n; ++v)
                    packet.vertex(verts[v], scale, offset);
            }
            else if (n >= 3u)
            {
                // Clipped: the surviving pieces as a triangle list (PRIM type 3).
                uint32_t listTag[4] = {tag[0], (tag[1] & ~(7u << 15)) | (3u << 15), tag[2], tag[3]};
                packet.ensure(16u + 48u * 3u);
                uint8_t *tagAt = packet.tag(listTag);
                uint32_t count = 0;
                for (uint32_t t = 0; t + 2 < n; ++t)
                {
                    ClipVertex poly[12];
                    const int m = clipTriangle(verts[t], verts[t + 1], verts[t + 2], poly);
                    for (int k = 1; k + 1 < m; ++k)
                    {
                        if (packet.used + 3u * 48u > packet.size)
                        {
                            // Finish this list and start another in a new packet.
                            uint32_t *w = reinterpret_cast<uint32_t *>(tagAt);
                            w[0] = (w[0] & ~0x7FFFu) | count;
                            packet.submit();
                            tagAt = packet.tag(listTag);
                            count = 0;
                        }
                        packet.vertex(poly[0], scale, offset);
                        packet.vertex(poly[k], scale, offset);
                        packet.vertex(poly[k + 1], scale, offset);
                        count += 3u; // NLOOP counts vertices (one register set each)
                    }
                }
                uint32_t *w = reinterpret_cast<uint32_t *>(tagAt);
                w[0] = (w[0] & ~0x7FFFu) | count;
                if (count == 0u)
                    packet.used -= 16u; // nothing survived: drop the empty tag
            }
        };

        // The strip headers, read first: the renderer takes a run's strips
        // in groups of one PRIM, and whether a group can go to it (every
        // strip has three vertices or more) must be known before the
        // group's first vertex is written into its memory.
        Strip *const strips = scratch.strips; // (the draw path is not re-entered)
        // Only build the full strip records on a miss, a segment change,
        // an independent check or a renderer decline.
        auto readHeaders = [&]() {
            uint32_t stripCount = 0;
            for (uint32_t header = top, vi = top + L.vertexBase; stripCount < 64u;)
            {
                Strip &s = strips[stripCount];
                src.row(header, s.tag);
                const uint32_t n = s.tag[0] & 0x7FFFu;
                if (n == 0u || n > 64u || ((s.tag[1] >> 28) & 0xFu) != 3u)
                    break;
                if (vi + L.st + n > kDataQwords || vi + L.rgba + n > kDataQwords ||
                    ((L.lit || L.envMap) && vi + L.normal + n > kDataQwords))
                    break;
                s.n = n;
                s.vi = vi;
                ++stripCount;
                if (s.tag[0] & 0x8000u) // EOP: the last strip
                    break;
                ++header;
                vi += n;
            }
            return stripCount;
        };
        // Headers, state, constants and ST are always current.
        // Only a complete uniform group may bypass the VU attribute rows.
        auto restore = [&]() {
            if (packed)
            {
                packed->restore(*memory);
                packed = nullptr;
            }
        };
        uint32_t stripCount = plan ? plan->count : readHeaders();
#if TS_NATIVE_RING_SELFCHECK
        bool ringChecked = false, ringDiffered = false;
        if (plan && ringCheck)
        {
            ++g_stripTotals.planChecks;
            const uint32_t count = readHeaders();
            bool diff = count != plan->count;
            unsigned oddStarts = 0;
            for (uint32_t k = 0; !diff && k < count; ++k)
            {
                const unsigned parity = (strips[k].vi - top - L.vertexBase) & 1u;
                oddStarts += parity;
                diff = (strips[k].n | (parity << 7)) != plan->codes[k] ||
                       ((strips[k].tag[1] >> 14) & 4095u) != ((plan->tag >> 14) & 4095u);
            }
            if (diff || oddStarts != plan->oddStarts || !count ||
                strips[count - 1].vi + strips[count - 1].n != top + L.vertexBase + plan->vertices)
            {
                ++g_nv2aTextureStats.ringDiffs;
                plan = nullptr;
                stripCount = count;
            }
        }
        if (plan && g_nv2aTextureStats.ringDiffs)
        {
            plan = nullptr;
            stripCount = readHeaders();
        }
#endif
        if (!plan)
            restore();
        if (stripCount == 0u)
            return false; // nothing at all: not even the state block
#if TS_NATIVE_TEXKICK_SHORTCUT
        // The texture kick (TS_NATIVE_TEXKICK_SHORTCUT above): dlSelectTextureKick's
        // template is one strip of three vertices, PACKED ST/RGBAQ/XYZF2
        // with PRE and PRIM 0x4C (a gouraud strip, texture off), EOP, on the
        // Plain entry, with its three position rows unpacked as zeros (the
        // colours are 0xFFFF V4-16 at the Plain layout's RGBA array; the ST
        // rows are whatever VU1 memory holds). Three vertices at one point
        // make a zero-area triangle, which neither the GS nor the NV2A
        // rasterises. Submit the empty run with its full state effects.
        // A run the renderer declines falls through to the path
        // below (which declines it again and takes the CPU path).
        if (!plan && gpuTransform && stripCount == 1u && strips[0].n == 3u && !L.lit && !L.envMap && !L.skinned &&
            strips[0].tag[0] == 0x00008003u && strips[0].tag[1] == 0x30264000u && strips[0].tag[2] == 0x00000412u)
        {
            uint32_t pos[3][4];
            bool zero = true;
            for (uint32_t v = 0; v < 3u && zero; ++v)
            {
                src.row(strips[0].vi + L.pos + v, pos[v]);
                zero = (pos[v][0] | pos[v][1] | pos[v][2]) == 0u;
            }
            const uint32_t prim = (strips[0].tag[1] >> 15) & 0x7FFu;
            if (zero)
            {
                sendState();
                packet.submit(); // the state block as a packet, when it had to be one
                sink.drainOthers(memory);
            }
            auto submitKick = [&]() {
                if constexpr (std::is_same_v<Sink, ProductionSink>)
                    return gs.submitEmptyXf(prim, *xc);
                GSXfCursor kick;
                if (!sink.beginXfRun(gs, prim, *xc, kick)) return false;
                sink.endXfRun(gs, kick);
                return true;
            };
            if (zero && submitKick())
            {
                TS_RENDER_COUNT(++g_renderCounters.draws);
                TS_RENDER_COUNT(++g_renderCounters.drawStrips);
                TS_RENDER_COUNT(g_renderCounters.drawVertices += 3u);
                TS_RENDER_COUNT(++g_renderCounters.gpuRuns);
                TS_NATIVE_STAT(++g_nv2aTextureStats.texKicks);
                sink.primNoDraw(gs, prim);
                return true;
            }
        }
#endif
        sendState();
        // (The strips' arrays lie back to back from top + vertexBase.)
        TS_RENDER_COUNT(++g_renderCounters.draws);
        TS_RENDER_COUNT(g_renderCounters.drawStrips += stripCount);
        TS_RENDER_COUNT(g_renderCounters.drawVertices +=
                        (plan ? plan->vertices : strips[stripCount - 1u].vi + strips[stripCount - 1u].n - (top + L.vertexBase)));

#if TS_NATIVE_RING_SELFCHECK
        g_stripTotals.setup += __builtin_ia32_rdtsc() - prepared.setupStart;
        // The strip the pipeline's first decode gives, and a cached shadow
        // of the records written into the ring.
        static GSXfVertex s_ringRef[64], s_ringShadow[64];
        auto checkRingStrip = [&](const Strip &strip, const GSXfVertex *written) {
            for (uint32_t i = 0; i < strip.n; ++i)
                src.decodeReference(L, strip.vi, i, s_ringRef[i]);
            ringChecked = true;
            if (std::memcmp(s_ringRef, written, strip.n * sizeof(GSXfVertex)) == 0)
                return;
            if (ringDiffered)
                return;
            ringDiffered = true;
            if (g_nv2aTextureStats.ringDiffs >= 16u)
                return;
            uint32_t i = 0;
            while (std::memcmp(&s_ringRef[i], &written[i], sizeof(GSXfVertex)) == 0)
                ++i;
            uint32_t word = 0;
            while (std::memcmp(reinterpret_cast<const uint8_t *>(&s_ringRef[i]) + word * 4u,
                               reinterpret_cast<const uint8_t *>(&written[i]) + word * 4u, 4) == 0)
                ++word;
            std::cout << "[TS:ringcheck] run " << g_nv2aTextureStats.ringChecked << ": strip of " << strip.n
                      << " at qword " << strip.vi << ", vertex " << i << ", word " << word << " differs" << std::endl;
        };
#endif

        // GPU path: a strip's vertices decoded from the arrays straight into
        // the renderer's transform ring through the run's cursor (one
        // joined strip; the ring is write-combined memory, written front to
        // back and never read back; legacy joins cache the last vertex),
        // or into a local array the renderer lays out itself (a triangle
        // list, flat shading). The strip header loop above keeps every
        // array inside VU1 memory, so the decode needs no wrap per vertex.
        const uint32_t kind = static_cast<uint32_t>(&L - ts_native_xf::kLayouts);
        GSXfCursor &cursor = prepared.cursor;
        auto gpuStrip = [&](const Strip &strip) {
            const uint32_t n = strip.n, vi = strip.vi;
            // M8: a source that knows where the strip's arrays lie in guest
            // RAM (R2's GuestSource) may hand it to the renderer to fetch in
            // place (a gouraud run only; the source says whether the strip
            // is eligible); what the renderer does not take goes into the
            // ring as below.
            if constexpr (requires(GSXfInPlaceStrip &ip) {
                              src.inPlaceStrip(kind, vi, n, ip);
                              sink.xfInPlace(gs, cursor, &ip, 1u);
                          })
            {
                GSXfInPlaceStrip ip;
                if (cursor.direct && src.inPlaceStrip(kind, vi, n, ip))
                {
                    sink.xfInPlace(gs, cursor, &ip, 1u);
                    if (cursor.inPlaceTaken != 0u)
                        return;
                }
            }
            if (cursor.direct)
            {
                // Room for the strip and its join, else the next segment.
#if TS_XF_COMPACT_INPUT
                const uint32_t room = cursor.compact
                    ? uint32_t(cursor.compactEnd - cursor.compactNext) / sizeof(ts_native_xf::CompactVertex)
                    : uint32_t(cursor.end - cursor.next);
                if (room < n + 2u)
#else
                if (uint32_t(cursor.end - cursor.next) < n + 2u)
#endif
                    sink.growXfCursor(gs, cursor, n + 2u);
#if TS_NATIVE_RING_SELFCHECK && TS_XF_RANGE_JOINS
                const bool prefix = cursor.odd;
#endif
                src.writeJoinedStrip(kind, cursor, vi, n);
#if TS_NATIVE_RING_SELFCHECK
                if (ringCheck)
                {
#if TS_XF_RANGE_JOINS
                    if (cursor.ranges)
                    {
                        // Replay the same writer into ordinary RAM. Check
                        // the physical prefix, parity, range and all records.
                        static GSXfVertex records[65];
                        uint8_t code = 0;
                        GSXfCursor scratch{};
                        scratch.direct = true;
                        scratch.odd = prefix;
                        scratch.ranges = &code;
                        scratch.compact = cursor.compact;
                        if (scratch.compact)
                            scratch.compactNext = reinterpret_cast<uint8_t *>(records);
                        else
                            scratch.next = records;
                        src.writeJoinedStrip(kind, scratch, vi, n);
                        const uint32_t len = n + unsigned(prefix);
                        ringDiffered |= code != (n | (unsigned(prefix) << 7)) ||
                            scratch.odd != (prefix ^ bool(n & 1u)) || scratch.strips != 1 || scratch.vertices != n;
#if TS_XF_COMPACT_INPUT
                        if (scratch.compact)
                        {
                            using namespace gs_xf_compact;
                            const auto *bytes = reinterpret_cast<const uint8_t *>(records);
                            ringDiffered |= scratch.compactNext != bytes + len * sizeof(CompactVertex);
                            if (prefix)
                                ringDiffered |= std::memcmp(bytes, bytes + sizeof(CompactVertex), sizeof(CompactVertex)) != 0;
                            for (uint32_t i = 0; i < n; ++i)
                            {
                                CompactVertex v;
                                std::memcpy(&v, bytes + (i + unsigned(prefix)) * sizeof(v), sizeof(v));
                                fullFromCompact(L.envMap, s_ringShadow[i], v);
                            }
                            checkRingStrip(strip, s_ringShadow);
                            return;
                        }
#endif
                        ringDiffered |= scratch.next != records + len;
                        if (prefix)
                            ringDiffered |= std::memcmp(records, records + 1, sizeof(*records)) != 0;
                        checkRingStrip(strip, records + unsigned(prefix));
                        return;
                    }
#endif
                    // The legacy writer caches its last vertex.
                    src.decodeStrip(kind, vi, n - 1u, s_ringShadow);
                    s_ringShadow[n - 1u] = cursor.last;
                    checkRingStrip(strip, s_ringShadow);
                }
#endif
            }
            else
            {
                GSXfVertex list[64];
                src.decodeStrip(kind, vi, n, list);
#if TS_NATIVE_RING_SELFCHECK
                if (ringCheck)
                    checkRingStrip(strip, list);
#endif
                sink.emitXfStrip(gs, list, n);
            }
        };

        // A strip the renderer transforms: PRE set (the tag carries PRIM).
        auto gpuEligible = [&](const Strip &s) { return gpuTransform && (s.tag[1] & (1u << 14)) != 0u; };
        for (uint32_t i = 0; i < stripCount;)
        {
            if (!plan && !gpuEligible(strips[i]))
            {
                cpuStrip(strips[i].tag, strips[i].n, strips[i].vi);
                ++i;
                continue;
            }
            // The run of strips of one PRIM, back to back, the renderer takes
            // as one call, in order with everything else. A strip of fewer
            // than three vertices sends the whole group to the CPU path (as
            // the renderer declined such a group before).
            const uint32_t prim = ((plan ? plan->tag : strips[i].tag[1]) >> 15) & 0x7FFu;
            uint32_t j = plan ? stripCount : i;
            bool ok = true;
            while (j < stripCount && gpuEligible(strips[j]) && ((strips[j].tag[1] >> 15) & 0x7FFu) == prim)
            {
                ok = ok && strips[j].n >= 3u;
                ++j;
            }
#if TS_NATIVE_RING_SELFCHECK
            const uint64_t beginStart = __builtin_ia32_rdtsc();
#endif
            // A uniform group can arrive with its state already applied.
            // In that case the cursor belongs to this group, including
            // when the renderer declined and already released its lock.
            bool opened = prepared.opened;
            if (!prepared.consumed)
            {
                packet.submit();
                sink.drainOthers(memory);
                opened = ok && sink.beginXfRun(gs, prim, *xc, cursor);
            }
#if TS_NATIVE_RING_SELFCHECK
            g_stripTotals.begin += __builtin_ia32_rdtsc() - beginStart;
#endif
            if (opened)
            {
                TS_RENDER_COUNT(++g_renderCounters.gpuRuns);
                TS_RENDER_COUNT(g_renderCounters.flatRuns += cursor.direct ? 0u : 1u);
                TS_RENDER_COUNT(g_renderCounters.mergedRuns += cursor.direct && cursor.join ? 1u : 0u);
#if TS_NATIVE_RING_SELFCHECK
                const uint64_t stripStart = __builtin_ia32_rdtsc();
#endif
                bool batched = false;
#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
                if constexpr (std::is_same_v<Source, VuSource>)
                {
                    if (cursor.direct && cursor.ranges && cursor.compact == (!L.lit && !L.skinned))
                    {
                        using namespace ts_native_xf;
                        const uint32_t firstVi = plan ? top + L.vertexBase : strips[i].vi;
                        const uint32_t limit = plan ? firstVi + plan->vertices : strips[j-1].vi + strips[j-1].n;
                        batched = groupFits(cursor, firstVi, limit, j - i);
#if TS_NATIVE_RING_SELFCHECK
                        const uint32_t n = limit - firstVi;
                        batched &= !ringDiffered && !g_nv2aTextureStats.ringDiffs;
                        if (batched && ringCheck)
                        {
                            // All source rows are bounded by the VU memory
                            // size. The shadow never reads GPU ring memory.
                            alignas(16) static GSXfVertex shadow[kDataQwords + 64];
                            static uint8_t codes[64];
                            auto *base = reinterpret_cast<uint8_t *>(shadow);
                            GSXfCursor tmp{};
                            tmp.odd = cursor.odd;
                            tmp.ranges = codes;
                            tmp.compact = cursor.compact;
                            if (tmp.compact) tmp.compactNext = base;
                            else tmp.next = shadow;
                            // Use a disjoint tail of the existing CPU shadow.
                            // Reconstruct records from the GPU's attribute offsets
                            // independently of the writer's plane pointers.
                            constexpr uint32_t planeCapacity = 128;
                            auto *const testRing = reinterpret_cast<uint8_t *>(shadow + 128);
                            // Match the alignment of the live position array.
                            const uint32_t startSlot = (uintptr_t(cursor.planes.color) >> 2) & 31u;
                            if (cursor.planes.xyz && plan)
                            {
                                // Exercise each live alignment. The private shadow
                                // has room on both sides of every written span.
                                // Include 16 bytes per slot of spare shadow as
                                // the reference for the widest plane's margins.
                                static_assert(sizeof(shadow) >= 128 * sizeof(GSXfVertex) +
                                              planeCapacity * (GSXfPlanes::bytes + 16u));
                                std::memset(testRing, 0xa5, planeCapacity * (GSXfPlanes::bytes + 16u));
                                tmp.planes.bind(testRing, planeCapacity, startSlot);
                            }
                            writeGroup(kind, tmp, src.data, strips + i, j - i, plan, firstVi,
                                       packed ? packed->bank : nullptr);
                            if (tmp.planes.xyz)
                            {
                                const unsigned physical = std::min(tmp.planes.written, planeCapacity - startSlot);
                                ringDiffered |= physical != tmp.planes.written;
                                // Check the storage outside the intended records,
                                // including planes disabled by this shader.
                                auto checkMargins = [&](unsigned plane, unsigned stride, bool active) {
                                    const auto *p = testRing + plane * planeCapacity;
                                    const unsigned begin = startSlot * stride;
                                    const unsigned end = begin + (active ? physical * stride : 0);
                                    const auto *fill = testRing + planeCapacity * GSXfPlanes::bytes;
                                    ringDiffered |= std::memcmp(p, fill, begin) != 0;
                                    ringDiffered |= std::memcmp(p + end, fill, planeCapacity * stride - end) != 0;
                                };
                                checkMargins(0, 12, true);
                                checkMargins(12, 12, L.lit || L.envMap);
                                checkMargins(24, 16, !L.envMap);
                                checkMargins(40, 4, true);
                                for (unsigned r = 0; r < physical; ++r)
                                {
                                    const unsigned slot = startSlot + r;
                                    GSXfVertex rec{};
                                    std::memcpy(&rec.x, testRing + 12 * slot, 12);
                                    if (L.lit || L.envMap)
                                        std::memcpy(&rec.nx, testRing + 12 * planeCapacity + 12 * slot, 12);
                                    // Reconstruct the reference D3D word after the
                                    // planar vertex program's red/blue exchange.
                                    const auto *rgba = testRing + 40 * planeCapacity + 4 * slot;
                                    rec.color = uint32_t(rgba[2]) | (uint32_t(rgba[1]) << 8) |
                                                (uint32_t(rgba[0]) << 16) | (uint32_t(rgba[3]) << 24);
                                    if (L.envMap) rec.q = 1.f;
                                    else std::memcpy(&rec.s, testRing + 24 * planeCapacity + 16 * slot, 16);
                                    if (tmp.compact)
                                    {
                                        const auto narrow = gs_xf_compact::compactFromFull(L.envMap, rec);
                                        std::memcpy(base + r * sizeof(narrow), &narrow, sizeof(narrow));
                                    }
                                    else shadow[r] = rec;
                                }
                            }
                            // Expand before the independent reference reads.
                            // The snapshot's payload is immutable until return.
                            if (packed) packed->restore(*memory);
                            bool odd = cursor.odd;
                            uint32_t offset = 0;
                            const uint32_t stride = tmp.compact ? sizeof(CompactVertex) : sizeof(GSXfVertex);
                            for (uint32_t k = i; k < j; ++k)
                            {
                                const Strip &s = strips[k];
                                ringDiffered |= codes[k-i] != (s.n | (unsigned(odd) << 7));
                                if (odd)
                                {
                                    const auto *prefix = base + offset++ * stride;
                                    ringDiffered |= std::memcmp(prefix, prefix + stride, stride) != 0;
                                }
                                if (tmp.compact)
                                {
                                    for (uint32_t v = 0; v < s.n; ++v)
                                    {
                                        CompactVertex rec;
                                        std::memcpy(&rec, base + (offset + v) * stride, sizeof(rec));
                                        fullFromCompact(L.envMap, s_ringShadow[v], rec);
                                    }
                                    checkRingStrip(s, s_ringShadow);
                                }
                                else
                                    checkRingStrip(s, shadow + offset);
                                offset += s.n;
                                odd ^= (s.n & 1u) != 0;
                            }
                            if (tmp.planes.xyz) ringDiffered |= offset != tmp.planes.written;
                            ringDiffered |= !tmp.join || tmp.odd != odd || tmp.vertices != n || tmp.strips != j - i ||
                                (tmp.compact ? tmp.compactNext != base + offset * stride : tmp.next != shadow + offset);
                            ++g_stripTotals.checked;
                            batched = !ringDiffered;
                        }
#endif
                        if (batched)
                            emitGroup(kind, cursor, src.data, strips + i, j - i, plan, firstVi, packed);
                    }
                }
#endif
                if (!batched)
                {
                    restore();
                    if (plan)
                        readHeaders();
#if TS_NATIVE_RING_SELFCHECK
                    ++g_stripTotals.fallback;
#endif
                    for (uint32_t k = i; k < j; ++k)
                        gpuStrip(strips[k]);
                }
#if TS_NATIVE_RING_SELFCHECK
                g_stripCycles += __builtin_ia32_rdtsc() - stripStart;
#endif
                sink.endXfRun(gs, cursor);
            }
            else
            {
                restore();
                if (plan)
                    readHeaders();
                TS_RENDER_COUNT(g_renderCounters.declinedRuns += ok ? 1u : 0u);
                for (uint32_t k = i; k < j; ++k)
                    cpuStrip(strips[k].tag, strips[k].n, strips[k].vi);
            }
            i = j;
        }
#if TS_NATIVE_RING_SELFCHECK
        if (ringChecked)
        {
            ++g_nv2aTextureStats.ringChecked;
            if (ringDiffered)
                ++g_nv2aTextureStats.ringDiffs;
        }
#endif
        packet.submit(); // the state block and the strips
        return true;
    }

    // A draw entry's batch at `top`: strip headers (GIF tags; NLOOP = vertex
    // count, EOP on the last) from top+0, vertex arrays from top+vertexBase,
    // the render-state block (one A+D GIF packet) at top+216. The vertices
    // are transformed, lit and clipped, and the GS gets the same packets the
    // microprogram would have kicked (strips in GS screen space, three
    // registers a vertex) - on the renderer's path, as raw vertices for its
    // transform programs. False: not a batch this code takes (the exact
    // translator runs the entry).
    template <class Source, class Sink>
    bool runDrawT(const Layout &L, Source &src, uint32_t top, PS2Memory *memory, GS &gs, Sink &sink)
    {
#if TS_NATIVE_RING_SELFCHECK
        const uint64_t setupStart = __builtin_ia32_rdtsc();
#endif
        const uint8_t *const data = src.vuData(); // the constant rows

        // Render-state block: one packed A+D packet.
        uint32_t stateTag[4];
        src.row(top + 216u, stateTag);
        const uint32_t nloop = stateTag[0] & 0x7FFFu, nreg = (stateTag[1] >> 28) ? (stateTag[1] >> 28) : 16u;
        const uint32_t stateQwords = 1u + nloop * nreg;
        if (stateQwords > 32u || ((top + 216u + stateQwords) > kDataQwords))
            return false;
        const uint8_t *const stateBlock = src.rows(top + 216u);
        const uint32_t stateBytes = stateQwords * 16u;

        const bool gpuTransform = sink.gpuTransform();
#if TS_NATIVE_DRAW_SELFCHECK
        static uint32_t s_runs = 0;
        const bool check = gpuTransform && g_nv2aTextureStats.drawChecked < TS_NATIVE_DRAW_SELFCHECK_RUNS &&
                           (s_runs++ % TS_NATIVE_DRAW_SELFCHECK_EVERY) == 0u;
#else
        const bool check = false;
#endif
        // On the renderer's path the block is decoded once (materialFor) and
        // applied to the GS front end directly: no GIF packet, and a repeat
        // of the block before it applies nothing.
        bool materialFound = false;
        const GS::StateBlock *material = gpuTransform ? materialFor(stateBlock, stateBytes, materialFound) : nullptr;
        // The GPU transform's constants (raw VU1 rows) for this batch.
        GSXfConstants *xc = nullptr;
        if (gpuTransform)
        {
            xc = &transformConstants(data, check);
            xc->variant = L.envMap ? GSXfConstants::EnvMap
                          : L.skinned ? GSXfConstants::Skinned
                          : L.lit     ? GSXfConstants::Lit
                                      : GSXfConstants::Plain;
            xc->check = check ? 1u : 0u;
        }

        const StripPlan *plan = nullptr;
#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
        StripPlan localPlan;
        if constexpr (std::is_same_v<Source, VuSource> && std::is_same_v<Sink, ProductionSink>)
            if (gpuTransform && material && !sink.othersQueued(memory))
            {
                // A part plan is local to this MSCAL. Material, program,
                // TOP and GIF arbitration still have to allow a GPU draw.
                plan = src.packed && src.packed->bank->layout == &L ? src.packed->plan : nullptr;
                if (!plan) plan = planFor(localPlan, data, top, L);
#if TS_NATIVE_RING_SELFCHECK
                if (plan) ++g_stripTotals.uniform;
#endif
            }
#endif
        ts_geometry::Draw *packed = nullptr;
        if constexpr (std::is_same_v<Source, VuSource>)
            packed = src.packed;
        if (packed && (!plan || !packed->bank->covers(plan->vertices)))
        {
#if defined(PLATFORM_XBOX)
            if (packed->sequence) packed->sequence->finish();
#endif
            packed->restore(*memory);
            packed = nullptr;
        }
#if TS_NATIVE_RING_SELFCHECK
        static uint32_t s_ringRuns = 0;
        const bool ringCheck = gpuTransform && (s_ringRuns++ % TS_NATIVE_RING_SELFCHECK_EVERY) == 0u;
        const bool inspect = check || ringCheck || g_nv2aTextureStats.ringDiffs;
#else
        [[maybe_unused]] const bool inspect = check;
#endif
        DrawSetup prepared{stateBlock, stateBytes, material, xc, plan, packed, gpuTransform, materialFound, check,
#if TS_NATIVE_RING_SELFCHECK
                           ringCheck, setupStart,
#endif
        };
#if defined(PLATFORM_XBOX) && TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
        // Common case: one validated PRE group, one material, one ring
        // reservation. No packet, CPU matrices, clip vertices or per-strip
        // records on this call frame. Never retry an applied material.
        if constexpr (std::is_same_v<Source, VuSource> && std::is_same_v<Sink, ProductionSink>)
        {
            if (plan && !inspect)
            {
                const uint32_t prim = (plan->tag >> 15) & 0x7ffu;
                GSXfCursor &cursor = prepared.cursor;
                const uint32_t first = top + L.vertexBase;
                // Only offer a complete, nonwrapping group. The backend
                // decides the winding and available room after state changes.
                if (plan->vertices <= 64u && (L.lit || first + plan->vertices + 128u <= kDataQwords))
                    cursor.group = {uint8_t(plan->vertices), plan->count, uint8_t(plan->oddStarts), 0, 0};
#if TS_NATIVE_RING_SELFCHECK
                const uint64_t begin = __builtin_ia32_rdtsc();
                g_stripTotals.setup += begin - setupStart;
#endif
                auto *const sequence = packed ? packed->sequence : nullptr;
                const auto result = gs.beginMaterialRun(*material, prim, *xc, cursor, prepared.opened, sequence);
                prepared.consumed = result != GS::StateBlockResult::NotApplied;
#if TS_NATIVE_RING_SELFCHECK
                prepared.setupStart = __builtin_ia32_rdtsc();
                g_stripTotals.begin += prepared.setupStart - begin;
                g_stripTotals.fused += prepared.consumed;
                g_stripTotals.fusedRepeat += result == GS::StateBlockResult::Repeated;
#endif
                if (prepared.consumed)
                {
                    TS_NATIVE_STAT(result == GS::StateBlockResult::Repeated ? ++g_nv2aTextureStats.materialRepeats
                                   : materialFound ? ++g_nv2aTextureStats.materialHits : ++g_nv2aTextureStats.materialMisses);
                    if (cursor.group.reserved ||
                        (prepared.opened && cursor.direct && cursor.ranges && cursor.compact == (!L.lit && !L.skinned) &&
                         groupFits(cursor, first, first + plan->vertices, plan->count)))
                    {
                        TS_RENDER_COUNT(++g_renderCounters.draws);
                        TS_RENDER_COUNT(g_renderCounters.drawStrips += plan->count);
                        TS_RENDER_COUNT(g_renderCounters.drawVertices += plan->vertices);
                        TS_RENDER_COUNT(++g_renderCounters.gpuRuns);
                        TS_RENDER_COUNT(g_renderCounters.mergedRuns += cursor.join ? 1u : 0u);
                        const auto kind = uint32_t(&L - ts_native_xf::kLayouts);
                        emitGroup(kind, cursor, data, nullptr, plan->count, plan, first, packed);
#if TS_NATIVE_RING_SELFCHECK
                        ++g_stripTotals.streamed;
                        g_stripCycles += __builtin_ia32_rdtsc() - prepared.setupStart;
#endif
                        gs.endXfRun(cursor, packed && packed->following ? sequence : nullptr);
                        return true;
                    }
                }
            }
        }
#endif
        // An inspection, a missing plane or another GIF path can
        // bypass beginMaterialRun. Release any previous group's lock
        // before general replay, including packet submission and drains.
#if defined(PLATFORM_XBOX)
        if constexpr (std::is_same_v<Source, VuSource>)
            if (src.packed && src.packed->sequence) src.packed->sequence->finish();
#endif
        return runDrawGeneral(L, src, top, memory, gs, sink, prepared);
    }
}

// ---- Exported by vu1_native_ts.cpp (section 6, I-3).

// The VU1 data rows (16 bytes each, 1024 in all) the program at pc reads
// when started with TOP = top: the rows the debt map (D2) must settle before
// the program runs. The window wraps at 1024 like VU1 addresses (first +
// count may pass 1024: a draw entry's runs from TOP round to the constant
// rows). An entry this program does not recognise, or an interpreted
// program, reads everything: first 0, count 1024. (C-XF: the kick and the
// draw entries narrowed; the constant entries read everything.)
void vu1NativeReadWindow(uint32_t pc, uint32_t top, uint32_t *first, uint32_t *count);

// The microprogram's constant entries (0x3af8 .. 0x3f00: the batch's rows
// copied into the fixed constant slots, the matrix products), run without
// an MSCAL (C-REC's prologue token calls them directly): true when pc is one
// and it ran; false for a draw entry, the kick (0x3fe0) or anything else.
// vuData: VU1 data memory; top: the run's TOP.
bool vu1NativeConstantEntry(uint32_t pc, uint8_t *vuData, uint32_t top);
// The draw entries' layout (vu1_native_xf.h), null when pc is not one: a
// records builder maps a batch's UNPACK rows by it.
const ts_native_xf::Layout *vu1NativeDrawLayout(uint32_t pc);
