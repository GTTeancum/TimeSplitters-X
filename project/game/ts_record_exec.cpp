// R1, the records engine's replay (ts_record_desc.h; src/xbox/PUSH-BC-PLAN.md
// section 3.1; owned by C-REC). A chain token the decoder reaches at a
// command boundary runs its descriptor's ops through the decoder's own
// helpers except for contiguous V3-32 and V4 uploads. Those write the same
// VU rows directly and are covered by the independent T0 comparison.
// What it skips is the
// decoder's per-command work on the chain: reading the pieces, parsing the
// VIFcodes, the NOP and FLUSH commands. The ops' sources are asked for one
// batch ahead: while batch b's program runs (its MSCAL), the bounded lines of
// batch b+1's data are on their way.
#if defined(PLATFORM_XBOX)
#include "ts_record_desc.h"
#include "ts_geometry.h"

#include "runtime/ps2_memory.h"
#include "runtime/ps2_vif1_reader.h"
#include "runtime/ps2_vu1_watch.h"
#if TS_XBOX60_QA
#include "../../src/xbox/xbox_perf.h"
#include "../../src/xbox/gs_nv2a_backend.h"
#endif

#include <xmmintrin.h>

namespace
{
    enum : uint8_t
    {
        kMark = 0x07,
        kMscal = 0x14,
        kMscalf = 0x15,
    };
    // An UNPACK reads at most 256 vectors of 16 bytes: its span reader is
    // given that much (it reads only what the command's size says; the
    // builder checked the bytes lie in one payload).
    constexpr uint32_t kUnpackSpan = 256u * 16u;

#if TS_XBOX60_QA
    struct UploadTotals
    {
        uint32_t rows[3] = {}, xyz = 0, other = 0, packets = 0;
        uint64_t replay = 0, replayNative = 0;
        uint32_t linear = 0, chains = 0, bytes = 0;
        uint32_t alignedGroups = 0, tails = 0, expanded = 0;
        uint32_t prefetched = 0, prefetchSamples = 0;
        uint64_t prefetchCycles = 0;
        uint32_t parts = 0, partArrays = 0, plans = 0, partDiffs = 0, partChecks = 0;
        uint32_t formats[16] = {}, masked = 0, mode = 0, strided = 0;
    } s_uploads;
    void uploadReport(XboxReportLine &line)
    {
        static Vif1Timing last;
        static UploadTotals previous;
        static uint32_t frame = 0;
        const uint32_t frames = g_nv2aTextureStats.gameFrames - frame;
        line.add(" f=%u packets=%u rows32=%u rows16=%u rows8=%u other=%u walkK=%u decodeK=%u",
                 frames, s_uploads.packets - previous.packets, s_uploads.rows[0] - previous.rows[0],
                 s_uploads.rows[1] - previous.rows[1], s_uploads.rows[2] - previous.rows[2],
                 s_uploads.other - previous.other, unsigned((g_vif1Timing.walk - last.walk) / 1000u),
                 unsigned((g_vif1Timing.decode - last.decode) / 1000u));
        const uint64_t total = (s_uploads.replay - previous.replay) / 1000u;
        const uint64_t native = s_uploads.replayNative - previous.replayNative;
        line.add(" xyz=%u replayK=%u mask=%u mode=%u stride=%u drawdiff=%u/%u ringdiff=%u/%u",
                 s_uploads.xyz - previous.xyz, unsigned(total > native ? total - native : 0),
                 s_uploads.masked - previous.masked, s_uploads.mode - previous.mode,
                 s_uploads.strided - previous.strided, g_nv2aTextureStats.drawDiffs,
                 g_nv2aTextureStats.drawChecked, g_nv2aTextureStats.ringDiffs, g_nv2aTextureStats.ringChecked);
        line.add(" linear=%u chains=%u bytes=%u", s_uploads.linear - previous.linear,
                 s_uploads.chains - previous.chains, s_uploads.bytes - previous.bytes);
        line.add(" aligned=%u tails=%u expanded=%u", s_uploads.alignedGroups - previous.alignedGroups,
                 s_uploads.tails - previous.tails, s_uploads.expanded - previous.expanded);
        line.add(" parts=%u arrays=%u plans=%u partDiff=%u/%u", s_uploads.parts - previous.parts,
                 s_uploads.partArrays - previous.partArrays, s_uploads.plans - previous.plans,
                 s_uploads.partDiffs, s_uploads.partChecks);
        for (unsigned i = 0; i < 16; ++i)
            if (const uint32_t n = s_uploads.formats[i] - previous.formats[i])
                line.add(" fmt%u=%u", i, n);
        frame = g_nv2aTextureStats.gameFrames;
        previous = s_uploads;
        last = g_vif1Timing;
    }
    [[maybe_unused]] const bool s_reportUploads = xboxRegisterReportLine("[TS:upload]", &uploadReport);
#endif

    // Two V4-8 rows per bounded load. Unpack bytes to words and then
    // to full dwords, keeping the sign bits through both stages. Close
    // MMX before returning to any C++ call (MMX aliases x87 registers).
    template <bool usn>
    inline void expandBytes(uint8_t *dst, const uint8_t *src, uint32_t count)
    {
        if (count >= 2)
        {
            // Recent clang headers lower even the pi8 intrinsics to SSE2.
            // Use the original MMX encodings and keep the entire region,
            // including EMMS, in one block with no intervening calls.
            unsigned pairs = count / 2;
            count &= 1u;
            const int32_t mask = usn ? 0 : -1;
            __asm__ volatile(
                "movd %[mask], %%mm7\n\t"
                "punpckldq %%mm7, %%mm7\n\t"
                "1:\n\t"
                "movq (%[src]), %%mm0\n\t"
                "pxor %%mm2, %%mm2\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpgtb %%mm0, %%mm2\n\t"      // 0 > byte
                "pand %%mm7, %%mm2\n\t"
                "punpcklbw %%mm2, %%mm0\n\t"
                "punpckhbw %%mm2, %%mm1\n\t"
                "movq %%mm2, %%mm3\n\t"
                "punpcklbw %%mm2, %%mm2\n\t"    // low four sign words
                "punpckhbw %%mm3, %%mm3\n\t"    // high four sign words
                "movq %%mm0, %%mm4\n\t"
                "movq %%mm1, %%mm5\n\t"
                "punpcklwd %%mm2, %%mm0\n\t"
                "punpckhwd %%mm2, %%mm4\n\t"
                "punpcklwd %%mm3, %%mm1\n\t"
                "punpckhwd %%mm3, %%mm5\n\t"
                "movq %%mm0, (%[dst])\n\t"
                "movq %%mm4, 8(%[dst])\n\t"
                "movq %%mm1, 16(%[dst])\n\t"
                "movq %%mm5, 24(%[dst])\n\t"
                "addl $8, %[src]\n\t"
                "addl $32, %[dst]\n\t"
                "decl %[pairs]\n\t"
                "jnz 1b\n\t"
                "emms"
                : [src] "+&r"(src), [dst] "+&r"(dst), [pairs] "+&r"(pairs)
                : [mask] "rm"(mask)
                : "cc", "memory", "mm0", "mm1", "mm2", "mm3", "mm4", "mm5", "mm7");
        }
        if (count)
        {
            for (unsigned lane = 0; lane < 4; ++lane)
            {
                const int32_t v = usn ? int32_t(src[lane]) : int32_t(int8_t(src[lane]));
                __builtin_memcpy(dst + lane * 4, &v, 4);
            }
        }
    }

    template <typename T>
    inline void expandRows(uint8_t *dst, const uint8_t *src, uint32_t count)
    {
        // The precalc builder guarantees all input lanes are contiguous.
        // Source addresses are word-aligned at best. Preserve sign extension
        // exactly, including the upper bytes that the shader does not read.
#pragma clang loop unroll_count(4)
        for (; count; --count, src += 4 * sizeof(T), dst += 16)
        {
            T lanes[4];
            std::memcpy(lanes, src, sizeof(lanes));
            const int32_t row[4] = {lanes[0], lanes[1], lanes[2], lanes[3]};
            std::memcpy(dst, row, sizeof(row));
        }
    }

