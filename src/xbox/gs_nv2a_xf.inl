    // ---- gs_nv2a_xf.inl: the native transform half (src/xbox/PUSH-BC-PLAN.md
    // W0-S; owned by C-XF): the vertex programs and attributes, the transform
    // constants, the transform ring's segments (nextXfSegment, reserveXf) and
    // the xf runs (beginXfRun, the cursor, emitXfStrip, endXfRun). Part of
    // struct GSNv2aBackend::Impl in gs_nv2a_backend.cpp (one translation
    // unit; included once, there).

    // All vertex programs stay resident (78 of 136 slots); a mode switch is
    // one PROGRAM_START write. Loaded once, with the first frame's setup
    // (nothing else touches the GPU's program memory, the literals or the
    // semaphore context).
    // By vertex mode: 0 pass-through, 1-4 the transform programs, 5-8 the
    // same for in-place strips (5-7: modes 1-3's programs; 8: the skin
    // program that reads the bone index in place, with TS_NATIVE_INPLACE,
    // else mode 4's).
    uint32_t programStart[9] = {};
    bool programsLoaded = false;
    uint64_t waitCycles = 0, readbackCycles = 0;

    uint32_t *uploadVertexProgram(uint32_t *p)
    {
        p = push1(p, NV097_SET_TRANSFORM_EXECUTION_MODE,
                  NV097_SET_TRANSFORM_EXECUTION_MODE_MODE_PROGRAM |
                      (NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE_PRIV << 2));
        p = push1(p, NV097_SET_TRANSFORM_PROGRAM_CXT_WRITE_EN, 0);
        p = push1(p, NV097_SET_TRANSFORM_PROGRAM_LOAD, 0);
        uint32_t slot = 0;
        for (uint32_t m = 0; m < kVertexProgramCount; ++m)
        {
            programStart[m < 5u ? m : 8u] = slot; // (the sixth: the skin-in-place program)
            const VertexProgram &vp = kVertexPrograms[m];
            for (uint32_t i = 0; i < vp.count; i += 4)
            {
                p = pushMethod(p, NV097_SET_TRANSFORM_PROGRAM, 4);
                std::memcpy(p, vp.words + i, 16);
                p += 4;
            }
            slot += vp.count / 4;
        }
        programStart[5] = programStart[1];
        programStart[6] = programStart[2];
        programStart[7] = programStart[3];
        if (kVertexProgramCount <= 5u)
            programStart[8] = programStart[4];
        p = push1(p, NV097_SET_TRANSFORM_PROGRAM_START, 0);
        // Fences go through their own DMA object (pushFence).
        p = push1(p, NV097_SET_CONTEXT_DMA_SEMAPHORE, kFenceDma);
        // The compiler's literals (c[34] = 0, 1, 0.5).
        p = push1(p, NV097_SET_TRANSFORM_CONSTANT_LOAD, kConstantBase + 34u);
        p = pushMethod(p, NV097_SET_TRANSFORM_CONSTANT, 4);
        const float literals[4] = {0.0f, 1.0f, 0.5f, 0.0f};
        std::memcpy(p, literals, 16);
        p += 4;
        return p;
    }

#if TS_XF_PLANES
    static uint32_t planeFormat(unsigned slot, uint32_t mode)
    {
        constexpr uint32_t off = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        constexpr uint32_t xyz = off | (3u << 4) | (12u << 8);
        switch (slot)
        {
        case 0: return xyz;
        case 2: return mode == 1u + GSXfConstants::Plain ? off : xyz;
        case 3: return NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D | (4u << 4) | (4u << 8);
        case 9:
            if (mode == 1u + GSXfConstants::EnvMap) return off;
            return off | ((mode == 1u + GSXfConstants::Plain ? 3u : 4u) << 4) | (16u << 8);
        default: return off;
        }
    }

    uint32_t *setPlaneAttributes(uint32_t *p, uint32_t mode, uint32_t previous)
    {
        if (previous && previous <= 4u)
        {
            // All four pointers survive shader changes. Only the normal
            // enable and the texture width can change between modes.
            const auto normal = planeFormat(2, mode), tex = planeFormat(9, mode);
            if (normal != planeFormat(2, previous))
                p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT + 2u * 4, normal);
            if (tex != planeFormat(9, previous))
                p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT + 9u * 4, tex);
#if TS_XBOX60_QA
            ++s_xfCosts.planeSwitches;
#endif
            return p;
        }
        // Bind even the disabled arrays. The segment changes only the
        // index in DRAW_ARRAYS, never an array base.
        const uint32_t start = physical(xfVertices);
        p = pushMethod(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);
        for (unsigned slot = 0; slot < 16; ++slot)
            *p++ = planeFormat(slot, mode);
        p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET, start);
        p = pushMethod(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 2u * 4, 2);
        *p++ = start + GSXfPlanes::normalOffset * kMaxXfVertices;
        *p++ = start + GSXfPlanes::colorOffset * kMaxXfVertices;
        return push1(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 9u * 4,
                     start + GSXfPlanes::texOffset * kMaxXfVertices);
    }
#endif

    // Vertex array formats for a vertex mode (0: GpuVertex, 1-4: GSXfVertex;
    // 5-8, in place: every array off here, each strip sets its own).
    uint32_t *setAttributes(uint32_t *p, uint32_t mode, [[maybe_unused]] uint32_t previous = 0)
    {
#if TS_XF_PLANES
        if (mode && mode <= 4u)
            return setPlaneAttributes(p, mode, previous);
#endif
        p = pushMethod(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);
        for (int i = 0; i < 16; ++i)
            *p++ = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F; // size 0: disabled
        if (mode >= 5u)
            return p;
        struct Attribute
        {
            uint32_t index, type, components, offset;
        };
        static const Attribute screen[] = {
            {0, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 4, 0},
            {3, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D, 4, 16},
            {9, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 4, 20},
        };
        static const Attribute raw[] = {
            {0, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 0},
            {2, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 12},
            {3, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D, 4, 24},
            {9, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 4, 28},
        };
        const Attribute *list = mode ? raw : screen;
        int count = mode ? 4 : 3;
        uint32_t stride = mode ? uint32_t(sizeof(GSXfVertex)) : uint32_t(sizeof(GpuVertex));
#if TS_XF_COMPACT_INPUT
        static const Attribute plain[] = {{0, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 0},
            {9, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 12}, {3, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D,4,24}};
        static const Attribute env[] = {{0, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 0},
            {2, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 3, 12}, {3, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D,4,24}};
        if (compactMode(mode)) { list = mode == 1u ? plain : env; count = 3; stride = kCompactStride; }
#endif
        const uint8_t *base = mode ? reinterpret_cast<const uint8_t *>(xfVertices) : reinterpret_cast<const uint8_t *>(vertices);
        for (int i = 0; i < count; ++i)
        {
            const Attribute &a = list[i];
            p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT + 4 * a.index, a.type | (a.components << 4) | (stride << 8));
            p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 4 * a.index, physical(base + a.offset));
        }
        return p;
    }

    void setAttributes()
    {
        uint32_t *p = pb_begin();
        p = setAttributes(p, 0);
        pb_end(p);
    }

    // ------------------------------------------- native transform (GPU)
    GSXfVertex *xfVertices = nullptr;
    uint32_t xfUsed = 0, xfSerial = 0;
    float xfK[kXfConstantRegs - 1][4] = {}; // k[0..33]; c[34] is loaded with the programs

    // What the GPU's constant registers hold: only rows that differ are sent
    // (an object changes its matrix rows; lights and viewport rarely change),
    // which keeps ~900 objects a frame from filling the push buffer.
