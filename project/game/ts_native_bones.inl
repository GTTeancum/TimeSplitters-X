// Included by ts_native_math.cpp inside its private namespace. Xbox only.
#if TS_XBOX60_QA
struct SkeletonCosts
{
    uint64_t treeCycles, lightCycles;
    uint32_t trees, nodes, multiplied, lit, batched, lightChecks, lightDiffs;
    uint32_t singles, unskinned, deadlines;
    uint32_t sineGroups, nativeSines, otherSines, resetBones, resetRuns;
};
SkeletonCosts skeletonCosts{};
uint32_t treeChecks = 0, treeDiffs = 0, tailChecks = 0, tailDiffs = 0;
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
    line.add(" tailDiff=%u/%u single=%u unskinned=%u due=%u", tailDiffs, tailChecks,
             now.singles - prev.singles, now.unskinned - prev.unskinned, now.deadlines - prev.deadlines);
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

inline void restoreLightFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t frame)
{
    // 0x25d144: the epilogue.
    SET_GPR_U64(ctx, 31, READ64(frame + 0x290u));
    SET_GPR_U64(ctx, 30, READ64(frame + 0x280u));
    SET_GPR_U64(ctx, 23, READ64(frame + 0x270u));
    SET_GPR_U64(ctx, 22, READ64(frame + 0x260u));
    SET_GPR_U64(ctx, 21, READ64(frame + 0x250u));
    SET_GPR_U64(ctx, 20, READ64(frame + 0x240u));
    SET_GPR_U64(ctx, 19, READ64(frame + 0x230u));
    SET_GPR_U64(ctx, 18, READ64(frame + 0x220u));
    SET_GPR_U64(ctx, 17, READ64(frame + 0x210u));
    SET_GPR_U64(ctx, 16, READ64(frame + 0x200u));
    ctx->f[23] = floatOf(READ32(frame + 0x2B8u));
    ctx->f[22] = floatOf(READ32(frame + 0x2B0u));
    ctx->f[21] = floatOf(READ32(frame + 0x2A8u));
    ctx->f[20] = floatOf(READ32(frame + 0x2A0u));
    SET_GPR_S32(ctx, 29, static_cast<int32_t>(frame + 0x2C0u));
    returnToCaller(ctx);
}

// Enter at 0x25cf10 with the full pass count. Only the final pass has
// live scratch, GPR and VU results. Keep the resumable loop for any batch
// that could reach a deadline, alias input, or call a replaced math leaf.
#if PS2X_EE_COUNTDOWN && !TS_NATIVE_DIRECT_LEAF && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS && \
    !PS2X_WRITE_JOURNAL && !TS_NATIVE_INPLACE
