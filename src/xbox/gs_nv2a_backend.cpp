// GS renderer for the original Xbox (NV2A via pbkit). See gs_nv2a_backend.h.
#include "gs_nv2a_backend.h"
#if TS_XF_COMPACT_INPUT
#include "runtime/gs/gs_xf_compact.h"
#endif
#include "gs_nv2a_clip.h"
#include "gs_nv2a_screen_math.h" // the screen-vertex arithmetic (shared with the host test)
#include "xbox_perf.h"           // TS_NATIVE_EMIT_TIER0 (the Tier 0 switch the bulk path follows)
#include "xbox_texture_pack.h"
#include "pbkit/ts_scan.h"
#include "runtime/ps2_host_settings.h" // widescreen: the bulk path declines (gs_nv2a_screen.inl)
#include "runtime/ps2_measure.h" // TS_MEASURE_PUSHBC: beginXfRun, keyFor, texture() and the DrawKey compares timed
#include "runtime/gs/gs_texture_hash.h"
#include "xbox_diag.h"           // TS_DIAG: the picture diagnostics' switches (src/xbox/DIAG.md)

// Packed draws use separate position, normal, colour and texture
// streams in the existing allocation. The deterministic backend reads
// complete interleaved records, so it keeps the original representation.
#if TS_XF_COMPACT_INPUT && TS_XF_RANGE_JOINS && !TS_DET && !TS_NATIVE_INPLACE && !TS_RECORD_DIRECT
#define TS_XF_PLANES 1
#else
#define TS_XF_PLANES 0
#endif

// Split screen (REWRITE-PLAN.md M2.3). Each switch at 0 restores the old path.
// TS_NV2A_DISPLAY_HEIGHT 1: the GS frame's height (its mapping onto the
// 640x480 screen) comes from the display registers of the last presentation
// (gs_nv2a_clip::frameRows), not from the first draw's scissor, which only
// gives the frame's height when the first draw covers the whole frame. In a
// match it does, split screen too (bossMainLoop starts every frame with
// dlClearFB under a 640x224 scissor, before the views); the display is the
// sturdier source, and what the PS2 and the PC presenters show.
#ifndef TS_NV2A_DISPLAY_HEIGHT
#define TS_NV2A_DISPLAY_HEIGHT 1
#endif
// TS_NV2A_SCISSOR 1: the GS scissor is applied as the NV2A window clip, so a
// view (playerSetWindow: 2 players top and bottom, 3-4 in quarters) draws
// inside its own rectangle only, as on the PS2 and in the PC renderer
// (glScissor). The game's full-screen scissor is pbkit's own full-screen
// clip, which is never pushed; smaller ones (rooms seen through portals,
// bgGfx and propGfxRoom; HUD windows) now clip as on the PS2, where the old
// path drew past them.
#ifndef TS_NV2A_SCISSOR
#define TS_NV2A_SCISSOR 1
#endif

#include <hal/debug.h>
#include <hal/video.h>
#include <pbkit/pbkit.h>
#include <pbkit/pbkit_dma.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <list>
#include <set>
#include <vector>

// TS_TEXTURE_INDEX 1: the texture cache's records are found through a hash
// index over their whole key (Impl::textureIndex); 0: by a walk of the list.
#ifndef TS_TEXTURE_INDEX
#define TS_TEXTURE_INDEX 1
#endif
// TS_TEXTURE_RECENT_WAYS: ways of the recent-texture table's 64 sets (4: a
// texture's palette and TEXA variants, and textures whose addresses share
// a set, stay side by side; 1: 64 entries by address, as before).
#ifndef TS_TEXTURE_RECENT_WAYS
#define TS_TEXTURE_RECENT_WAYS 4
#endif
// TS_GPU_RANGE_MEMO 1: the local-memory range the GPU has drawn this frame
// is worked out again only when the rows drawn or the frame change (once or
// twice a frame); 0: at every use.
#ifndef TS_GPU_RANGE_MEMO
#define TS_GPU_RANGE_MEMO 1
#endif
// TS_CLUT_IDENTITY 1: full CLUT loads are found by identity (CBP, format and
// GS page versions -> the content hash; 24 bytes an entry) and the CPU
// renderer's CLUT buffer is filled only when something reads it; 0: the
// 128-entry palette cache holding each buffer (1 KB an entry), as before.
// Off by itself when the boot self-test of the load order fails.
#ifndef TS_CLUT_IDENTITY
#define TS_CLUT_IDENTITY 1
#endif
// TS_XF_DIRTY_ROWS 1: only the transform-constant rows the native pipeline
// says changed (nv2aXfConstantsChanged) are rebuilt and compared, and only
// rows rebuilt with a new value are sent to the GPU; 0: the whole block
// rebuilt and compared, and every row compared with the GPU's copy.
#ifndef TS_XF_DIRTY_ROWS
#define TS_XF_DIRTY_ROWS 1
#endif
// TS_NATIVE_EMIT_BULK 1 (default: TS_NATIVE_EMIT_TIER0's value; src/xbox/
// PUSH-BC-PLAN.md section 3.2, C-EMIT): the Tier 0 bulk path, SubmitPrimitives
// in gs_nv2a_screen.inl, takes a run of decoded primitives of one PRIM in
// one call (one texture lookup, one key, one reserve); the backend declares
// it in DrawPaths. 0: the old path (the front end kicks primitives one by
// one; DrawPaths has no bulk bit, so a build with TS_NATIVE_EMIT_TIER0 on
// and this off refuses to start).
#ifndef TS_NATIVE_EMIT_BULK
#define TS_NATIVE_EMIT_BULK TS_NATIVE_EMIT_TIER0
#endif
// TS_NV2A_SCREEN_SEGMENTS 1 (C-EMIT, section 5.10): the screen vertex ring
// is two fenced segments, like the transform ring; a full segment is
// handed to the GPU behind a fence and the ring waits only for the other
// segment's fence. 0: a full ring drains the whole GPU (waitIdle).
#ifndef TS_NV2A_SCREEN_SEGMENTS
#define TS_NV2A_SCREEN_SEGMENTS 1
#endif
// TS_NV2A_SPRITE_QUADS 1 (C-EMIT, section 5.10 "optional QUADS after T9"):
// the bulk path sends sprites as one quad of four vertices (topology 2)
// instead of two triangles of three. Only when the console probe's T9 has
// shown a quad covers exactly the pixels of its triangle pair. 0 (default):
// triangle pairs, as the per-primitive path.
#ifndef TS_NV2A_SPRITE_QUADS
#define TS_NV2A_SPRITE_QUADS 0
#endif
// TS_NV2A_SELFCHECK 1 (default: TS_NATIVE_DRAW_SELFCHECK's value): every
// texture lookup also walks the list and every full CLUT load also takes
// the CPU renderer's row reads, every constant upload checks the rows it
// leaves out; differences count in drawdiff= and the [TS:tex] line, the
// first few are logged, and the old path's result is the one used.
#ifndef TS_NV2A_SELFCHECK
#if defined(TS_NATIVE_DRAW_SELFCHECK)
#define TS_NV2A_SELFCHECK TS_NATIVE_DRAW_SELFCHECK
#else
#define TS_NV2A_SELFCHECK 0
#endif
#endif

void xboxGpuOwnsDisplay(bool owns);
void xboxLogToScreen(bool enabled);
extern "C" void pb_ts_set_depth_format(unsigned int fmt); // src/xbox/pbkit/pbkit_ts.c
extern "C" unsigned int pb_ts_end_count;                  // pb_end calls so far (pbkit_ts.c)
extern "C" int pb_ts_back_buffer_on_screen(void);         // the next frame's target is on screen
#if TS_DIAG
extern "C" int pb_ts_diag_untiled, pb_ts_diag_back_buffers; // boot: set before pb_init (pbkit_ts.c)
extern "C" int pb_ts_pending_flips(void);                    // finished frames not shown yet
extern "C" int pb_ts_buffer_count(void);
#endif

namespace
{
    constexpr uint32_t kMaxGpuAddress = 0x03FFAFFFu;
    constexpr uint64_t kPageBytes = 8192u;
    constexpr uint32_t kPageCount = 512u;
    constexpr uint32_t kScreenWidth = 640u, kScreenHeight = 480u;
    constexpr uint32_t kDisplayRows = 448u; // the game's displayed frame height
    constexpr uint32_t kMaxVertices = 8192u;             // per batch run (288 KB)
    // The runtime path's texture cache (textures decoded at run time and kept on
    // the GPU; least recently drawn out first, gs_nv2a_state.inl) is counted in
    // the memory its textures really take. GPU memory comes from
    // MmAllocateContiguousMemoryEx in whole 4 KB pages, so a 32 x 32 DXT1
    // texture (512 bytes of texels) costs a page; the budget used to count
    // texels only, and so did not bound the memory. 1.5 MB of pages holds
    // roughly what the old 1 MB of texels held, rounding included. With the pack
    // pool (1.25 MB, fixed) and the dropped and one-frame textures waiting for
    // the GPU (kRetiredLimit, 768 KB of pages) the renderer's textures take at
    // most about 3.5 MB of the 64 MB console, where about 5 MB is free once a
    // level has loaded. A level's world textures are the pack's (one match:
    // about 1.14 MB); the runtime path draws under 256 KB of texels a frame
    // while the pack carries the world (kPackTrialBytes), so even the lower
    // budget below is about three frames of it: no thrash.
    constexpr size_t kGpuPageBytes = 4096u;
    constexpr size_t kTextureBudget = 1536u * 1024u;
    // Records in the cache (pack copies included; they cost the byte budget
    // nothing): past kRecordLimit, the least recently drawn of those the
    // last two frames did not draw go, down to kRecordTrimTo (trimRecords).
    // Below the texture index's own limit (kIndexFull, 768), so lookups stay
    // on the index.
    constexpr size_t kRecordLimit = 512u, kRecordTrimTo = 448u;
    // pbkit allocates another 8 KiB. A long frame can cross the end
    // of this allocation. Rewind after consuming the submitted words.
    constexpr uint32_t kPushBufferBytes = 512u * 1024u;

    // The prebuilt texture pack (xbox_texture_pack.h) and the GPU memory its
    // entries are read into. The world textures of one match (the PC
    // port's dump of a session) come to about 1.14 MB with mip chains.
    constexpr const char *kTexturePackPath = "D:\\textures.xtp";
#if TS_HWPROF
    // Profiler builds: the profiler's 96 KB table is reserved at start-up
    // (xbox_hwprof.cpp) and comes out of this pool, not the game's memory.
    constexpr uint32_t kTexturePoolBytes = 1280u * 1024u - 128u * 1024u;
#else
    constexpr uint32_t kTexturePoolBytes = 1280u * 1024u;
#endif
    // While the pack carries the world textures, the runtime path keeps only
    // what the pack lacks (front-end art, screen copies, palettes made at
    // run time), and its budget is lowered to pay for part of the pool. Not
    // before the pack has shown it: the runtime path's own textures must
    // stay under half the lower budget for kPackTrialFrames frames in a row
    // (a pack whose keys do not match, or a full pool, leaves the world on
    // the runtime path, which the lower budget would turn into one-frame
    // textures and GPU waits). One frame over three quarters of it restores
    // the full budget at once. The trial counts a frame's texels
    // (kPackTrialBytes, as before); the budget counts pages (kTextureBudget).
    constexpr size_t kTextureBudgetWithPack = 768u * 1024u;
    constexpr size_t kPackTrialBytes = 512u * 1024u;
    constexpr uint32_t kPackTrialFrames = 300u;
    // A pack texture that found no room in the pool is drawn through the
    // runtime path; it tries the pool again after this many frames (by then
    // the entries it would displace have been idle long enough to go).
    constexpr uint32_t kPackRetryFrames = 30u;

// TS_NV2A_TEXTURE_STREAM 1: a texture is decoded and encoded through fixed
// buffers allocated with the renderer (80 KB), not two vectors as large as
// the biggest texture seen so far (decoded RGBA, up to 4 MB, and the encoded
// copy), which stayed allocated and grew mid-match whenever a bigger texture
// came (the first 256 x 256 one grew `decoded` from 64 KB to exactly 256 KB).
// Up to kScratchTexels texels it is decoded once (the second decode is
// gone); a bigger one is decoded a band of rows at a time: for the pack
// key (a pack hit stops there), for its format, then to encode it into its
// GPU memory. Same texels, format and size as before. 0: the vectors, as
// before.
// TS_NV2A_TEXTURE_SELFCHECK 1 (development): each texture is also made the
// old way and the two compared (drawdiff "texenc"; allocates).
#ifndef TS_NV2A_TEXTURE_STREAM
#define TS_NV2A_TEXTURE_STREAM 1
#endif
#ifndef TS_NV2A_TEXTURE_SELFCHECK
#define TS_NV2A_TEXTURE_SELFCHECK 0
#endif
// The whole-texture path's members: without streaming, for its self-check,
// and in the diagnostic build (TS_DIAG), which switches between the two.
#define TS_NV2A_TEXTURE_WHOLE (!TS_NV2A_TEXTURE_STREAM || TS_NV2A_TEXTURE_SELFCHECK || TS_DIAG)
#if TS_DIAG
// The diagnostic build's switches: compiled in whatever their values, so the
// renderer's own must be at their release settings.
#if !TS_NV2A_DISPLAY_HEIGHT || !TS_NV2A_SCISSOR || !TS_NV2A_TEXTURE_STREAM || !TS_CLUT_IDENTITY || !TS_GPU_RANGE_MEMO
#error "TS_DIAG needs TS_NV2A_DISPLAY_HEIGHT, TS_NV2A_SCISSOR, TS_NV2A_TEXTURE_STREAM, TS_CLUT_IDENTITY and TS_GPU_RANGE_MEMO at 1"
#endif
#endif
#if TS_NV2A_TEXTURE_STREAM
    constexpr uint32_t kScratchTexels = 16384u; // 128 x 128 decoded at once: 64 KB
    constexpr size_t kStageBytes = 16384u;      // encoded texels on their way to the GPU
    // The rows of a bigger texture decoded at a time: as many as fit the
    // scratch, a multiple of 8 (whole 2x2 pairs and whole block rows of the
    // halved texture). At least 16: textures are at most 1,024 wide.
    constexpr uint32_t streamRows(uint32_t width) { return (kScratchTexels / width) & ~7u; }
#endif
// TS_NV2A_MISS_KEYS_FIXED 1: the miss statistics' key sets are fixed tables
// (Impl::KeySet), not std::sets allocating as the frame goes. 0: the sets.
#ifndef TS_NV2A_MISS_KEYS_FIXED
#define TS_NV2A_MISS_KEYS_FIXED 1
#endif
// TS_NV2A_MP_TEXTURE_BUDGET 1: in split screen (2-4 local players) the
// runtime path's textures take less memory at their peak (the cache plus the
// dropped and one-frame textures waiting for the GPU): with the pack carrying
// the world 896 KB against 1.25 MB (1 MB + 768 KB in its trial), without it
// 1.4 MB against 1.75 MB.
// - At most kMultiplayerRetiredLimit waits for the GPU (else 768 KB); past
//   it the GPU is waited for and they are freed, mid-frame.
// - While the pack carries the world (the runtime path drew under half of
//   kTextureBudgetWithPack for kMultiplayerQuietFrames frames in a row), the
//   cache budget is kTextureBudgetWithPack at once, not after the pack's
//   300-frame trial, and the cache is trimmed to it at the frame's start
//   (what the last frame did not draw goes; a lowered budget otherwise only
//   stops growth). A frame over half lifts it at once, before the pack's own
//   three-quarter restore would.
// Costs decodes and GPU waits when the runtime path is heavy. Not measured
// (no split-screen run yet): off. 0: the same for any number of players.
#ifndef TS_NV2A_MP_TEXTURE_BUDGET
#define TS_NV2A_MP_TEXTURE_BUDGET 0
#endif
    constexpr size_t kMultiplayerRetiredLimit = 384u * 1024u;
    constexpr uint32_t kMultiplayerQuietFrames = 30u;
    // The game's local player count (ilinkGetNumLocalPlayers: gp - 0x608C).
    constexpr uint32_t kLocalPlayersAddress = 0x003AE764u;