    template <bool linear = false, bool account = true>
    __attribute__((always_inline)) inline bool uploadRows(
        PS2Memory &memory, uint32_t cmd, const uint8_t *src, PS2Memory::Vif1UnpackCounts &counts, uint32_t top = 0)
    {
#if TS_VU1_DEBT_SITES
        return false;
#else
        // No future reads of a guest address. Materialize the written lanes
        // immediately at the same point in the command stream as UNPACK.
        // A different cycle, mask, mode, unsupported format or wrapping write
        // stays with the full decoder. The old path in the differential
        // check still parses the original pieces independently.
        const VIFRegisters &regs = memory.vif1_regs;
        const uint32_t format = (cmd >> 24) & 31u;
        const uint32_t vl = format - 12u;
        const uint32_t n = (((cmd >> 16) - 1u) & 255u) + 1u;
        uint32_t row = top + (cmd & 1023u);
        if constexpr (!linear)
        {
            if ((vl > 2u && format != 8u) || (regs.mode & 3u) || ((regs.cycle ^ (regs.cycle >> 8)) & 255u))
                return false;
            row = (cmd + ((cmd & 0x8000u) ? regs.tops : 0u)) & 1023u;
            if (row + n > 1024u || !memory.getVU1Data())
                return false;
            g_vu1WatchedRows.note(row, n);
        }
        uint8_t *dst = memory.getVU1Data() + row * 16u;
        if (format == 8u)
        {
            // Only XYZ is present. A 16-byte load could cross the payload
            // boundary and a 16-byte store would destroy the previous W.
#pragma clang loop unroll_count(4)
            for (uint32_t i = 0; i < n; ++i, src += 12, dst += 16)
            {
                _mm_storel_pi(reinterpret_cast<__m64 *>(dst),
                              _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64 *>(src)));
                std::memcpy(dst + 8, src + 8, 4);
            }
        }
        else if (!vl)
        {
            uint32_t left = n;
            for (; left >= 4; left -= 4, src += 64, dst += 64)
            {
                if (!linear && left > 10)
                {
                    vif1PrefetchLine(src + 128);
                    vif1PrefetchLine(src + 160);
                }
                const float *s = reinterpret_cast<const float *>(src);
                float *d = reinterpret_cast<float *>(dst);
                _mm_storeu_ps(d, _mm_loadu_ps(s));
                _mm_storeu_ps(d + 4, _mm_loadu_ps(s + 4));
                _mm_storeu_ps(d + 8, _mm_loadu_ps(s + 8));
                _mm_storeu_ps(d + 12, _mm_loadu_ps(s + 12));
            }
            for (; left; --left, src += 16, dst += 16)
                _mm_storeu_ps(reinterpret_cast<float *>(dst), _mm_loadu_ps(reinterpret_cast<const float *>(src)));
        }
        else if (!linear && vl == 1u)
        {
            if (cmd & 0x4000u) expandRows<uint16_t>(dst, src, n);
            else expandRows<int16_t>(dst, src, n);
        }
        else
        {
            if (cmd & 0x4000u) expandBytes<true>(dst, src, n);
            else expandBytes<false>(dst, src, n);
        }
        if constexpr (account)
        {
            counts.fast += n;
#if TS_XBOX60_QA
            if (format == 8u) s_uploads.xyz += n;
            else s_uploads.rows[vl] += n;
#endif
        }
        return true;
#endif
    }

    inline uint32_t payloadBytes(uint32_t cmd)
    {
        const unsigned op = (cmd >> 24) & 127u;
        return ((((cmd >> 16) - 1u) & 255u) + 1u) * (op == 0x68 ? 12u : op == 0x6c ? 16u : 4u);
    }

    // Only request lines inside an array's storage. Aligned precalculated
    // arrays can start halfway through a 32-byte CPU cache line.
    inline void prefetchSpan(const uint8_t *data, unsigned bytes)
    {
        const auto *p = reinterpret_cast<const char *>(data);
        _mm_prefetch(p, _MM_HINT_T0);
        unsigned offset = 32u - (uintptr_t(p) & 31u);
        for (; offset + 96u < bytes; offset += 128u)
        {
            _mm_prefetch(p + offset, _MM_HINT_T0);
            _mm_prefetch(p + offset + 32, _MM_HINT_T0);
            _mm_prefetch(p + offset + 64, _MM_HINT_T0);
            _mm_prefetch(p + offset + 96, _MM_HINT_T0);
        }
        for (; offset < bytes; offset += 32u)
            _mm_prefetch(p + offset, _MM_HINT_T0);
    }

    // Eight padded vertices occupy three cache lines per XYZ stream
    // and one per byte stream. Walk these together. An array starting
    // halfway into a line can also touch a final half-line. compilePart
    // records which ones need it, without retaining any payload bytes.
    template<bool lit, bool skin>
    inline void prefetchPlanes(ts_record::PartShape part, const uint8_t *xyz, const uint8_t *color,
                               const uint8_t *normal, const uint8_t *bone)
    {
        using Shape = ts_record::PartShape;
        auto hint = [](const uint8_t *p) { _mm_prefetch(reinterpret_cast<const char *>(p), _MM_HINT_T0); };
        const unsigned bytes = part.padded * 4u;
        const unsigned full = bytes & ~31u;
#pragma clang loop unroll(disable)
        for (unsigned i = 0; i < full; i += 32)
        {
            hint(xyz + 3 * i);
            hint(xyz + 3 * i + 32);
            hint(xyz + 3 * i + 64);
            if constexpr (lit)
            {
                hint(normal + 3 * i);
                hint(normal + 3 * i + 32);
                hint(normal + 3 * i + 64);
            }
            hint(color + i);
            if constexpr (skin) hint(bone + i);
        }
        if (bytes != full)
        {
            // Four remaining vertices occupy 48 and 16 bytes. Both
            // permitted start alignments touch exactly two and one lines.
            hint(xyz + 3 * full);
            hint(xyz + 3 * full + 32);
            if constexpr (lit)
            {
                hint(normal + 3 * full);
                hint(normal + 3 * full + 32);
            }
            hint(color + full);
            if constexpr (skin) hint(bone + full);
        }
        else if (part.flags & (Shape::XyzTail | Shape::ColorTail | Shape::NormalTail | Shape::BoneTail))
        {
            if (part.flags & Shape::XyzTail) hint(xyz + (3 * bytes - 16));
            if (part.flags & Shape::ColorTail) hint(color + (bytes - 16));
            if constexpr (lit)
                if (part.flags & Shape::NormalTail) hint(normal + (3 * bytes - 16));
            if constexpr (skin)
                if (part.flags & Shape::BoneTail) hint(bone + (bytes - 16));
        }
    }

    template <bool linear = false>
    inline const ts_record::RecOp *prefetchBatch(const ts_record::RecOp *op, const ts_record::RecOp *end)
    {
        if constexpr (linear)
        {
            if (op < end && op->cmd == ts_record::kPartCycle && op->part.headers)
            {
                const auto part = op->part;
#if TS_XBOX60_QA
                const bool sample = !(s_uploads.prefetched++ & 255u);
                const uint64_t start = sample ? __builtin_ia32_rdtsc() : 0;
#endif
                const auto *a = op + 1;
                prefetchSpan(a++->data, part.headers * 16u);
                const auto *xyz = a++->data;
                const auto *bone = part.skinned() ? a++->data : nullptr;
                const auto *stq = a++->data;
                const auto *color = a++->data;
                const auto *normal = part.lit() ? a++->data : nullptr;
                if (part.skinned())
                    prefetchPlanes<true, true>(part, xyz, color, normal, bone);
                else if (part.lit())
                    prefetchPlanes<true, false>(part, xyz, color, normal, nullptr);
                else
                    prefetchPlanes<false, false>(part, xyz, color, nullptr, nullptr);
                prefetchSpan(stq, part.vertices * 16u);
                if (part.material())
                {
                    // Seven aligned vectors touch four lines at either alignment.
                    const auto *p = reinterpret_cast<const char *>(a++->data);
                    _mm_prefetch(p, _MM_HINT_T0);
                    _mm_prefetch(p + 32, _MM_HINT_T0);
                    _mm_prefetch(p + 64, _MM_HINT_T0);
                    _mm_prefetch(p + 96, _MM_HINT_T0);
                }
#if TS_XBOX60_QA
                if (sample)
                {
                    s_uploads.prefetchCycles += __builtin_ia32_rdtsc() - start;
                    ++s_uploads.prefetchSamples;
                }
#endif
                return a;
            }
        }
        for (; op < end; ++op)
        {
            const uint8_t opcode = (op->cmd >> 24) & 0x7F;
            if (opcode == kMscal || opcode == kMscalf)
                break;
            // Immediates have no payload. A linear STCYCL's spare
            // word may contain a part shape instead of a null pointer.
            if (opcode <= kMark)
                continue;
            if constexpr (linear)
                prefetchSpan(op->data, payloadBytes(op->cmd));
            else
                _mm_prefetch(reinterpret_cast<const char *>(op->data), _MM_HINT_T0);
        }
        return op;
    }

