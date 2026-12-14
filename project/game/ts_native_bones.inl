// Included by ts_native_math.cpp inside its private namespace. Xbox only.
#if TS_XBOX60_QA
struct SkeletonCosts
{
    uint64_t treeCycles, lightCycles;
    uint32_t trees, nodes, multiplied, lit, batched, lightChecks, lightDiffs;
    uint32_t sineGroups, nativeSines, otherSines, resetBones, resetRuns;
};
SkeletonCosts skeletonCosts{};
uint32_t treeChecks = 0, treeDiffs = 0;
struct BoneTimer
{
    uint64_t &cycles;
    uint64_t start = __builtin_ia32_rdtsc();
    ~BoneTimer() { cycles += __builtin_ia32_rdtsc() - start; }
};

void reportSkeleton(XboxReportLine &line)
{
    static SkeletonCosts prev{};
    static uint32_t frame = 0;
    const SkeletonCosts now = skeletonCosts;
    const uint32_t end = g_nv2aTextureStats.gameFrames;
    line.add(" f=%u treeK=%u trees=%u nodes=%u mul=%u lightK=%u lit=%u batched=%u", end - frame,
             unsigned((now.treeCycles - prev.treeCycles) / 1000), now.trees - prev.trees, now.nodes - prev.nodes,
             now.multiplied - prev.multiplied, unsigned((now.lightCycles - prev.lightCycles) / 1000),
             now.lit - prev.lit, now.batched - prev.batched);
    line.add(" treeDiff=%u/%u lightDiff=%u/%u", treeDiffs, treeChecks, now.lightDiffs, now.lightChecks);
    line.add(" slerpGroups=%u sines=%u other=%u", now.sineGroups - prev.sineGroups,
             now.nativeSines - prev.nativeSines, now.otherSines - prev.otherSines);
    line.add(" resetBones=%u runs=%u", now.resetBones - prev.resetBones, now.resetRuns - prev.resetRuns);
    frame = end;
    prev = now;
}
[[maybe_unused]] const bool registeredSkeleton = xboxRegisterReportLine("[TS:bones]", &reportSkeleton);
#endif

// Validate the installed function at each object. A known slot avoids
// resolving its address repeatedly and still sees later replacements.
template<uint32_t pc>
TS_ALWAYS_INLINE GuestFunction boneFunction(PS2Runtime *runtime)
{
#if TS_NATIVE_CALL_SLOTS && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS
    constexpr uint32_t slot = ps2SlotOf(pc);
    if constexpr (slot != PS2X_NO_FUNCTION_SLOT)
        return g_ps2RecompiledFunctionTable[slot];
#endif
    return runtime->lookupFunction(pc);
}

