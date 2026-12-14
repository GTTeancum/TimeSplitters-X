#pragma once

#include "runtime/gs/gs_types.h"
#if defined(PLATFORM_XBOX)
#include "runtime/gs/gs_xf_inplace.h"
#include "runtime/gs/gs_xf_planes.h"
#endif

#include <cstdint>
#include <functional>
#include <vector>

#if defined(PLATFORM_XBOX)
#ifndef TS_XF_COMPACT_INPUT
#define TS_XF_COMPACT_INPUT 1
#endif
#ifndef TS_XF_RANGE_JOINS
#define TS_XF_RANGE_JOINS 1
#endif
#ifndef TS_XF_COMPACT_TRACE
#define TS_XF_COMPACT_TRACE 0
#endif
#endif

// A native vertex pipeline's raw vertex (model space) and the constants a
// GPU vertex program transforms it with (project/game/vu1_native_ts.cpp,
// src/xbox/shaders/gs_xf.vs.cg). Matrices are row vectors as the VU1 keeps
// them: clip = x*row0 + y*row1 + z*row2 + row3.
struct GSXfVertex
{
    float x, y, z;
    float nx, ny, nz;
    uint32_t color; // B, G, R, A bytes (GS values, 0x80 = 1.0)
    float s, t, q;  // texture coordinates; q divides s and t
    float bone4;    // bone index * 4 (skinned)
};
static_assert(sizeof(GSXfVertex) == 44, "GSXfVertex layout");

struct GSXfConstants
{
    enum Variant : uint32_t { Plain = 0, Lit = 1, EnvMap = 2, Skinned = 3 };
    // Raw rows 0..32 correspond to the retained VU image. The backend
    // builds row 33 locally for lighting. Both stages use the same mask.
    static constexpr uint64_t viewportRows = 3ull << 28;
    static constexpr uint64_t shaderRows(uint32_t shader)
    {
        constexpr uint64_t base = 15ull | viewportRows;
        switch (shader)
        {
        case Plain: return base;
        case EnvMap: return base | (7ull << 30);
        case Lit: return base | (15ull << 12) | (15ull << 24) | (1ull << 33);
        case Skinned: return ((1ull << 30) - 1) | (1ull << 33);
        default: return (1ull << 34) - 1;
        }
    }
    float mvp[3][4][4];        // bones 0..2
    float lightDir[3][4][4];   // normal -> four light intensities (row 3: ambient)
    float lightColour[4][4];   // intensities -> RGB
    float scale[4], offset[4]; // viewport: GS coordinates = ndc * scale + offset
    float model[3][4];         // environment map: the normal's rotation rows
    uint32_t variant;
    uint32_t serial;           // changes whenever the values may have (0: always rebuild)
    // Development (TS_NATIVE_DRAW_SELFCHECK): the backend also takes its full
    // paths (texture lookup, constant rebuild) and reports any difference.
    uint32_t check = 0;
};