#if !TS_VU1_DEBT_SITES
    // Two TOP windows can alternate across chains. Attribute uploads
    // replace a prefix. Keep its longest live tail so restoring
    // after a shorter upload still reproduces the complete VU data image.
    // These buffers are private to the synchronous renderer, like its
    // vertex scratch. The worker and dry replay never enter here.
    using ts_geometry::Bank;
    using ts_geometry::Plane;
    Bank s_banks[2];
    bool s_busy = false;

#if TS_XBOX60_QA
    alignas(16) uint8_t s_expected[16384];
    bool s_compare;
    void mirror(const uint8_t *src, uint32_t cmd, uint32_t top)
    {
        uint8_t *out = s_expected + (top + (cmd & 1023u)) * 16;
        const unsigned n = ((cmd >> 16) & 255u) ? ((cmd >> 16) & 255u) : 256u;
        for (unsigned i = 0; i < n; ++i, out += 16)
        {
            if (((cmd >> 24) & 127u) == 0x6eu)
            {
                for (unsigned k = 0; k < 4; ++k)
                {
                    int32_t lane = (cmd & 0x4000u) ? int32_t(*src) : int32_t(int8_t(*src));
                    std::memcpy(out + k * 4u, &lane, 4);
                    ++src;
                }
            }
            else
            {
                const unsigned bytes = ((cmd >> 24) & 127u) == 0x68u ? 12u : 16u;
                std::memcpy(out, src, bytes);
                src += bytes;
            }
        }
    }
    struct GeometryStats
    {
        uint32_t groups, packed, rows, replaced, settled, declined, samples, diffs;
        uint32_t continued, matrices, patched, bones, superseded;
        uint32_t combined, matrixChecks, matrixDiffs;
        uint32_t folded, blocks, blockBytes, single;
        uint64_t restore;
    } s_geometry{};
    void geometryReport(XboxReportLine &line)
    {
        static GeometryStats prev{};
        static uint32_t frame;
        const auto &g = s_geometry;
        line.add(" f=%u groups=%u packed=%u rows=%u replaced=%u settled=%u decline=%u restoreK=%u diff=%u/%u",
                 g_nv2aTextureStats.gameFrames - frame, g.groups - prev.groups, g.packed - prev.packed,
                 g.rows - prev.rows, g.replaced - prev.replaced, g.settled - prev.settled,
                 g.declined - prev.declined, unsigned((g.restore - prev.restore) / 1000), g.diffs, g.samples);
        line.add(" superseded=%u", g.superseded - prev.superseded);
        line.add(" continued=%u bridged=%u patched=%u bones=%u",
                 g.continued - prev.continued, g.matrices - prev.matrices,
                 g.patched - prev.patched, g.bones - prev.bones);
        line.add(" folded=%u blocks=%u bytes=%u single=%u", g.folded - prev.folded,
                 g.blocks - prev.blocks, g.blockBytes - prev.blockBytes, g.single - prev.single);
        prev = g;
        frame = g_nv2aTextureStats.gameFrames;
    }
    void replayReport(XboxReportLine &line)
    {
        static Vif1Timing previous{};
        static uint32_t joined, hints, samples;
        static uint64_t cycles;
        const auto &g = s_geometry;
        const uint32_t n = s_uploads.prefetchSamples - samples;
        line.add(" parts=%u hintSamples=%u hintCycles=%u", s_uploads.prefetched - hints, n,
                 n ? unsigned((s_uploads.prefetchCycles - cycles) / n) : 0u);
        hints = s_uploads.prefetched;
        samples = s_uploads.prefetchSamples;
        cycles = s_uploads.prefetchCycles;
        line.add(" dynamic=%u dynRows=%u dynCalls=%u",
                 g_vif1Timing.inlinePackets - previous.inlinePackets,
                 g_vif1Timing.inlineRows - previous.inlineRows,
                 g_vif1Timing.inlineCalls - previous.inlineCalls);
        line.add(" matrices=%u directRefs=%u", g_vif1Timing.matrices - previous.matrices,
                 g_vif1Timing.directRefs - previous.directRefs);
        line.add(" splitSix=%u joined=%u mDiff=%u/%u", g_vif1Timing.splitSix - previous.splitSix,
                 g.combined - joined, g.matrixDiffs, g.matrixChecks);
        joined = g.combined;
        line.add(" next=%u posDiff=%u/%u", g_vif1Timing.following - previous.following,
                 g_vif1Timing.cursorDiffs, g_vif1Timing.cursorChecks);
        previous = g_vif1Timing;
    }
    [[maybe_unused]] const bool s_reportReplay = xboxRegisterReportLine("[TS:replay]", &replayReport);
    [[maybe_unused]] const bool s_reportGeometry = xboxRegisterReportLine("[TS:geometry]", &geometryReport);