    uint32_t physical(const void *p) { return uint32_t(reinterpret_cast<uintptr_t>(p)) & 0x03FFFFFFu; }

    void *allocGpu(size_t bytes)
    {
        return MmAllocateContiguousMemoryEx(bytes, 0, kMaxGpuAddress, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
    }

    // Push-buffer methods written in place. pbkit's pb_push1 and pb_push are
    // out of line and each goes through pb_push_to: two or three calls per
    // register write, thousands a frame. Same words as pbkit's EncodeMethod
    // (pbkit_ts.c): parameter count, subchannel (3D), method.
    constexpr uint32_t methodHeader(uint32_t method, uint32_t count)
    {
        return (count << 18) + (uint32_t(SUBCH_3D) << 13) + method;
    }
    // The header of a method whose count parameters the caller writes next.
    __attribute__((always_inline)) inline uint32_t *pushMethod(uint32_t *p, uint32_t method, uint32_t count)
    {
        *p = methodHeader(method, count);
        return p + 1;
    }
    __attribute__((always_inline)) inline uint32_t *push1(uint32_t *p, uint32_t method, uint32_t value)
    {
        p[0] = methodHeader(method, 1u);
        p[1] = value;
        return p + 2;
    }

    [[maybe_unused]] uint32_t log2u(uint32_t v)
    {
        uint32_t n = 0;
        while ((1u << n) < v)
            ++n;
        return n;
    }

    using GpuVertex = gs_nv2a_screen::Vertex;
    static_assert(offsetof(GpuVertex, color) == 16 && offsetof(GpuVertex, s) == 20 &&
                  offsetof(GpuVertex, q) == 32, "screen attribute offsets");

    // ----------------------------------------------------------- shaders
    const uint32_t kVertexProgram[] = {
#include "gs_vs.inl"
    };
    const uint32_t kXfPlain[] = {
#if TS_XF_PLANES
#include "gs_xf_plain_rgba.inl"
#else
#include "gs_xf_plain.inl"
#endif
    };
    const uint32_t kXfLit[] = {
#if TS_XF_PLANES
#include "gs_xf_lit_rgba.inl"
#else
#include "gs_xf_lit.inl"
#endif
    };
    const uint32_t kXfEnv[] = {
#if TS_XF_PLANES
#include "gs_xf_env_rgba.inl"
#else
#include "gs_xf_env.inl"
#endif
    };
    const uint32_t kXfSkin[] = {
#if TS_XF_PLANES
#include "gs_xf_skin_rgba.inl"
#else
#include "gs_xf_skin.inl"
#endif
    };
#if TS_NATIVE_INPLACE
    // M8's skin program for in-place strips (vertex mode 8): the bone index
    // read as the game keeps it (shaders/gs_xf.vs.cg, XF_SKIN_INPLACE; built
    // by src/xbox/mk/c_xf.mk with TS_NATIVE_INPLACE=1).
    const uint32_t kXfSkinInPlace[] = {
#include "gs_xf_skininplace.inl"
    };
#endif
    struct VertexProgram
    {
        const uint32_t *words;
        uint32_t count;
    };
    // Vertex mode 0: pass-through (screen-space vertices); 1 + variant: the
    // native pipeline's transform programs (GSXfConstants::Variant).
    // (The in-place modes 5-8 run these too: gs_nv2a_xf.inl's programStart;
    // a sixth, with TS_NATIVE_INPLACE, is mode 8's.)
    const VertexProgram kVertexPrograms[] = {
        {kVertexProgram, sizeof(kVertexProgram) / 4}, {kXfPlain, sizeof(kXfPlain) / 4},
        {kXfLit, sizeof(kXfLit) / 4},                 {kXfEnv, sizeof(kXfEnv) / 4},
        {kXfSkin, sizeof(kXfSkin) / 4},
#if TS_NATIVE_INPLACE
        {kXfSkinInPlace, sizeof(kXfSkinInPlace) / 4},
#endif
    };
    constexpr uint32_t kVertexProgramCount = uint32_t(sizeof(kVertexPrograms) / sizeof(kVertexPrograms[0]));
    constexpr uint32_t kXfConstantRegs = 35;   // k[0..33] and the compiler's literals at c[34]
    constexpr uint32_t kConstantBase = 96;     // vp20's c[0] in the NV2A's constant file
    constexpr uint32_t kMaxXfVertices = 8192u; // 352 KB

#define MASK(mask, val) (((val) << (__builtin_ffs(mask) - 1)) & (mask))
    // The generated programs call pb_push1 and advance p themselves: the
    // inline encoder in its place (same words).
#define pb_push1(p, method, value) push1(p, method, value)
    uint32_t *pushUntextured(uint32_t *p)
    {
#include "gs_ps_untextured.inl"
        return p;
    }
    uint32_t *pushModulate(uint32_t *p)
    {
#include "gs_ps_modulate.inl"
        return p;
    }
    uint32_t *pushModulateTcc(uint32_t *p)
    {
#include "gs_ps_modulate_tcc.inl"
        return p;
    }
    uint32_t *pushDecal(uint32_t *p)
    {
#include "gs_ps_decal.inl"
        return p;
    }
    uint32_t *pushDecalTcc(uint32_t *p)
    {
#include "gs_ps_decal_tcc.inl"
        return p;
    }
    uint32_t *pushHighlight(uint32_t *p)
    {
#include "gs_ps_highlight.inl"
        return p;
    }
    uint32_t *pushHighlightTcc(uint32_t *p)
    {
#include "gs_ps_highlight_tcc.inl"
        return p;
    }
    uint32_t *pushModulateTccUnit(uint32_t *p)
    {
#include "gs_ps_modulate_tcc_unit.inl"
        return p;
    }
    uint32_t *pushDecalTccUnit(uint32_t *p)
    {
#include "gs_ps_decal_tcc_unit.inl"
        return p;
    }
    uint32_t *pushHighlightTccUnit(uint32_t *p)
    {
#include "gs_ps_highlight_tcc_unit.inl"
        return p;
    }
#undef pb_push1
#undef MASK

    // Pixel program variants (index = shader key).
    uint32_t *(*const kPixelPrograms[])(uint32_t *) = {
        pushUntextured, pushModulate, pushModulateTcc, pushDecal, pushDecalTcc, pushHighlight, pushHighlightTcc,
        pushModulateTccUnit, pushDecalTccUnit, pushHighlightTccUnit,
    };

    // unitAlpha: the texture's stored alpha 1.0 is GS 0x80 (Texture::unitAlpha),
    // so its TCC programs leave out the alpha's x2.
    int pixelProgramFor(const GSDrawState &state, bool unitAlpha)
    {
        if (!state.prim.tme)
            return 0;
        const bool tcc = state.context.tex0.tcc != 0;
        switch (state.context.tex0.tfx)
        {
        case 0: return tcc ? (unitAlpha ? 7 : 2) : 1;
        case 1: return tcc ? (unitAlpha ? 8 : 4) : 3;
        default: return tcc ? (unitAlpha ? 9 : 6) : 5;
        }
    }

    // --------------------------------------------------------- GS helpers
    GSCpuBackend::VramRange frameRangeRows(uint32_t psm, uint32_t fbp, uint32_t fbw, uint32_t rows)
    {
        GSDrawState state{};
        state.context.frame.psm = static_cast<uint8_t>(psm);
        state.context.frame.fbp = fbp;
        state.context.frame.fbw = std::max<uint32_t>(fbw, 1u);
        state.context.scissor.x1 = static_cast<uint16_t>(std::max<uint32_t>(fbw, 1u) * 64u - 1u);
        state.context.scissor.y1 = static_cast<uint16_t>(rows ? rows - 1u : 0u);
        return GSCpuBackend::FrameRange(state);
    }

    // A page-aligned frame's exact pages (GSCpuBackend::FrameRange adds a
    // spare page for unaligned bases; for the screen that spare page is the
    // one after a 640x448 16-bit frame, where the game keeps CLUTs).
    GSCpuBackend::VramRange frameRangeExact(uint32_t psm, uint32_t fbp, uint32_t fbw, uint32_t rows)
    {
        uint32_t pw = 64, ph = 32;
        if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S)
            ph = 64;
        else if (psm != GS_PSM_CT32 && psm != GS_PSM_CT24 && psm != GS_PSM_Z32 && psm != GS_PSM_Z24)
            return frameRangeRows(psm, fbp, fbw, rows);
        const uint64_t begin = uint64_t(fbp) * 8192u;
        const uint64_t pages = uint64_t((std::max<uint32_t>(rows, 1u) + ph - 1u) / ph) * ((uint64_t(std::max<uint32_t>(fbw, 1u)) * 64u) / pw);
        return {begin, begin + pages * 8192u};
    }

    inline uint64_t cycles()
    {
        uint32_t lo, hi;
        __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
        return (uint64_t(hi) << 32) | lo;
    }

    bool overlaps(const GSCpuBackend::VramRange &a, const GSCpuBackend::VramRange &b)
    {
        if (a.end == UINT64_MAX || b.end == UINT64_MAX)
            return true;
        return a.begin < b.end && b.begin < a.end;
    }

