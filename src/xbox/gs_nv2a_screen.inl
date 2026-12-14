    // ---- gs_nv2a_screen.inl: the screen-vertex half (src/xbox/PUSH-BC-PLAN.md
    // W0-S; owned by C-EMIT): the screen vertex ring (reserve) and
    // submitScreenVerts, the GS front end's primitives on the GPU, and the
    // Tier 0 bulk path (submitPrimitives, section 3.2 item 1). Part of
    // struct GSNv2aBackend::Impl in gs_nv2a_backend.cpp (one translation
    // unit; included once, there). The vertex arithmetic is shared with the
    // host test through gs_nv2a_screen_math.h.

    // The draw paths this half implements (GSNv2aBackend::DrawPaths):
    // kGSDrawPathSubmitPrimitives with the bulk path (TS_NATIVE_EMIT_BULK).
    static constexpr uint32_t kScreenDrawPaths = TS_NATIVE_EMIT_BULK ? kGSDrawPathSubmitPrimitives : 0u;

    // ------------------------------------------------------------ drawing
    GpuVertex *vertices = nullptr;
    uint32_t verticesUsed = 0;

#if TS_NV2A_SCREEN_SEGMENTS
    // The screen vertex ring as two fenced segments (section 5.10): a
    // segment is closed by a fence (after the draws that use its vertices)
    // and handed to the GPU, and the ring continues in the other one,
    // waiting only until that one's fence has passed, instead of draining
    // the whole GPU when the ring is full (waitIdle). Both segments start
    // fresh with the frame (beginFrame).
    static constexpr uint32_t kScreenSegments = 2u, kScreenSegment = kMaxVertices / kScreenSegments;
    uint32_t screenSegment = 0, screenFence[kScreenSegments] = {};
    void resetScreenSegments()
    {
        screenSegment = 0u;
        for (uint32_t &f : screenFence)
            f = 0u;
    }
    void nextScreenSegment()
    {
        flushBatch(); // the segment's last draws, then its fence
        screenFence[screenSegment] = ++fenceSerial;
        cursor = pushFence(openCursor(), fenceSerial);
        closeBlock(); // hand the segment to the GPU now
        ++g_nv2aTextureStats.screenSegments;
        screenSegment = (screenSegment + 1u) % kScreenSegments;
        verticesUsed = screenSegment * kScreenSegment;
        batchFirst = verticesUsed;
        const uint32_t needed = screenFence[screenSegment];
        if (needed != 0u && int32_t(*fence - needed) < 0)
        {
            ++g_nv2aTextureStats.waitScreen;
            const uint64_t start = cycles();
            // An idle GPU has passed every fence (also covers a semaphore
            // that never arrives).
            while (int32_t(*fence - needed) < 0 && pb_busy())
            {
            }
            waitCycles += cycles() - start;
            g_nv2aTextureStats.kcycWait = uint32_t(waitCycles / 1000u);
        }
    }
#else
    void resetScreenSegments() {}