#endif

    // Only a complete, accepted part can make rows of the outgoing
    // layout dead. Its UNPACKs finish before the next program, with
    // no guest calls or partial exits. The array ranges are disjoint,
    // sorted by VU address (not necessarily by command order).
    struct Cover
    {
        unsigned row, count;
        bool xyz;
    };
    void settleGaps(PS2Memory &memory, const Bank &bank, const Cover (&ranges)[6],
                    const Plane &plane, const uint8_t *src)
    {
        const unsigned first = plane.cmd & 1023u, end = first + plane.count();
        const bool triple = ((plane.cmd >> 24) & 31u) == 8u;
        unsigned cursor = first;
        PS2Memory::Vif1UnpackCounts unused;
        for (const auto range : ranges)
        {
            // XYZ and normals preserve W. They cannot supersede an
            // old four-lane colour or bone index.
            if (!range.count || (range.xyz && !triple)) continue;
            const unsigned limit = std::min(end, range.row);
            if (limit > cursor)
            {
                const unsigned n = limit - cursor;
                const uint32_t cmd = (plane.cmd & ~0x00ff03ffu) | (n << 16) | cursor;
                uploadRows<true, false>(memory, cmd, src + (cursor - first) * (triple ? 12u : 4u),
                                        unused, bank.top);
#if TS_XBOX60_QA
                s_geometry.settled += n;
#endif
                cursor = limit;
            }
            if (cursor == end) break;
            const unsigned past = std::min(end, range.row + range.count);
            if (past > cursor)
            {
#if TS_XBOX60_QA
                s_geometry.superseded += past - cursor;
#endif
                cursor = past;
                if (cursor == end) break;
            }
        }
    }

    // A layout switch at one TOP cannot invalidate the disjoint TOP.
    // Keep a plane only when its first row and capacity in the incoming
    // layout can represent the entire live prefix. Its untouched tail
    // must remain recoverable after a shorter replacement.
    void settleBank(PS2Memory &memory, Bank &bank, const ts_native_xf::Layout *next = nullptr,
                    const ts_record::PartShape *part = nullptr)
    {
        const auto &old = *bank.layout;
        Cover ranges[6];
        if (part)
        {
            const unsigned base = next->vertexBase, n = part->padded;
            ranges[0] = {base, n, true};
            ranges[1] = {base + next->rgba, n, false};
            ranges[2] = {base + next->st, part->vertices, false};
            ranges[3] = {base + next->boneIndex, part->skinned() ? n : 0u, false};
            ranges[4] = {base + next->normal, part->lit() ? n : 0u, true};
            ranges[5] = {216u, 1u, false}; // drain the final gap
        }
        PS2Memory::Vif1UnpackCounts unused;
        auto expand = [&](Plane &plane, const uint8_t *src, bool keep) {
            if (!plane.cmd || (keep && next && plane.count() <= next->rgba)) return;
            if (part)
                settleGaps(memory, bank, ranges, plane, src);
            else
            {
                uploadRows<true, false>(memory, plane.cmd, src, unused, bank.top);
#if TS_XBOX60_QA
                s_geometry.settled += plane.count();
#endif
            }
            plane.cmd = 0;
        };
        const bool sameBase = next && next->vertexBase == old.vertexBase;
        expand(bank.position, bank.xyz, sameBase);
        expand(bank.color, bank.rgba, sameBase && next->rgba == old.rgba);
        expand(bank.normal, bank.normals, false);
        expand(bank.bone, bank.indices, false);
        // Keep the bytes and top intact for an in-progress ring check.
        bank.layout = next;
    }

    void restoreGeometry(PS2Memory &memory)
    {
#if TS_XBOX60_QA
        const uint64_t begin = __builtin_ia32_rdtsc();
#endif
        for (auto &bank : s_banks)
            if (bank.layout) settleBank(memory, bank);
#if TS_XBOX60_QA
        s_geometry.restore += __builtin_ia32_rdtsc() - begin;
        if (s_compare)
        {
            ++s_geometry.samples;
            if (std::memcmp(s_expected, memory.getVU1Data(), sizeof(s_expected)))
            {
                ++s_geometry.diffs;
                std::memcpy(memory.getVU1Data(), s_expected, sizeof(s_expected));
            }
            s_compare = false;
        }
#endif
    }

    void closeWindow(PS2Memory &memory)
    {
        restoreGeometry(memory);
        s_busy = false;
    }

    // In the registered layout the model and its product occupy the first
    // eight bits together. Bone products start at bits 8 and 12, lights
    // at 18, 22, 26 and 30. Preserve the original number of store events.
    inline void noteMatrix(unsigned offset)
    {
        auto &w = g_vu1WatchedRows;
        if (w.ranges == 2 && w.first[0] == 4 && w.end[0] == 22 && w.first[1] == 106 && w.end[1] == 122)
        {
            w.writes += 1u + unsigned(offset == 4);
            w.dirty |= offset == 4 ? 255ull : 15ull << (offset >= 22 ? offset - 4 : offset);
            return;
        }
        if (offset == 4) w.note(4, 4);
        w.note(offset >= 22 ? offset + 84 : offset + 4, 4);
    }

    // For a recognised four-row upload, both the original TOP data and
    // the program results must be visible afterwards. The source is
    // disjoint from VU memory, and the TOP rows cannot alias constants.
    inline void writeMatrix(uint8_t *vu, const uint8_t *rows, unsigned row, unsigned offset)
    {
        const auto *src = reinterpret_cast<const float *>(rows);
        auto *input = reinterpret_cast<float *>(vu + row * 16);
        auto *base = reinterpret_cast<float *>(vu);
        if (offset >= 22)
        {
            const unsigned dest = 106u + (offset - 22u);
            for (unsigned i = 0; i < 16; i += 4)
            {
                const auto v = _mm_loadu_ps(src + i);
                _mm_store_ps(input + i, v);
                _mm_store_ps(base + dest * 4 + i, v);
            }
            noteMatrix(offset);
            return;
        }

        // Keep the four multiplies and three additions in the microprogram's
        // order. Only entry 3d40 also saves the original model at rows 4..7.
        const auto a = _mm_load_ps(base), b = _mm_load_ps(base + 4);
        const auto c = _mm_load_ps(base + 8), d = _mm_load_ps(base + 12);
        for (unsigned i = 0; i < 16; i += 4)
        {
            const auto m = _mm_loadu_ps(src + i);
            _mm_store_ps(input + i, m);
            if (offset == 4) _mm_store_ps(base + 16 + i, m);
            auto result = _mm_mul_ps(a, _mm_shuffle_ps(m, m, 0x00));
            result = _mm_add_ps(result, _mm_mul_ps(b, _mm_shuffle_ps(m, m, 0x55)));
            result = _mm_add_ps(result, _mm_mul_ps(c, _mm_shuffle_ps(m, m, 0xaa)));
            result = _mm_add_ps(result, _mm_mul_ps(d, _mm_shuffle_ps(m, m, 0xff)));
            _mm_store_ps(base + (offset + 4u) * 4u + i, result);
        }
        noteMatrix(offset);
    }

#if TS_XBOX60_QA
    // No second MSCAL or GPU submission. Compare against the separate
    // UNPACK and constant routine on the existing private reference image.
    __attribute__((noinline)) void inspectMatrix(uint8_t *vu, const uint8_t *rows, unsigned top,
                                                  unsigned offset, uint32_t upload, uint32_t pc)
    {
        if (!s_compare)
            std::memcpy(s_expected, vu, 122u * 16u);
        const auto before = g_vu1WatchedRows;
        mirror(rows, upload, top);
        vu1NativeConstantEntry(pc, s_expected, top);
        const auto expected = g_vu1WatchedRows;
        g_vu1WatchedRows = before;

        const unsigned row = top + offset;
        writeMatrix(vu, rows, row, offset);
        ++s_geometry.matrixChecks;
        if (g_vu1WatchedRows.dirty != expected.dirty || g_vu1WatchedRows.writes != expected.writes ||
            std::memcmp(vu + row * 16u, s_expected + row * 16u, 64) ||
            std::memcmp(vu, s_expected, 122u * 16u))
        {
            ++s_geometry.matrixDiffs;
            std::memcpy(vu + row * 16u, s_expected + row * 16u, 64);
            std::memcpy(vu, s_expected, 122u * 16u);
            g_vu1WatchedRows = expected;
        }
    }
#endif

    bool canBridgeMatrix(unsigned top)
    {
        for (const auto &bank : s_banks)
            if (bank.layout && bank.top != top && top < bank.top + 224u && bank.top < top + 224u)
                return false;

        return true;
    }

    void bridgeMatrix(unsigned top, unsigned offset, const uint8_t *rows)
    {
        // Light uploads can intersect the previous position array. Mirror
        // only those XYZ lanes. The real V4 write maintains every W, even
        // if the next draw replaces only a prefix or uses another layout.
        if (offset + 4 > 24)
        {
            for (auto &bank : s_banks)
            {
                if (!bank.layout || bank.top != top) continue;
                const unsigned start = bank.layout->vertexBase;
                const unsigned end = std::min(offset + 4, start + bank.position.count());
                for (unsigned i = std::max(start, offset); i < end; ++i)
                {
                    std::memcpy(bank.xyz + (i - start) * 12, rows + (i - offset) * 16, 12);
#if TS_XBOX60_QA
                    ++s_geometry.patched;
#endif
                }
            }
        }
#if TS_XBOX60_QA
        ++s_geometry.matrices;
#endif
    }

    Bank *windowFor(uint32_t top, const ts_native_xf::Layout *layout)
    {
        Bank *free = nullptr;
        for (auto &bank : s_banks)
        {
            if (!bank.layout) free = &bank;
            else if (bank.top == top) return &bank;
            // Only pending attributes must be disjoint from the other's
            // full window. Header/state overlap alone is harmless because
            // both are always immediate. Attributes span at most [24,216).
            else if (top < bank.top + 224u && bank.top < top + 224u) return nullptr;
        }
        if (free)
        {
            free->top = top;
            free->layout = layout;
        }
        return free;
    }

    enum Route : unsigned { kImmediate, kPosition, kNormal, kColor, kBone, kExpand };

    // Source alignment and byte count are immutable descriptor properties.
    // TOP is a live value, so its alignment is checked on entry. A partial
    // vector is never read past the payload or written over the old tail.
    template<bool aligned>
    inline void transferArray(uint8_t *dst, const uint8_t *src, unsigned bytes)
    {
        auto *out = reinterpret_cast<float *>(dst);
        const auto *in = reinterpret_cast<const float *>(src);
        const unsigned words = (bytes & ~15u) >> 2;
        if (aligned || !((uintptr_t(in) | uintptr_t(out)) & 15u))
        {
#pragma clang loop unroll_count(4)
            for (unsigned i = 0; i < words; i += 4)
                _mm_store_ps(out + i, _mm_load_ps(in + i));
        }
        else
        {
#pragma clang loop unroll_count(4)
            for (unsigned i = 0; i < words; i += 4)
                _mm_storeu_ps(out + i, _mm_loadu_ps(in + i));
        }
        if constexpr (!aligned)
        {
            if (bytes & 15u)
            {
#if TS_XBOX60_QA
                ++s_uploads.tails;
#endif
                src += bytes & ~15u;
                dst += bytes & ~15u;
                if (bytes & 8u)
                {
                    _mm_storel_pi(reinterpret_cast<__m64 *>(dst),
                                  _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64 *>(src)));
                    src += 8;
                    dst += 8;
                }
                if (bytes & 4u) std::memcpy(dst, src, 4);
            }
        }
    }

    // Read each live GIF header while copying it. Preserve all four
    // words for CPU draws and fallback. A plan is valid only when this
    // array alone covers the group and its count matches the STQ array.
    inline void copyHeaders(ts_geometry::StripPlan &plan, uint8_t *dst,
                            const uint8_t *src, ts_record::PartShape part)
    {
        const auto word = [](const uint8_t *p) {
            uint32_t v;
            std::memcpy(&v, p, 4);
            return v;
        };
        const uint32_t tag = word(src + 4) & ts_geometry::StripPlan::mask;
        unsigned diff = (tag & 0xf0004000u) ^ 0x30004000u;
        unsigned total = 0, oddStarts = 0;
        for (unsigned i = 0; i < part.headers; ++i, src += 16, dst += 16)
        {
            const uint32_t header = word(src);
            const uint32_t n = header & 0x7fffu;
            diff |= (word(src + 4) ^ tag) & ts_geometry::StripPlan::mask;
            diff |= unsigned(n < 3);
            diff |= (header & 0x8000u) ^ (i + 1u == part.headers ? 0x8000u : 0u);
            oddStarts += total & 1u;
            plan.lengths[i] = uint8_t(n);
            total += n;
            _mm_store_ps(reinterpret_cast<float *>(dst), _mm_load_ps(reinterpret_cast<const float *>(src)));
        }
        // The compiler already bounded vertices by the layout capacity
        // and the live TOP check bounded the entire texture/normal array.
        // A single plain triangle can be the special texture kick.
        if (!diff && total == part.vertices && (part.lit() || total != 3))
        {
            plan.tag = tag;
            plan.vertices = uint16_t(total);
            plan.count = part.headers;
            plan.oddStarts = oddStarts;
        }
    }