    bool isIndexed(uint32_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    // GS depth to the 24-bit buffer: the ZBUF format's range spread over it
    // (the GS clamps z to the format's maximum). The game's 3D z is 16-bit;
    // dividing it down would leave 256 depth levels.
    float depthScale(uint32_t zpsm)
    {
        switch (zpsm)
        {
        case GS_PSM_Z16:
        case GS_PSM_Z16S: return 256.0f;
        case GS_PSM_Z24: return 1.0f;
        default: return 1.0f / 256.0f;
        }
    }
    // The screen-vertex arithmetic lives in gs_nv2a_screen_math.h (one copy
    // for the per-primitive path, the bulk path and the host test).
    using gs_nv2a_screen::d3dColor;
    using gs_nv2a_screen::depth24;

    // NV2A swizzled texture layout: texel coordinates interleaved bit by bit
    // (u first) while both sizes last, then the longer one's upper bits.
    struct Swizzle
    {
        uint32_t maskU = 0, maskV = 0;
        Swizzle(uint32_t w, uint32_t h)
        {
            uint32_t bit = 0;
            for (uint32_t size = 1; size < w || size < h; size <<= 1)
            {
                if (size < w)
                    maskU |= 1u << bit++;
                if (size < h)
                    maskV |= 1u << bit++;
            }
        }
        static uint32_t spread(uint32_t value, uint32_t mask)
        {
            uint32_t out = 0;
            for (uint32_t bit = 1; mask; bit <<= 1)
            {
                const uint32_t lowest = mask & (~mask + 1u);
                if (value & bit)
                    out |= lowest;
                mask &= mask - 1u;
            }
            return out;
        }
    };
}

// Development aid: the renderer's current step, read with a debugger.
extern "C" volatile int g_nv2aStep = 0;
// Presentation counters, cumulative from boot, read over XBDM from thread
// context (names in build/xbox/main.map; the TS_DIAG summary prints them
// a second at a time). pbkit_ts.c keeps g_tsPbkitDeferredSwaps.
extern "C" volatile uint32_t g_tsFramesPresented = 0;      // frames queued for a vblank (pb_finished)
extern "C" volatile uint32_t g_tsEmptyPresents = 0;        // presentations with no frame to queue
extern "C" volatile uint32_t g_tsScanoutGuardHits = 0;     // frames whose target was on screen at their start
extern "C" volatile uint32_t g_tsScanoutGuardWaitMs = 0;   // time those frames waited for it to leave
extern "C" volatile uint32_t g_tsScanoutGuardTimeouts = 0; // waits given up (drew into the screen)
GSNv2aTextureStats g_nv2aTextureStats{};
#if TS_XBOX60_QA
extern uint32_t ts60TextureSets, ts60SetChecks, ts60SetDiffs;
extern uint32_t ts60SamePrim, ts60SameTexture, ts60DirectTexture, ts60DecodedTexture;
extern uint32_t ts60TextureChecks, ts60TextureDiffs, ts60StateDeltas;
#endif
#if TS_XF_COMPACT_TRACE
TsXfInputStats g_tsXfInputStats{};
#endif
std::atomic<uint32_t> g_nv2aReleaseRequests{0};
#if TS_XBOX60_QA
// Capture the completed Xbox colour surface after its fence. Odd
// sequence means a copy is in progress. Never use QA frame times.
extern "C" {
    alignas(32) uint16_t ts60_rgb565[480][640]{};
    volatile uint32_t ts60_rgb_seq = 0;
    volatile uint32_t ts60_rgb_frame = 0;
}
#endif
namespace
{
    GSNv2aLookupStats s_lookupStats{};
#if TS_XBOX60_QA
    struct PaletteStats
    {
        uint32_t batches, folded, checks, diffs;
        uint32_t queries, blocks, blockQueries, checksFlat, diffsFlat, renewed, invalidated;
        uint32_t hot, hotChecks, hotDiffs, ranges, rangeChecks, rangeDiffs;
    } s_paletteStats{};
    void reportPalettes(XboxReportLine &line)
    {
        static PaletteStats prior{};
        const auto &pal = s_paletteStats;
        line.add(" batches=%u folded=%u diff=%u/%u", pal.batches - prior.batches,
                 pal.folded - prior.folded, pal.diffs, pal.checks);
        line.add(" hot=%u hotDiff=%u/%u ranges=%u rangeDiff=%u/%u",
                 pal.hot - prior.hot, pal.hotDiffs, pal.hotChecks,
                 pal.ranges - prior.ranges, pal.rangeDiffs, pal.rangeChecks);
        line.add(" pages=%u blocks=%u pageDiff=%u/%u renewed=%u invalidated=%u",
                 pal.queries - prior.queries, pal.blocks - prior.blocks, pal.diffsFlat, pal.checksFlat,
                 pal.renewed - prior.renewed, pal.invalidated - prior.invalidated);
        prior = pal;
    }
    [[maybe_unused]] const bool s_paletteReport = xboxRegisterReportLine("[TS:palette]", &reportPalettes);
    struct BindingStats
    {
        uint32_t hits, checks, diffs, models, modelChecks, modelDiffs, submits, submitChecks, submitDiffs;
        uint32_t reused, rasterSkips, rasterDiffs, retained, retainChecks;
        uint32_t materialRuns, materialLoads, materialHits, materialDiffs, materialChecks;
        uint32_t reservations, reserveDiffs;
        uint32_t repeatCandidates, repeatChecks, repeatGroups;
    } s_bindStats{};
    void reportBindings(XboxReportLine &line)
    {
        static BindingStats prev{};
        const auto &s = s_bindStats;
        line.add(" tex=%u texDiff=%u/%u models=%u keyDiff=%u/%u constOnly=%u stateDiff=%u/%u",
                 s.hits - prev.hits, s.diffs, s.checks, s.models - prev.models,
                 s.modelDiffs, s.modelChecks, s.submits - prev.submits, s.submitDiffs, s.submitChecks);
        static uint32_t sets;
        line.add(" sets=%u setDiff=%u/%u", ts60TextureSets - sets, ts60SetDiffs, ts60SetChecks);
        line.add(" raster=%u kept=%u retain=%u rasterDiff=%u retainChecks=%u", s.reused - prev.reused,
                 s.rasterSkips - prev.rasterSkips, s.retained - prev.retained, s.rasterDiffs, s.retainChecks);
        line.add(" bound=%u loads=%u returns=%u returnDiff=%u/%u",
                 s.materialRuns - prev.materialRuns, s.materialLoads - prev.materialLoads,
                 s.materialHits - prev.materialHits, s.materialDiffs, s.materialChecks);
        line.add(" reserved=%u reserveDiff=%u", s.reservations - prev.reservations, s.reserveDiffs);
        line.add(" repeat=%u audits=%u", s.repeatGroups - prev.repeatGroups, s.repeatChecks);
        sets = ts60TextureSets;
        prev = s;
    }
    [[maybe_unused]] const bool s_bindingReport = xboxRegisterReportLine("[TS:bindings]", &reportBindings);
    struct ScreenCosts
    {
        uint32_t sprites, checked, diffs, reused, rangeChecks, rangeDiffs;
        uint32_t continued, keyChecks, keyDiffs;
        uint32_t keptPush, rewinds, midFrame, queued, rendering, late;
        uint64_t rewindCycles, commandWords, captureCycles;
        uint32_t captures, captureGame;
        uint32_t loads, loadRows, loadChecks, loadDiffs;
        uint64_t loadCycles;
    } s_screenCosts{};
    void reportScreen(XboxReportLine &line)
    {
        static ScreenCosts prev{};
        const auto &s = s_screenCosts;
        line.add(" sprites=%u spriteDiff=%u/%u ranges=%u rangeDiff=%u/%u",
                 s.sprites - prev.sprites, s.diffs, s.checked,
                 s.reused - prev.reused, s.rangeDiffs, s.rangeChecks);
        line.add(" screenJoin=%u screenDiff=%u/%u", s.continued - prev.continued, s.keyDiffs, s.keyChecks);
        line.add(" pushKiB=%u kept=%u rewind=%u mid=%u queued=%u rendering=%u late=%u rewindK=%u",
                 unsigned((s.commandWords - prev.commandWords) / 256u), s.keptPush - prev.keptPush,
                 s.rewinds - prev.rewinds, s.midFrame - prev.midFrame, s.queued - prev.queued,
                 s.rendering - prev.rendering, s.late, unsigned((s.rewindCycles - prev.rewindCycles) / 1000u));
        line.add(" grabs=%u grabK=%u grabGame=%u", s.captures - prev.captures,
                 unsigned((s.captureCycles - prev.captureCycles) / 1000u), s.captureGame);
        line.add(" loads=%u rows=%u loadK=%u loadDiff=%u/%u", s.loads - prev.loads, s.loadRows - prev.loadRows,
                 unsigned((s.loadCycles - prev.loadCycles) / 1000u), s.loadDiffs, s.loadChecks);
        prev = s;
    }
    [[maybe_unused]] const bool s_screenReport = xboxRegisterReportLine("[TS:screen]", &reportScreen);
    struct XfCosts
    {
        uint64_t texture, constants, submit;
        uint32_t deferred, resumed, compared, checks, diffs, draws, empty, specialRows, exact, planar, staged, segments, planeSwitches;
        uint32_t indexBatches, indexWords, indexSplits, indexChecks, indexDiffs;
        uint32_t planned, planChecks, planDiffs;
        uint32_t binds, formatChecks, formatDiffs, matrixOnly;
    };
    XfCosts s_xfCosts{};
    void reportXf(XboxReportLine &line)
    {
        static XfCosts prev{};
        static uint32_t frames, changed, prim, same, direct, decoded, deltas;
        const XfCosts cur = s_xfCosts;
        const uint32_t frame = g_nv2aTextureStats.gameFrames;
        line.add(" f=%u texK=%u constK=%u submitK=%u draws=%u", frame - frames,
                 unsigned((cur.texture - prev.texture) / 1000), unsigned((cur.constants - prev.constants) / 1000),
                 unsigned((cur.submit - prev.submit) / 1000), cur.draws - prev.draws);
        line.add(" deferred=%u resumed=%u compared=%u changed=%u checks=%u diffs=%u",
                 cur.deferred - prev.deferred, cur.resumed - prev.resumed, cur.compared - prev.compared,
                 s_lookupStats.constRows - changed, cur.checks - prev.checks, cur.diffs - prev.diffs);
        line.add(" prim=%u same=%u direct=%u", ts60SamePrim - prim, ts60SameTexture - same, ts60DirectTexture - direct);
        frames = frame;
        line.add(" empty=%u rawRows=%u", cur.empty - prev.empty,
                 (cur.compared - prev.compared) - (cur.specialRows - prev.specialRows));
        changed = s_lookupStats.constRows;
        prim = ts60SamePrim;
        same = ts60SameTexture;
        direct = ts60DirectTexture;
        line.add(" decoded=%u texDiff=%u/%u", ts60DecodedTexture - decoded, ts60TextureDiffs, ts60TextureChecks);
        decoded = ts60DecodedTexture;
        line.add(" partial=%u exact=%u", ts60StateDeltas - deltas, cur.exact - prev.exact);
        line.add(" planar=%u staged=%u wraps=%u switches=%u", cur.planar - prev.planar, cur.staged - prev.staged,
                 cur.segments - prev.segments, cur.planeSwitches - prev.planeSwitches);
        deltas = ts60StateDeltas;
        prev = cur;
    }
    void reportIndices(XboxReportLine &line)
    {
        static XfCosts prev{};
        const auto &cur = s_xfCosts;
        line.add(" ixDiff=%u/%u ix=%u ixWords=%u ixSplit=%u", cur.indexDiffs, cur.indexChecks,
                 cur.indexBatches - prev.indexBatches, cur.indexWords - prev.indexWords,
                 cur.indexSplits - prev.indexSplits);
        line.add(" plans=%u planDiff=%u/%u", cur.planned - prev.planned, cur.planDiffs, cur.planChecks);
        line.add(" binds=%u formatDiff=%u/%u matrixOnly=%u", cur.binds - prev.binds,
                 cur.formatDiffs, cur.formatChecks, cur.matrixOnly - prev.matrixOnly);
        prev = cur;
    }
    [[maybe_unused]] const bool s_indexReport = xboxRegisterReportLine("[TS:indices]", &reportIndices);
    [[maybe_unused]] const bool s_xfReport = xboxRegisterReportLine("[TS:xf]", &reportXf);
    uint32_t s_continued = 0, s_continueChecks = 0, s_continueDiffs = 0;
#endif
    // nv2aXfConstantsChanged's last serial and its rows.
    uint32_t s_xfChangedSerial = 0;
    uint64_t s_xfChangedRows = ~0ull;
    bool s_xfExactRows = false;
}
GSNv2aLookupStats nv2aLookupStats() { return s_lookupStats; }

void nv2aXfConstantsChanged(uint32_t serial, uint64_t rows, bool exactRows)
{
    s_xfChangedSerial = serial;
    s_xfChangedRows = rows;
    s_xfExactRows = exactRows;
}

std::ostream &operator<<(std::ostream &out, const GSNv2aLookupStats &s)
{
    return out << "look=" << s.textures << " slow=" << s.textureSlow << " ovf=" << s.indexOverflows
               << " idxdiff=" << s.indexDiffs << " clut=" << s.clutLoads << " hit=" << s.clutHits
               << " miss new/conf/ver/other=" << s.clutNew << "/" << s.clutConflicts << "/" << s.clutVersions << "/"
               << s.clutOther << " direct=" << s.clutDirect << " fill=" << s.clutFills
               << " cdiff=" << s.clutDiffs << "/" << s.clutChecks << " krows=" << s.constRows
               << " kup=" << s.constUploads << " keyhit=" << s.keyHits << " keydiff=" << s.keyChecks << "/" << s.keyDiffs
#if TS_XBOX60_QA
               << " cont=" << s_continued << " contdiff=" << s_continueDiffs << "/" << s_continueChecks
#endif
               ;
}

// Guest RAM, for the local player count (TS_NV2A_MP_TEXTURE_BUDGET).
namespace
{
    const uint8_t *g_nv2aGuestRam = nullptr;
}
void nv2aSetGuestRam(const uint8_t *rdram)
{
    g_nv2aGuestRam = rdram;
}

struct GSNv2aBackend::Impl
{
    GSCpuBackend cpu;
    uint8_t *vram = nullptr;
    uint32_t vramSize = 0;

    // ------------------------------------------------------ page versions
    // A write stamps every affected page with one increasing clock.
    // For a fixed texture footprint the maximum changes exactly when a
    // page in that footprint changes. Whole blocks need just one load.
    static constexpr uint32_t kBlockPages = 16;
    static_assert(kPageCount % kBlockPages == 0);
    std::array<uint32_t, kPageCount> pageVersion{};
    std::array<uint32_t, kPageCount / kBlockPages> blockVersion{};
    uint32_t pageEpoch = 1, pageEra = 0;