#endif

    // Room for count more vertices in the current batch (the next segment,
    // or - without segments - a wait for the GPU to finish the frame's
    // earlier vertices when the buffer is full).
    GpuVertex *reserve(const DrawKey &key, uint32_t count)
    {
        // A borrowed key stays valid through flush and segment changes.
        // A local quad key has a different topology and must compare.
        const bool borrowed = &key == &keyMemo.key;
        if (!(borrowed && screenHasLiveKey) && !sameRun(key))
            flushBatch();
#if TS_NV2A_SCREEN_SEGMENTS
        if (verticesUsed + count > (screenSegment + 1u) * kScreenSegment)
            nextScreenSegment();
#else
        if (verticesUsed + count > kMaxVertices)
        {
            ++g_nv2aTextureStats.waitVb;
            waitIdle();
            verticesUsed = 0;
            batchFirst = 0;
        }
#endif
        if (batchCount == 0)
        {
            xfConstantsOnly = false;
            batchKey = key;
            batchFirst = verticesUsed;
        }
        screenHasLiveKey = borrowed;
        GpuVertex *out = vertices + verticesUsed;
        verticesUsed += count;
        batchCount += count;
        return out;
    }

    void submitScreen(const GSPrimitiveBatch &batch)
    {
        submitScreenVerts(batch.state, batch.vertices.data(), batch.vertexCount);
    }

    // Set after the frame's display dimensions have been resolved.
    float screenScaleX = 1.0f, screenScaleY = 1.0f;

    // A draw serial covers the texture extent, clamping and draw target.
    // beginFrame invalidates this result whenever the display range moves.
    // The GPU can write more rows between two sprites, so check those live.
    struct ScreenRead
    {
        uint32_t serial = 0;
        GSCpuBackend::VramRange source{};
        bool feedback = false;
    } screenRead;

    bool screenFeedback(const GSDrawState &state)
    {
        auto ranges = [&]() {
            const auto source = GSCpuBackend::TextureRange(state);
            const bool feedback = (frameOpen && overlaps(source, screenRange())) ||
                                  overlaps(source, GSCpuBackend::FrameRange(state));
            return ScreenRead{frameOpen ? state.serial : 0u, source, feedback};
        };
        bool reuse = frameOpen && state.serial && state.serial == screenRead.serial;
#if TS_DIAG || !TS_NV2A_KEY_CACHE
        reuse = false;
#endif
#if TS_XBOX60_QA
        if (s_screenCosts.rangeDiffs) reuse = false;
        if (reuse && !(s_screenCosts.reused++ & 255u))
        {
            const auto fresh = ranges();
            ++s_screenCosts.rangeChecks;
            if (fresh.source.begin != screenRead.source.begin || fresh.source.end != screenRead.source.end ||
                fresh.feedback != screenRead.feedback)
            {
                ++s_screenCosts.rangeDiffs;
                reuse = false;
            }
        }
#endif
        if (!reuse) screenRead = ranges();
        return screenRead.feedback || (screenGpuNewer && overlaps(screenRead.source, gpuRange()));
    }

    struct ScreenDraw
    {
        gs_nv2a_screen::Mapping map;
        uint32_t rowLimit, width, height;
    } screenDraw{};

    void mapScreen(const GSDrawState &state, const Texture *tex, ScreenDraw &out) const
    {
        const auto &ctx = state.context;
        out.map.ofx = float(ctx.xyoffset.ofx >> 4);
        out.map.ofy = float(ctx.xyoffset.ofy >> 4);
        out.map.sx = screenScaleX;
        out.map.sy = screenScaleY;
        out.map.zpsm = ctx.zbuf.psm;
        out.width = tex ? tex->width : 1u;
        out.height = tex ? tex->height : 1u;
        out.map.texW = float(out.width);
        out.map.texH = float(out.height);
        out.map.fst = state.prim.fst;
        // The clear can cover all 512 rows, including palette storage.
        // Only displayed rows can become newer on the GPU here.
        out.rowLimit = std::min<uint32_t>(frameHeight, kDisplayRows);
    }

    bool continuesScreenDraw(const GSDrawState &state, const Texture *tex)
    {
#if TS_NV2A_KEY_CACHE && !TS_NV2A_KEY_SELFCHECK && !TS_DIAG && !TS_MEASURE_PUSHBC
        // Texture lookup has already resolved feedback, page versions
        // and pending uploads. Match the dimensions used for UV scaling
        // as well as all the inputs to the existing draw key.
        if (!screenHasLiveKey || !batchCount || !keyMatches(state, tex) ||
            (tex && (tex->width != screenDraw.width || tex->height != screenDraw.height)))
            return false;
#if TS_XBOX60_QA
        if (s_screenCosts.keyDiffs) return false;
        if (!(s_screenCosts.continued++ & 255u))
        {
            ScreenDraw fresh;
            mapScreen(state, tex, fresh);
            const auto &a = fresh.map, &b = screenDraw.map;
            ++s_screenCosts.keyChecks;
            if (!(batchKey == buildKey(state, tex)) || !(batchKey == keyMemo.key) ||
                fresh.rowLimit != screenDraw.rowLimit || a.sx != b.sx || a.sy != b.sy ||
                a.ofx != b.ofx || a.ofy != b.ofy || a.zpsm != b.zpsm ||
                a.texW != b.texW || a.texH != b.texH || a.fst != b.fst)
            {
                ++s_screenCosts.keyDiffs;
                keyMemo.serial = 0;
                return false;
            }
        }
#endif
        ++s_lookupStats.keyHits;
        return true;
#else
        (void)state;
        (void)tex;
        return false;
#endif
    }

    const DrawKey &openScreenDraw(const GSDrawState &state, const GSVertex *verts, uint32_t count)
    {
#if TS_DIAG
        if (frameOpen && state.context.frame.fbp != frameFbp && diagFrameSwitch(state))
#else
        if (frameOpen && state.context.frame.fbp != frameFbp)
#endif
            finishFrame();
        if (!frameOpen)
            beginFrame(state);
        else if (screenVramNewer)
            loadScreenFromVram();
#if TS_DIAG
        diagScreenDraw(state);
#endif

        const Texture *tex = state.prim.tme ? texture(state) : nullptr;
        if (!continuesScreenDraw(state, tex))
        {
            keyFor(state, tex);
            mapScreen(state, tex, screenDraw);
        }
        const auto &ctx = state.context;
        g_nv2aTextureStats.zpsm = screenDraw.map.zpsm;
        g_nv2aTextureStats.test = uint32_t(ctx.test >> 16) & 0xFu;
        g_nv2aTextureStats.zmask = ctx.zbuf.zmask ? 1u : 0u;
        if (((ctx.test >> 17) & 3u) >= 2u) // depth-compared draws only
            for (uint32_t i = 0; i < count && i < 3u; ++i)
            {
                const uint32_t z = uint32_t(std::min(verts[i].z, 4294967295.0));
                if (g_nv2aTextureStats.zmax == 0u || z > g_nv2aTextureStats.zmax) g_nv2aTextureStats.zmax = z;
                if (g_nv2aTextureStats.zmin == 0u || z < g_nv2aTextureStats.zmin) g_nv2aTextureStats.zmin = z;
            }
        return keyMemo.key;
    }
    // Rows the GPU has drawn this frame (gpuRows), from a vertex's y.
    void noteRow(float y, const ScreenDraw &d)
    {
        const float row = y - d.map.ofy + 1.0f;
        if (row > float(gpuRows))
            gpuRows = row >= float(d.rowLimit) ? d.rowLimit : uint32_t(row);
    }