#if TS_XF_DIRTY_ROWS
    // The rows of xfK given a new value since they were last sent (all at
    // first): the rows that differ from the GPU's, known without comparing.
    static constexpr uint64_t kAllXfRows = (1ull << (kXfConstantRegs - 1u)) - 1u;
    uint64_t gpuDirty = kAllXfRows;
    // A pending row has newer source data. xfK and the open batch still
    // agree until a shader actually needs that row.
    uint64_t xfPending = kAllXfRows;
    static_assert(GSXfConstants::shaderRows(UINT32_MAX) == kAllXfRows);
#endif
#if !TS_XF_DIRTY_ROWS || TS_NV2A_SELFCHECK
    float gpuK[kXfConstantRegs - 1][4]; // (with TS_XF_DIRTY_ROWS: the self-check's copy)
    bool gpuKValid = false;
#endif

    uint32_t *uploadConstants(uint32_t *p)
    {
        constexpr uint32_t rows = kXfConstantRegs - 1u;
#if TS_XF_DIRTY_ROWS
        uint64_t dirty = gpuDirty;
        gpuDirty = 0u;
#if TS_NV2A_SELFCHECK
        // The rows left out must hold the GPU's values already.
        for (uint32_t r = 0; r < rows && gpuKValid; ++r)
            if (!((dirty >> r) & 1u) && std::memcmp(gpuK[r], xfK[r], 16) != 0)
            {
                noteDrawDiff("constant upload", r, xfSerial);
                dirty |= 1ull << r;
            }
#endif
        // A method takes at most eight adjacent registers. Jump directly
        // to each run of set bits and preserve ascending register order.
        const auto send = [&](uint32_t r, uint32_t n) {
            const uint32_t end = r + n;
            p = push1(p, NV097_SET_TRANSFORM_CONSTANT_LOAD, kConstantBase + r);
            p = pushMethod(p, NV097_SET_TRANSFORM_CONSTANT, (end - r) * 4u);
            for (uint32_t i = r; i < end; ++i)
                std::memcpy(p + 4u * (i - r), xfK[i], 16);
            p += (end - r) * 4u;
            s_lookupStats.constUploads += end - r;
#if TS_NV2A_SELFCHECK
            std::memcpy(gpuK[r], xfK[r], (end - r) * 16u);
#endif
        };
        // Use the processor's word width for ordinary matrix updates.
        // The wide path keeps runs crossing row 31 in one method.
        if (dirty == 15u)
            send(0, 4);
        else if (!(dirty >> 32))
        {
            uint32_t bits = uint32_t(dirty);
            while (bits)
            {
                const uint32_t r = std::countr_zero(bits);
                const uint32_t n = std::countr_one((bits >> r) & 0xffu);
                bits &= ~(((1u << n) - 1u) << r);
                send(r, n);
            }
        }
        else while (dirty)
        {
            const uint32_t r = std::countr_zero(dirty);
            const uint32_t n = std::countr_one(uint32_t(dirty >> r) & 0xffu);
            dirty &= ~(((1ull << n) - 1u) << r);
            send(r, n);
        }
#if TS_NV2A_SELFCHECK
        gpuKValid = true;
#endif
        return p;
#else
        uint32_t r = 0;
        while (r < rows)
        {
            if (gpuKValid && std::memcmp(gpuK[r], xfK[r], 16) == 0)
            {
                ++r;
                continue;
            }
            uint32_t end = r + 1u;
            while (end < rows && (!gpuKValid || std::memcmp(gpuK[end], xfK[end], 16) != 0) && end - r < 8u)
                ++end;
            p = push1(p, NV097_SET_TRANSFORM_CONSTANT_LOAD, kConstantBase + r);
            p = pushMethod(p, NV097_SET_TRANSFORM_CONSTANT, (end - r) * 4u);
            std::memcpy(p, xfK[r], (end - r) * 16u);
            p += (end - r) * 4u;
            std::memcpy(gpuK[r], xfK[r], (end - r) * 16u);
            r = end;
        }
        gpuKValid = true;
        return p;
#endif
    }

    // The transform buffer is a ring of segments, each closed by a fence:
    // the GPU writes the fence value (back-end semaphore, after the draws
    // before it have rendered) and a segment is reused once its fence has
    // passed, instead of draining the whole GPU when the buffer wraps.
    // Segments of 4,096 vertices: each one closed is a hand-over to the GPU
    // (nextXfSegment), so larger segments mean fewer of them. Two of them
    // (the other gives the GPU 4,096 vertices of lead) keep the ring at
    // 352 KB, leaving memory for triple buffering and the texture pack.
    static constexpr uint32_t kXfSegments = 2u, kXfSegment = kMaxXfVertices / kXfSegments;
    static_assert(kXfSegment == 4096u, "transform ring layout");
#if TS_XF_EARLY_SUBMIT
    bool xfMidpointSent = false;
    bool sendXfMidpoint()
    {
        if (xfMidpointSent)
            return false;
        // Count actual bytes so mixed strides do not move the threshold.
        constexpr uint32_t bytes = kXfSegment * sizeof(GSXfVertex);
#if TS_XF_COMPACT_INPUT
        const uint32_t used = xfHighByte - xfSegment * bytes;
#else
        const uint32_t used = (xfUsed - xfSegment * kXfSegment) * sizeof(GSXfVertex);
#endif
        if (used < bytes / 2u)
            return false;
        xfMidpointSent = true;
        // A near-full segment will be handed over with its fence anyway.
        return used < bytes * 7u / 8u;
    }
#endif
#if TS_XF_RANGE_JOINS
    // Every accepted strip has 3..64 vertices. The 28-byte layout is the
    // densest possible segment, so no draw or wrap needs a dynamic list.
    static constexpr uint32_t kMaxRanges = kXfSegment * sizeof(GSXfVertex) / 28u / 3u;
    uint8_t xfRanges[kMaxRanges];
    uint32_t xfRangeCount = 0;
    bool xfOdd = false;

#if TS_XF_PLANES
    // A strip that starts odd needs a leading duplicate if DRAW_ARRAYS
    // restarts primitive assembly. Planar groups store no such duplicate.
    // For those batches encode the joined stream explicitly in index pairs.
    // Each strip contributes its own vertices and each join adds two.
    static constexpr uint32_t kIndexMethodWords = 2047;
    static constexpr uint32_t kMaxIndexWords = kXfSegment / 2u + kXfSegment / 3u;
    static_assert(kMaxXfVertices <= 65536 && kMaxIndexWords + 33u <= 2u * kIndexMethodWords);

    struct IndexPlan
    {
        uint32_t words = 0, split = 0, firstWords = 0;
    };

    // Reservations already know the logical count and all local strip
    // parities. A staged writer can introduce stored duplicates, so any
    // batch containing one still uses the physical range scan.
    bool xfReservedOnly = false, xfNeedsIndices = false;

    uint32_t scanXfIndexWords() const
    {
        uint32_t vertices = 0;
        bool needed = false;
        for (uint32_t i = 0; i < xfRangeCount; ++i)
        {
            const unsigned code = xfRanges[i];
            needed |= (vertices & 1u) != (code >> 7);
            vertices += code & 127u;
        }
        return needed ? (vertices + 1u) / 2u + xfRangeCount - 1u : 0u;
    }

    IndexPlan planXfIndices() const
    {
        IndexPlan plan;
        if (xfReservedOnly)
        {
            if (xfNeedsIndices) plan.words = (batchCount + 1u) / 2u + xfRangeCount - 1u;
#if TS_XBOX60_QA
            if (s_xfCosts.planDiffs || !(s_xfCosts.planned++ & 255u))
            {
                const uint32_t expected = scanXfIndexWords();
                ++s_xfCosts.planChecks;
                if (plan.words != expected)
                {
                    ++s_xfCosts.planDiffs;
                    noteDrawDiff("strip word count", plan.words, expected);
                    plan.words = expected;
                }
            }
#endif
        }
        else plan.words = scanXfIndexWords();
        plan.firstWords = plan.words;
        if (plan.words > kIndexMethodWords)
        {
            // Finish a complete strip. The preceding last index is
            // already paired with itself if it ended on an odd count.
            // The new header will start on the next two-index bridge.
            uint32_t total = 0;
            for (uint32_t i = 0; i < xfRangeCount; ++i)
            {
                total += xfRanges[i] & 127u;
                const uint32_t words = (total + 1u) / 2u + i;
                if (words > kIndexMethodWords)
                {
                    plan.split = i;
                    break;
                }
                plan.firstWords = words;
            }
        }
        return plan;
    }

    uint32_t *writeXfIndices(uint32_t *p, const IndexPlan &plan) const
    {
        constexpr uint32_t method = 0x40000000u | NV097_ARRAY_ELEMENT16;
        p = pushMethod(p, method, plan.firstWords);
        uint32_t slot = batchFirst;
        bool odd = false;
        for (uint32_t i = 0; i < xfRangeCount; ++i)
        {
            const unsigned code = xfRanges[i];
            // A mixed batch can include a staged strip with a stored
            // duplicate. Skip it and reference the real vertex twice.
            uint32_t first = slot + (code >> 7);
            const uint32_t end = first + (code & 127u);
            if (i)
            {
                if (i == plan.split)
                    p = pushMethod(p, method, plan.words - plan.firstWords);
                // Even: [last, first] [first, second] ...
                // Odd:  [last, last] was already sent. [first, first]
                // starts the next range, preserving winding on restart.
                *p++ = (odd ? first : slot - 1u) | (first << 16);
                first += unsigned(odd);
            }
            const unsigned n = end - first;
            odd = (n & 1u) != 0;
            // Each pair advances by two in both halves. Even at the end
            // of the ring the low index stays well below the carry bit.
            uint32_t pair = first | ((first + 1u) << 16);
            for (unsigned pairs = n >> 1; pairs; --pairs, pair += 0x00020002u)
                *p++ = pair;
            if (odd) *p++ = (end - 1u) * 0x00010001u;
            slot = end;
        }
        return p;
    }