// calGlobalMatrices, 0x2149b0. The guest uses a self jump and returns to
// 0x214a50 at each level. Keep the traversal here until the outer return.
// The original stack layout also lets the normal scheduler resume a
// pending matrix multiply or a sibling at any depth.
void nativeGlobalMatrices(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
#if TS_XBOX60_QA
    BoneTimer timer{skeletonCosts.treeCycles};
    ++skeletonCosts.trees;
#endif
    if (boneFunction<0x2d5e98u>(runtime) != &nativeVu0MulMatrix)
    {
        calGlobalMatrices_0x2149b0(rdram, ctx, runtime);
        return;
    }
    uint32_t sp = GPR_U32(ctx, 29);
    const uint32_t initialSp = sp;
    uint64_t node = GPR_U64(ctx, 16), index = GPR_U64(ctx, 17);
    uint64_t matrices = GPR_U64(ctx, 18), object = GPR_U64(ctx, 19), parent = GPR_U64(ctx, 20);
    auto publish = [&] {
        SET_GPR_U64(ctx, 16, node);
        SET_GPR_U64(ctx, 17, index);
        SET_GPR_U64(ctx, 18, matrices);
        SET_GPR_U64(ctx, 19, object);
        SET_GPR_U64(ctx, 20, parent);
        SET_GPR_S32(ctx, 29, int32_t(sp));
    };
    auto times80 = [&](uint32_t v) {
        const int64_t product = int64_t(int32_t(v)) * 80;
        ctx->lo = sext32(product);
        ctx->hi = sext32(product >> 32);
        return uint32_t(product);
    };
    auto signedByte = [&](uint32_t addr) { return int32_t(int8_t(READ8(addr))); };

descend:
    sp -= 96;
    WRITE64(sp + 48, object);
    WRITE64(sp + 32, matrices);
    WRITE64(sp + 16, index);
    WRITE64(sp + 80, GPR_U64(ctx, 31));
    WRITE64(sp + 64, parent);
    WRITE64(sp, node);
    object = GPR_U64(ctx, 4);
    matrices = GPR_U64(ctx, 5);
    index = GPR_U64(ctx, 6);
    for (;;)
    {
#if TS_XBOX60_QA
        ++skeletonCosts.nodes;
#endif
        const uint32_t table = READ32(lo32(object));
        const uint32_t base = table - times80(READ32(table));
        const uint32_t at = base + lo32(index) * 80u;
        node = sext32(at);
        parent = GPR_U64(ctx, 7);
        SET_GPR_S32(ctx, 3, int32_t(base));
        SET_GPR_S32(ctx, 4, int32_t(lo32(index) * 80u));
        SET_GPR_S32(ctx, 5, 80);
        if (signedByte(at) == 0)
        {
            const uint32_t p = times80(lo32(parent));
            SET_GPR_S32(ctx, 4, int32_t(p));
            if (int64_t(parent) >= 0)
            {
                const uint32_t dst = lo32(matrices) + uint32_t(signedByte(at + 1)) * 64u;
                const uint32_t src = lo32(matrices) + uint32_t(signedByte(base + p + 1)) * 64u;
                SET_GPR_S32(ctx, 2, int32_t(base + p));
                SET_GPR_S32(ctx, 5, int32_t(src));
                SET_GPR_U32(ctx, 31, 0x214a2cu);
                // Keep the dispatch charge and the exact resume state on
                // the slow edge. Ordinary RAM goes straight to the SSE core.
                if (runtime->eeCheckpointDue(EeScheduler::kGuestDispatchCycles))
                {
                    publish();
                    SET_GPR_S32(ctx, 4, int32_t(dst));
                    SET_GPR_S32(ctx, 6, int32_t(dst));
                    ctx->pc = 0x2d5e98u;
                    return;
                }
                if (Ps2XboxInRam<uint8_t[64]>(dst) && Ps2XboxInRam<uint8_t[64]>(src))
                {
                    multiplyColumns<true>(rdram, ctx, runtime, src, dst, dst);
                    SET_GPR_S32(ctx, 4, int32_t(dst + 64));
                    SET_GPR_S32(ctx, 6, int32_t(dst + 64));
                }
                else
                {
                    publish();
                    SET_GPR_S32(ctx, 4, int32_t(dst));
                    SET_GPR_S32(ctx, 6, int32_t(dst));
                    ctx->pc = 0x2d5e98u;
                    nativeVu0MulMatrix(rdram, ctx, runtime);
                    if (ctx->pc != 0x214a2cu || runtime->isStopRequested())
                        return;
                }
#if TS_XBOX60_QA
                ++skeletonCosts.multiplied;
#endif
            }
            SET_GPR_U64(ctx, 7, index);
        }
        SET_GPR_S32(ctx, 2, 3);
        const int32_t child = signedByte(at + 3);
        if (child >= 0)
        {
            const int32_t kind = signedByte(at);
            SET_GPR_S32(ctx, 3, kind);
            SET_GPR_U64(ctx, 4, object);
            if (kind != 3)
            {
                SET_GPR_U64(ctx, 5, matrices);
                SET_GPR_S32(ctx, 6, child);
                SET_GPR_U32(ctx, 31, 0x214a50u);
                goto descend;
            }
        }
        for (;;)
        {
            const int32_t sibling = signedByte(lo32(node) + 4);
            SET_GPR_S32(ctx, 6, sibling);
            if (sibling >= 0)
            {
                index = uint32_t(sibling);
                SET_GPR_U64(ctx, 7, parent);
                if (runtime->eeCheckpointDue())
                {
                    publish();
                    ctx->pc = 0x2149d8u;
                    return;
                }
                break;
            }
            const uint64_t ra = READ64(sp + 80);
            SET_GPR_U64(ctx, 31, ra);
            parent = READ64(sp + 64);
            object = READ64(sp + 48);
            matrices = READ64(sp + 32);
            index = READ64(sp + 16);
            node = READ64(sp);
            sp += 96;
            if (sp == initialSp || lo32(ra) != 0x214a50u)
            {
                publish();
                returnToCaller(ctx);
                return;
            }
        }
    }
}

#if TS_NATIVE_TRANSCRIBED_LIGHT
// Rotate three light directions at once. A lane is a light. Each output
// row uses the same ordered dot product as transpose + matrixVecRotAligned.
// The fourth column of the bone cannot contribute to any of the three.
struct LightMatrix
{
    __m128 c0, c1, c2, c3;