#if TS_XBOX60_QA
    // Check the gaps against an eager image before the next group
    // can hide a missing row. Derive coverage from the bank commands,
    // independent of the ranges used to retire the preceding layout.
    bool checkSurvivors(const Bank &bank, const uint8_t *topData)
    {
        const auto *expected = s_expected + bank.top * 16;
        for (unsigned row = 24; row < 216; ++row)
        {
            auto pending = [row](const Plane &p) {
                return row - (p.cmd & 1023u) < p.count();
            };
            if (pending(bank.color) || pending(bank.bone)) continue;
            const unsigned skip = pending(bank.position) || pending(bank.normal) ? 12u : 0u;
            const unsigned offset = row * 16 + skip;
            if (std::memcmp(expected + offset, topData + offset, 16 - skip)) return false;
        }
        return true;
    }

    // A later draw can overwrite all the rows before the end-of-window
    // image comparison. Check sampled uploads here as well, using only
    // the original command's destination, format and element count.
    bool checkPart(const Bank &bank, const uint8_t *topData, const ts_record::RecOp *first,
                   const ts_record::RecOp *call, bool nonzeroQ)
    {
        const auto &layout = *bank.layout;
        if (nonzeroQ)
        {
            if (layout.envMap) return false;
            const auto &tex = first[3 + unsigned(layout.skinned)];
            if ((tex.cmd & 1023u) != layout.vertexBase + layout.st) return false;
            for (unsigned i = 0; i < payloadBytes(tex.cmd); i += 16)
            {
                uint32_t q;
                std::memcpy(&q, tex.data + i + 8, sizeof(q));
                if (!(q & 0x7fffffffu)) return false;
            }
        }
        for (auto *a = first + 1; a != call; ++a)
        {
            const unsigned offset = a->cmd & 1023u;
            const unsigned bytes = payloadBytes(a->cmd);
            const uint8_t *dst;
            if (offset == layout.vertexBase) dst = bank.xyz;
            else if (offset == layout.vertexBase + layout.rgba) dst = bank.rgba;
            else if (layout.lit && offset == layout.vertexBase + layout.normal) dst = bank.normals;
            else if (layout.skinned && offset == layout.vertexBase + layout.boneIndex) dst = bank.indices;
            else dst = topData + offset * 16;
            if (std::memcmp(dst, a->data, bytes)) return false;
        }
        return true;
    }
