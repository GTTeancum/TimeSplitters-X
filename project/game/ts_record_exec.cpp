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
        uint32_t linear = 0, chains = 0, repeated = 0, bytes = 0, repeatBytes = 0;
        uint32_t sampled = 0, equal = 0;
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
        line.add(" linear=%u chains=%u repeated=%u bytes=%u repeatBytes=%u sampled=%u equal=%u",
                 s_uploads.linear - previous.linear, s_uploads.chains - previous.chains,
                 s_uploads.repeated - previous.repeated, s_uploads.bytes - previous.bytes,
                 s_uploads.repeatBytes - previous.repeatBytes, s_uploads.sampled - previous.sampled,
                 s_uploads.equal - previous.equal);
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

    template <bool linear = false>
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
        counts.fast += n;
#if TS_XBOX60_QA
        if (format == 8u) s_uploads.xyz += n;
        else s_uploads.rows[vl] += n;
#endif
        return true;
#endif
    }

    inline uint32_t payloadBytes(uint32_t cmd)
    {
        const unsigned op = (cmd >> 24) & 127u;
        return ((((cmd >> 16) - 1u) & 255u) + 1u) * (op == 0x68 ? 12u : op == 0x6c ? 16u : 4u);
    }

    template <bool linear = false>
    inline void prefetchBatch(const ts_record::RecOp *op, const ts_record::RecOp *end)
    {
        for (; op < end; ++op)
        {
            const uint8_t opcode = (op->cmd >> 24) & 0x7F;
            if (opcode == kMscal || opcode == kMscalf)
                break;
            if (!op->data)
                continue;
            const char *p = reinterpret_cast<const char *>(op->data);
            _mm_prefetch(p, _MM_HINT_T0);
            if constexpr (linear)
            {
                const unsigned bytes = payloadBytes(op->cmd);
                for (unsigned offset = 32u - (uintptr_t(p) & 31u); offset < bytes; offset += 32)
                    _mm_prefetch(p + offset, _MM_HINT_T0);
            }
        }
    }

#if !TS_VU1_DEBT_SITES
    // Only MSCAL can change the live destination. A failed guard resumes
    // general replay at the first unexecuted op, including after a draw.
    inline void runLinear(PS2Memory &memory, uint32_t extent, const ts_record::RecOp *&op,
                          const ts_record::RecOp *end, PS2Memory::Vif1UnpackCounts &counts)
    {
        auto &regs = memory.vif1_regs;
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
                const uint8_t *data = op++->data;
                if (data)
                {
                    uploadRows<true>(memory, cmd, data, counts, top);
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
#if TS_XBOX60_QA
    // Registry reuse is an upper bound. Separately compare every payload
    // byte for one sampled precalc chain per frame. Never reuse this data.
    void noteReplay(uint32_t slot, const RecDesc &desc)
    {
        if (desc.origin != kPrecalc || slot >= 4096u)
            return;
        struct Stamp { uint32_t frame, chain; };
        static Stamp seen[4096];
        const uint32_t frame = g_nv2aTextureStats.gameFrames;
        const bool repeat = seen[slot].frame == frame && seen[slot].chain == desc.chain;
        seen[slot] = {frame, desc.chain};
        ++s_uploads.chains;
        s_uploads.bytes += desc.pieceBytes;
        if (repeat)
        {
            ++s_uploads.repeated;
            s_uploads.repeatBytes += desc.pieceBytes;
        }
        static uint8_t snapshot[16384];
        static uint32_t sampleFrame = ~0u, address, fingerprint, length, tick;
        if (!desc.linearRows || desc.pieceBytes > sizeof(snapshot))
            return;
        const bool save = sampleFrame != frame;
        if (save)
        {
            if (repeat || (++tick % 73u) != 0)
                return;
            sampleFrame = frame;
            address = desc.chain;
            fingerprint = desc.fingerprint;
            length = 0;
        }
        else if (address != desc.chain || fingerprint != desc.fingerprint)
            return;
        unsigned bytes = 0;
        if (!save)
            ++s_uploads.sampled;
        for (const RecOp *op = desc.ops(); op < desc.ops() + desc.opCount; ++op)
        {
            if (!op->data)
                continue;
            const unsigned n = payloadBytes(op->cmd);
            if (bytes + n > sizeof(snapshot))
                return;
            if (save)
                std::memcpy(snapshot + bytes, op->data, n);
            else if (bytes + n > length || std::memcmp(snapshot + bytes, op->data, n))
                return;
            bytes += n;
        }
        if (save)
            length = bytes;
        else if (length == bytes)
            ++s_uploads.equal;
    }
#endif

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

    bool replayRecord(PS2Memory &memory, const RecDesc &desc)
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
            runLinear(memory, desc.linearRows, op, end, counts);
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
        }
#endif
        return true;
    }
}
#endif