// Where a run of joined strips goes in the backend's transform ring
// (GSRasterBackend::BeginXfRun): the caller writes records from next up to
// end and keeps a cached copy of the last one it wrote (the ring is
// write-combined and never read back; the next strip's join repeats it).
// Handed back at EndXfRun, so a strip costs no call into the backend.
struct GSXfCursor
{
#if defined(PLATFORM_XBOX)
    // Alternative views of identical cursor slots; adding the flag in prior
    // padding does not move any field, including in-place fetches below.
    union { GSXfVertex *next = nullptr; uint8_t *compactNext; };
    union { GSXfVertex *end = nullptr; uint8_t *compactEnd; };
#else
    GSXfVertex *next = nullptr, *end = nullptr;
#endif
    bool direct = false; // one joined strip into the ring (else EmitXfStrip)
    bool join = false;   // a strip goes before: the next one starts with (last, first)
#if defined(PLATFORM_XBOX)
    bool compact = false;
#if TS_XF_RANGE_JOINS
    bool odd = false; // parity of the logical strip, including the previous run
#endif
#endif
    uint32_t strips = 0, vertices = 0; // counted by the caller (status block)
    GSXfVertex last{};
#if defined(PLATFORM_XBOX)
    // In-place fetch (XfInPlace, src/xbox/PUSH-BC-PLAN.md M8): the run's
    // prepared in-place strips (null: none) and how many of them the backend
    // took. GS::beginXfRun clears both every time; the runner sets inPlace
    // null when its prepare fails.
    const GSXfInPlaceStrip *inPlace = nullptr;
    uint32_t inPlaceTaken = 0;
#if TS_XF_RANGE_JOINS
    // One byte per source strip, owned by the open batch. The high bit
    // marks a stored duplicate in the interleaved path. Planar groups
    // leave it clear and fetch duplicates by range or index.
    uint8_t *ranges = nullptr;
#if TS_XF_COMPACT_INPUT
    GSXfPlanes planes{}; // null for recording, legacy and deterministic backends
    // Only the complete native material path may offer one group.
    // A nonzero reservation guarantees a planar writer can finish without
    // growing the cursor. The GS lock protects it until endXfRun.
    struct Group
    {
        uint8_t vertices, strips, oddStarts; // relative to the group's first vertex
        uint8_t reserved : 7; // one physical slot per original vertex
        uint8_t finalOdd : 1;
    } group{};
#endif
#endif
};

// The six-register packet has no backend effects after TEX0. Forward
// its TEXFLUSH and optional palette load with the draw, under the GS
// lock. Pointers are valid only until BeginNativeRun returns.
#ifndef TS_GS_NATIVE_RUN
#if TS_DET
#define TS_GS_NATIVE_RUN 0
#else
#define TS_GS_NATIVE_RUN 1
#endif
#endif
struct GSNativeRun
{
    const GSDrawState *state = nullptr;
    const GSXfConstants *constants = nullptr;
    const GSTex0Reg *load = nullptr; // null for a repeat
    const GSTexClutReg *texclut = nullptr;
    uint64_t tex0 = 0;
    uint32_t materialId = 0; // nonzero requires a texture flush
};
enum class GSNativeRunResult : uint8_t
{
    Unsupported = 0, // no effects consumed, replay flush, load and BeginXfRun
    Begun = 1,       // the run is open (EndXfRun closes it)
    Declined = 2,    // flush and load consumed, draw declined
};

// The draw paths a backend implements beyond the old ones (DrawPaths), so
// start-up can say which are active and assert that a switched-on path has a
// backend behind it (xboxInstallBackend).
enum GSBackendDrawPath : uint32_t
{
    kGSDrawPathSubmitPrimitives = 1u, // SubmitPrimitives (Tier 0 bulk, C-EMIT)
    kGSDrawPathXfInPlace = 2u,        // XfInPlace (M8, C-XF)
    kGSDrawPathNativeRun = 4u,        // BeginNativeRun (B-GS phase 2)
#endif
};

class GSRasterBackend
{
public:
    virtual ~GSRasterBackend() = default;

#if defined(PLATFORM_XBOX)
    // Which of the paths above this backend implements (0: none). The
    // defaults of those virtuals are the old path either way.
    virtual uint32_t DrawPaths() const { return 0u; }

#endif
    virtual void Initialize(uint8_t *vram, uint32_t vramSize) = 0;
    virtual void Reset() = 0;