    struct PageSpan { uint32_t first, end; };
    static PageSpan pageSpan(const GSCpuBackend::VramRange &range)
    {
        // Conservatively cover all VRAM for unknown or wrapping ranges.
        if (range.end > kPageCount * kPageBytes || range.begin > range.end)
            return {0, kPageCount};
        return {uint32_t(range.begin / kPageBytes), uint32_t((range.end + kPageBytes - 1) / kPageBytes)};
    }

    void bumpPages(const GSCpuBackend::VramRange &range)
    {
        if (!++pageEpoch)
        {
            // Texture records keep the era in their high word. Raw
            // palette pairs and short-lived epoch hints need a reset.
            ++pageEra;
            pageEpoch = 1;
            pageVersion.fill(0);
            blockVersion.fill(0);
#if TS_CLUT_IDENTITY
            paletteIds.fill({});
#if !TS_NV2A_SELFCHECK
            hotPalettes.fill({});
#endif
#endif
            materialTextures.fill({});
            recentTextures.fill({});
            binding = {};
            lastTexture = nullptr;
        }
        const auto span = pageSpan(range);
        if (span.first == span.end) return;
        for (uint32_t p = span.first; p < span.end; ++p)
            pageVersion[p] = pageEpoch;
        for (uint32_t b = span.first / kBlockPages; b <= (span.end - 1) / kBlockPages; ++b)
            blockVersion[b] = pageEpoch;
    }

    uint64_t rangeVersion(const GSCpuBackend::VramRange &range) const
    {
        const auto span = pageSpan(range);
        uint32_t p = span.first, latest = 0;
        if (span.end - p >= kBlockPages)
        {
            while (p % kBlockPages)
                latest = std::max(latest, pageVersion[p++]);
            for (; p + kBlockPages <= span.end; p += kBlockPages)
            {
                latest = std::max(latest, blockVersion[p / kBlockPages]);
#if TS_XBOX60_QA
                ++s_paletteStats.blocks;
#endif
            }
        }
        for (; p < span.end; ++p)
            latest = std::max(latest, pageVersion[p]);
#if TS_XBOX60_QA
        auto &stats = s_paletteStats;
        ++stats.queries;
        // Sample the queries that actually skipped pages. Short ranges
        // already use the flat scan and cannot exercise the block cache.
        const bool usedBlock = span.end / kBlockPages > (span.first + kBlockPages - 1) / kBlockPages;
        if (usedBlock && (!(stats.blockQueries++ & 255u) || stats.diffsFlat))
        {
            ++stats.checksFlat;
            uint32_t flat = 0;
            for (uint32_t i = span.first; i < span.end; ++i)
                flat = std::max(flat, pageVersion[i]);
            if (flat != latest)
            {
                ++stats.diffsFlat;
                latest = flat;
            }
        }
#endif
        return (uint64_t(pageEra) << 32) | latest;
    }

    // ------------------------------------------------------------ screen
    // The GS buffers shown on screen (from presentation requests) and the
    // one the GPU frame is drawing into.
    std::array<uint32_t, 2> displayFbp{UINT32_MAX, UINT32_MAX};
    bool frameOpen = false;
    XboxGameDraw frameDraw{};
    uint32_t frameFbp = 0, frameFbw = 10, framePsm = GS_PSM_CT16, frameHeight = 224;
#if TS_NV2A_DISPLAY_HEIGHT
    // What the display showed at the last presentation (rows 0: nothing yet;
    // the first draw's scissor decides).
    gs_nv2a_clip::Display display{};
    uint32_t heightNotes = 0; // frames whose first draw's scissor disagreed (logged, the first few)
#endif
    bool screenGpuNewer = false;   // GPU pixels not yet in local memory
    bool screenVramNewer = false;  // local memory changed after the GPU drew
    uint32_t lastPresentedFbp = UINT32_MAX;

    GSCpuBackend::VramRange screenRange() const
    {
        // Displayed rows only: the game uploads CLUTs below row 448 of the
        // frame region; those uploads must not reload the whole screen.
        return frameRangeExact(framePsm, frameFbp, frameFbw, std::min<uint32_t>(frameHeight, kDisplayRows));
    }

    // Rows the GPU has drawn this frame. Reads of local memory below them
    // (the game keeps its CLUTs under the visible 448 rows, inside the
    // 512-row frame region) need no read-back of the GPU's pixels.
    uint32_t gpuRows = 0;
#if TS_GPU_RANGE_MEMO
    // Only beginFrame changes the frame mapping. Cache the range by
    // the number of live rows within that frame. Return it by reference
    // so a texture or palette hit need not copy two 64-bit offsets.
    GSCpuBackend::VramRange gpuRangeMemo{};
    uint32_t gpuRangeRows = UINT32_MAX;
    const GSCpuBackend::VramRange &gpuRange()
    {
#if TS_DIAG
        const uint32_t rows = dv[xdiag::kReadbackAll] ? std::min<uint32_t>(frameHeight, kDisplayRows)
                                                       : std::max<uint32_t>(gpuRows, 1u);
        if (!dv[xdiag::kRangeMemo]) gpuRangeRows = UINT32_MAX;
#else
        const uint32_t rows = std::max<uint32_t>(gpuRows, 1u);
#endif
        if (rows != gpuRangeRows)
        {
            gpuRangeRows = rows;
            gpuRangeMemo = frameRangeExact(framePsm, frameFbp, frameFbw, rows);
        }
#if TS_XBOX60_QA
        else if (!(s_paletteStats.ranges++ & 1023u))
        {
            ++s_paletteStats.rangeChecks;
            const auto fresh = frameRangeExact(framePsm, frameFbp, frameFbw, rows);
            if (fresh.begin != gpuRangeMemo.begin || fresh.end != gpuRangeMemo.end)
            {
                ++s_paletteStats.rangeDiffs;
                gpuRangeMemo = fresh;
            }
        }
        if (s_paletteStats.rangeDiffs) gpuRangeRows = UINT32_MAX;
#endif
        return gpuRangeMemo;
    }
#else
    GSCpuBackend::VramRange gpuRange() const
    {
        return frameRangeExact(framePsm, frameFbp, frameFbw, std::max<uint32_t>(gpuRows, 1u));
    }
#endif

    bool isScreenTarget(const GSDrawState &state) const
    {
        const GSFrameReg &f = state.context.frame;
        if (f.fbw != 10u || (f.psm != GS_PSM_CT16 && f.psm != GS_PSM_CT16S && f.psm != GS_PSM_CT32 && f.psm != GS_PSM_CT24))
            return false;
        if (displayFbp[0] == UINT32_MAX)
            return true; // nothing presented yet: any 640-wide colour buffer
        return f.fbp == displayFbp[0] || f.fbp == displayFbp[1];
    }

#if TS_DIAG
    // ---- picture diagnostics (TS_DIAG, xbox_diag.h): the switches as at
    // this frame's start, and what was last logged.
    uint8_t dv[xdiag::kItems] = {};
    uint32_t diagGeneration = 0;
    bool diagClutSelfTest = true; // the boot self-test's verdict (TS_CLUT_IDENTITY)
    uint32_t diagFrameKey[5] = {UINT32_MAX, 0, 0, 0, 0}; // fbp, fbw, psm, height, display rows
    uint64_t diagDisplayKey[3] = {~0ull, 0, 0};          // pmode, dispfb, display
    uint64_t diagScissorKey = ~0ull;
    uint32_t diagOffTarget[3] = {UINT32_MAX, 0, 0};      // off-screen target: fbp, fbw, psm

    // The switches' values from now on; a change drops what was worked out
    // under the old ones (kept clip and key, the GPU's state, the palette path).
    void diagRefresh() { diagRefreshBody(); }
    // Every screen draw: counted, partial ones (a scissor short of the
    // frame) too, and a change of scissor logged.
    void diagScreenDraw(const GSDrawState &state)
    {
        ++xdiag::g_count.screenDraws;
        const GSScissorReg &s = state.context.scissor;
        if (s.x0 > 0u || s.y0 > 0u || uint32_t(s.x1) + 1u < frameFbw * 64u || uint32_t(s.y1) + 1u < frameHeight)
            ++xdiag::g_count.partialDraws;
        uint64_t key;
        std::memcpy(&key, &s, sizeof(key));
        if (key != diagScissorKey)
        {
            diagScissorKey = key;
            if (xdiag::logAllowed())
            {
                uint32_t x, y;
                gs_nv2a_clip::windowClip(s.x0, s.x1, s.y0, s.y1, frameFbw * 64u, frameHeight, x, y);
                xdiag::logLine("[TS:diag] scissor %u-%u,%u-%u of %ux%u fbp=%u -> clip x %u-%u y %u-%u%s", unsigned(s.x0),
                               unsigned(s.x1), unsigned(s.y0), unsigned(s.y1), unsigned(frameFbw * 64u),
                               unsigned(frameHeight), unsigned(frameFbp), unsigned(x & 0xFFFu), unsigned(x >> 16),
                               unsigned(y & 0xFFFu), unsigned(y >> 16), dv[xdiag::kScissor] ? "" : " (SCI off: whole screen)");
            }
        }
    }

    // A draw for the other display buffer while a frame is open: true ends
    // the frame (release); FBS 0 keeps drawing into it.
    bool diagFrameSwitch(const GSDrawState &state)
    {
        ++xdiag::g_count.frameSwitches;
        if (xdiag::logAllowed())
            xdiag::logLine("[TS:diag] frame switch: draw to fbp %u while frame fbp %u is open (%s)",
                           unsigned(state.context.frame.fbp), unsigned(frameFbp),
                           dv[xdiag::kFrameSwitch] ? "frame ended" : "FBS off: kept");
        if (dv[xdiag::kFrameSwitch])
            return true;
        ++xdiag::g_count.frameSwitchesKept;
        return false;
    }

    // FLW: before a frame draws, the finished frames still waiting for a
    // vblank: 1 keeps the next back buffer off the screen (at most
    // buffers - 2 waiting), 2 waits for every flip. 100 ms at most.
    void diagFlipWait()
    {
        const int mode = dv[xdiag::kFlipWait];
        if (!mode)
            return;
        const int limit = mode == 1 ? std::max(pb_ts_buffer_count() - 2, 0) : 0;
        if (pb_ts_pending_flips() <= limit)
            return;
        ++xdiag::g_count.flipWaits;
        const DWORD start = GetTickCount();
        while (pb_ts_pending_flips() > limit && GetTickCount() - start < 100u)
        {
        }
        xdiag::g_count.flipWaitMs += GetTickCount() - start;
    }

    // The frame's target and height, logged when they change.
    void diagFrameLog(const GSDrawState &state)
    {
        const uint32_t key[5] = {frameFbp, frameFbw, framePsm, frameHeight, display.rows};
        if (std::memcmp(key, diagFrameKey, sizeof(key)) == 0)
            return;
        std::memcpy(diagFrameKey, key, sizeof(key));
        if (xdiag::logAllowed())
            xdiag::logLine("[TS:diag] frame fbp=%u fbw=%u psm=%u height=%u (display rows %u fbw %u psm %u; first "
                           "scissor rows %u; HGT %u)",
                           unsigned(frameFbp), unsigned(frameFbw), unsigned(framePsm), unsigned(frameHeight),
                           unsigned(display.rows), unsigned(display.fbw), unsigned(display.psm),
                           unsigned(gs_nv2a_clip::scissorRows(state.context.scissor.y1)), unsigned(dv[xdiag::kHeight]));
    }
#endif

#include "gs_nv2a_state.inl"
#include "gs_nv2a_screen.inl"

#if TS_DIAG
    void diagRefreshBody()
    {
        const uint32_t generation = xdiag::g_generation;
        if (generation == diagGeneration)
            return;
        diagGeneration = generation;
        for (int i = 0; i < xdiag::kItems; ++i)
            dv[i] = xdiag::g_value[i];
        clipScissor = UINT64_MAX;
        keyMemo.serial = 0;
        stateValid = false;
        lastTexture = nullptr;
        clutIdentity = diagClutSelfTest && dv[xdiag::kClutId] != 0;
        gpuRangeRows = UINT32_MAX;
    }
#endif

    void waitIdle()
    {
        g_nv2aStep = 10;
        ++g_nv2aTextureStats.gpuWaits;
        flushBatch();
        closeBlock();
        g_nv2aStep = 11;
        const uint64_t start = cycles();
        while (pb_busy())
        {
        }
        waitCycles += cycles() - start;
        g_nv2aTextureStats.kcycWait = uint32_t(waitCycles / 1000u);
        g_nv2aStep = 12;
    }

#include "gs_nv2a_xf.inl"
    volatile uint32_t *fence = nullptr; // GPU-written (semaphore offset)
    uint32_t fenceSerial = 0, xfSegment = 0, segmentFence[kXfSegments] = {};

    // The fence word has its own DMA object (handle kFenceDma, 64 bytes): the
    // semaphore offset is 0 within it. (pbkit points the semaphore context
    // at its own 32-byte buffer.)
    static constexpr uint32_t kFenceDma = 21u;
    uint32_t *pushFence(uint32_t *p, uint32_t value)
    {
        p = push1(p, NV097_SET_SEMAPHORE_OFFSET, 0u);
        return push1(p, NV097_BACK_END_WRITE_SEMAPHORE_RELEASE, value);
    }