#if TS_XBOX60_QA
    // Keep the independent corner expansion off the regular draw stack.
    // Compare in cached RAM, then commit the original records on mismatch.
    template<bool quads>
    __attribute__((noinline)) void inspectSprite(GpuVertex *out, const GSVertex &a, const GSVertex &b,
                                                  const ScreenDraw &d)
    {
        constexpr unsigned count = quads ? 4u : 6u;
        GSVertex corners[4];
        GpuVertex expected[count], actual[count];
        gs_nv2a_screen::spriteCorners(a, b, corners);
        auto map = d.map;
        map.sx = float(kScreenWidth) / float(frameFbw * 64u);
        map.sy = float(kScreenHeight) / float(frameHeight);
        for (unsigned i = 0; i < count; ++i)
        {
            const auto &c = corners[quads ? i : unsigned(gs_nv2a_screen::kSpriteOrder[i])];
            gs_nv2a_screen::emit(expected[i], c, b, c.x, c.y, map);
            noteRow(c.y, d);
        }
        if (!s_screenCosts.diffs)
        {
            gs_nv2a_screen::writeSprite<quads>(actual, a, b, d.map);
            ++s_screenCosts.checked;
            if (std::memcmp(expected, actual, sizeof(expected))) ++s_screenCosts.diffs;
        }
        std::memcpy(out, expected, sizeof(expected));
    }