    virtual void Submit(const GSPrimitiveBatch &batch) = 0;
    // A whole triangle strip in one call (the Xbox renderer); false when
    // the backend wants it as individual primitives.
    virtual bool SubmitStrip(const GSDrawState &, const GSVertex *, uint32_t) { return false; }
#if defined(PLATFORM_XBOX)
    // Decoded primitives of one PRIM (prim: the PRIM register value) in one
    // call, from the GIF bulk path (src/xbox/PUSH-BC-PLAN.md section 3.2,
    // Tier 0): a triangle strip's or fan's vertices in order, sprites as
    // vertex pairs. False (the default, and whenever the backend declines:
    // render-to-texture, widescreen): the front end kicks them one by one as
    // before.
    virtual bool SubmitPrimitives(const GSDrawState &, uint32_t /*prim*/, const GSVertex *, uint32_t /*count*/) { return false; }
#endif
    // A run of triangle strips of raw vertices for the backend's own
    // transform (the Xbox renderer's vertex programs), written by the caller
    // straight into the backend's vertex memory, so a vertex decoded from
    // the game's data is stored once. BeginXfRun takes the run's state and
    // constants (false: the caller transforms the strips itself; every strip
    // of the run must have three vertices or more) and hands out a cursor.
    // With cursor.direct the run's strips go into the backend's ring as one
    // joined strip: the caller writes each strip's records at cursor.next
    // (without reading back: the memory may be write-combined), two
    // repeated vertices first when cursor.join is set (the last record
    // written and the strip's first: degenerate triangles draw nothing),
    // moves next on and sets join; a strip that does not fit before
    // cursor.end asks GrowXfCursor for room (it takes the records written
    // so far and starts a fresh batch, join clear). Without direct (the
    // backend lays the strips out itself), EmitXfStrip takes each strip
    // from the caller's array. EndXfRun takes the cursor back and closes
    // the run; nothing else may touch the GS between BeginXfRun and
    // EndXfRun.
    virtual bool BeginXfRun(const GSDrawState &, const GSXfConstants &, GSXfCursor &) { return false; }
    virtual void GrowXfCursor(GSXfCursor &, uint32_t /*count*/) {}
    virtual void EmitXfStrip(const GSXfVertex *, uint32_t /*count*/) {}
    virtual void EndXfRun(GSXfCursor &) {}
#if defined(PLATFORM_XBOX)
    // A zero-area texture setup primitive has no vertex output.
    virtual bool SubmitEmptyXf(const GSDrawState &state, const GSXfConstants &constants, GSXfCursor &cursor)
    {
        if (!BeginXfRun(state, constants, cursor)) return false;
        EndXfRun(cursor);
        return true;
    }
    // Inside an open run: strips the GPU fetches from guest RAM in place
    // (M8, C-XF) instead of records written into the ring. The default does
    // nothing: the caller then writes the records as before (it checks
    // cursor.inPlaceTaken).
    virtual void XfInPlace(GSXfCursor &, const GSXfInPlaceStrip *, uint32_t /*count*/) {}
    // A native run with a bound material (B-GS phase 2). Unsupported (the
    // default): the caller uses BeginXfRun.
    virtual GSNativeRunResult BeginNativeRun(const GSNativeRun &, GSXfCursor &) { return GSNativeRunResult::Unsupported; }
#endif
    virtual void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) = 0;
    // Development: the CLUT buffer and its CLD address mirror as one value,
    // for self-checks that compare backend state (0: not tracked).
    virtual uint64_t DebugClutState() { return 0; }

    virtual void BeginTransfer(const GSTransferCommand &command) = 0;
    virtual void UploadImage(const uint8_t *data, uint32_t sizeBytes) = 0;

    virtual void Flush() = 0;
    virtual void TextureFlush() = 0;
    virtual void Sync(GSSyncReason reason) = 0;
    virtual PresentationFrame Present(const GSPresentationRequest &request) = 0;
    // Backends that run asynchronously produce the frame later, in command
    // order, and hand it to done (on their own thread). Returns false when
    // unsupported; the caller then uses Present().
    virtual bool PresentAsync(const GSPresentationRequest &, std::function<void(PresentationFrame &&)>) { return false; }

    virtual bool ClearFramebuffer(const GSContext &context, uint32_t rgba) = 0;
    virtual uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) = 0;

    virtual uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const = 0;
    virtual void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) = 0;
    virtual void SnapshotVram(std::vector<uint8_t> &out) const = 0;
    virtual GSTransferSnapshot GetTransferSnapshot() const = 0;
};

// Split screen: the game's overrides say whether it shows two or more views
// (project/game/ts_overrides.cpp, from the number of local players); what
// assumes one full-screen view - the GS front end's widescreen HUD
// narrowing - consults it. Kept in runtime/gs/gs_frontend.cpp; false until
// set.
void gsSetSplitScreen(bool split);
bool gsSplitScreen();