    __m128 apply(__m128 v) const
    {
        __m128 sum = PS2_VMUL(c0, TS_LANE(v, 0));
        sum = PS2_VADD(sum, PS2_VMUL(c1, TS_LANE(v, 1)));
        sum = PS2_VADD(sum, PS2_VMUL(c2, TS_LANE(v, 2)));
        return PS2_VADD(sum, PS2_VMUL(c3, TS_LANE(v, 3)));
    }
};

struct LightRows
{
    __m128 x, y, z, w;
};

struct LightBatch
{
    bool active = false;
    uint32_t output = 0;
#if TS_XBOX60_QA
    bool check = false;
    LightRows expected;
#endif

    void finish()
    {
        if (active)
        {
            ps2xNoYieldLeave(0x7402u);
            active = false;
        }
    }
    ~LightBatch() { finish(); }

    // All scratch writes, temporary registers and VU state in a pass
    // are overwritten by the final pass. Run that one through the full
    // routine to leave the guest stack and registers exactly as before.
    bool prepare(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime,
                 uint32_t frame, uint32_t object, uint32_t character, uint32_t count)
    {
#if TS_XBOX60_QA
        skeletonCosts.lit += count;
        if (skeletonCosts.lightDiffs)
            return false;
#endif
        if (count < 2 || count > 128 || !Ps2XboxInRam<uint8_t[0x2c0]>(frame) ||
            !Ps2XboxInRam<uint8_t[0x20]>(object))
            return false;
        const uint32_t bones = READ32(object + 4);
        output = READ32(object + 0x18);
        const uint32_t bytes = count * 64;
        if (!bones || !output || !Ps2FastRangeIsContiguous(bones, bytes) ||
            !Ps2FastRangeIsContiguous(output, bytes))
            return false;
        auto intersects = [](uint32_t a, uint32_t n, uint32_t b, uint32_t size) {
            return a < b + size && b < a + n;
        };
        auto overlaps = [&](uint32_t a, uint32_t size) {
            return intersects(a, size, output, bytes) || intersects(a, size, frame, 0x2c0);
        };
        if (overlaps(bones, bytes) || overlaps(object, 0x20) || intersects(output, bytes, frame, 0x2c0))
            return false;
        const bool attached = READ32(frame + 0x1fc) != 0;
        uint32_t outer = 0;
        if (attached)
        {
            if (!Ps2XboxInRam<uint8_t[0x6f0]>(character) || overlaps(character + 0x6ec, 4))
                return false;
            outer = READ32(character + 0x6ec);
            if (!outer || !Ps2XboxInRam<uint8_t[64]>(outer) || overlaps(outer, 64))
                return false;
        }
        // Respect replacements of any of the three math routines.
        if (boneFunction<0x2d5e98u>(runtime) != &nativeVu0MulMatrix ||
            boneFunction<0x2d5f60u>(runtime) != &nativeVu0TransposeMatrix ||
            boneFunction<0x2b5638u>(runtime) != &nativeMatrixVecRotAligned)
            return false;

        active = true;
        ps2xNoYieldEnter(0x7402u);
        auto load = [&](uint32_t p) { return Ps2XboxLoad128(rdram, p); };
        const uint32_t rotation = frame + 0xa0;
        LightMatrix m{load(rotation), load(rotation + 16), load(rotation + 32), load(rotation + 48)};
        if (attached)
        {
            const LightMatrix c{load(outer), load(outer + 16), load(outer + 32), load(outer + 48)};
            m = {c.apply(m.c0), c.apply(m.c1), c.apply(m.c2), c.apply(m.c3)};
        }
        __m128 x = load(frame + 0x30), y = load(frame + 0x40), z = load(frame + 0x50);
        __m128 zero = _mm_setzero_ps();
        _MM_TRANSPOSE4_PS(x, y, z, zero);
        auto project = [&](uint32_t addr) {
            const __m128 col = m.apply(load(addr));
            __m128 sum = PS2_VMUL(TS_LANE(col, 0), x);
            sum = PS2_VADD(sum, PS2_VMUL(TS_LANE(col, 1), y));
            sum = PS2_VADD(sum, PS2_VMUL(TS_LANE(col, 2), z));
            return _mm_and_ps(sum, maskXYZ());
        };
        const __m128 unitW = _mm_set_ps(1.f, 0.f, 0.f, 0.f);
        for (uint32_t offset = 0; offset < bytes - 64; offset += 64)
        {
            for (uint32_t row = 0; row < 48; row += 16)
                Ps2XboxWriteRam128(rdram, ctx, output + offset + row, _mm_castps_si128(project(bones + offset + row)));
            Ps2XboxWriteRam128(rdram, ctx, output + offset + 48, _mm_castps_si128(unitW));
        }
        // Keep the guest charges for the fused leaf calls and loop edges.
        const uint32_t pass = (attached ? 6u : 5u) * EeScheduler::kGuestDispatchCycles +
                              EeScheduler::kGeneratedCheckpointCycles;
        runtime->eeCheckpointDue((count - 1) * pass);
#if TS_XBOX60_QA
        static uint32_t samples = 0;
        skeletonCosts.batched += count - 1;
        check = (++samples % 16u) == 1u;
        if (check)
        {
            const uint32_t last = bones + bytes - 64;
            expected = {project(last), project(last + 16), project(last + 32), unitW};
            output += bytes - 64;
        }
#endif
        return true;
    }
#if TS_XBOX60_QA
    void verify(const uint8_t *rdram) const
    {
        if (check)
        {
            ++skeletonCosts.lightChecks;
            skeletonCosts.lightDiffs += std::memcmp(rdram + output, &expected, sizeof(expected)) != 0;
        }
    }
#endif
};
#endif