#define TS_FUSED_LIGHT_TAIL 1
bool tryLightTail(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    const uint32_t frame = GPR_U32(ctx, 29), object = GPR_U32(ctx, 21), count = GPR_U32(ctx, 19);
    if (!count || count > 128 || !Ps2XboxInRam<uint8_t[0x2c0]>(frame) ||
        !Ps2XboxInRam<uint8_t[0x20]>(object) || runtime->isStopRequested())
        return false;
    const uint32_t bones = READ32(object + 4), output = READ32(object + 0x18);
    const uint32_t colors = READ32(object + 0x1c), bytes = count * 64;
    if (!output || !colors || !Ps2FastRangeIsContiguous(output, bytes) ||
        !Ps2XboxInRam<uint8_t[64]>(colors) || (bones && !Ps2FastRangeIsContiguous(bones, bytes)))
        return false;
    auto intersects = [](uint32_t a, uint32_t n, uint32_t b, uint32_t size) {
        return a < b + size && b < a + n;
    };
    auto overlaps = [&](uint32_t a, uint32_t size) {
        return intersects(a, size, output, bytes) || intersects(a, size, frame, 0x2c0) ||
               intersects(a, size, colors, 64);
    };
    if (overlaps(object, 0x20) || (bones && overlaps(bones, bytes)) ||
        intersects(output, bytes, frame, 0x2c0) || intersects(colors, 64, frame, 0x2c0) ||
        intersects(output, bytes, colors, 64))
        return false;

    const bool attached = bones && READ32(frame + 0x1fc) != 0;
    uint32_t outer = 0;
    if (attached)
    {
        const uint32_t character = GPR_U32(ctx, 30);
        if (!Ps2XboxInRam<uint8_t[0x6f0]>(character) || overlaps(character + 0x6ec, 4))
            return false;
        outer = READ32(character + 0x6ec);
        if (!outer || !Ps2XboxInRam<uint8_t[64]>(outer) || overlaps(outer, 64))
            return false;
    }
    if (bones && (boneFunction<0x2d5e98u>(runtime) != &nativeVu0MulMatrix ||
                  boneFunction<0x2d5f60u>(runtime) != &nativeVu0TransposeMatrix ||
                  boneFunction<0x2b5638u>(runtime) != &nativeMatrixVecRotAligned))
        return false;

    const uint32_t calls = bones ? (attached ? 6u : 5u) : 0u;
    const uint32_t charge = (count - 1) * EeScheduler::kGeneratedCheckpointCycles +
                            count * calls * EeScheduler::kGuestDispatchCycles;
    if (charge && g_ps2xEeBudget <= int32_t(charge))
    {
#if TS_XBOX60_QA
        ++skeletonCosts.deadlines;
#endif
        return false;
    }
    if (charge)
        runtime->eeCheckpointDue(charge);
#if TS_XBOX60_QA
    skeletonCosts.batched += count;
    skeletonCosts.singles += count == 1;
    skeletonCosts.unskinned += !bones;
#endif

    auto load = [&](uint32_t addr) { return Ps2XboxLoad128(rdram, addr); };
    auto store = [&](uint32_t addr, __m128 v) {
        Ps2XboxWriteRam128(rdram, ctx, addr, _mm_castps_si128(v));
    };
    const __m128 unitW = _mm_set_ps(1.f, 0.f, 0.f, 0.f);
    auto block = [&](uint32_t addr, __m128 x, __m128 y, __m128 z) {
        store(addr, x);
        store(addr + 16, y);
        store(addr + 32, z);
        store(addr + 48, unitW);
    };
    // lwc1/swc1 copy XYZ only. Each scratch W survives every iteration.
    __m128 a = PS2_VBLEND(load(frame + 0x1b0), load(frame + 0x30), maskXYZ());
    __m128 b = PS2_VBLEND(load(frame + 0x1c0), load(frame + 0x40), maskXYZ());
    __m128 c = PS2_VBLEND(load(frame + 0x1e0), load(frame + 0x50), maskXYZ());
    std::memcpy(&ctx->f[2], rdram + frame + 0x38, 4);
    std::memcpy(&ctx->f[3], rdram + frame + 0x40, 12);
    std::memcpy(&ctx->f[6], rdram + frame + 0x50, 12);
#if TS_XBOX60_QA
    static uint32_t samples = 0;
    const bool sample = bones && (++samples % 16u) == 1u;
    __m128 expected[3];
#else
    constexpr bool sample = false;
#endif
    if (bones)
    {
        uint32_t rotation = frame + 0xa0;
        if (attached)
        {
            multiplyColumns<true>(rdram, ctx, runtime, outer, rotation, frame + 0x160);
            rotation = frame + 0x160;
        }
        const uint32_t last = bones + bytes - 64;
        if (count > 1 || sample)
        {
            const LightMatrix m{load(rotation), load(rotation + 16), load(rotation + 32), load(rotation + 48)};
            __m128 x = a, y = b, z = c, zero = _mm_setzero_ps();
            _MM_TRANSPOSE4_PS(x, y, z, zero);
            auto project = [&](uint32_t addr) {
                const __m128 col = m.apply(load(addr));
                __m128 sum = PS2_VMUL(TS_LANE(col, 0), x);
                sum = PS2_VADD(sum, PS2_VMUL(TS_LANE(col, 1), y));
                sum = PS2_VADD(sum, PS2_VMUL(TS_LANE(col, 2), z));
                return _mm_and_ps(sum, maskXYZ());
            };
            for (uint32_t offset = 0; offset < bytes - 64; offset += 64)
                block(output + offset, project(bones + offset), project(bones + offset + 16),
                      project(bones + offset + 32));
#if TS_XBOX60_QA
            if (sample)
                for (unsigned i = 0; i < 3; ++i)
                    expected[i] = project(last + i * 16);
#endif
        }

        // Publish the final product, all eight transpose registers and
        // the last rotation's ACC.xyz while retaining the product's ACC.w.
        multiplyColumns<true>(rdram, ctx, runtime, rotation, last, frame + 0xe0);
        SET_GPR_S32(ctx, 4, int32_t(frame + 0x120));
        SET_GPR_S32(ctx, 5, int32_t(frame + 0xe0));
        nativeVu0TransposeMatrix(rdram, ctx, runtime);
        const __m128 c0 = _mm_castsi128_ps(GPR_VEC(ctx, 8));
        const __m128 c1 = _mm_castsi128_ps(GPR_VEC(ctx, 9));
        const __m128 c2 = _mm_castsi128_ps(GPR_VEC(ctx, 10));
        __m128 acc;
        auto rotate = [&](__m128 v) {
            acc = PS2_VMUL(c0, TS_LANE(v, 0));
            acc = PS2_VADD(acc, PS2_VMUL(c1, TS_LANE(v, 1)));
            return PS2_VBLEND(v, PS2_VADD(acc, PS2_VMUL(c2, TS_LANE(v, 2))), maskXYZ());
        };
        a = rotate(a);
        b = rotate(b);
        c = rotate(c);
        ctx->vu0_vf[4] = c0;
        ctx->vu0_vf[5] = c1;
        ctx->vu0_vf[6] = c2;
        ctx->vu0_vf[8] = c;
        ctx->vu0_acc = PS2_VBLEND(ctx->vu0_acc, acc, maskXYZ());
        SET_GPR_S32(ctx, 5, int32_t(frame + 0x1e0));
        SET_GPR_S32(ctx, 7, 0);
    }
    SET_GPR_S32(ctx, 6, bones ? int32_t(bones + bytes) : 0);
    store(frame + 0x1b0, a);
    store(frame + 0x1c0, b);
    store(frame + 0x1e0, c);
    __m128 zero = _mm_setzero_ps();
    _MM_TRANSPOSE4_PS(a, b, c, zero);
    for (uint32_t offset = bones ? bytes - 64 : 0; offset < bytes; offset += 64)
        block(output + offset, a, b, c);
#if TS_XBOX60_QA
    if (sample)
    {
        ++skeletonCosts.lightChecks;
        skeletonCosts.lightDiffs += std::memcmp(rdram + output + bytes - 64, expected, sizeof(expected)) != 0;
    }
#endif
    for (unsigned i = 0; i < 48; i += 16)
        store(colors + i, _mm_and_ps(load(frame + 0x60 + i), maskXYZ()));
    store(colors + 48, PS2_VBLEND(unitW, load(frame + 0x90), maskXYZ()));
    ctx->f[0] = floatOf(READ32(frame + 0x98));
    ctx->f[1] = 1.f;
    SET_GPR_U64(ctx, 1, 0x3f800000u);
    SET_GPR_S32(ctx, 2, int32_t(colors + 56));
    restoreLightFrame(rdram, ctx, runtime, frame);
    return true;
}
#else
#define TS_FUSED_LIGHT_TAIL 0
#endif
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
#if TS_NATIVE_TRANSCRIBED_LIGHT && TS_FUSED_LIGHT_TAIL
    // Use the same frozen clock and 4 KiB scratch as the hierarchy check.
    // Seed unused lanes as well so a lost W or upper half is observable.
    if (boneFunction<0x2d5e98u>(&runtime) == &nativeVu0MulMatrix &&
        boneFunction<0x2d5f60u>(&runtime) == &nativeVu0TransposeMatrix &&
        boneFunction<0x2b5638u>(&runtime) == &nativeMatrixVecRotAligned)
    {
        constexpr uint32_t character = start + 0x40, outer = start + 0x750, frame = start + 0xd00;
        for (uint32_t test = 0; test < 48; ++test)
        {
            const uint32_t count = 1 + test % 8, kind = (test / 8) % 3;
            const uint32_t shift = test >= 24 ? 4 : 0;
            auto setup = [&](R5900Context &state) {
                R5900Context *ctx = &state;
                std::memset(ctx, 0, sizeof(*ctx));
                auto word = [&](uint32_t addr, uint32_t v) { std::memcpy(rdram + addr, &v, 4); };
                for (uint32_t i = 0; i < size; i += 4)
                    word(start + i, bitsOf((int((i * 17 + test * 7) % 97) - 48) / 32.f));
                word(start + 4, kind ? start + 0x800 + shift : 0);
                word(start + 0x18, start + 0xa10 + shift);
                word(start + 0x1c, start + 0xc20 + shift);
                word(character + 0x6ec, outer);
                word(frame + 0x1fc, kind == 2);
                word(frame + 0x290, done);
                word(frame + 0x294, 0);
                for (int reg = 1; reg < 32; ++reg)
                    SET_GPR_VEC(ctx, reg, _mm_set1_epi32(0x12340000 + reg));
                SET_GPR_U32(ctx, 17, frame + 0x120);
                SET_GPR_U32(ctx, 18, 0);
                SET_GPR_U32(ctx, 19, count);
                SET_GPR_U32(ctx, 20, frame + 0xe0);
                SET_GPR_U32(ctx, 21, start);
                SET_GPR_U32(ctx, 22, frame + 0x160);
                SET_GPR_U32(ctx, 23, frame + 0xa0);
                SET_GPR_U32(ctx, 29, frame);
                SET_GPR_U32(ctx, 30, character);
                ctx->pc = 0x25cf10u;
            };
            setup(want);
            obInstLightUpdate_0x25c160(rdram, &want, &runtime);
            std::memcpy(wanted, rdram + start, size);
            setup(got);
            const bool fused = tryLightTail(rdram, &got, &runtime);
            got.branch_pc = want.branch_pc;
            ++tailChecks;
            if (!fused || want.pc != done || got.pc != done || std::memcmp(&want, &got, sizeof(want)) ||
                std::memcmp(wanted, rdram + start, size))
                ++tailDiffs;
        }
    }
#endif
    std::memcpy(rdram + start, saved, size);
    skeletonCosts = {};
    return !treeDiffs;
}
#endif