    // The end of the last frame on the GPU (finishFrame's fence). Until it
    // passes, the GPU may still read that frame's vertices, transform
    // buffer and retired textures; read-backs and screen loads wait for an
    // idle GPU themselves.
    uint32_t frameEndFence = 0;
    bool frameEndPending = false;
#if TS_XBOX60_QA
    // The fence follows both the last draw and pbkit's target switch.
    // Keep the actual submitted pointer and pitch, since pb_back_buffer()
    // has already advanced by the time this copy becomes safe.
    struct PendingCapture
    {
        const uint8_t *pixels;
        uint32_t pitch, frame, game;
    } capture{};

    void completeCapture()
    {
        if (!capture.pixels) return;
        const uint64_t start = cycles();
        const uint32_t seq = ts60_rgb_seq;
        ts60_rgb_seq = seq + 1;
        __asm__ volatile("" ::: "memory");
        if (capture.pitch == sizeof(ts60_rgb565[0]))
            std::memcpy(ts60_rgb565, capture.pixels, sizeof(ts60_rgb565));
        else
            for (uint32_t row = 0; row < kScreenHeight; ++row)
                std::memcpy(ts60_rgb565[row], capture.pixels + row * capture.pitch, sizeof(ts60_rgb565[0]));
        ts60_rgb_frame = capture.frame;
        __asm__ volatile("" ::: "memory");
        ts60_rgb_seq = seq + 2;
        ++s_screenCosts.captures;
        s_screenCosts.captureGame = capture.game;
        s_screenCosts.captureCycles += cycles() - start;
        capture = {};
    }
#endif

    void settleFrame()
    {
        if (!frameEndPending)
            return;
        frameEndPending = false;
        if (int32_t(*fence - frameEndFence) < 0)
        {
            ++g_nv2aTextureStats.gpuWaits;
            const uint64_t start = cycles();
            while (int32_t(*fence - frameEndFence) < 0 && pb_busy())
            {
            }
            waitCycles += cycles() - start;
            g_nv2aTextureStats.kcycWait = uint32_t(waitCycles / 1000u);
        }
#if TS_XBOX60_QA
        completeCapture();
#endif
        trimRecords();
        freeRetired();
#if TS_NV2A_MP_TEXTURE_BUDGET
        if (splitScreen && textureBytes > effectiveBudget())
            trimCache();
#endif
    }


    // A request to give memory back (g_nv2aReleaseRequests, from
    // xboxReleaseMemory): every texture of the runtime path goes, freed at
    // once with the GPU idle (here at a frame's start, before anything of it
    // is pushed); what the game draws next is decoded again. Pack records
    // stay: the pool is the pack's.
    uint32_t releaseSeen = 0;
    void releaseIfAsked()
    {
        const uint32_t requests = g_nv2aReleaseRequests.load(std::memory_order_relaxed);
        if (requests == releaseSeen)
            return;
        releaseSeen = requests;
        const size_t before = textureBytes;
        while (pb_busy())
        {
        }
        for (auto it = textures.begin(); it != textures.end();)
        {
            const auto next = std::next(it);
            if (!it->pooled)
                retireTexture(it);
            it = next;
        }
        freeRetired();
        std::cout << "[TS:mem] low memory: texture cache emptied (" << before / 1024u << " KB)" << std::endl;
    }

    // pb_finished hands out the next of the three buffers without checking
    // the screen: with frames queued, or one shown late, that can be the
    // buffer still being scanned out, and the frame's clear and draws would
    // then show on the TV (moving black bands; a grab of the finished frame
    // looks clean). Nothing is drawn into it until the screen has moved on:
    // the queued frames ahead of it take it off at their vblank. 100 ms at
    // most (pbkit's debug screen, or a lost flip): then draw anyway.
    void waitBackBufferOffScreen()
    {
        if (!pb_ts_back_buffer_on_screen())
            return;
        ++g_tsScanoutGuardHits;
        const DWORD start = GetTickCount();
        while (pb_ts_back_buffer_on_screen())
        {
            if (GetTickCount() - start >= 100u)
            {
                ++g_tsScanoutGuardTimeouts;
                break;
            }
            SwitchToThread();
        }
        g_tsScanoutGuardWaitMs += GetTickCount() - start;
    }

    void beginFrame(const GSDrawState &state)
    {
        g_nv2aStep = 20;
#if TS_DIAG
        diagRefresh();
#endif
        frameOpen = true;
        frameDraw = xboxPerfCurrentDraw();
        frameFbp = state.context.frame.fbp;
        frameFbw = state.context.frame.fbw;
        framePsm = state.context.frame.psm;
#if TS_GPU_RANGE_MEMO
        gpuRangeRows = UINT32_MAX;
#endif
#if TS_NV2A_DISPLAY_HEIGHT
        // The buffer shown at the last presentation (the game draws the same
        // size into both buffers).
        frameHeight = gs_nv2a_clip::frameRows(display, frameFbw, framePsm, state.context.scissor.y1);
        if (frameHeight != gs_nv2a_clip::scissorRows(state.context.scissor.y1) && ++heightNotes <= 4u)
            std::cout << "[TS:nv2a] frame height " << frameHeight << " from the display (first draw's scissor: "
                      << gs_nv2a_clip::scissorRows(state.context.scissor.y1) << " rows)" << std::endl;
#else
        frameHeight = std::clamp<uint32_t>(uint32_t(state.context.scissor.y1) + 1u, 1u, 512u);
#endif
#if TS_DIAG
        if (!dv[xdiag::kHeight]) // HGT 0: the first draw's scissor, as before Push A
            frameHeight = std::clamp<uint32_t>(uint32_t(state.context.scissor.y1) + 1u, 1u, 512u);
        diagFrameLog(state);
#endif
#if TS_NV2A_SCISSOR
        clipScissor = UINT64_MAX; // the mapping may have changed (clipFor)
#endif
        // The display mapping stays fixed until the next beginFrame.
        screenScaleX = float(kScreenWidth) / float(frameFbw * 64u);
        screenScaleY = float(kScreenHeight) / float(frameHeight);
        screenRead.serial = 0;
        gpuRows = 0;
        settleFrame();
        releaseIfAsked();
#if TS_DIAG
        diagFlipWait();
#endif
        waitBackBufferOffScreen();
        beginPushFrame();
        // The frame's setup goes to the GPU as one block (each hand-over is
        // a write-combine flush and a DMA register write).
        uint32_t *p = pb_begin();
        if (!programsLoaded)
        {
            p = uploadVertexProgram(p);
            programsLoaded = true;
        }
        // Z from the vertex, not W (the kernel leaves w-buffering on; with
        // w = 1 everywhere every pixel would tie and the last face drawn
        // would win), fixed-point depth, perspective-correct texturing.
        p = push1(p, NV097_SET_CONTROL0, NV097_SET_CONTROL0_TEXTURE_PERSPECTIVE_ENABLE);
        p = push1(p, NV097_SET_STENCIL_TEST_ENABLE, 0);
        p = push1(p, NV097_SET_CULL_FACE_ENABLE, 0);
        p = push1(p, NV097_SET_FOG_ENABLE, 0);
        for (unsigned i = 1; i < 4; ++i)
            p = push1(p, NV097_SET_TEXTURE_CONTROL0 + 64 * i, 0);
#if TS_NV2A_SCISSOR
        // The clear covers the whole screen, not the last frame's last view.
        if (gpuClipX != gs_nv2a_clip::kFullClipX || gpuClipY != gs_nv2a_clip::kFullClipY)
            p = pushWindowClip(p, gs_nv2a_clip::kFullClipX, gs_nv2a_clip::kFullClipY);
#endif
        // GS depth tests keep the greater value: start from the nearest-is-0 side.
        p = pushMethod(p, NV097_SET_CLEAR_RECT_HORIZONTAL, 2);
        *p++ = ((kScreenWidth - 1u) << 16);
        *p++ = ((kScreenHeight - 1u) << 16);
        p = pushMethod(p, NV097_SET_ZSTENCIL_CLEAR_VALUE, 3);
        *p++ = 0;    // depth 0, stencil 0
#if TS_DIAG
        // CLR: the colour buffer too, black (1) or a bright colour (2: magenta
        // read as R5G6B5, green as A8R8G8B8): rows nothing draws show it.
        *p++ = dv[xdiag::kClear] == 2u ? 0xF81FF81Fu : 0u;
        *p++ = dv[xdiag::kClear] ? 0xF3u : 0x03u;
#else
        *p++ = 0;    // colour (unused)
        *p++ = 0x03; // clear depth and stencil
#endif
        pb_end(p);
        stateValid = false;
        currentProgram = -1;
        xfConstantsOnly = false;
        xfHasLiveKey = screenHasLiveKey = false;
        verticesUsed = 0;
        resetScreenSegments();
        // The GPU is idle at a frame's start (settleFrame): every fence passed.
        xfUsed = 0;
#if TS_XF_COMPACT_INPUT
        xfCompact = false;
        xfHighByte = 0; xfLimit = kXfSegment;
#endif
        xfSegment = 0;
#if TS_XF_EARLY_SUBMIT
        xfMidpointSent = false;
#endif
        for (uint32_t &f : segmentFence)
            f = 0u;
        // A frame the CPU changed since (loading screens, movies) starts from it.
        if (screenVramNewer)
            loadScreenFromVram();
    }

    void finishFrame()
    {
        g_nv2aStep = 30;
        if (!frameOpen)
            return;
        flushBatch();
        closeBlock();
#if TS_DIAG
        ++xdiag::g_count.frames;
        // DRN: the GPU finishes the frame before its flip is queued; the
        // overlay is drawn by the CPU into the finished frame.
        const bool overlay = xdiag::overlayVisible();
        if (dv[xdiag::kGpuDrain] || overlay)
            while (pb_busy())
            {
            }
        if (overlay)
            xdiag::drawOverlay(pb_back_buffer(), pb_back_buffer_pitch(), XVideoGetMode().bpp == 16);
        xdiag::maybeSummary();
#endif
        shownBuffer = pb_back_buffer(); // drawn into; on screen until the next flip
        g_nv2aStep = 31;
        // Discard ambiguous ownership if a buffer spans several slots.
        if (frameDraw.game != g_nv2aTextureStats.gameFrames)
            frameDraw = {};
#if TS_XBOX60_QA
        // Keep the capture cadence, but let the flip proceed immediately.
        if (frameNumber % (frameNumber < 1300u ? 48u : 96u) == 0u && XVideoGetMode().bpp == 16)
            capture = {reinterpret_cast<const uint8_t *>(shownBuffer), uint32_t(pb_back_buffer_pitch()),
                       g_nv2aTextureStats.gameFrames, frameDraw.game};
#endif
        while (pb_ts_finished(frameDraw.game, frameDraw.scriptRead))
        {
        }
        ++g_tsFramesPresented;
        g_nv2aStep = 32;
        // The GPU finishes this frame while the game builds the next one;
        // the next frame's start waits for this fence (settleFrame).
        frameEndFence = ++fenceSerial;
        cursor = pushFence(openCursor(), frameEndFence);
        closeBlock();
        // Include pbkit's back-buffer selection and the end fence, even
        // when one of them was the last command before a restart.
        previousPushWords = framePushDwords + size_t(pb_ts_put() - pushStart);
        g_nv2aTextureStats.pushPeakKB = std::max<uint32_t>(g_nv2aTextureStats.pushPeakKB,
            uint32_t(previousPushWords / 256u));
#if TS_XBOX60_QA
        s_screenCosts.commandWords += previousPushWords;
#endif
        frameEndPending = true;
        frameOpen = false;
        screenGpuNewer = true;
        packFrameEnd();
#if TS_NV2A_MP_TEXTURE_BUDGET
        updateSplitScreen();
#endif
        g_nv2aTextureStats.frameTextures = frameTextures;
        g_nv2aTextureStats.frameTextureBytes = frameTextureBytes;
        g_nv2aTextureStats.frameFills = frameFills;
        frameTextures = frameTextureBytes = frameFills = 0;
        // Hand-overs to the GPU (pb_end, pbkit's own included) since the
        // last frame's end.
        g_nv2aTextureStats.framePbEnds = pb_ts_end_count - frameEndPbEnds;
        g_nv2aTextureStats.pbEnds = frameEndPbEnds = pb_ts_end_count;
#if TS_NV2A_MISS_KEYS_FIXED
        missKeysThis ^= 1u; // this frame's keys are last frame's now
        frameKeys().clear();
#else
        lastFrameKeys.swap(frameKeys);
        frameKeys.clear();
#endif
#if TS_TEXTURE_INDEX
        if (!indexValid && textures.size() <= kIndexRefill)
            rebuildIndex();
#endif
        s_lookupStats.clutFills = cpu.ClutFills();
        ++frameNumber;
        g_nv2aTextureStats.frames = frameNumber;
    }
    uint32_t frameEndPbEnds = 0;


    // The allocation head is fixed. A frame can now start partway
    // through the allocation. Keep the last 32 KiB for the largest
    // batch, frame setup and flip commands past the last space check.
    uint32_t *pushHead = nullptr, *pushStart = nullptr;
    static constexpr size_t kPushLimitDwords = (kPushBufferBytes - 32u * 1024u) / 4u;