#endif

    // The four-row padding is common to every byte and triple stream,
    // but never applies to STQ. One iteration owns four vertices and
    // consumes exactly three aligned vectors per triple array.
    template<bool lit, bool skin>
    inline void copyPartPlanes(Bank &bank, unsigned n, const uint8_t *xyz,
                               const uint8_t *color, const uint8_t *normal, const uint8_t *bone)
    {
        auto copy = [](uint8_t *dst, const uint8_t *src) {
            _mm_store_ps(reinterpret_cast<float *>(dst), _mm_load_ps(reinterpret_cast<const float *>(src)));
        };
        auto triples = [](uint8_t *dst, const uint8_t *src) {
            const auto *in = reinterpret_cast<const float *>(src);
            auto *out = reinterpret_cast<float *>(dst);
            const auto x = _mm_load_ps(in), y = _mm_load_ps(in + 4), z = _mm_load_ps(in + 8);
            _mm_store_ps(out, x);
            _mm_store_ps(out + 4, y);
            _mm_store_ps(out + 8, z);
        };
#pragma clang loop unroll(disable)
        for (unsigned i = 0; i < n * 4u; i += 16)
        {
            triples(bank.xyz + 3 * i, xyz + 3 * i);
            if constexpr (lit) triples(bank.normals + 3 * i, normal + 3 * i);
            copy(bank.rgba + i, color + i);
            if constexpr (skin) copy(bank.indices + i, bone + i);
        }
    }

    // Fold Q while the rows are already in registers. A magnitude bit
    // shared by every Q proves neither sign of zero occurs. A zero AND
    // is inconclusive and leaves per-row handling enabled. No floating
    // comparison, no mutation of the VU image, no reads into padding.
    inline bool copyPartTexture(uint8_t *dst, const uint8_t *src, unsigned vertices)
    {
        auto *out = reinterpret_cast<float *>(dst);
        const auto *in = reinterpret_cast<const float *>(src);
        // Start on a four-row boundary even for an exact multiple of four.
        alignas(16) static constexpr uint32_t allBits[4] = {~0u, ~0u, ~0u, ~0u};
        __m128 common;
        std::memcpy(&common, allBits, sizeof(common));
        unsigned i = 0;
        for (; i + 4 <= vertices; i += 4)
        {
            const auto a = _mm_load_ps(in + 4 * i), b = _mm_load_ps(in + 4 * i + 4);
            const auto c = _mm_load_ps(in + 4 * i + 8), d = _mm_load_ps(in + 4 * i + 12);
            _mm_store_ps(out + 4 * i, a);
            _mm_store_ps(out + 4 * i + 4, b);
            _mm_store_ps(out + 4 * i + 8, c);
            _mm_store_ps(out + 4 * i + 12, d);
            common = _mm_and_ps(common, _mm_and_ps(_mm_and_ps(a, b), _mm_and_ps(c, d)));
        }
        for (; i < vertices; ++i)
        {
            const auto row = _mm_load_ps(in + 4 * i);
            _mm_store_ps(out + 4 * i, row);
            common = _mm_and_ps(common, row);
        }
        uint32_t words[4];
        std::memcpy(words, &common, sizeof(words));
        return (words[2] & 0x7fffffffu) != 0;
    }

    // The shape was proved with all sources aligned. We still take
    // ownership at replay time. No cached payload or delayed guest read.
    // A shorter prefix keeps its previous tail. Mixed sign extension
    // must fall back before any word in the group is consumed.
    inline bool acceptsPart(const Bank &bank, ts_record::PartShape part)
    {
        const auto conflict = [&](const Plane &p) { return (p.cmd & 0x4000u) && p.count() > part.padded; };
        return !conflict(bank.color) && !(part.skinned() && conflict(bank.bone));
    }

    inline void copyPart(Bank &bank, uint8_t *topData, VIFRegisters &regs,
                         const ts_record::RecOp *first, PS2Memory::Vif1UnpackCounts &counts,
                         ts_geometry::StripPlan &plan)
    {
        const auto part = first->part;
        const unsigned n = part.padded;
        const auto *op = first + 1;
        const auto claim = [&](Plane &plane) {
            const auto &upload = *op++;
            const unsigned old = plane.count();
            if (old <= n) plane.cmd = upload.cmd;
#if TS_XBOX60_QA
            s_geometry.replaced += std::min(n, old);
#endif
            return upload.data;
        };
        regs.cycle = ts_record::kPartCycle & 65535u;
        copyHeaders(plan, topData, op++->data, part);
        const auto *xyz = claim(bank.position);
        const auto *bone = part.skinned() ? claim(bank.bone) : nullptr;
        const auto *stq = op++->data;
        const auto *color = claim(bank.color);
        const auto *normal = part.lit() ? claim(bank.normal) : nullptr;
        if (part.skinned())
            copyPartPlanes<true, true>(bank, n, xyz, color, normal, bone);
        else if (part.lit())
            copyPartPlanes<true, false>(bank, n, xyz, color, normal, nullptr);
        else
            copyPartPlanes<false, false>(bank, n, xyz, color, nullptr, nullptr);

        auto *tex = topData + (bank.layout->vertexBase + bank.layout->st) * 16u;
        if (plan.count)
            plan.nonzeroQ = copyPartTexture(tex, stq, part.vertices);
        else
            transferArray<true>(tex, stq, part.vertices * 16u);
        if (part.material()) transferArray<true>(topData + 216u * 16u, op++->data, 112u);

        const unsigned full = part.headers + part.vertices + (part.material() ? 7u : 0u);
        const unsigned triples = part.lit() ? n * 2u : n;
        const unsigned byteRows = part.skinned() ? n * 2u : n;
        counts.fast += full + triples + byteRows;
#if TS_XBOX60_QA
        if (s_compare)
        {
            for (const auto *a = first + 1; a != op; ++a)
                mirror(a->data, a->cmd, bank.top);
            ++s_uploads.partChecks;
            if (!checkPart(bank, topData, first, op, plan.nonzeroQ)) ++s_uploads.partDiffs;
        }
        s_uploads.plans += plan.count != 0;
        const unsigned arrays = unsigned(op - first - 1);
        s_uploads.packets += arrays;
        s_uploads.linear += arrays;
        s_uploads.xyz += triples;
        s_uploads.rows[0] += full;
        s_uploads.rows[2] += byteRows;
        s_geometry.rows += triples + byteRows;
        s_geometry.bones += part.skinned() ? n : 0u;
        s_geometry.blocks += arrays;
        s_geometry.blockBytes += full * 16u + triples * 12u + byteRows * 4u;
        ++s_uploads.parts;
        s_uploads.partArrays += arrays;
#endif
    }

    // Only independent V3 and byte uploads need expansion here. Other
    // arrays can use the same copy loop, even in a mixed-format draw.
    template<bool aligned>
    inline bool copyBlocks(PS2Memory &memory, Bank &bank, uint8_t *topData, VIFRegisters &regs,
                           const ts_record::RecOp *&op, const ts_record::RecOp *stop,
                           uint32_t routes, PS2Memory::Vif1UnpackCounts &counts)
    {
        struct Target
        {
            uint16_t plane, data;
            uint32_t stride;
        };
        static constexpr Target targets[] = {
            {0, 0, 16},
            {offsetof(Bank, position), offsetof(Bank, xyz), 12},
            {offsetof(Bank, normal), offsetof(Bank, normals), 12},
            {offsetof(Bank, color), offsetof(Bank, rgba), 4},
            {offsetof(Bank, bone), offsetof(Bank, indices), 4},
        };
        static_assert(alignof(Bank) >= 16 && offsetof(Bank, xyz) % 16 == 0 &&
                      offsetof(Bank, normals) % 16 == 0 && offsetof(Bank, rgba) % 16 == 0 &&
                      offsetof(Bank, indices) % 16 == 0);
        auto *base = reinterpret_cast<uint8_t *>(&bank);
        for (; op < stop; ++op)
        {
            const uint32_t cmd = op->cmd;
            if (!(cmd & 0x40000000u))
            {
                regs.cycle = cmd & 65535u;
                continue;
            }
            const unsigned route = routes & 7u;
            routes >>= 3;
            if constexpr (!aligned)
            {
                if (route == kExpand)
                {
                    uploadRows<true>(memory, cmd, op->data, counts, bank.top);
#if TS_XBOX60_QA
                    if (s_compare) mirror(op->data, cmd, bank.top);
                    ++s_uploads.packets;
                    ++s_uploads.linear;
                    ++s_uploads.expanded;
#endif
                    continue;
                }
            }
            const Target &target = targets[route];
            const unsigned n = (((cmd >> 16) - 1u) & 255u) + 1u;
            uint8_t *dst;
            if (route)
            {
                auto &plane = *reinterpret_cast<Plane *>(base + target.plane);
                const unsigned old = plane.count();
                if (old <= n)
                    plane.cmd = cmd;
                else if (target.stride == 4 && ((plane.cmd ^ cmd) & 0x4000u))
                    return false; // resume at this unexecuted upload
                dst = base + target.data;
#if TS_XBOX60_QA
                s_geometry.rows += n;
                s_geometry.replaced += std::min(n, old);
                if (route == kBone) s_geometry.bones += n;
                if (target.stride == 12) s_uploads.xyz += n;
                else s_uploads.rows[2] += n;
#endif
            }
            else
            {
                dst = topData + (cmd & 1023u) * 16;
#if TS_XBOX60_QA
                s_uploads.rows[0] += n;
#endif
            }
            const unsigned bytes = n * target.stride;
            transferArray<aligned>(dst, op->data, bytes);
            counts.fast += n;
#if TS_XBOX60_QA
            if (s_compare) mirror(op->data, cmd, bank.top);
            ++s_uploads.packets;
            ++s_uploads.linear;
            ++s_geometry.blocks;
            s_geometry.blockBytes += bytes;
#endif
        }
        return true;
    }

    // Eager uploads may cover the headers, ST, unused gap
    // and state block. Reject any crossing into a packed plane.
    inline bool independent(const ts_native_xf::Layout &L, uint32_t cmd)
    {
        const unsigned start = cmd & 1023u;
        const unsigned end = start + (((cmd >> 16) - 1u) & 255u) + 1u;
        const unsigned base = L.vertexBase;
        if (end <= base || start >= 216u) return true;
        if (start < base + 2 * L.rgba) return false;
        if (L.skinned && start < base + L.boneIndex + L.rgba && end > base + L.boneIndex)
            return false;
        return !(L.lit || L.envMap) || end <= base + L.normal || start >= base + L.normal + L.rgba;
    }

    inline void drawPacked(PS2Memory &memory, uint32_t cmd, Bank &bank,
                           const ts_geometry::StripPlan *plan, GSMaterialSequence &sequence, bool following)
    {
        const uint32_t pc = (cmd & 65535u) * 8u;
        uint32_t top, itop;
        if (memory.vif1_regs.tops != bank.top || !memory.vif1BeginKnownMscal(pc, ts_geometry::program, top, itop))
        {
            sequence.finish();
            restoreGeometry(memory);
            memory.vif1Mscal(cmd);
            return;
        }
        ts_geometry::Draw draw{&bank, &restoreGeometry, plan};
        draw.sequence = &sequence;
        draw.following = following;
        const bool handled = ts_geometry::submit(pc, top, memory, draw);
#if TS_XBOX60_QA
        ++s_geometry.groups;
        s_geometry.packed += draw.emitted;
#endif
        if (handled)
            memory.vif1NativeExit(top, itop);
        else
        {
            sequence.finish();
            restoreGeometry(memory);
            memory.vif1Interpret(pc, top, itop);
        }
    }

    // Reuse the prefetch scan to identify the next draw. The first
    // irregular command is left untouched for ordinary replay.
    void runPacked(PS2Memory &memory, uint32_t extent, const ts_record::RecOp *&op,
                   const ts_record::RecOp *end, PS2Memory::Vif1UnpackCounts &counts,
                   Vif1RecordWindow *window)
    {
#if TS_XBOX60_QA
        static uint32_t sampleSequence;
        if ((++sampleSequence & 255u) == 1u && !s_compare)
        {
            if (window) window->finish(memory);
            s_compare = true;
            std::memcpy(s_expected, memory.getVU1Data(), sizeof(s_expected));
        }
        if (window && window->settle) ++s_geometry.continued;
#endif
        s_busy = true;
        GSMaterialSequence sequence;
        auto &regs = memory.vif1_regs;
        const auto *stop = prefetchBatch<true>(op, end);
        while (stop != end)
        {
            const uint32_t top = regs.tops;
            if (top < std::max(122u, g_vu1WatchedRows.pastLast) || top > 1024u - std::max(217u, extent) ||
                (regs.mode & 3u) || ((regs.cycle ^ (regs.cycle >> 8)) & 255u))
                break;
            uint32_t routes = stop->routes;
            if (!routes) break;
            const auto *layout = &ts_native_xf::kLayouts[((routes & ts_record::kLayoutMask) >> 24) - 1];
            Bank *bank = windowFor(top, layout);
            if (!bank)
            {
                restoreGeometry(memory);
                bank = windowFor(top, layout);
            }
#if TS_XBOX60_QA
            s_geometry.folded += (routes >> ts_record::kFoldedShift) & 15u;
#endif
            ts_geometry::StripPlan plan;
            plan.count = 0;
            uint8_t *const topData = memory.getVU1Data() + top * 16u;
            const bool aligned = (routes & ts_record::kAlignedArrays) && !(uintptr_t(topData) & 15u);
            const bool whole = aligned && op->cmd == ts_record::kPartCycle && op->part.headers &&
                               acceptsPart(*bank, op->part);
            const bool changed = bank->layout != layout;
            if (changed)
            {
#if TS_XBOX60_QA
                const uint64_t start = __builtin_ia32_rdtsc();
                ++s_geometry.single;
#endif
                settleBank(memory, *bank, layout, whole ? &op->part : nullptr);
#if TS_XBOX60_QA
                s_geometry.restore += __builtin_ia32_rdtsc() - start;
#endif
            }
            if (aligned)
            {
#if TS_XBOX60_QA
                ++s_uploads.alignedGroups;
#endif
                if (whole)
                {
                    copyPart(*bank, topData, regs, op, counts, plan);
                    op = stop;
#if TS_XBOX60_QA
                    if (s_compare && changed && !checkSurvivors(*bank, topData))
                        ++s_uploads.partDiffs;
                    if (s_uploads.partDiffs)
                    {
                        // Finish the pending banks from the eager image
                        // before executing this still-unconsumed MSCAL.
                        restoreGeometry(memory);
                        break;
                    }
#endif
                }
                else if (!copyBlocks<true>(memory, *bank, topData, regs, op, stop, routes, counts)) break;
            }
            else if (!copyBlocks<false>(memory, *bank, topData, regs, op, stop, routes, counts)) break;
            const uint32_t cmd = op++->cmd;
            stop = prefetchBatch<true>(op, end);
            drawPacked(memory, cmd, *bank, plan.count ? &plan : nullptr, sequence,
                       stop != end && stop->routes != 0);
        }
        sequence.finish();
#if TS_XBOX60_QA
        s_geometry.declined += op != end;
#endif
        if (op == end && window &&
#if TS_XBOX60_QA
            !s_geometry.diffs && !g_nv2aTextureStats.ringDiffs &&
#endif
            (s_banks[0].layout || s_banks[1].layout))
        {
            window->settle = &closeWindow;
            return;
        }
        if (window && window->settle) window->finish(memory);
        else closeWindow(memory);
    }

    // Only MSCAL can change the live destination. A failed guard resumes
    // general replay at the first unexecuted op, including after a draw.
    inline void runLinear(PS2Memory &memory, uint32_t extent, const ts_record::RecOp *&op,
                          const ts_record::RecOp *end, PS2Memory::Vif1UnpackCounts &counts,
                          Vif1RecordWindow *window)
    {
        auto &regs = memory.vif1_regs;
#if TS_XF_RANGE_JOINS && TS_XF_COMPACT_INPUT && TS_NATIVE_XF_SSE && !TS_DET
        if (extent <= 248u && !PS2Memory::onVif1Worker() && (!s_busy || (window && window->settle)) &&
            memory.getVU1Data() &&
#if TS_XBOX60_QA
            !s_geometry.diffs && !s_uploads.partDiffs && !g_nv2aTextureStats.ringDiffs &&
#endif
            memory.vif1NativeActive(ts_geometry::program))
        {
            runPacked(memory, extent, op, end, counts, window);
            if (op == end) return;
        }
#endif
        if (window) window->finish(memory);
        prefetchBatch<true>(op, end);
        while (op != end)
        {
            const uint32_t top = regs.tops;
            if (top < g_vu1WatchedRows.pastLast || top >= 1024u || top + extent > 1024u ||
                (regs.mode & 3u) || ((regs.cycle ^ (regs.cycle >> 8)) & 255u) || !memory.getVU1Data())
                return;
            do
            {
                const uint32_t cmd = op->cmd;
                const auto *current = op++;
                if (cmd & 0x40000000u) // linear UNPACK, never a call or STCYCL
                {
                    uploadRows<true>(memory, cmd, current->data, counts, top);
#if TS_XBOX60_QA
                    ++s_uploads.packets;
                    ++s_uploads.linear;
#endif
                }
                else if (((cmd >> 24) & 127u) == 1u)
                    regs.cycle = cmd & 65535u;
                else
                {
                    prefetchBatch<true>(op, end);
                    memory.vif1Mscal(cmd);
                    break;
                }
            } while (op != end);
        }
    }