#endif

    template<bool quads>
    inline void drawSprite(GpuVertex *out, const GSVertex &a, const GSVertex &b, const ScreenDraw &d)
    {
#if TS_XBOX60_QA
        if (!(s_screenCosts.sprites++ & 255u) || s_screenCosts.diffs)
            return inspectSprite<quads>(out, a, b, d);
#endif
        gs_nv2a_screen::writeSprite<quads>(out, a, b, d.map);
        // The old stream visits a.y then b.y before repeating either.
        // Taking the row high-water mark needs each ordinate only once.
        noteRow(a.y, d);
        noteRow(b.y, d);
    }

    // A primitive from the GS front end (count = its vertices) or a whole
    // triangle strip from the native vertex pipeline (SubmitStrip).
    void submitScreenVerts(const GSDrawState &state, const GSVertex *verts, uint32_t count)
    {
        const DrawKey &key = openScreenDraw(state, verts, count);
        const auto &d = screenDraw;
        auto emit = [&](GpuVertex &o, const GSVertex &v, const GSVertex &colorSource, float x, float y) {
            gs_nv2a_screen::emit(o, v, colorSource, x, y, d.map);
            noteRow(y, d);
        };

        switch (state.prim.type)
        {
        case GS_PRIM_TRIANGLE:
        case GS_PRIM_TRISTRIP:
        case GS_PRIM_TRIFAN:
        {
            if (count < 3)
                return;
            if (count == 3)
            {
                GpuVertex *out = reserve(key, 3);
                for (int i = 0; i < 3; ++i)
                {
                    const GSVertex &v = verts[i];
                    emit(out[i], v, state.prim.iip ? v : verts[2], v.x, v.y);
                }
                break;
            }
            // A whole strip: each vertex converted once, the triangles as a
            // list (flat shading takes each triangle's last vertex colour).
            GpuVertex strip[64];
            const uint32_t n = std::min<uint32_t>(count, 64u);
            for (uint32_t i = 0; i < n; ++i)
                emit(strip[i], verts[i], verts[i], verts[i].x, verts[i].y);
            GpuVertex *out = reserve(key, 3u * (n - 2u)); // one key check per strip
            for (uint32_t i = 2; i < n; ++i, out += 3)
            {
                out[0] = strip[i - 2];
                out[1] = strip[i - 1];
                out[2] = strip[i];
                if (!state.prim.iip)
                    out[0].color = out[1].color = strip[i].color;
            }
            break;
        }
        case GS_PRIM_SPRITE:
        {
            if (count < 2)
                return;
            drawSprite<false>(reserve(key, 6), verts[0], verts[1], d);
            break;
        }
        default:
            return; // points and lines: not drawn on the GPU yet
        }
        screenGpuNewer = true;
    }

    // Tier 0's decoded primitives of one PRIM in one call (GSRasterBackend::
    // SubmitPrimitives, section 3.2 items 1-3): one texture lookup, one key
    // and one reserve for the run (in chunks when it is very long), the
    // same vertices the per-primitive path would have written. False, and
    // the front end kicks them one by one as before, when the run is not
    // for the screen, draws points or lines, reads a texture from the
    // screen being drawn (the per-primitive path writes the GPU's pixels
    // back before each such read; one lookup for the run could not), or
    // the front end's widescreen HUD narrowing may apply (one view with
    // widescreen on: the per-primitive path moves HUD primitives on
    // copies, which it cannot do here).
    bool submitPrimitives(const GSDrawState &state, uint32_t /*prim*/, const GSVertex *verts, uint32_t count)
    {
        // (Compiled whatever the switch says; off, the old path's answer.)
        if (!TS_NATIVE_EMIT_BULK)
            return false;
        const uint32_t gpuCount = gs_nv2a_screen::gpuVertexCount(state.prim.type, count);
        // The run in chunks the ring takes at once (a strip of 64 is one
        // chunk; only a very long run needs more; a fan longer than a chunk
        // is left to the per-primitive path).
        constexpr uint32_t kChunkGpu = 768u;
        if (gpuCount == 0u || !isScreenTarget(state) || (hostSettings().widescreen && !gsSplitScreen()) ||
            (state.prim.type == GS_PRIM_TRIFAN && gpuCount > kChunkGpu))
        {
            ++g_nv2aTextureStats.bulkDeclined;
            return false;
        }
        if (state.prim.tme && screenFeedback(state))
        {
            ++g_nv2aTextureStats.bulkDeclined;
            return false;
        }
        const DrawKey &key = openScreenDraw(state, verts, count);
        const auto &d = screenDraw;
        ++g_nv2aTextureStats.bulkCalls;
        g_nv2aTextureStats.bulkPrims += gpuCount / 3u;
        auto note = [&](const GSVertex &v) { noteRow(v.y, d); };
        if (state.prim.type == GS_PRIM_SPRITE)
        {
            constexpr bool quads = TS_NV2A_SPRITE_QUADS != 0;
            constexpr unsigned stride = quads ? 4u : 6u;
#if TS_NV2A_SPRITE_QUADS
            DrawKey spriteKey = key;
            spriteKey.topology = 2u;
#else
            const DrawKey &spriteKey = key;
#endif
            // Keep the original chunk boundaries, even for quads.
            for (uint32_t from = 0; from + 1u < count;)
            {
                const uint32_t n = std::min<uint32_t>((count - from) & ~1u, (kChunkGpu / 6u) * 2u);
                GpuVertex *out = reserve(spriteKey, (n / 2u) * stride);
                for (uint32_t i = from; i < from + n; i += 2, out += stride)
                    drawSprite<quads>(out, verts[i], verts[i + 1], d);
                from += n;
            }
            screenGpuNewer = true;
            return true;
        }
        for (uint32_t from = 0; from < count;)
        {
            uint32_t n = count - from, overlap = 0;
            if (gs_nv2a_screen::gpuVertexCount(state.prim.type, n) > kChunkGpu)
            {
                switch (state.prim.type)
                {
                case GS_PRIM_TRIANGLE: n = kChunkGpu; break;        // whole triangles
                default: n = kChunkGpu / 3u + 2u; overlap = 2u; break; // a strip: the next chunk repeats two
                }
            }
            const uint32_t gpu = gs_nv2a_screen::gpuVertexCount(state.prim.type, n);
            if (gpu == 0u)
                break;
            GpuVertex *out = reserve(key, gpu);
            gs_nv2a_screen::convertRun(state.prim.type, state.prim.iip, verts + from, n, d.map, out, note);
            from += n - overlap;
        }
        screenGpuNewer = true;
        return true;
    }