    // Commands accumulate in an open block and go to the GPU in chunks of
    // kBlockDwords (closeBlock): each hand-over costs several emulated
    // register accesses, a sixth of a frame when done per batch.
    uint32_t *openBlock = nullptr, *cursor = nullptr;
    size_t framePushDwords = 0, previousPushWords = 0;
    static constexpr size_t kBlockDwords = (48u * 1024u) / 4u;

    void rewindPush(bool midFrame)
    {
        const uint64_t start = cycles();
#if TS_XBOX60_QA
        const unsigned flags = pb_ts_rewind(1);
#else
        const unsigned flags = pb_ts_rewind(0);
#endif
        const uint64_t elapsed = cycles() - start;
        waitCycles += elapsed;
        g_nv2aTextureStats.kcycWait = uint32_t(waitCycles / 1000u);
        if (flags & TS_PUSH_QUEUED) ++g_nv2aTextureStats.gpuWaits;
        if (midFrame) ++g_nv2aTextureStats.waitPush;
#if TS_XBOX60_QA
        ++s_screenCosts.rewinds;
        s_screenCosts.midFrame += midFrame;
        s_screenCosts.queued += (flags & TS_PUSH_QUEUED) != 0;
        s_screenCosts.rendering += (flags & TS_PUSH_RENDERING) != 0;
        s_screenCosts.late += (flags & TS_PUSH_LATE) != 0;
        s_screenCosts.rewindCycles += elapsed;
#endif
        pushStart = pushHead = pb_ts_put();
    }

    void beginPushFrame()
    {
        framePushDwords = 0;
        // Prefer a restart after the previous frame fence to one in
        // the middle of a busy scene. The estimate is just a hint.
        // openCursor checks the physical limit before every batch.
        uint32_t *const put = pb_ts_put();
        if (!pushHead || size_t(put - pushHead) + previousPushWords + kBlockDwords >= kPushLimitDwords)
            rewindPush(false);
        else
        {
            pushStart = put;
#if TS_XBOX60_QA
            ++s_screenCosts.keptPush;
#endif
        }
    }

    void closeBlock()
    {
        if (!openBlock)
            return;
#if TS_DIAG
        if (dv[xdiag::kFence])
            __asm__ __volatile__("sfence" ::: "memory"); // FNC: CPU writes to GPU memory out first
#endif
        pb_end(cursor);
        openBlock = cursor = nullptr;
    }

    // A mid-frame wrap waits for command consumption only. GPU resource
    // lifetimes and the current batch do not depend on the PUT position.
    uint32_t *openCursor()
    {
        if (openBlock)
        {
            if (size_t(cursor - pushHead) < kPushLimitDwords)
                return cursor;
            closeBlock();
        }
        uint32_t *const put = pb_ts_put();
        if (!pushHead || size_t(put - pushHead) >= kPushLimitDwords)
        {
            if (pushStart) framePushDwords += size_t(put - pushStart);
            rewindPush(true);
        }
        openBlock = cursor = pb_begin();
        return cursor;
    }

    void checkPushSpace()
    {
        closeBlock();
        openCursor();
    }

    void flushBatch()
    {
        g_nv2aStep = 60;
        if (batchCount == 0)
            return;
#if TS_XBOX60_QA
        const uint64_t submitStart = __builtin_ia32_rdtsc();
#endif
#if TS_XF_RANGE_JOINS
        // Reserve the complete draw before BEGIN. Allow an extra 1024 words
        // for all state, constants and method headers. Never reset mid-strip.
        static_assert(2 * kMaxRanges + 1024 < 32 * 1024 / sizeof(uint32_t));
        if (xfRangeCount && openBlock)
        {
            uint32_t words = 2u * xfRangeCount;
#if TS_XF_PLANES
            static_assert(kMaxIndexWords + 2u + 1024u < 32u * 1024u / sizeof(uint32_t));
            // At most two method headers, two indices per join, one
            // trailing pad index. Physical slots include any duplicates.
            words = std::max(words, (batchCount + 1u) / 2u + xfRangeCount + 1u);
#endif
            if (size_t(cursor - openBlock) + words + 1024u > kBlockDwords) closeBlock();
        }
#endif
        uint32_t *p = openCursor();
        bool constantsOnly = xfConstantsOnly && stateValid;
#if TS_XBOX60_QA
        if (constantsOnly)
        {
            if (!(s_bindStats.submits++ & 255u))
            {
                ++s_bindStats.submitChecks;
                DrawKey expected = applied;
                expected.constSerial = batchKey.constSerial;
                if (!(expected == batchKey))
                {
                    ++s_bindStats.submitDiffs;
                    noteDrawDiff("constant-only batch", applied.constSerial, batchKey.constSerial);
                }
            }
            if (s_bindStats.submitDiffs) constantsOnly = false;
        }
#endif
        if (constantsOnly)
        {
            p = uploadConstants(p);
            applied.constSerial = batchKey.constSerial;
        }
        else if (!stateMatches())
            p = applyState(p, batchKey);
        xfConstantsOnly = false;
        if (batchKey.topology == 2u)
        {
            // Quads (the Tier 0 bulk path's sprites, TS_NV2A_SPRITE_QUADS):
            // 256 vertices a draw, whole quads each.
            p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_QUADS);
            for (uint32_t first = 0; first < batchCount; first += 256)
            {
                const uint32_t n = std::min<uint32_t>(batchCount - first, 256u);
                p = push1(p, 0x40000000u | NV097_DRAW_ARRAYS, ((n - 1u) << 24) | (batchFirst + first));
            }
        }
        else if (batchKey.topology == 1u)
        {
            // One strip; a draw takes at most 256 vertices, so consecutive
            // draws overlap by two (a fresh strip continues the triangles;
            // culling is off, so the flipped winding does not matter).
            p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP);
#if TS_XF_RANGE_JOINS
            if (xfRangeCount)
                p = submitXfRanges(p);
            else
#endif
            for (uint32_t first = 0;;)
            {
                const uint32_t n = std::min<uint32_t>(batchCount - first, 256u);
                p = push1(p, 0x40000000u | NV097_DRAW_ARRAYS, ((n - 1u) << 24) | (batchFirst + first));
                if (first + n >= batchCount)
                    break;
                first += n - 2u;
            }
        }
        else
        {
            p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLES);
            for (uint32_t first = 0; first < batchCount; first += 256)
            {
                const uint32_t n = std::min<uint32_t>(batchCount - first, 256u);
                p = push1(p, 0x40000000u | NV097_DRAW_ARRAYS, ((n - 1u) << 24) | (batchFirst + first));
            }
        }
        p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
        cursor = p;
        // Let the GPU start the first half while the CPU fills the rest.
        // Only a completed batch can be published. Reuse still waits for
        // the end-of-segment semaphore, even if the midpoint was sent.
        if (
#if TS_XF_EARLY_SUBMIT
            sendXfMidpoint() ||
#endif
            size_t(cursor - openBlock) >= kBlockDwords)
            closeBlock();
        batchFirst += batchCount;
        batchCount = 0;
        xfHasLiveKey = screenHasLiveKey = false;
#if TS_XBOX60_QA
        ++s_xfCosts.draws;
        s_xfCosts.submit += __builtin_ia32_rdtsc() - submitStart;
#endif
    }



    // ----------------------------------------- screen <-> local memory
    // GPU pixels (back buffer, 640x480, R5G6B5 or X8R8G8B8) into the GS
    // frame buffer.
    void writeBackScreen()
    {
        g_nv2aStep = 40;
        if (!screenGpuNewer)
            return;
#if TS_DIAG
        if (!dv[xdiag::kReadback])
        {
            ++xdiag::g_count.readbacksSkipped; // RB 0: GS memory keeps what it had
            return;
        }
#endif
        ++g_nv2aTextureStats.waitReadback;
        const uint64_t readbackStart = cycles();
        waitIdle();
        const uint8_t *fb = frameOpen ? reinterpret_cast<const uint8_t *>(pb_back_buffer()) : reinterpret_cast<const uint8_t *>(lastShownBuffer());
        const uint32_t pitch = pb_back_buffer_pitch();
        const bool fb16 = XVideoGetMode().bpp == 16;
        const uint32_t width = frameFbw * 64u, height = frameHeight;
#if TS_DIAG
        // RBA: every displayed row, not only those drawn this frame.
        const uint32_t rows = dv[xdiag::kReadbackAll] ? std::min<uint32_t>(height, kDisplayRows)
                                                       : std::min<uint32_t>(std::max<uint32_t>(gpuRows, 1u), height);
        ++xdiag::g_count.readbacks;
        xdiag::g_count.readbackRows += rows;
#else
        const uint32_t rows = std::min<uint32_t>(std::max<uint32_t>(gpuRows, 1u), height);
#endif
        const bool sixteen = framePsm == GS_PSM_CT16 || framePsm == GS_PSM_CT16S;
        // One row at a time: a whole frame's worth (up to 1.1 MB) is more
        // than the Xbox can be sure to spare.
#if TS_NV2A_TEXTURE_STREAM
        // In the texture scratch (no texture is being made here): no
        // allocation mid-match. FBW is 6 bits: at most 4,032 wide.
        static_assert(63u * 64u <= kScratchTexels, "a frame row fits the texture scratch");
        uint32_t *const values = texScratch;
#else
        std::vector<uint32_t> buffer(width);
        uint32_t *const values = buffer.data();
#endif
        for (uint32_t y = 0; y < rows; ++y)
        {
            const uint8_t *row = fb + size_t(y * kScreenHeight / height) * pitch;
            for (uint32_t x = 0; x < width; ++x)
            {
                const uint32_t sx = x * kScreenWidth / width;
                uint32_t r, g, b, a;
                if (fb16)
                {
                    uint16_t v;
                    std::memcpy(&v, row + sx * 2u, 2);
                    r = (v >> 8) & 0xF8u; g = (v >> 3) & 0xFCu; b = (v << 3) & 0xF8u; a = 0xFFu;
                }
                else
                {
                    uint32_t v;
                    std::memcpy(&v, row + sx * 4u, 4);
                    r = (v >> 16) & 0xFFu; g = (v >> 8) & 0xFFu; b = v & 0xFFu; a = v >> 24;
                }
                values[x] = sixteen ? (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (a >= 0xFFu ? 0x8000u : 0u)
                                    : r | (g << 8) | (b << 16) | ((a / 2u) << 24);
            }
            cpuFlushed().WriteVramRect(framePsm, frameFbp * 32u, frameFbw, 0, y, width, 1, values);
        }
        cpu.TextureFlush();
        bumpPages(frameRangeExact(framePsm, frameFbp, frameFbw, rows));
        screenGpuNewer = false;
        readbackCycles += cycles() - readbackStart;
        g_nv2aTextureStats.kcycReadback = uint32_t(readbackCycles / 1000u);
    }

    // Convert in cached memory. A 16-bit result only overwrites input
    // pixels already consumed. Copy the completed row to the surface
    // without reading back through the write-combined mapping.
    template<bool src16, bool dst16>
    static void convertScreenRow(uint32_t *pixels)
    {
        for (unsigned x = 0; x < kScreenWidth; ++x)
        {
            const uint32_t v = pixels[x];
            if constexpr (dst16)
            {
                const uint16_t out = src16 ?
                    uint16_t(((v & 31u) << 11) | ((v & 0x03e0u) << 1) | ((v >> 10) & 31u)) :
                    uint16_t(((v & 0xf8u) << 8) | ((v >> 5) & 0x07e0u) | ((v >> 19) & 31u));
                std::memcpy(reinterpret_cast<uint8_t *>(pixels) + x * 2, &out, 2);
            }
            else if constexpr (src16)
                pixels[x] = ((v & 31u) << 19) | ((v & 0x03e0u) << 6) | ((v & 0x7c00u) >> 7) |
                            ((v & 0x8000u) ? 0xff000000u : 0u);
            else
                pixels[x] = ((v & 255u) << 16) | (v & 0xff00u) | ((v >> 16) & 255u) |
                            (std::min((v >> 24) * 2u, 255u) << 24);
        }
    }

#if TS_XBOX60_QA
    // Use the original pixel sampler and channel equations independently
    // of both the x map and the row converter. Also covers repeated rows.
    __attribute__((noinline)) void referenceScreenRow(uint32_t *pixels, uint32_t y, bool fb16, bool compare)
    {
        const uint32_t sy = y * frameHeight / kScreenHeight;
        const bool sixteen = framePsm == GS_PSM_CT16 || framePsm == GS_PSM_CT16S;
        const unsigned stride = fb16 ? 2u : 4u;
        for (uint32_t x = 0; x < kScreenWidth; ++x)
        {
            const uint32_t v = cpu.ReadVram(framePsm, frameFbp * 32u, frameFbw,
                                            x * (frameFbw * 64u) / kScreenWidth, sy);
            uint32_t r, g, b, a;
            if (sixteen)
            {
                r = (v & 0x1fu) << 3;
                g = ((v >> 5) & 0x1fu) << 3;
                b = ((v >> 10) & 0x1fu) << 3;
                a = v & 0x8000u ? 255u : 0u;
            }
            else
            {
                r = v & 255u;
                g = (v >> 8) & 255u;
                b = (v >> 16) & 255u;
                a = std::min<uint32_t>((v >> 24) * 2u, 255u);
            }
            const uint32_t expected = fb16 ? ((r & 0xf8u) << 8) | ((g & 0xfcu) << 3) | (b >> 3)
                                           : (a << 24) | (r << 16) | (g << 8) | b;
            auto *dst = reinterpret_cast<uint8_t *>(pixels) + x * stride;
            if (compare)
            {
                uint32_t actual = 0;
                std::memcpy(&actual, dst, stride);
                if (actual != expected && !s_screenCosts.loadDiffs)
                {
                    ++s_screenCosts.loadDiffs;
                    noteDrawDiff("screen restore", actual, expected);
                }
            }
            std::memcpy(dst, &expected, stride);
        }
    }
#endif

    // Local memory's frame buffer into the back buffer (the CPU drew or
    // uploaded into it: loading screens, movies, CPU-side draws).
    __attribute__((noinline)) void loadScreenFromVram()
    {
#if TS_DIAG
        if (!dv[xdiag::kScreenLoad])
        {
            ++xdiag::g_count.screenLoadsSkipped; // LDS 0: the back buffer keeps the GPU's pixels
            screenVramNewer = false;
            return;
        }
        ++xdiag::g_count.screenLoads;
#endif
        ++g_nv2aTextureStats.screenLoads;
        g_nv2aStep = 50;
        waitIdle();
        uint8_t *fb = reinterpret_cast<uint8_t *>(pb_back_buffer());
        const uint32_t pitch = pb_back_buffer_pitch();
        const uint32_t width = frameFbw * 64u, height = frameHeight;
        const bool sixteen = framePsm == GS_PSM_CT16 || framePsm == GS_PSM_CT16S;
        const bool fb16 = XVideoGetMode().bpp == 16;
        // The GS state lock spans this restore. No source write can
        // intervene between two samples of the same row.
        alignas(16) uint32_t pixels[kScreenWidth];
        uint16_t columns[kScreenWidth];
        for (uint32_t x = 0; x < kScreenWidth; ++x)
            columns[x] = uint16_t(x * width / kScreenWidth);
        const unsigned rowBytes = kScreenWidth * (fb16 ? 2u : 4u);
        uint32_t previous = UINT32_MAX;
#if TS_XBOX60_QA
        const uint64_t start = cycles();
        ++s_screenCosts.loads;
#endif
        for (uint32_t y = 0; y < kScreenHeight; ++y)
        {
            const uint32_t sy = y * height / kScreenHeight;
#if TS_XBOX60_QA
            if (s_screenCosts.loadDiffs)
                referenceScreenRow(pixels, y, fb16, false);
            else
#endif
            if (sy != previous)
            {
                cpu.ReadVramSamples(framePsm, frameFbp * 32u, frameFbw, sy, columns, kScreenWidth, pixels);
                if (fb16)
                {
                    if (sixteen) convertScreenRow<true, true>(pixels);
                    else convertScreenRow<false, true>(pixels);
                }
                else
                {
                    if (sixteen) convertScreenRow<true, false>(pixels);
                    else convertScreenRow<false, false>(pixels);
                }
                previous = sy;
#if TS_XBOX60_QA
                ++s_screenCosts.loadRows;
#endif
            }
#if TS_XBOX60_QA
            // Move the checked row from frame to frame.
            if (!s_screenCosts.loadDiffs && y == ((s_screenCosts.loads - 1u) * 137u) % kScreenHeight)
            {
                ++s_screenCosts.loadChecks;
                referenceScreenRow(pixels, y, fb16, true);
            }
#endif
            std::memcpy(fb + size_t(y) * pitch, pixels, rowBytes);
        }
#if TS_XBOX60_QA
        s_screenCosts.loadCycles += cycles() - start;
#endif
#if TS_DIAG
        if (dv[xdiag::kFence])
            __asm__ __volatile__("sfence" ::: "memory");
#endif
        screenVramNewer = false;
        screenGpuNewer = false;
    }

    DWORD *shownBuffer = nullptr;
    const uint32_t *lastShownBuffer() const
    {
        return reinterpret_cast<const uint32_t *>(shownBuffer ? shownBuffer : pb_back_buffer());
    }

    // A CPU-side change to local memory range: textures revalidate, and a
    // change to the screen buffer must reach the GPU.
    void noteCpuWrite(const GSCpuBackend::VramRange &range)
    {
        bumpPages(range);
        if (overlaps(range, screenRange()))
        {
            if (screenGpuNewer && overlaps(range, gpuRange()))
            {
                ++g_nv2aTextureStats.wbCpuWrite;
                writeBackScreen(); // keep the GPU's pixels the CPU did not touch
            }
            screenVramNewer = true;
        }
    }

    GSTransferCommand transfer{};
};