#if TS_XBOX60_QA
    // Consume the encoded commands as a strip assembler. Ignore only
    // degenerate triangles. Check the ordered triples against the source
    // strips with independent winding, including a possible header reset.
    bool checkXfIndices(const uint32_t *p, const uint32_t *end, bool restart) const
    {
        uint32_t source = 0, slot = batchFirst, vertex = 2, parity = 0;
        uint32_t a = 0, b = 0, taken = 0;
        while (p != end)
        {
            const uint32_t header = *p++;
            const unsigned count = (header >> 18) & 2047u;
            if (!count || count > unsigned(end - p) ||
                header != methodHeader(0x40000000u | NV097_ARRAY_ELEMENT16, count)) return false;
            if (restart) taken = 0;
            for (unsigned j = 0; j < count * 2u; ++j)
            {
                const unsigned v = (p[j / 2u] >> ((j & 1u) * 16u)) & 65535u;
                if (v < batchFirst || v >= batchFirst + batchCount) return false;
                if (taken >= 2 && a != b && a != v && b != v)
                {
                    if (source == xfRangeCount) return false;
                    const unsigned code = xfRanges[source];
                    const unsigned expected = slot + (code >> 7) + vertex;
                    if (v != expected || a != expected - 2u || b != expected - 1u ||
                        (taken & 1u) != ((parity + vertex) & 1u)) return false;
                    if (++vertex == (code & 127u))
                    {
                        ++source;
                        parity ^= code & 1u;
                        slot = expected + 1u;
                        vertex = 2;
                    }
                }
                ++taken;
                a = b;
                b = v;
            }
            p += count;
        }
        return source == xfRangeCount && slot == batchFirst + batchCount;
    }
#endif
#endif

    uint32_t *submitXfRanges(uint32_t *p)
    {
#if TS_XF_PLANES
        if (xfRangeCount > 1u)
        {
            const auto plan = planXfIndices();
            if (plan.words)
            {
#if TS_XBOX60_QA
                ++s_xfCosts.indexBatches;
                s_xfCosts.indexWords += plan.words + 1u + unsigned(plan.split != 0);
                s_xfCosts.indexSplits += plan.split != 0;
                if (plan.split || !(s_xfCosts.indexBatches & 255u) || s_xfCosts.indexBatches == 1u)
                {
                    // Never read back from the write-combined push buffer.
                    static uint32_t shadow[kMaxIndexWords + 2u];
                    const auto *end = writeXfIndices(shadow, plan);
                    ++s_xfCosts.indexChecks;
                    if (!checkXfIndices(shadow, end, false) || !checkXfIndices(shadow, end, true))
                    {
                        ++s_xfCosts.indexDiffs;
                        ++g_nv2aTextureStats.ringDiffs;
                        noteDrawDiff("strip indices", batchFirst, batchCount);
                    }
                }
                if (!s_xfCosts.indexDiffs)
#endif
                {
                    p = writeXfIndices(p, plan);
                    xfRangeCount = 0;
                    return p;
                }
            }
        }
#endif
        // The original stream between strips was ...A, A, B, B, C...
        // Reuse the physical records through DRAW_ARRAYS ranges. The
        // bridge alone cannot produce a triangle even if the hardware
        // restarts at a range. Each productive range has at most 65 records.
        uint32_t first = batchFirst;
        for (uint32_t i = 0; i < xfRangeCount;)
        {
            const uint32_t stop = std::min(i + 1023u, xfRangeCount);
            const uint32_t words = 2u * (stop - i) - (i == 0u ? 1u : 0u);
            p = pushMethod(p, 0x40000000u | NV097_DRAW_ARRAYS, words);
            for (; i < stop; ++i)
            {
                const GSXfRange range(first, xfRanges[i]);
                if (i != 0u) *p++ = range.bridge();
                *p++ = range.strip();
                first += range.count;
            }
        }
        xfRangeCount = 0;
        return p;
    }
#endif
#if TS_XF_COMPACT_INPUT
    static constexpr uint32_t kCompactStride = sizeof(gs_xf_compact::CompactVertex);
    static bool compactMode(uint32_t mode) { return gs_xf_compact::mode(mode); }
    bool xfCompact = false;
    uint32_t xfLimit = kXfSegment, xfHighByte = 0;
    uint32_t xfStride() const { return gs_xf_compact::stride(xfCompact && !TS_XF_PLANES); }
    uint32_t xfCeilIndex(uint32_t bytes) const
    {
        return gs_xf_compact::ceilIndex(xfCompact && !TS_XF_PLANES, bytes);
    }
    void xfSetEnd()
    {
        const uint32_t endBytes = (xfSegment + 1u) * kXfSegment * sizeof(GSXfVertex);
        xfLimit = gs_xf_compact::floorIndex(xfCompact && !TS_XF_PLANES, endBytes);
    }
    void setXfPacking(bool next)
    {
        // All batches using the previous layout must have flushed before
        // switching coordinates. Round UP; never alias a record still in use.
        if (next == xfCompact) return;
        xfCompact = next;
#if TS_XF_PLANES
        return; // staging format changes, the GPU index stays in the same units
#endif
        xfUsed = xfCeilIndex(xfHighByte);
        xfSetEnd();
        // An empty texture-select run must not consume padding or a fence.
        // If there is less than one aligned slot left, the cursor is empty;
        // the first actual reservation, not this switch, advances the ring.
    }
    void noteXfWrite(uint32_t count)
    {
        if (!count) return;
#if TS_XF_COMPACT_TRACE
        g_tsXfInputStats.padding += xfUsed * xfStride() - xfHighByte;
#endif
        xfHighByte = (xfUsed + count) * xfStride();
    }
    uint32_t xfEndIndex() const { return xfLimit; }
#else
    uint32_t xfEndIndex() const { return (xfSegment + 1u) * kXfSegment; }