#endif
}

namespace ts_record
{
#if !TS_VU1_DEBT_SITES
    // takeUploadCall already proved the format, count, call opcode and
    // source span. Refuse before writing anything if the live program,
    // buffer ownership or destination differs from the expected pair.
    bool uploadMatrix(PS2Memory &memory, uint32_t upload, uint32_t call, const uint8_t *rows,
                      Vif1RecordWindow &window)
    {
        unsigned offset;
        const uint32_t pc = (call & 65535u) * 8u;
        switch (pc)
        {
        case 0x3d40: offset = 4; break;
        case 0x3e20: offset = 8; break;
        case 0x3f00: offset = 12; break;
        case 0x3af8: offset = 22; break;
        case 0x3b50: offset = 26; break;
        case 0x3ba8: offset = 30; break;
        case 0x3c00: offset = 34; break;
        default: return false;
        }
        auto &regs = memory.vif1_regs;
        const unsigned top = regs.tops;
        uint8_t *const vu = memory.getVU1Data();
        if ((upload & 1023u) != offset || top < 122u || top > 1024u - 38u ||
            top < g_vu1WatchedRows.pastLast || (uintptr_t(vu) & 15u) || PS2Memory::onVif1Worker() ||
            s_busy != (window.settle != nullptr) || (window.settle && window.settle != &closeWindow))
            return false;
        const auto src = uintptr_t(rows), base = uintptr_t(vu);
        if (src < base ? base - src < 64u : src - base < 16384u) return false;
#if TS_XBOX60_QA
        if (s_geometry.matrixDiffs || s_geometry.diffs) return false;
#endif
        if (window.settle && !canBridgeMatrix(top)) return false;
#if TS_XBOX60_QA
        const uint32_t oldStat = regs.stat;
#endif
        // Latch the current TOP once. From here to native exit the stores
        // use that TOP directly and cannot dispatch or change VU code.
        uint32_t runTop, itop;
        if (!memory.vif1BeginKnownMscal(pc, ts_geometry::program, runTop, itop)) return false;
        if (window.settle) bridgeMatrix(runTop, offset, rows);
        regs.cycle = 0x0404;
        regs.code = call;
        regs.num = (call >> 16) & 255u;
        if (call & 0x80000000u) regs.stat |= 1u << 11;
#if TS_XBOX60_QA
        const bool sample = !(s_geometry.combined++ & 255u) || s_compare;
        if (sample)
            inspectMatrix(vu, rows, runTop, offset, upload, pc);
        else
#endif
            writeMatrix(vu, rows, runTop + offset, offset);
        memory.vif1NativeExit(runTop, itop);
#if TS_XBOX60_QA
        if (sample)
        {
            const unsigned next = (regs.base + ((oldStat & 128u) ? 0u : regs.ofst)) & 1023u;
            const uint32_t status = (oldStat ^ 128u) | ((call >> 31) << 11);
            if (regs.top != top || regs.tops != next || regs.itop != (regs.itops & 1023u) ||
                regs.stat != status || regs.code != call || regs.num != ((call >> 16) & 255u) || regs.cycle != 0x0404)
                ++s_geometry.matrixDiffs;
        }
#endif
        return true;
    }