// ------------------------------------------------------------------------
std::unique_ptr<GSNv2aBackend> GSNv2aBackend::Create()
{
    // The texture pack's pool first: its 1.25 MB in one piece is surest to
    // be found before the screen buffers, the GPU buffers and the game take
    // their share.
    std::unique_ptr<GSNv2aBackend> backend(new GSNv2aBackend());
    backend->m->openTexturePack();
#if TS_DIAG
    // The diagnostic switches' starting values and the boot settings
    // (D:\diag.ini), before pbkit allocates its buffers.
    xdiag::loadIni();
    pb_ts_diag_untiled = xdiag::g_boot.untiledColour;
    pb_ts_diag_back_buffers = xdiag::g_boot.buffers - 1;
    backend->m->diagRefresh();
#endif
    // 16-bit colour and depth, like the game's own buffers: a 640x480 screen
    // buffer is 0.6 MB instead of 1.2, and there are two plus the depth buffer.
    XVideoSetMode(640, 480, 16, REFRESH_DEFAULT);
    pb_set_color_format(NV097_SET_SURFACE_FORMAT_COLOR_LE_R5G6B5, false);
    pb_ts_set_depth_format(NV097_SET_SURFACE_FORMAT_ZETA_Z24S8);
    // The push buffer (520 KB with pbkit's margin) is pb_init's one large
    // contiguous allocation; it fails with -3 when that is not available.
    pb_size(kPushBufferBytes);
    if (const int error = pb_init(); error != 0)
    {
        debugPrint("pbkit: pb_init failed (%d)\n", error);
        return nullptr;
    }
    Impl &impl = *backend->m;
    impl.vertices = static_cast<GpuVertex *>(allocGpu(kMaxVertices * sizeof(GpuVertex)));       // 288 KB
    impl.xfVertices = static_cast<GSXfVertex *>(allocGpu(kMaxXfVertices * sizeof(GSXfVertex))); // 352 KB
    impl.fence = static_cast<volatile uint32_t *>(allocGpu(64));
    if (impl.fence)
    {
        *impl.fence = 0u;
        static s_CtxDma fenceDma;
        pb_create_dma_ctx(Impl::kFenceDma, DMA_CLASS_3D, DWORD(reinterpret_cast<uintptr_t>(const_cast<uint32_t *>(impl.fence))),
                          63u, &fenceDma);
        pb_bind_channel(&fenceDma);
    }
    if (!impl.vertices || !impl.xfVertices || !impl.fence)
    {
        debugPrint("nv2a: no contiguous memory for the vertex buffers\n");
        pb_kill();
        // The software renderer takes over: give back what was allocated.
        if (impl.vertices)
            MmFreeContiguousMemory(impl.vertices);
        if (impl.xfVertices)
            MmFreeContiguousMemory(impl.xfVertices);
        if (impl.fence)
            MmFreeContiguousMemory(const_cast<uint32_t *>(impl.fence));
        return nullptr;
    }
    pb_show_front_screen();
    // nxdk's own framebuffer (the start-up text screen) is no longer shown:
    // free it (1.2 MB). Nothing may print on screen afterwards (XVideoSetFB
    // rejects pbkit's write-combined addresses, so it cannot be repointed);
    // only a fatal error message would still write to it.
    xboxLogToScreen(false);
    if (unsigned char *old = XVideoGetFB())
        MmFreeContiguousMemory(old);
    xboxGpuOwnsDisplay(true);
    return backend;
}

// The renderer the in-place writer hooks reach (one NV2A backend at a time).
namespace
{
    GSNv2aBackend::Impl *s_inPlaceImpl = nullptr;
}

GSNv2aBackend::GSNv2aBackend() : m(std::make_unique<Impl>()) { s_inPlaceImpl = m.get(); }
GSNv2aBackend::~GSNv2aBackend()
{
    if (s_inPlaceImpl == m.get())
        s_inPlaceImpl = nullptr;
}

void nv2aInPlaceBeforeWrite()
{
    if (s_inPlaceImpl)
        s_inPlaceImpl->inPlaceBarrier();
}

void nv2aInPlaceAfterWrite(bool flushCache)
{
    if (s_inPlaceImpl)
        s_inPlaceImpl->inPlaceAfterWrite(flushCache);
}

void GSNv2aBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    m->vram = vram;
    m->vramSize = vramSize;
#if TS_CLUT_IDENTITY && !TS_NV2A_SELFCHECK
    m->pendingClut = {};
#endif
    m->cpu.Initialize(vram, vramSize);
#if TS_CLUT_IDENTITY
    // Boot self-test: the full-load order against the row reads it
    // replaces, over random local memory (restored); palette identities
    // only when they agree.
    if (vram && !m->clutOrderChecked)
    {
        m->clutOrderChecked = true;
        m->clutIdentity = m->cpu.CheckFullClutOrder();
#if TS_DIAG
        m->diagClutSelfTest = m->clutIdentity;
        m->clutIdentity = m->clutIdentity && m->dv[xdiag::kClutId] != 0;
#endif
        std::cout << "[TS:xbox] CLUT load order self-test: "
                  << (m->clutIdentity ? "ok" : "differs, palette identities off") << std::endl;
    }
#endif
}

void GSNv2aBackend::Reset()
{
#if TS_CLUT_IDENTITY && !TS_NV2A_SELFCHECK
    m->pendingClut = {};
#endif
    m->cpu.Reset();
    m->textureFlushPending = false; // the reset invalidated the page cache
    m->bumpPages({0, UINT64_MAX});
    m->clutCbp[0] = m->clutCbp[1] = UINT32_MAX;
    m->targetPages.reset();
}

void GSNv2aBackend::Submit(const GSPrimitiveBatch &batch)
{
        g_nv2aStep = 80;
    if (m->isScreenTarget(batch.state))
    {
        m->submitScreen(batch);
        return;
    }
    // Off-screen target: the CPU renderer draws it into local memory.
#if TS_DIAG
    ++xdiag::g_count.offscreenDraws;
    {
        const GSFrameReg &f = batch.state.context.frame;
        const uint32_t key[3] = {uint32_t(f.fbp), uint32_t(f.fbw), uint32_t(f.psm)};
        if (std::memcmp(key, m->diagOffTarget, sizeof(key)) != 0)
        {
            std::memcpy(m->diagOffTarget, key, sizeof(key));
            const GSScissorReg &s = batch.state.context.scissor;
            if (xdiag::logAllowed())
                xdiag::logLine("[TS:diag] off-screen target fbp=%u fbw=%u psm=%u prim=%u scissor %u-%u,%u-%u tex=%u "
                               "tbp0=%u (screen fbp %u/%u)",
                               unsigned(key[0]), unsigned(key[1]), unsigned(key[2]), unsigned(batch.state.prim.type),
                               unsigned(s.x0), unsigned(s.x1), unsigned(s.y0), unsigned(s.y1),
                               unsigned(batch.state.prim.tme), unsigned(batch.state.context.tex0.tbp0),
                               unsigned(m->displayFbp[0]), unsigned(m->displayFbp[1]));
        }
    }
#endif
    ++g_nv2aTextureStats.offscreenDraws;
    g_nv2aTextureStats.offscreenFbp = batch.state.context.frame.fbp;
    g_nv2aTextureStats.offscreenFbw = batch.state.context.frame.fbw;
    g_nv2aTextureStats.offscreenPsm = batch.state.context.frame.psm;
    g_nv2aTextureStats.offscreenPrim = batch.state.prim.type;
    const GSCpuBackend::VramRange textureRange = GSCpuBackend::TextureRange(batch.state);
    if (batch.state.prim.tme && m->screenGpuNewer && overlaps(textureRange, m->gpuRange()))
    {
        ++g_nv2aTextureStats.wbDraw;
        m->writeBackScreen();
    }
    m->cpuFlushed().Submit(batch);
    const GSCpuBackend::VramRange target = GSCpuBackend::FrameRange(batch.state);
    m->noteCpuWrite(target);
    m->markTargetPages(target, true);
}

bool GSNv2aBackend::BeginXfRun(const GSDrawState &state, const GSXfConstants &constants, GSXfCursor &cursor)
{
    return m->beginXfRun(state, constants, cursor);
}

bool GSNv2aBackend::SubmitEmptyXf(const GSDrawState &state, const GSXfConstants &constants, GSXfCursor &cursor)
{
#if !TS_DIAG && !TS_DET
    // All GS writes (including texture loads and PRE) have happened.
    // An empty, untextured strip on the current target reads no vertices
    // and needs no shader constants, ring space or batch split. Mirror
    // the normal end-of-run framebuffer bookkeeping. Any frame transition,
    // VRAM reload or effective texture enable takes the full path.
    if (!constants.check && constants.variant == GSXfConstants::Plain && !state.prim.tme &&
        state.prim.type == GS_PRIM_TRISTRIP && !state.prim.fst && m->frameOpen &&
        state.context.frame.fbp == m->frameFbp && !m->screenVramNewer && m->isScreenTarget(state))
    {
        m->markXfTarget();
#if TS_XBOX60_QA
        ++s_xfCosts.empty;
#endif
        return true;
    }
#endif
    return GSRasterBackend::SubmitEmptyXf(state, constants, cursor);
}