#endif
    void nextXfSegment()
    {
#if TS_XBOX60_QA
        ++s_xfCosts.segments;
#endif
        flushBatch(); // the segment's last draws, then its fence
        segmentFence[xfSegment] = ++fenceSerial;
        cursor = pushFence(openCursor(), fenceSerial);
        // Hand the segment to the GPU now: held back until the block fills,
        // the GPU starts late and the ring catches up with it (measured:
        // about 4 ms a frame of transform-buffer waits).
        closeBlock();
        xfSegment = (xfSegment + 1u) % kXfSegments;
#if TS_XF_EARLY_SUBMIT
        xfMidpointSent = false;
#endif
#if TS_XF_COMPACT_INPUT
        xfHighByte = xfSegment * kXfSegment * sizeof(GSXfVertex);
        xfUsed = xfCeilIndex(xfHighByte);
        xfSetEnd();
#else
        xfUsed = xfSegment * kXfSegment;
#endif
        const uint32_t needed = segmentFence[xfSegment];
        if (needed != 0u && int32_t(*fence - needed) < 0)
        {
            ++g_nv2aTextureStats.waitXf;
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

    // The active transform batch owns its key across segment switches.
    uint8_t *reserveXf(uint32_t count)
    {
        if (xfUsed + count > xfEndIndex())
            nextXfSegment();
        if (batchCount == 0)
            batchFirst = xfUsed;
#if TS_XF_COMPACT_INPUT
        noteXfWrite(count);
        uint8_t *out = reinterpret_cast<uint8_t *>(xfVertices) + xfUsed * xfStride();
#else
        uint8_t *out = reinterpret_cast<uint8_t *>(xfVertices + xfUsed);
#endif
#if TS_XF_COMPACT_TRACE
        g_tsXfInputStats.records[batchKey.vertexMode - 1u] += count;
#endif
        xfUsed += count;
        batchCount += count;
        return out;
    }
    // The transform constants k[0..33]: the native pipeline's rows as they
    // are, its viewport mapped onto this 640x480 screen and depth format,
    // and fixed values (clamp, depth range).
    struct XfMapping
    {
        float sx, sy, dz, ofx, ofy;
    };
    XfMapping xfMapping{};
    static void buildXfConstants(const GSXfConstants &c, const XfMapping &m, float k[kXfConstantRegs - 1][4])
    {
        std::memcpy(k[0], c.mvp, sizeof(c.mvp));
        std::memcpy(k[12], c.lightDir, sizeof(c.lightDir));
        std::memcpy(k[24], c.lightColour, sizeof(c.lightColour));
        const float scale[4] = {c.scale[0] * m.sx, c.scale[1] * m.sy, c.scale[2] * m.dz, 0.0f};
        const float offset[4] = {(c.offset[0] - m.ofx) * m.sx, (c.offset[1] - m.ofy) * m.sy, c.offset[2] * m.dz, 0.0f};
        std::memcpy(k[28], scale, 16);
        std::memcpy(k[29], offset, 16);
        std::memcpy(k[30], c.model, sizeof(c.model));
        const float clampLit[4] = {127.0f / 255.0f, 0.0f, 0.5f, 16777215.0f}; // .w: depth range
        std::memcpy(k[33], clampLit, 16);
    }
#if TS_XF_DIRTY_ROWS
    // Row r of the same (GSXfConstants is 33 rows of four floats, which are
    // k's rows 0-32: nv2aXfConstantsChanged counts them so).
    static_assert(offsetof(GSXfConstants, lightDir) == 12u * 16u && offsetof(GSXfConstants, lightColour) == 24u * 16u &&
                      offsetof(GSXfConstants, scale) == 28u * 16u && offsetof(GSXfConstants, offset) == 29u * 16u &&
                      offsetof(GSXfConstants, model) == 30u * 16u && offsetof(GSXfConstants, variant) == 33u * 16u,
                  "GSXfConstants rows");
    static void xfRow(const GSXfConstants &c, const XfMapping &m, uint32_t r, float row[4])
    {
        switch (r)
        {
        case 28u:
            row[0] = c.scale[0] * m.sx;
            row[1] = c.scale[1] * m.sy;
            row[2] = c.scale[2] * m.dz;
            row[3] = 0.0f;
            break;
        case 29u:
            row[0] = (c.offset[0] - m.ofx) * m.sx;
            row[1] = (c.offset[1] - m.ofy) * m.sy;
            row[2] = c.offset[2] * m.dz;
            row[3] = 0.0f;
            break;
        case 33u:
            row[0] = 127.0f / 255.0f;
            row[1] = 0.0f;
            row[2] = 0.5f;
            row[3] = 16777215.0f;
            break;
        default:
            std::memcpy(row, reinterpret_cast<const uint8_t *>(&c) + r * 16u, 16);
            break;
        }
    }
#endif

    // Retain matching raster registers across texture, program and
    // matrix switches. Neither a change of ID nor a missing ID requires
    // a flush if the registers themselves match.
    bool continuesXfBatch(const DrawKey &base, const DrawRoute &route, bool &retain) const
    {
#if TS_MEASURE_PUSHBC
        MeasureTimer measureCmp(g_measure.keyCmpCycles, g_measure.keyCmps);
#endif
        retain = base.rasterId && base.rasterId == batchKey.rasterId;
        const RasterRegs &raster = base;
        const RasterRegs &old = batchKey;
#if TS_XBOX60_QA
        if (retain)
        {
            if (!(s_bindStats.retained++ & 255u))
            {
                ++s_bindStats.retainChecks;
                if (!(raster == old))
                {
                    ++s_bindStats.rasterDiffs;
                    noteDrawDiff("batch raster", base.rasterId, batchKey.rasterId);
                }
            }
            if (s_bindStats.rasterDiffs) retain = false;
        }
#endif
        return !batchCount ||
               (route == static_cast<const DrawRoute &>(batchKey) && (retain || raster == old));
    }

    // Keep the full rebuild, viewport conversion and QA scratch out of
    // the common begin path. A flush here never changes batchKey itself.
    __attribute__((noinline)) void syncXfConstants(const GSDrawState &state, const GSXfConstants &c)
    {
        const auto &ctx = state.context;
#if TS_XBOX60_QA
        const uint64_t constStart = __builtin_ia32_rdtsc();
#endif
        const bool mapped = frameFbw == xfBuiltFbw && frameHeight == xfBuiltHeight && ctx.xyoffset.ofx == xfBuiltOfx &&
                            ctx.xyoffset.ofy == xfBuiltOfy && ctx.zbuf.psm == xfBuiltZpsm;
        const bool built = c.serial != 0u && c.serial == xfBuiltSerial && mapped;
#if TS_XF_DIRTY_ROWS
        const uint64_t needed = GSXfConstants::shaderRows(c.variant);
        if (!built || c.check || (xfPending & needed))
#else
        if (!built || c.check)
#endif
        {
#if TS_XF_DIRTY_ROWS
            // A skipped serial loses the delta. Mapping alone affects only
            // scale and offset. A shader change can expose earlier edits
            // even when the source serial has not moved at all.
            const uint32_t next = xfBuiltSerial + 1u ? xfBuiltSerial + 1u : 1u;
            uint64_t rows = kAllXfRows;
            bool exactRaw = false;
            if (xfBuiltSerial && c.serial == xfBuiltSerial)
                rows = 0;
            else if (xfBuiltSerial && c.serial == next && c.serial == s_xfChangedSerial)
            {
                rows = s_xfChangedRows & kAllXfRows;
                // Every program uses matrix zero. When only its rows
                // changed and the rest of this shader is current, the
                // previous batch is the only reader of the old matrix.
                // Copy all four rows locally, upload just the changed ones.
                if (mapped && s_xfExactRows && !c.check && rows && rows <= 15u && !(xfPending & needed))
                {
                    if (batchCount) flushBatch();
                    __builtin_memcpy(xfK, c.mvp[0], sizeof(c.mvp[0]));
                    gpuDirty |= rows;
                    xfBuiltSerial = c.serial;
                    ++xfSerial;
                    const unsigned count = rows == 15u ? 4u : std::popcount(uint32_t(rows));
                    s_lookupStats.constRows += count;
#if TS_XBOX60_QA
                    ++s_xfCosts.matrixOnly;
                    s_xfCosts.exact += count;
                    s_xfCosts.constants += __builtin_ia32_rdtsc() - constStart;
#endif
                    return;
                }
                // A pending row can change back before its shader uses
                // it. The delta from the immediate predecessor cannot
                // tell us whether that row differs from the open batch.
                exactRaw = s_xfExactRows && !(uint32_t(xfPending & needed) & 0x0fffffffu) && !c.check;
            }
            if (!mapped)
                rows |= GSXfConstants::viewportRows;
#if TS_XBOX60_QA
            s_xfCosts.deferred += std::popcount(rows & ~needed);
            s_xfCosts.resumed += std::popcount(xfPending & needed & ~rows);
#endif
            xfPending |= rows;
            rows = xfPending & needed;
            xfPending &= ~needed;
#if TS_XBOX60_QA
            const unsigned direct = exactRaw ? std::popcount(uint32_t(rows) & 0x0fffffffu) : 0;
            s_xfCosts.exact += direct;
            s_xfCosts.compared += std::popcount(rows) - direct;
#endif
#endif
            xfBuiltSerial = c.serial;
            xfBuiltFbw = frameFbw;
            xfBuiltHeight = frameHeight;
            xfBuiltOfx = ctx.xyoffset.ofx;
            xfBuiltOfy = ctx.xyoffset.ofy;
            xfBuiltZpsm = ctx.zbuf.psm;
            const auto mapping = [&] {
                return XfMapping{float(kScreenWidth) / float(frameFbw * 64u), float(kScreenHeight) / float(frameHeight),
                                 depthScale(ctx.zbuf.psm), float(ctx.xyoffset.ofx >> 4), float(ctx.xyoffset.ofy >> 4)};
            };
            if (!mapped)
                xfMapping = mapping();
#if TS_XF_DIRTY_ROWS
            // The first 28 rows have identical byte layout in c and xfK.
            // With an exact delta we can flush once and copy directly.
            // Otherwise compare bytes here, including on sampled checks.
            const auto *source = reinterpret_cast<const uint8_t *>(&c);
            uint32_t rawChanges = 0;
            const uint32_t raw = uint32_t(rows) & 0x0fffffffu;
            if (raw && exactRaw)
            {
                if (batchCount)
                    flushBatch();
                rawChanges = raw;
                // A model matrix is the common update.
                if (raw == 15u)
                {
                    __builtin_memcpy(xfK, c.mvp[0], sizeof(c.mvp[0]));
                    s_lookupStats.constRows += 4;
                }
                else
                    for (uint32_t bits = raw; bits; bits &= bits - 1u)
                    {
                        const unsigned r = std::countr_zero(bits);
                        __builtin_memcpy(xfK[r], source + r * 16u, 16);
                        ++s_lookupStats.constRows;
                    }
            }
            else for (uint32_t bits = raw; bits; bits &= bits - 1u)
            {
                const unsigned r = std::countr_zero(bits);
                const auto *src = source + r * 16u;
                if (__builtin_memcmp(src, xfK[r], 16) == 0)
                    continue;
                if (!rawChanges && batchCount)
                    flushBatch(); // the batch so far uses the old constants
                __builtin_memcpy(xfK[r], src, 16);
                rawChanges |= 1u << r;
                ++s_lookupStats.constRows;
            }
            uint32_t highChanges = 0;
            uint32_t high = uint32_t(rows >> 28);
#if TS_XBOX60_QA
            s_xfCosts.specialRows += std::popcount(high);
#endif
            for (; high; high &= high - 1u)
            {
                const unsigned bit = std::countr_zero(high);
                const unsigned r = bit + 28;
                float row[4];
                xfRow(c, xfMapping, r, row);
                if (std::memcmp(row, xfK[r], 16) == 0)
                    continue;
                if (!rawChanges && !highChanges && batchCount)
                    flushBatch();
                std::memcpy(xfK[r], row, 16);
                highChanges |= 1u << bit;
                ++s_lookupStats.constRows;
            }
            if (rawChanges | highChanges)
            {
                gpuDirty |= rawChanges | (uint64_t(highChanges) << 28);
                ++xfSerial;
            }
            if (c.check)
#endif
            {
                float k[kXfConstantRegs - 1][4];
                buildXfConstants(c, mapping(), k);
#if TS_XF_DIRTY_ROWS
                bool mismatch = false;
                for (uint64_t mask = kAllXfRows & ~xfPending; mask; mask &= mask - 1)
                {
                    const unsigned r = std::countr_zero(mask);
                    mismatch |= std::memcmp(k[r], xfK[r], 16) != 0;
                }
#if TS_XBOX60_QA
                ++s_xfCosts.checks;
                s_xfCosts.diffs += mismatch;
#endif
#else
                const bool mismatch = std::memcmp(k, xfK, sizeof(k)) != 0;
#endif
                if (mismatch)
                {
                    if (built || TS_XF_DIRTY_ROWS) // a check run: the rebuild the serial skipped (or the rows rebuilt) left them out
                        noteDrawDiff("constants", c.serial, xfSerial);
                    if (batchCount)
                        flushBatch(); // the batch so far uses the old constants
#if TS_XF_DIRTY_ROWS
                    xfPending = 0;
                    xfMapping = mapping();
                    for (uint32_t r = 0; r < kXfConstantRegs - 1u; ++r)
                        if (std::memcmp(k[r], xfK[r], 16) != 0)
                            gpuDirty |= 1ull << r;
#endif
                    std::memcpy(xfK, k, sizeof(k));
                    ++xfSerial;
                }
            }
        }
#if TS_XBOX60_QA
        // Includes a flush of the preceding batch if its constants changed.
        s_xfCosts.constants += __builtin_ia32_rdtsc() - constStart;
#endif
    }

    // A run of strips of raw vertices for the transform programs: the frame
    // and texture handling of submitScreenVerts, then the constants (with
    // this frame's 640x480 mapping and depth format folded in). The strips
    // follow (the run's cursor / emitXfStrip), written into the transform ring
    // by the caller or laid out from its array: one joined strip (gouraud),
    // or a triangle list with each triangle's last vertex first (the GS
    // flat-shades with the last vertex, the NV2A with the first). The caller
    // sends no strip of fewer than three vertices.
    bool beginXfRun(const GSDrawState &state, const GSXfConstants &c, GSXfCursor &cursor,
                    const GSNativeRun *native = nullptr)
    {
#if TS_MEASURE_PUSHBC
        MeasureTimer measureXf(g_measure.implBeginXfCycles, g_measure.implBeginXf); // texture() and keyFor included
#endif
        if (state.prim.type != GS_PRIM_TRISTRIP || state.prim.fst || c.variant > 3u || !isScreenTarget(state))
            return false;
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

        // A native repeat already issued TEXFLUSH and has no palette load.
        // The live batch pins the raster key. Reuse it only when the current
        // binding also passes all texture lifetime and feedback checks.
        [[maybe_unused]] bool auditRepeat = false;
#if TS_XF_PLANES && TS_NV2A_KEY_CACHE && !TS_NV2A_KEY_SELFCHECK && !TS_DIAG && !TS_MEASURE_PUSHBC
        if (native && !native->load && !c.check && c.serial && c.serial == xfBuiltSerial &&
            xfHasLiveKey && batchCount && state.prim.iip && state.prim.tme &&
            batchKey.vertexMode == 1u + c.variant && batchKey.constSerial == xfSerial &&
            batchKey.texture == binding.texture && boundTextureCurrent(state, binding.texture) &&
            keyMatches(state, binding.texture))
        {
#if TS_XBOX60_QA
            auditRepeat = !(s_bindStats.repeatCandidates++ & 255u);
            if (auditRepeat) ++s_bindStats.repeatChecks;
            if (!auditRepeat && !s_bindStats.diffs && !s_bindStats.modelDiffs && !s_continueDiffs)
#endif
            {
                binding.texture->lastUse = ++textureTick;
                ++g_nv2aTextureStats.textureFast;
                ++s_lookupStats.textures;
                ++s_lookupStats.keyHits;
#if TS_XBOX60_QA
                ++s_bindStats.repeatGroups;
                ++s_continued;
#endif
                cursor.direct = true;
                cursor.compact = xfCompact;
                cursor.strips = cursor.vertices = 0;
                openXfCursor(cursor, true);
                return true;
            }
        }
#endif
#if TS_XBOX60_QA
        const uint64_t texStart = __builtin_ia32_rdtsc();
#endif
        checkRun = c.check != 0u || auditRepeat;
        const Texture *tex = state.prim.tme ? texture(state, native) : nullptr;
        checkRun = false;
#if TS_XBOX60_QA
        s_xfCosts.texture += __builtin_ia32_rdtsc() - texStart;
#endif
#if TS_NV2A_KEY_CACHE && !TS_NV2A_KEY_SELFCHECK && !TS_DIAG
        // The GS state, frame mapping, program and resolved texture are
        // unchanged. Moving to a different model only needs a constants
        // update. A changed shader row submits the old batch *before* its
        // value is replaced, leaving its other settings on the GPU.
        if (xfHasLiveKey && batchCount && state.prim.iip && batchKey.vertexMode == 1u + c.variant &&
            batchKey.constSerial == xfSerial && batchKey.texture == tex && keyMatches(state, tex))
        {
            const bool model = !c.serial || c.serial != xfBuiltSerial;
#if TS_XBOX60_QA
            if (model) ++s_bindStats.models;
            if (c.check || auditRepeat || (model && !(s_bindStats.models & 255u)))
            {
                DrawKey fresh = buildKey(state, tex);
                fresh.vertexMode = 1u + c.variant;
                fresh.topology = 1;
                fresh.constSerial = xfSerial;
                if (model) ++s_bindStats.modelChecks;
                else ++s_continueChecks;
                if (!(fresh == batchKey))
                {
                    if (model) ++s_bindStats.modelDiffs;
                    else ++s_continueDiffs;
                    keyMemo.serial = 0;
                    noteDrawDiff("continued key", state.serial, xfBuiltSerial);
                }
            }
            if (!c.check && !s_bindStats.modelDiffs && !s_continueDiffs)
#else
            if (!c.check)
#endif
            {
                ++s_lookupStats.keyHits;
                if (model)
                {
                    syncXfConstants(state, c);
                    if (!batchCount)
                    {
                        // flushBatch left all other fields in place.
                        batchKey.constSerial = xfSerial;
                        xfConstantsOnly = true;
                        xfHasLiveKey = true;
                    }
                }
#if TS_XBOX60_QA
                else ++s_continued;
#endif
                cursor.direct = true;
                cursor.strips = cursor.vertices = 0;
#if TS_XF_COMPACT_INPUT
                cursor.compact = xfCompact;
#endif
                openXfCursor(cursor, native != nullptr);
                return true;
            }
        }
#endif
        const DrawKey &base = keyFor(state, tex);
        DrawRoute key = base;
        key.vertexMode = 1u + c.variant;
        key.topology = state.prim.iip ? 1u : 0u; // flat shading needs the list's vertex order
#if TS_NV2A_SCISSOR
        if (c.check)
        {
            // Self-check run: the kept window clip against the run's scissor
            // mapped afresh.
            uint32_t x, y;
            const GSScissorReg &s = state.context.scissor;
            gs_nv2a_clip::windowClip(s.x0, s.x1, s.y0, s.y1, frameFbw * 64u, frameHeight, x, y);
            if (x != key.clipX || y != key.clipY)
            {
                noteDrawDiff("window clip", (uint64_t(key.clipY) << 32) | key.clipX, (uint64_t(y) << 32) | x);
                key.clipX = x;
                key.clipY = y;
            }
        }
#endif

        syncXfConstants(state, c);
        key.constSerial = xfSerial;
        // syncXfConstants can submit the preceding batch, but never
        // looks up another key. Its raster state survives submission.
        bool retain;
        if (!continuesXfBatch(base, key, retain)) flushBatch();
        if (!batchCount)
        {
            static_cast<DrawRoute &>(batchKey) = key;
            if (!retain)
            {
                static_cast<RasterRegs &>(batchKey) = base;
                batchKey.rasterId = base.rasterId;
            }
            xfConstantsOnly = false;
        }
#if TS_XF_COMPACT_INPUT
        setXfPacking(compactMode(key.vertexMode));
        cursor.compact = xfCompact;
#endif
        cursor.direct = key.topology == 1u;
        cursor.strips = cursor.vertices = 0u;
        if (cursor.direct)
        {
            openXfCursor(cursor, native != nullptr);
            xfHasLiveKey = true;
        }
        else
            cursor.next = cursor.end = nullptr;
        return true;
    }

#if TS_XF_PLANES
    // Complete packed groups use at most 64 slots. Leave space for the
    // interleaved fallback and its stored duplicates in staging.
    // The packed writer advances over the slots it wrote directly.
    static constexpr uint32_t kStageSlots = 96;
    alignas(16) GSXfVertex xfStage[kStageSlots];
    static_assert(GSXfPlanes::bytes == sizeof(GSXfVertex));

    // The caller has one complete strip plan and will write directly
    // under the GS lock. No command is published here. In particular,
    // leave an undersized segment to the normal grow/flush path.
    bool reserveXfGroup(GSXfCursor &cursor, uint32_t room)
    {
        auto &g = cursor.group;
        if (!g.strips || g.strips > 24u || g.vertices > 64u || g.vertices < 3u * g.strips || g.vertices > room)
            return false;
#if TS_XBOX60_QA
        if (s_bindStats.reserveDiffs) return false;
#endif
        // The GPU references both endpoints by range or explicit index.
        // Odd boundaries also require just one physical slot per vertex.
        const uint32_t slots = g.vertices;
        g.reserved = uint8_t(slots);
        noteXfWrite(slots);
        xfUsed += slots;
        batchCount += slots;
        if (!xfRangeCount)
        {
            xfReservedOnly = true;
            xfNeedsIndices = false;
        }
        // An odd incoming winding makes the first strip itself odd.
        // Otherwise the group's local odd-start count is authoritative.
        xfNeedsIndices |= cursor.odd || g.oddStarts != 0;
        xfRangeCount += g.strips;
        xfOdd = cursor.odd ^ bool(g.vertices & 1u);
        g.finalOdd = xfOdd;
        g_nv2aTextureStats.xfStrips += g.strips;
        g_nv2aTextureStats.xfVertices += g.vertices;
#if TS_XF_COMPACT_TRACE
        g_tsXfInputStats.records[batchKey.vertexMode - 1u] += slots;
#endif
#if TS_XBOX60_QA
        ++s_bindStats.reservations;
        s_xfCosts.planar += slots;
#endif
        markXfTarget();
        return true;
    }

    void putXfVertex(const GSXfPlanes &dst, unsigned i, const GSXfVertex &v)
    {
        std::memcpy(dst.xyz + 12u * i, &v.x, 12);
        if (batchKey.vertexMode != 1u + GSXfConstants::Plain)
            std::memcpy(dst.normal + 12u * i, &v.nx, 12);
        // Staged and flat vertices arrive in the interleaved D3D format.
        const uint32_t rgb = __builtin_bswap32(v.color);
        const uint32_t rgba = (rgb >> 8) | (rgb << 24);
        std::memcpy(dst.color + 4u * i, &rgba, 4);
        if (batchKey.vertexMode != 1u + GSXfConstants::EnvMap)
            std::memcpy(dst.tex + 16u * i, &v.s, 16);
    }
    uint32_t takePlanes(const GSXfCursor &c)
    {
#if TS_XBOX60_QA
        if (c.group.reserved)
        {
            // Reconciliation uses the writer's count, never staging.
            s_xfCosts.planar += c.planes.written;
            return c.planes.written;
        }
#endif
        const auto *bytes = reinterpret_cast<const uint8_t *>(xfStage);
        const uint32_t n = xfCompact ? uint32_t(c.compactNext - bytes) / kCompactStride
                                     : uint32_t(c.next - xfStage);
        // An admitted packed group is always the first writer. Any
        // subsequent scalar records are appended after that prefix.
        for (unsigned i = c.planes.written; i < n; ++i)
        {
            if (xfCompact)
            {
                gs_xf_compact::CompactVertex tmp;
                std::memcpy(&tmp, bytes + i * kCompactStride, kCompactStride);
                GSXfVertex v;
                gs_xf_compact::fullFromCompact(batchKey.vertexMode == 1u + GSXfConstants::EnvMap, v, tmp);
                putXfVertex(c.planes, i, v);
            }
            else putXfVertex(c.planes, i, xfStage[i]);
        }
#if TS_XBOX60_QA
        s_xfCosts.planar += c.planes.written;
        s_xfCosts.staged += n - c.planes.written;
#endif
        return n;
    }
#endif

    // The joined strips of a direct run are written by the caller (cursor):
    // complete material groups reserve all slots here. Other writes are
    // taken into the batch on growXfCursor or endXfRun. Neither route
    // reads back from the GPU ring.
    void openXfCursor(GSXfCursor &cursor, [[maybe_unused]] bool material = false)
    {
        cursor.join = batchCount != 0u;
        if (!cursor.join) batchFirst = xfUsed;
#if TS_XF_RANGE_JOINS
        cursor.ranges = xfRanges + xfRangeCount;
        cursor.odd = xfRangeCount != 0u && xfOdd;
#endif
#if TS_XF_PLANES
        cursor.planes.bind(reinterpret_cast<uint8_t *>(xfVertices), kMaxXfVertices, xfUsed);
        const uint32_t room = std::min(kStageSlots, xfEndIndex() - xfUsed);
        if (material && reserveXfGroup(cursor, room)) return;
        if (xfCompact)
        {
            cursor.compactNext = reinterpret_cast<uint8_t *>(xfStage);
            cursor.compactEnd = cursor.compactNext + room * kCompactStride;
        }
        else
        {
            cursor.next = xfStage;
            cursor.end = xfStage + room;
        }
#else
#if TS_XF_COMPACT_INPUT
        if (xfCompact)
        {
            uint8_t *base = reinterpret_cast<uint8_t *>(xfVertices);
            cursor.compactNext = base + std::min(xfUsed, xfEndIndex()) * kCompactStride;
            cursor.compactEnd = base + xfEndIndex() * kCompactStride;
        }
        else
#endif
        {
            cursor.next = xfVertices + std::min(xfUsed, xfEndIndex());
            cursor.end = xfVertices + xfEndIndex();
        }
#endif
#if !TS_XF_RANGE_JOINS || TS_DET
        if (cursor.join)
            cursor.last = stripLast;
#endif
    }
    void takeXfCursor(GSXfCursor &cursor)
    {
#if TS_XF_PLANES
        const uint32_t written = takePlanes(cursor);
        noteXfWrite(written);
#elif TS_XF_COMPACT_INPUT
        const uint32_t written = xfUsed > xfEndIndex() ? 0u : xfCompact ? uint32_t(cursor.compactNext -
            (reinterpret_cast<uint8_t *>(xfVertices) + xfUsed*kCompactStride)) / kCompactStride :
            uint32_t(cursor.next - (xfVertices + xfUsed));
        noteXfWrite(written);
#else
        const uint32_t written = uint32_t(cursor.next - (xfVertices + xfUsed));
#endif
#if TS_XF_COMPACT_TRACE
        g_tsXfInputStats.records[batchKey.vertexMode - 1u] += written;
#endif
        xfUsed += written;
        batchCount += written;
#if !TS_XF_RANGE_JOINS || TS_DET
        if (written)
            stripLast = cursor.last;
#endif
#if TS_XF_RANGE_JOINS
#if TS_XF_PLANES
        if (cursor.strips) xfReservedOnly = false;
#endif
        xfRangeCount += cursor.strips;
        xfOdd = cursor.odd;
#endif
        g_nv2aTextureStats.xfStrips += cursor.strips;
        g_nv2aTextureStats.xfVertices += cursor.vertices;
        cursor.strips = cursor.vertices = 0u;
    }
    // The next strip (count records with its join) does not fit in the
    // segment: the segment's draws and fence go, and the cursor continues
    // in the next one (a fresh batch: its first strip needs no join).
    void growXfCursor(GSXfCursor &cursor, uint32_t count)
    {
        takeXfCursor(cursor);
        if (xfUsed + count > xfEndIndex())
            nextXfSegment();
        openXfCursor(cursor);
    }

    uint32_t xfBuiltSerial = 0, xfBuiltFbw = 0, xfBuiltHeight = 0, xfBuiltOfx = 0, xfBuiltOfy = 0, xfBuiltZpsm = 0;

    bool xfConstantsOnly = false; // only the shader rows changed since submission
#if !TS_XF_RANGE_JOINS || TS_DET
    GSXfVertex stripLast{}; // legacy joins or deterministic stream reconstruction
#endif

    // A strip of a run that is not direct (flat shading: a triangle list).
    void emitXfStrip(const GSXfVertex *v, uint32_t n)
    {
        ++g_nv2aTextureStats.xfStrips;
        g_nv2aTextureStats.xfVertices += n;
        // Each triangle's last vertex first: the GS flat-shades with the
        // last vertex, the NV2A with the first.
#if TS_XF_PLANES
        const unsigned count = 3u * (n - 2u);
        reserveXf(count);
        GSXfPlanes dst;
        dst.bind(reinterpret_cast<uint8_t *>(xfVertices), kMaxXfVertices, xfUsed - count);
        for (unsigned i = 2, j = 0; i < n; ++i)
        {
            putXfVertex(dst, j++, v[i]);
            putXfVertex(dst, j++, v[i - 2]);
            putXfVertex(dst, j++, v[i - 1]);
        }
#else
        uint8_t *bytes = reserveXf(3u * (n - 2u));
#if TS_XF_COMPACT_INPUT
        if (xfCompact)
        {
            const bool env = batchKey.vertexMode == 1u + GSXfConstants::EnvMap;
            gs_xf_compact::emitFlat(bytes, v, n, env);
            return;
        }
#endif
        GSXfVertex *out = reinterpret_cast<GSXfVertex *>(bytes);
        for (uint32_t i = 2; i < n; ++i, out += 3)
        {
            out[0] = v[i];
            out[1] = v[i - 2];
            out[2] = v[i - 1];
        }
#endif
    }

    void endXfRun(GSXfCursor &cursor)
    {
#if TS_XF_PLANES && TS_XBOX60_QA
        if (cursor.group.reserved)
        {
            // The writer disagreed with the reservation. No flush or
            // growth is possible during that write. Undo the prediction
            // and take the actual cursor before any draw can be queued.
            const auto &g = cursor.group;
            ++s_bindStats.reserveDiffs;
            xfUsed -= g.reserved;
            batchCount -= g.reserved;
            xfReservedOnly = false;
            xfRangeCount -= g.strips;
            xfHighByte = xfUsed * xfStride();
            g_nv2aTextureStats.xfStrips -= g.strips;
            g_nv2aTextureStats.xfVertices -= g.vertices;
            s_xfCosts.planar -= g.reserved;
#if TS_XF_COMPACT_TRACE
            g_tsXfInputStats.records[batchKey.vertexMode - 1u] -= g.reserved;
#endif
        }
#endif
        if (cursor.direct)
            takeXfCursor(cursor);
        markXfTarget();
    }

    void markXfTarget()
    {
        gpuRows = std::min<uint32_t>(frameHeight, kDisplayRows); // where it lands is not known here
        screenGpuNewer = true;
    }

    // The draw paths this half implements (GSNv2aBackend::DrawPaths):
    // kGSDrawPathXfInPlace with M8 (TS_NATIVE_INPLACE).
    static constexpr uint32_t kXfDrawPaths = TS_NATIVE_INPLACE ? kGSDrawPathXfInPlace : 0u;

    // ---------------------------------------------- in-place fetch (M8)
    // A run's strips drawn by the GPU from guest RAM where the game keeps
    // them (runtime/gs/gs_xf_inplace.h; prepared by project/game/
    // ts_inplace.cpp): vertex modes 5-8, the transform programs of modes
    // 1-4 (8: the skin program reading the bone index in place), each
    // strip's arrays pointed at its guest elements (physical offsets,
    // pbkit's DMA object 3), drawn as one triangle strip (DRAW_ARRAYS in
    // 256-vertex pieces overlapping by two, or its ARRAY_ELEMENT16 index
    // list with an odd tail in ARRAY_ELEMENT32: probe T5c). Only gouraud
    // runs (a direct cursor): a flat run's triangles need their last vertex
    // first, which the ring's layout gives and a strip in place cannot.
    // The ring's records the run wrote before go first (their batch is
    // flushed); the ring continues in a fresh batch after.
    //
    // Coherency (plan section 3.3 item 4): a new stamp (a hooked writer
    // touched guest RAM) breaks the vertex cache before the next in-place
    // strip; with inPlaceFlushPending (Case C: the GPU does not snoop the
    // CPU cache) a WBINVD goes first. inPlaceFence: the fence after the last
    // in-place strips, which nv2aInPlaceBeforeWrite waits for.
    uint32_t inPlaceStamp = 0, inPlaceFence = 0;
    bool inPlaceStampValid = false, inPlaceFlushPending = false, inPlaceUnfenced = false;

    // The format of one in-place array (attribute attr) and where it is.
    uint32_t *setInPlaceArray(uint32_t *p, uint32_t attr, const GSXfInPlaceArray &a)
    {
        uint32_t type = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, components = 0u;
        switch (a.format)
        {
        case GSXfInPlaceFormat::F32: components = a.components; break;
        case GSXfInPlaceFormat::UbRgba: type = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL; components = 4u; break;
        case GSXfInPlaceFormat::S16: type = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K; components = a.components; break;
        default: break; // off: size 0
        }
        p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT + 4u * attr, type | (components << 4) | (uint32_t(a.stride) << 8));
        if (components)
            p = push1(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 4u * attr, a.physical);
        return p;
    }

    void xfInPlace(GSXfCursor &xc, const GSXfInPlaceStrip *strips, uint32_t count)
    {
        xc.inPlaceTaken = 0u;
        // (Compiled whatever the switch says; off, the caller never gets here.)
        if (!TS_NATIVE_INPLACE || count == 0u || !xc.direct || batchKey.vertexMode == 0u || batchKey.vertexMode > 4u)
            return;
        const uint32_t mode = batchKey.vertexMode + 4u;
        // The run's ring records so far, as their own batch, first.
        takeXfCursor(xc);
        flushBatch();
        xfConstantsOnly = false;
        DrawKey key = batchKey;
        key.vertexMode = mode;
        uint32_t *p = openCursor();
        if (!(stateValid && applied == key))
            p = applyState(p, key); // the in-place program, the constants, every array off
        uint32_t taken = 0;
        for (; taken < count; ++taken)
        {
            const GSXfInPlaceStrip &s = strips[taken];
            const uint32_t n = s.indices ? s.indexCount : s.count;
            if (s.mode != mode || n < 3u)
                break; // the rest is the ring's
            if (inPlaceFlushPending)
            {
                // Case C: dirty CPU lines of the arrays reach RAM before the
                // GPU reads them.
                __asm__ __volatile__("wbinvd" ::: "memory");
                inPlaceFlushPending = false;
                ++g_nv2aTextureStats.inPlaceFlushes;
            }
            if (!inPlaceStampValid || s.stamp != inPlaceStamp)
            {
                p = push1(p, NV097_BREAK_VERTEX_BUFFER_CACHE, 0u);
                inPlaceStamp = s.stamp;
                inPlaceStampValid = true;
                ++g_nv2aTextureStats.inPlaceBreaks;
            }
            p = setInPlaceArray(p, 0u, s.position);
            p = setInPlaceArray(p, 2u, s.normal);
            p = setInPlaceArray(p, 3u, s.colour);
            p = setInPlaceArray(p, 9u, s.texture);
            p = setInPlaceArray(p, 10u, s.bone);
            p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP);
            if (s.indices)
            {
                // Index pairs, at most 2,047 words a header; an odd count
                // ends with one ARRAY_ELEMENT32.
                const uint32_t pairs = n / 2u;
                for (uint32_t j = 0; j < pairs;)
                {
                    const uint32_t c = std::min<uint32_t>(pairs - j, 2047u);
                    p = pushMethod(p, 0x40000000u | NV097_ARRAY_ELEMENT16, c);
                    for (uint32_t e = 0; e < c; ++e, ++j)
                        *p++ = uint32_t(s.indices[2u * j]) | (uint32_t(s.indices[2u * j + 1u]) << 16);
                }
                if (n & 1u)
                    p = push1(p, 0x40000000u | NV097_ARRAY_ELEMENT32, s.indices[n - 1u]);
            }
            else
                for (uint32_t first = 0;;)
                {
                    const uint32_t c = std::min<uint32_t>(n - first, 256u);
                    p = push1(p, 0x40000000u | NV097_DRAW_ARRAYS, ((c - 1u) << 24) | first);
                    if (first + c >= n)
                        break;
                    first += c - 2u;
                }
            p = push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
            ++g_nv2aTextureStats.inPlaceStrips;
            g_nv2aTextureStats.inPlaceVertices += n;
            if (size_t(p - openBlock) >= kBlockDwords)
            {
                cursor = p;
                closeBlock();
                p = openCursor();
            }
        }
        cursor = p;
        if (taken)
        {
            // applied holds the in-place mode: the ring's next batch sets
            // its own arrays again.
            inPlaceUnfenced = true;
            screenGpuNewer = true;
        }
        xc.inPlaceTaken = taken;
        openXfCursor(xc); // the ring continues: a fresh batch, no join
    }

    // nv2aInPlaceBeforeWrite: the in-place draws pushed so far are fenced,
    // handed to the GPU and waited for.
    void inPlaceBarrier()
    {
        if (!inPlaceUnfenced)
            return;
        inPlaceUnfenced = false;
        flushBatch();
        inPlaceFence = ++fenceSerial;
        cursor = pushFence(openCursor(), inPlaceFence);
        closeBlock();
        if (int32_t(*fence - inPlaceFence) < 0)
        {
            ++g_nv2aTextureStats.inPlaceBarrierWaits;
            const uint64_t start = cycles();
            // An idle GPU has passed every fence.
            while (int32_t(*fence - inPlaceFence) < 0 && pb_busy())
            {
            }
            waitCycles += cycles() - start;
            g_nv2aTextureStats.kcycWait = uint32_t(waitCycles / 1000u);
        }
    }
    // nv2aInPlaceAfterWrite.
    void inPlaceAfterWrite(bool flushCache)
    {
        inPlaceStampValid = false; // the next in-place strip breaks the vertex cache
        inPlaceFlushPending = inPlaceFlushPending || flushCache;
    }