    // The level builder uses header, XYZ, optional indices, STQ,
    // colour, optional normals, then an optional material. Only XYZ,
    // indices, colour and normals round up to a four-vertex boundary.
    // Check complete commands, including signedness and TOP addressing.
    static void compilePart(RecOp *first, const RecOp *call, const ts_native_xf::Layout &layout)
    {
        const unsigned arrays = 4u + unsigned(layout.lit) + unsigned(layout.skinned);
        const unsigned length = unsigned(call - first);
        if (layout.envMap || length < arrays + 1 || length > arrays + 2 ||
            first->cmd != kPartCycle)
            return;
        const bool material = length == arrays + 2;
        const auto *op = first + 1;
        const unsigned headers = (op[0].cmd >> 16) & 255u;
        const unsigned vertices = (op[2 + unsigned(layout.skinned)].cmd >> 16) & 255u;
        const unsigned padded = (vertices + 3u) & ~3u;
        if (!headers || headers > 24 || !vertices || padded > layout.rgba)
            return;
        const auto match = [&](unsigned code, unsigned offset, unsigned n) {
            return (op++)->cmd == ((code << 24) | (n << 16) | 0x8000u | offset);
        };
        const unsigned base = layout.vertexBase;
        if (!match(0x6c, 0, headers) || !match(0x68, base, padded) ||
            (layout.skinned && !match(0x6e, base + layout.boneIndex, padded)) ||
            !match(0x6c, base + layout.st, vertices) || !match(0x6e, base + layout.rgba, padded) ||
            (layout.lit && !match(0x68, base + layout.normal, padded)) ||
            (material && !match(0x6c, 216, 7)) || op != call)
            return;
        unsigned flags = (layout.lit ? PartShape::Lit : 0) |
                         (layout.skinned ? PartShape::Skin : 0) |
                         (material ? PartShape::Material : 0);
        if (!(padded & 7u))
        {
            const unsigned color = 4 + unsigned(layout.skinned);
            if (uintptr_t(first[2].data) & 16u) flags |= PartShape::XyzTail;
            if (uintptr_t(first[color].data) & 16u) flags |= PartShape::ColorTail;
            if (layout.skinned && (uintptr_t(first[3].data) & 16u)) flags |= PartShape::BoneTail;
            if (layout.lit && (uintptr_t(first[color + 1].data) & 16u)) flags |= PartShape::NormalTail;
        }
        first->part = {uint8_t(headers), uint8_t(vertices), uint8_t(padded), uint8_t(flags)};
    }
#endif

    // A linear chain has only data uploads, equal-cycle STCYCL and calls.
    // The low 24 bits hold three bits per upload. Check payload sizes and
    // formats once per descriptor.
    uint32_t compileDraw(RecOp *first, const RecOp *call)
    {
#if TS_VU1_DEBT_SITES
        (void)first;
        (void)call;
        return 0;
#else
        const auto *layout = vu1NativeDrawLayout((call->cmd & 65535u) * 8u);
        if (!layout) return 0;
        const auto &L = *layout;
        const unsigned base = L.vertexBase;
        uint32_t plan = uint32_t(layout - ts_native_xf::kLayouts + 1) << 24;
        unsigned shift = 0;
        bool aligned = true;
        auto *const startOp = first;
        for (; first != call; ++first)
        {
            if (!(first->cmd & 0x40000000u)) continue;
            if (shift == 24) return 0;
            const uint32_t cmd = first->cmd;
            const unsigned start = cmd & 1023u;
            const unsigned n = (((cmd >> 16) - 1u) & 255u) + 1u;
            const unsigned format = (cmd >> 24) & 31u;
            unsigned route = kImmediate;
            if (n <= L.rgba)
            {
                if (format == 8u && start == base)
                    route = kPosition;
                else if (format == 8u && (L.lit || L.envMap) && start == base + L.normal)
                    route = kNormal;
                else if (format == 14u && start == base + L.rgba)
                    route = kColor;
                else if (format == 14u && L.skinned && start == base + L.boneIndex)
                    route = kBone;
            }
            if (route == kImmediate && !independent(L, cmd)) return 0;
            if (route == kImmediate && format != 12u) route = kExpand;
            aligned &= route != kExpand && (route == kImmediate || !(n & 3u)) &&
                       !(uintptr_t(first->data) & 15u);
            plan |= route << shift;
            shift += 3;
        }
        if (aligned && shift)
        {
            compilePart(startOp, call, L);
            plan |= kAlignedArrays;
        }
        return plan;
#endif
    }

    bool recordEntryHolds(const PS2Memory &memory, const RecDesc &desc)
    {
        if ((desc.flags & kReplayable) == 0u)
            return false;
        if ((desc.flags & kAssumesCycleGe) != 0u)
        {
            // An UNPACK before the chain's first STCYCL was sized for CL >= WL.
            uint32_t cl = memory.vif1_regs.cycle & 0xFFu;
            uint32_t wl = (memory.vif1_regs.cycle >> 8) & 0xFFu;
            if (cl == 0u)
                cl = 1u;
            if (wl == 0u)
                wl = 1u;
            if (cl < wl)
                return false;
        }
        return true;
    }

    bool replayRecord(PS2Memory &memory, const RecDesc &desc, Vif1RecordWindow *window)
    {
        if (!recordEntryHolds(memory, desc))
            return false;
#if TS_XBOX60_QA
        const uint64_t begin = __builtin_ia32_rdtsc();
        const uint32_t native = g_nv2aTextureStats.kcycNative;
#endif
        const RecOp *op = desc.ops();
        const RecOp *const end = op + desc.opCount;
        PS2Memory::Vif1UnpackCounts counts;
#if !TS_VU1_DEBT_SITES
        if (desc.linearRows)
            runLinear(memory, desc.linearRows, op, end, counts, window);
        else if (window)
            window->finish(memory);
#else
        (void)window;
#endif
        prefetchBatch(op, end);
        for (; op < end; ++op)
        {
            const uint32_t cmd = op->cmd;
            const uint8_t opcode = (cmd >> 24) & 0x7F;
            if ((opcode & 0x60u) == 0x60u)
            {
#if TS_XBOX60_QA
                ++s_uploads.packets;
#endif
                if (uploadRows(memory, cmd, op->data, counts))
                    continue;
#if TS_XBOX60_QA
                ++s_uploads.other;
                ++s_uploads.formats[opcode & 15u];
                s_uploads.masked += (opcode >> 4) & 1u;
                s_uploads.mode += (memory.vif1_regs.mode & 3u) != 0;
                const uint32_t cycle = memory.vif1_regs.cycle;
                s_uploads.strided += ((cycle ^ (cycle >> 8)) & 255u) != 0;
#endif
                Vif1SpanReader in(op->data, kUnpackSpan);
                memory.vif1Unpack(cmd, in, counts, true);
            }
            else if (opcode <= kMark)
                memory.vif1Immediate(cmd);
            else if (opcode == kMscal || opcode == kMscalf)
            {
                prefetchBatch(op + 1, end); // the next batch's sources, while this one's program runs
                memory.vif1Mscal(cmd);
            }
            else // STMASK, STROW, STCOL
            {
                Vif1SpanReader in(op->data, 16u);
                memory.vif1Stxx(cmd, in);
            }
        }
        // CODE/NUM from the stream's last VIFcode, INT if any had the bit:
        // what the decoder leaves after reading the chain command by command.
        VIFRegisters &regs = memory.vif1_regs;
        regs.code = desc.finalCode;
        regs.num = (desc.finalCode >> 16) & 0xFFu;
        if ((desc.flags & kIntSeen) != 0u)
            regs.stat |= (1u << 11);
        g_vif1StreamStats.fastVectors += counts.fast;
        g_vif1StreamStats.slowVectors += counts.slow;
#if TS_XBOX60_QA
        // The native counter carries sub-thousand remainders. Subtract
        // over the whole reporting period without rounding each chain.
        if (!g_vif1DryDecode)
        {
            s_uploads.replay += __builtin_ia32_rdtsc() - begin;
            s_uploads.replayNative += uint32_t(g_nv2aTextureStats.kcycNative - native);
            if (desc.origin == kPrecalc)
            {
                ++s_uploads.chains;
                s_uploads.bytes += desc.pieceBytes;
            }
        }
#endif
        return true;
    }
}
#endif