void GSNv2aBackend::GrowXfCursor(GSXfCursor &cursor, uint32_t count) { m->growXfCursor(cursor, count); }

void GSNv2aBackend::EmitXfStrip(const GSXfVertex *vertices, uint32_t count) { m->emitXfStrip(vertices, count); }

void GSNv2aBackend::EndXfRun(GSXfCursor &cursor) { m->endXfRun(cursor); }

bool GSNv2aBackend::SubmitStrip(const GSDrawState &state, const GSVertex *vertices, uint32_t count)
{
    if (state.prim.type != GS_PRIM_TRISTRIP || count > 64u || !m->isScreenTarget(state))
        return false;
    m->submitScreenVerts(state, vertices, count);
    return true;
}

uint32_t GSNv2aBackend::DrawPaths() const
{
    return Impl::kStateDrawPaths | Impl::kScreenDrawPaths | Impl::kXfDrawPaths;
}

bool GSNv2aBackend::SubmitPrimitives(const GSDrawState &state, uint32_t prim, const GSVertex *vertices, uint32_t count)
{
    return m->submitPrimitives(state, prim, vertices, count);
}

void GSNv2aBackend::XfInPlace(GSXfCursor &cursor, const GSXfInPlaceStrip *strips, uint32_t count)
{
    m->xfInPlace(cursor, strips, count);
}

GSNativeRunResult GSNv2aBackend::BeginNativeRun(const GSNativeRun &run, GSXfCursor &cursor)
{
#if TS_GS_NATIVE_RUN && !TS_DET
    if (!run.materialId || !run.state || !run.constants || (run.load && !run.texclut))
        return GSNativeRunResult::Unsupported;
    // After these effects a declined drawing request must not replay
    // either the flush or the palette request. Off-screen rendering
    // resumes in the caller using the newly committed GS state.
    m->textureFlushPending = true;
    if (run.load) GSNv2aBackend::LoadClut(*run.load, *run.texclut);
#if TS_XBOX60_QA
    ++s_bindStats.materialRuns;
    s_bindStats.materialLoads += run.load != nullptr;
#endif
    return m->beginXfRun(*run.state, *run.constants, cursor, &run)
        ? GSNativeRunResult::Begun : GSNativeRunResult::Declined;
#else
    (void)run;
    (void)cursor;
    return GSNativeRunResult::Unsupported;
#endif
}

void GSNv2aBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
#if TS_CLUT_IDENTITY && !TS_NV2A_SELFCHECK
    if (m->tryFullClut(tex0, texclut)) return;
#endif
    if (!isIndexed(tex0.psm) || !m->indexedClutLoads(tex0))
        return;
#if TS_CLUT_IDENTITY && TS_NV2A_SELFCHECK
    // (No CPU renderer call: its pending TEXFLUSH waits for the next one
    // that reads through its page cache, which this load does not.)
    const bool identity = m->identityLoad(tex0);
    if (!identity)
        m->cpuFlushed();
#else
    m->cpuFlushed();
#endif
    ++g_nv2aTextureStats.clutLoads;
    ++s_lookupStats.clutLoads;
    if (m->screenGpuNewer && overlaps(GSCpuBackend::ClutRange(tex0), m->gpuRange()))
    {
        ++g_nv2aTextureStats.wbClut;
        m->writeBackScreen();
    }
#if TS_CLUT_IDENTITY
#if TS_NV2A_SELFCHECK
    if (identity)
    {
        m->loadFullClut(tex0, texclut);
        return;
    }
#endif
    if (m->clutIdentity)
    {
        // Not a full load, or its source wraps the end of GS memory.
        ++s_lookupStats.clutOther;
        m->cpu.LoadClut(tex0, texclut);
        m->refreshClutHash();
        return;
    }
#endif
    if (Impl::fullClutLoad(tex0))
    {
        if (m->palettes.empty())
            m->palettes.resize(Impl::kPalettes);
        const uint32_t cbp = tex0.cbp;
        Impl::Palette &e = m->palettes[(cbp ^ (cbp >> 7)) % Impl::kPalettes];
        const uint64_t versions = m->rangeVersion(GSCpuBackend::ClutRange(tex0));
        if (e.cbp == cbp && e.cpsm == tex0.cpsm && e.versions == versions)
        {
            ++g_nv2aTextureStats.paletteHits;
            ++s_lookupStats.clutHits;
            m->cpu.SetLoadedClut(tex0, e.clut, e.hash);
            m->clutHash = e.hash;
            return;
        }
        // Why it missed: the slot held this palette from other page
        // versions, held another one (a conflict), or nothing yet.
        ++(e.cbp == cbp && e.cpsm == tex0.cpsm ? s_lookupStats.clutVersions
           : e.cbp != UINT32_MAX              ? s_lookupStats.clutConflicts
                                              : s_lookupStats.clutNew);
        m->cpu.LoadClut(tex0, texclut);
        m->refreshClutHash();
        std::array<uint32_t, 2> mirror;
        m->cpu.GetClutState(e.clut, mirror);
        e.cbp = cbp;
        e.cpsm = tex0.cpsm;
        e.versions = versions;
        e.hash = m->clutHash;
        return;
    }
    ++s_lookupStats.clutOther;
    m->cpu.LoadClut(tex0, texclut);
    m->refreshClutHash();
}

uint64_t GSNv2aBackend::DebugClutState()
{
    std::array<uint16_t, 512> clut;
    std::array<uint32_t, 2> cpuCbp;
    m->cpuWithClut().GetClutState(clut, cpuCbp);
    uint64_t state = m->cpu.ClutHash();
    for (const uint64_t v : {uint64_t(cpuCbp[0]), uint64_t(cpuCbp[1]), uint64_t(m->clutCbp[0]), uint64_t(m->clutCbp[1]), m->clutHash})
        state = state * 0x100000001B3ull + v;
    return state;
}

void GSNv2aBackend::BeginTransfer(const GSTransferCommand &command)
{
    m->transfer = command;
    const GSBitBltBuf &buf = command.bitbltbuf;
#if TS_DIAG
    if (command.direction == 1u || command.direction == 2u)
    {
        ++xdiag::g_count.transfers;
        const auto read = frameRangeRows(buf.spsm, buf.sbp / 32u, buf.sbw,
                                         uint32_t(command.trxpos.ssay) + command.trxreg.rrh + 1u);
        if (overlaps(read, m->screenRange()))
            ++xdiag::g_count.screenTransfers;
    }
#endif
    if (command.direction == 1u || command.direction == 2u)
    {
        // Reads local memory: the GPU's screen pixels must be there.
        const auto source = frameRangeRows(buf.spsm, buf.sbp / 32u, buf.sbw,
                                           uint32_t(command.trxpos.ssay) + command.trxreg.rrh + 1u);
        if (m->screenGpuNewer && overlaps(source, m->gpuRange()))
        {
            ++g_nv2aTextureStats.wbTransfer;
            m->writeBackScreen();
        }
    }
    m->cpuFlushed().BeginTransfer(command);
    if (command.direction == 2u)
    {
        const auto dest = frameRangeRows(buf.dpsm, buf.dbp / 32u, buf.dbw,
                                         uint32_t(command.trxpos.dsay) + command.trxreg.rrh + 1u);
        m->noteCpuWrite(dest);
        // A copy of a render target (a screen copy) is one too; a copy of
        // texels is texels.
        const auto source = frameRangeRows(buf.spsm, buf.sbp / 32u, buf.sbw,
                                           uint32_t(command.trxpos.ssay) + command.trxreg.rrh + 1u);
        m->markTargetPages(dest, m->renderTarget(source));
    }
}

void GSNv2aBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    m->cpuFlushed().UploadImage(data, sizeBytes);
    const GSTransferCommand &c = m->transfer;
    const auto dest = frameRangeRows(c.bitbltbuf.dpsm, c.bitbltbuf.dbp / 32u, c.bitbltbuf.dbw,
                                     uint32_t(c.trxpos.dsay) + c.trxreg.rrh + 1u);
    m->noteCpuWrite({dest.begin, dest.end == UINT64_MAX ? UINT64_MAX : dest.end + 2u * kPageBytes});
    m->markTargetPages(dest, false); // uploaded texels: textures again
}

void GSNv2aBackend::Flush() { m->flushBatch(); }
void GSNv2aBackend::TextureFlush() { m->textureFlushPending = true; }
void GSNv2aBackend::Sync(GSSyncReason reason) { m->cpu.Sync(reason); }

PresentationFrame GSNv2aBackend::Present(const GSPresentationRequest &request)
{
        g_nv2aStep = 70;
    const uint32_t fbp = uint32_t(request.dispfb1 & 0x1FFu);
    if (fbp != m->displayFbp[0] && fbp != m->displayFbp[1])
    {
        m->displayFbp[1] = m->displayFbp[0];
        m->displayFbp[0] = fbp;
    }
#if TS_NV2A_DISPLAY_HEIGHT
    // The next frame's height (beginFrame, gs_nv2a_clip::frameRows).
    gs_nv2a_clip::displaySetup(request.pmode, request.dispfb1, request.display1, request.dispfb2, request.display2,
                               m->display);
#endif
#if TS_DIAG
    {
        // The GS display registers, logged when they change (DISPFB's FBP
        // alternates every frame: left out of the comparison).
        const bool first = (request.pmode & 1u) != 0u;
        const uint64_t dispfb = first ? request.dispfb1 : request.dispfb2;
        const uint64_t display = first ? request.display1 : request.display2;
        const uint64_t key[3] = {uint64_t(request.pmode), dispfb & ~uint64_t(0x1FFu), display};
        if (std::memcmp(key, m->diagDisplayKey, sizeof(key)) != 0)
        {
            std::memcpy(m->diagDisplayKey, key, sizeof(key));
            if (xdiag::logAllowed())
                xdiag::logLine("[TS:diag] display pmode=0x%x circuit %d fbp=%u fbw=%u psm=%u dbx=%u dby=%u "
                               "dx=%u dy=%u magh=%u magv=%u dw=%u dh=%u -> rows %u",
                               unsigned(request.pmode & 0xFFFFu), first ? 1 : 2, unsigned(dispfb & 0x1FFu),
                               unsigned((dispfb >> 9) & 0x3Fu), unsigned((dispfb >> 15) & 0x1Fu),
                               unsigned((dispfb >> 32) & 0x7FFu), unsigned((dispfb >> 43) & 0x7FFu),
                               unsigned(display & 0xFFFu), unsigned((display >> 12) & 0x7FFu),
                               unsigned((display >> 23) & 0xFu), unsigned((display >> 27) & 0x3u),
                               unsigned((display >> 32) & 0xFFFu), unsigned((display >> 44) & 0x7FFu),
                               unsigned(m->display.rows));
        }
        xdiag::maybeSummary();
    }
#endif
    if (m->frameOpen)
        m->finishFrame();
    else if (m->screenVramNewer)
    {
        // Nothing drawn on the GPU since the CPU changed the screen (loading
        // pictures, movies): show local memory's frame.
        GSDrawState state{};
        state.context.frame.fbp = fbp;
        state.context.frame.fbw = uint32_t((request.dispfb1 >> 9) & 0x3Fu);
        state.context.frame.psm = uint8_t((request.dispfb1 >> 15) & 0x1Fu);
        state.context.scissor.y1 = uint16_t(((request.display1 >> 44) & 0x7FFu));
        m->beginFrame(state);
        m->frameDraw = {}; // CPU image, even if a signal arrived in a kick
        m->finishFrame();
    }
    else
    {
        ++g_tsEmptyPresents; // nothing new: the last frame stays up, nothing queued
#if TS_XBOX60_QA
        // A static screen may not start a new frame for a long time.
        // Collect its sample only if the end fence has already passed.
        if (m->capture.pixels && m->frameEndPending && int32_t(*m->fence - m->frameEndFence) >= 0)
            m->completeCapture();
#endif
    }
    // The picture is on screen already: the host gets no pixels (and keeps
    // drawing nothing; xboxGpuOwnsDisplay).
    return {};
}

bool GSNv2aBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    GSDrawState state{};
    state.context = context;
#if TS_DIAG
    ++xdiag::g_count.clears;
    if (xdiag::logAllowed())
        xdiag::logLine("[TS:diag] clear fbp=%u fbw=%u psm=%u rgba=0x%08x (CPU renderer)", unsigned(context.frame.fbp),
                       unsigned(context.frame.fbw), unsigned(context.frame.psm), unsigned(rgba));
#endif
    const bool result = m->cpuFlushed().ClearFramebuffer(context, rgba);
    m->noteCpuWrite(GSCpuBackend::FrameRange(state));
    return result;
}

uint32_t GSNv2aBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    return m->cpuFlushed().ConsumeLocalToHostBytes(dst, maxBytes);
}

uint32_t GSNv2aBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    return m->cpu.ReadVram(psm, base, bw, x, y);
}

void GSNv2aBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    m->cpuFlushed().WriteVram(psm, base, bw, x, y, value);
    m->noteCpuWrite({0, UINT64_MAX});
}

void GSNv2aBackend::SnapshotVram(std::vector<uint8_t> &out) const { m->cpu.SnapshotVram(out); }
GSTransferSnapshot GSNv2aBackend::GetTransferSnapshot() const { return m->cpu.GetTransferSnapshot(); }