#if TS_XBOX60_QA
// Exercise true child returns, type-3 pruning, skipped parents, shared
// indices and sibling chains before play. Compare the full guest context,
// remaining guest stack and every output word with the translated routine.
bool checkGlobalMatrices(PS2Runtime &runtime)
{
    EeClockFreeze hold(runtime);
    uint8_t *rdram = runtime.memory().getRDRAM();
    constexpr uint32_t start = 0xc0000, size = 4096, table = start + 0x80, matrices = start + 0x600;
    constexpr uint32_t done = 0x12340;
    static uint8_t saved[size], wanted[size];
    static R5900Context want, got;
    std::memcpy(saved, rdram + start, size);
    for (uint32_t test = 0; test < 64; ++test)
    {
        auto run = [&](R5900Context &state, GuestFunction fn) {
            R5900Context *ctx = &state;
            std::memset(ctx, 0, sizeof(*ctx));
            std::memset(rdram + start, 0xa5, size);
            auto word = [&](uint32_t addr, uint32_t bits) { std::memcpy(rdram + addr, &bits, 4); };
            word(start, table);
            word(table, uint32_t(-1));
            for (uint32_t i = 0; i < 15; ++i)
            {
                uint8_t *rec = rdram + table + 80 * (i + 1);
                rec[0] = (test & 8) && i == 2 ? 3 : ((test >> (i % 6)) & 1);
                rec[1] = (test & 16) ? i % 5 : i;
                rec[3] = i < 7 ? 2 * i + 1 : 255;
                rec[4] = i & 1 ? i + 1 : 255;
                for (uint32_t j = 0; j < 16; ++j)
                    word(matrices + i * 64 + j * 4, bitsOf((int((i * 51 + j * 17 + test) % 61) - 30) / 32.0f));
            }
            for (int i = 16; i <= 20; ++i)
                SET_GPR_U64(ctx, i, 0x1234567800000000ull + i);
            SET_GPR_U32(ctx, 4, start);
            SET_GPR_U32(ctx, 5, matrices);
            SET_GPR_U32(ctx, 6, 0);
            SET_GPR_S32(ctx, 7, (test & 32) ? 3 : -1);
            SET_GPR_U32(ctx, 29, start + size);
            SET_GPR_U32(ctx, 31, done);
            ctx->pc = 0x2149b0u;
            fn(rdram, ctx, &runtime);
            for (unsigned i = 0; ctx->pc == 0x214a50u && i < 15; ++i)
                calGlobalMatrices_0x2149b0(rdram, ctx, &runtime);
        };
        run(want, &calGlobalMatrices_0x2149b0);
        std::memcpy(wanted, rdram + start, size);
        run(got, &nativeGlobalMatrices);
        // The patcher drops branch_pc outside delay slots.
        got.branch_pc = want.branch_pc;
        ++treeChecks;
        if (want.pc != done || got.pc != done || std::memcmp(&want, &got, sizeof(want)) ||
            std::memcmp(wanted, rdram + start, size))
            ++treeDiffs;
    }
    std::memcpy(rdram + start, saved, size);
    skeletonCosts = {};
    return !treeDiffs;
}
#endif
