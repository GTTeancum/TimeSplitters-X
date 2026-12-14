// propTickBefore, propUpdate and propTickAfter. The object list is shared with callbacks.
// Each pass uses the current base, count and attachment status.
#if TS_XBOX60_QA
struct PropWork
{
    uint32_t regular, attached, callbacks, lights, cleared, updates, recalc, characters;
    uint32_t before, reserved, skeletons, moved;
} propWork{};

void reportPropWork(XboxReportLine &line)
{
    static PropWork last{};
    const auto &v = propWork;
    line.add(" free=%u attached=%u callbacks=%u lit=%u cleared=%u updates=%u rooms=%u characters=%u",
             v.regular - last.regular, v.attached - last.attached, v.callbacks - last.callbacks,
             v.lights - last.lights, v.cleared - last.cleared, v.updates - last.updates,
             v.recalc - last.recalc, v.characters - last.characters);
    line.add(" before=%u reserved=%u skeletons=%u moved=%u", v.before - last.before,
             v.reserved - last.reserved, v.skeletons - last.skeletons, v.moved - last.moved);
    last = v;
}
[[maybe_unused]] const bool propReport = xboxRegisterReportLine("[TS:propwork]", &reportPropWork);
#endif

// The frame allocator (0x201f78) only advances two guest words. Keep
// separate safe points and publish each result before the next request.
// An installed replacement must still see the original call sequence.
#if TS_NATIVE_CALL_SLOTS
TS_INL void reservePropBytes(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28), size = GPR_U32(ctx, 4);
    const uint32_t start = READ32(gp - 0x49dc);
    const uint32_t used = READ32(gp - 0x6570) + size;
    SET_GPR_S32(ctx, 2, start);
    SET_GPR_S32(ctx, 3, used);
    SET_GPR_S32(ctx, 5, start + size);
    WRITE32(gp - 0x49dc, start + size);
    WRITE32(gp - 0x6570, used);
    ctx->pc = GPR_U32(ctx, 31);
}
#endif

inline bool reserveForProp(G_ARGS, uint32_t site)
{
#if TS_NATIVE_CALL_SLOTS && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS
    constexpr uint32_t slot = ps2SlotOf(0x201f78u);
    if constexpr (slot != PS2X_NO_FUNCTION_SLOT)
    {
        if (g_ps2RecompiledFunctionTable[slot] == &memdbAlloc_0x201f78)
        {
#if TS_XBOX60_QA
            ++propWork.reserved;
#endif
            SET_GPR_U32(ctx, 31, site + 8u);
            PS2X_CALL_ENTRY(reservePropBytes, 0x201f78u, site + 8u, return false);
            return true;
        }
    }
#endif
    return guestCall(G_PASS, 0x201f78u, site, site + 8u);
}

// First pass of propTickBefore. Only active props refresh the live count.
// Matrix blocks are 64 bytes per bone. The five per-instance pointers
// precede the two lighting pointers, whose lengths depend on visibility.
bool prepareProps(G_ARGS)
{
    SET_GPR_S32(ctx, 19, -16);
    do
    {
        const uint32_t gp = GPR_U32(ctx, 28);
        const uint32_t base = READ32(gp - 0x4f84);
        const uint32_t prop = base + lo32(mult(GPR_U64(ctx, 18), 0x250, ctx->lo, ctx->hi));
        const uint32_t flags = READ32(prop + 0x10);
        SET_GPR_S32(ctx, 4, base);
        SET_GPR_S32(ctx, 17, prop);
        SET_GPR_S32(ctx, 3, flags);
        if (!(flags & 0x80000000u))
        {
            uint32_t inst = READ32(prop + 0x20);
            const uint32_t object = READ32(inst);
            const uint32_t bones = READ32(object + 4);
            SET_GPR_S32(ctx, 5, inst);
            SET_GPR_S32(ctx, 2, object);
            SET_GPR_S32(ctx, 16, bones << 6);
            if (!bones)
            {
                for (unsigned off = 4; off <= 20; off += 4) WRITE32(inst + off, 0);
            }
            else
            {
#if TS_XBOX60_QA
                ++propWork.skeletons;
#endif
                for (unsigned i = 0; i < 5; ++i)
                {
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!reserveForProp(G_PASS, 0x26f584u + 16u * i)) return false;
                    inst = READ32(prop + 0x20);
                    if (i < 4)
                    {
                        SET_GPR_S32(ctx, 3, inst);
                        WRITE32(inst + 4u * (i + 1u), GPR_U32(ctx, 2));
                    }
                }
                const uint32_t live = READ32(prop + 0x10) & ~0x100u;
                SET_GPR_S32(ctx, 3, ~0x100u);
                SET_GPR_S32(ctx, 5, inst);
                WRITE32(inst + 0x14, GPR_U32(ctx, 2));
                WRITE32(prop + 0x10, live);
            }

            const uint32_t model = READ32(inst);
            const uint32_t light = READ32(model + 8);
            SET_GPR_S32(ctx, 4, model);
            if (light)
            {
                const uint32_t n = READ32(model + 4);
                const uint32_t mask = n ? READ32(prop + 0x10) & 0x0f000000u : 0u;
                SET_GPR_S32(ctx, 2, n ? mask : light);
                SET_GPR_U64(ctx, 3, 0x0f000000u);
                SET_GPR_S32(ctx, 4, mask ? n << 6 : 64u);
                if (!reserveForProp(G_PASS, 0x26f624u)) return false;
                SET_GPR_U64(ctx, 3, LW(prop + 0x20));
                SET_GPR_U64(ctx, 4, 64);
                WRITE32(GPR_U32(ctx, 3) + 0x18, GPR_U32(ctx, 2));
                if (!reserveForProp(G_PASS, 0x26f634u)) return false;
                inst = READ32(prop + 0x20);
                WRITE32(inst + 0x1c, GPR_U32(ctx, 2));
            }
            const uint32_t overrides = READ32(inst + 0xf8);
            SET_GPR_U64(ctx, 5, LW(gp - 0x4ea4));
            if (overrides)
            {
                SET_GPR_S32(ctx, 2, overrides);
                SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
                if (!guestCall(G_PASS, 0x274400u, 0x26f650, 0x26f658)) return false;
                SET_GPR_U64(ctx, 5, LW(gp - 0x4ea4));
            }
        }
        SET_GPR_U64(ctx, 18, addiu(GPR_U64(ctx, 18), 1));
        SET_GPR_U64(ctx, 2, 0x250);
        if (!slt(GPR_U64(ctx, 18), GPR_U64(ctx, 5))) return true;
    } while (!loopCheckpoint(ctx, runtime, 0x26f538));
    return false;
}

// The type dispatch follows animUpdate, which can replace the instance
// data. Preserve each call site's last comparison or delay-slot value.
inline bool tickPropType(G_ARGS, uint32_t prop)
{
    const int32_t type = int32_t(READ32(prop + 8));
    SET_GPR_S32(ctx, 3, type);
    switch (type)
    {
    case 4:
        SET_GPR_U64(ctx, 2, 1);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x26be78u, 0x26f874, 0x26f87c);
    case 8:
        SET_GPR_U64(ctx, 2, 8);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x26ddc0u, 0x26f884, 0x26f88c);
    case 16:
        SET_GPR_U64(ctx, 2, 1);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x26ece8u, 0x26f894, 0x26f89c);
    case 0x80:
        SET_GPR_U64(ctx, 2, 0x100);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x27bfc8u, 0x26f864, 0x26f86c);
    case 0x100:
        SET_GPR_U64(ctx, 2, 0x100);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x276678u, 0x26f854, 0x26f85c);
    case 0x200:
        SET_GPR_U64(ctx, 2, 1);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x26c440u, 0x26f8a4, 0x26f8ac);
    case 0x400:
        SET_GPR_U64(ctx, 2, 0x400);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x278bb0u, 0x26f8b4, 0x26f8bc);
    case 0x1000:
        SET_GPR_U64(ctx, 2, 0x1000);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        return guestCall(G_PASS, 0x26ecb8u, 0x26f844, 0x26f84c);
    default:
        SET_GPR_U64(ctx, 2, type < 5 || type == 0x40 || type == 0x800 ? 1u :
                            type < 0x40 ? 8u : type < 0x200 ? 0x100u : type < 0x800 ? 0x400u : 0x1000u);
        return true;
    }
}

inline bool updateFreeProp(G_ARGS, uint32_t prop, uint32_t flags)
{
    const uint32_t type = READ32(prop + 8);
    SET_GPR_S32(ctx, 3, type);
    if (type == 0x40 || type == 0x800)
    {
        SET_GPR_U64(ctx, 2, 0x800);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        if (type == 0x40)
        {
            if (!guestCall(G_PASS, 0x26ecf0u, 0x26f6d0, 0x26f6d8)) return false;
        }
        else if (!guestCall(G_PASS, 0x26b710u, 0x26f6e0, 0x26f6e8)) return false;
        flags = READ32(prop + 0x10);
        SET_GPR_S32(ctx, 5, flags);
        SET_GPR_S32(ctx, 2, flags & 0x80000100u);
        if (flags & 0x80000100u) return true;
        if (!READ32(prop + 0xbc))
        {
            const uint32_t current = READ32(prop + 8);
            SET_GPR_S32(ctx, 3, current);
            if (current == 0x40 && (flags & 2u))
            {
                const uint32_t status = READ32(READ32(prop + 0x160));
                SET_GPR_S32(ctx, 3, status);
                SET_GPR_U64(ctx, 4, 16);
                if (status == 16 && int32_t(READ32(GPR_U32(ctx, 28) - 0x6258)) >= 6)
                {
                    flags |= 1;
                    WRITE32(prop + 0x10, flags);
                    SET_GPR_S32(ctx, 5, flags);
                }
                if (flags & 1)
                {
                    SET_GPR_U64(ctx, 2, 1);
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!guestCall(G_PASS, 0x26a330u, 0x26f768, 0x26f770)) return false;
                    flags = READ32(prop + 0x10);
                    SET_GPR_S32(ctx, 5, flags);
                }
            }
        }
        SET_GPR_S32(ctx, 2, flags & 0x80000100u);
        if (flags & 0x80000100u) return true;
        SET_GPR_U64(ctx, 2, LW(prop + 0xbc));
        if (GPR_U64(ctx, 2)) return true;
    }

    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
    if (!guestCall(G_PASS, 0x212cf8u, 0x26f794, 0x26f79c)) return false;
    if (!tickPropType(G_PASS, prop)) return false;

    auto same = [&](unsigned current, unsigned previous) {
        ctx->f[1] = LWC1(prop + current);
        ctx->f[0] = LWC1(prop + previous);
        const bool match = FPU_C_EQ_S(ctx->f[1], ctx->f[0]);
        ctx->fcr31 = conditionBit(ctx->fcr31, match);
        return match;
    };
    const bool x = same(0x30, 0x70);
    WRITE32(prop + 0x1c, 0);
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
    if (!x || !same(0x34, 0x74) || !same(0x38, 0x78) || !same(0x4c, 0x80))
    {
#if TS_XBOX60_QA
        ++propWork.moved;
#endif
        SET_GPR_U64(ctx, 5, 1);
        if (!guestCall(G_PASS, 0x267338u, 0x26f918, 0x26f920)) return false;
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        SET_GPR_U64(ctx, 5, 1);
        if (!guestCall(G_PASS, 0x2675b8u, 0x26f924, 0x26f92c)) return false;
        WRITE32(prop + 0x1c, 0);
    }
    return true;
}

// Every prop, even a disabled or attached one, gets its rotated offset.
// Keep the original rotation and vector kernels, including scratch W,
// VU registers and rounding. Only the outer iteration is consolidated.
bool advanceProps(G_ARGS)
{
    SET_GPR_U64(ctx, 20, 0x1fd0000u);
    SET_GPR_S32(ctx, 19, GPR_U32(ctx, 29) + 0x40u);
    do
    {
#if TS_XBOX60_QA
        ++propWork.before;
#endif
        const uint32_t gp = GPR_U32(ctx, 28);
        const uint32_t base = READ32(gp - 0x4f84);
        const uint64_t offset = mult(GPR_U64(ctx, 18), 0x250, ctx->lo, ctx->hi);
        const uint32_t prop = base + lo32(offset);
        const uint32_t flags = READ32(prop + 0x10);
        SET_GPR_S32(ctx, 4, base);
        SET_GPR_S32(ctx, 16, prop);
        SET_GPR_U64(ctx, 17, LW(prop + 0x20));
        SET_GPR_S32(ctx, 5, flags);
        SET_GPR_S32(ctx, 2, flags & 0x80000100u);
        SET_GPR_U64(ctx, 3, offset);
        if (!(flags & 0x80000100u))
        {
            const uint32_t parent = READ32(prop + 0xbc);
            SET_GPR_S32(ctx, 2, parent);
            if (!parent && !updateFreeProp(G_PASS, prop, flags)) return false;
        }

        ctx->f[1] = LWC1(prop + 0x4c);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 29));
        SET_GPR_U64(ctx, 1, 0x43340000u);
        ctx->f[0] = 180.0f;
        ctx->f[12] = LWC1(gp - 0x7b24);
        ctx->f[12] = FPU_MUL_S(ctx->f[1], ctx->f[12]);
        ctx->f[12] /= ctx->f[0];
        SET_GPR_U64(ctx, 18, addiu(GPR_U64(ctx, 18), 1));
        if (!guestCall(G_PASS, 0x2b4a58u, 0x26f95c, 0x26f964)) return false;

        const uint32_t sp = GPR_U32(ctx, 29);
        const uint64_t delta = mult(LW(prop + 4), 12, ctx->lo, ctx->hi);
        const uint32_t src = GPR_U32(ctx, 20) + 0xdf0u + lo32(delta);
        SET_GPR_U64(ctx, 2, delta);
        SET_GPR_S32(ctx, 3, src);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 29));
        SET_GPR_U64(ctx, 5, GPR_U64(ctx, 19));
        SET_GPR_S32(ctx, 6, src);
        SET_GPR_S32(ctx, 7, src);
        ctx->f[0] = LWC1(src);
        ctx->f[1] = LWC1(src + 4);
        ctx->f[2] = LWC1(src + 8);
        SWC1(sp + 0x40, ctx->f[0]);
        SWC1(sp + 0x44, ctx->f[1]);
        SWC1(sp + 0x48, ctx->f[2]);
        if (!guestCall(G_PASS, 0x2b54c8u, 0x26f99c, 0x26f9a4)) return false;
        const uint64_t count = LW(gp - 0x4ea4);
        SWC1(prop + 0x1fc, LWC1(sp + 0x40));
        ctx->f[0] = LWC1(sp + 0x44);
        ctx->f[1] = LWC1(sp + 0x48);
        SWC1(prop + 0x200, ctx->f[0]);
        SWC1(prop + 0x204, ctx->f[1]);
        const bool more = slt(GPR_U64(ctx, 18), count);
        SET_GPR_U64(ctx, 2, more);
        if (!more) return true;
    } while (!loopCheckpoint(ctx, runtime, 0x26f680));
    return false;
}

void nativePropTickBefore(G_ARGS)
{
    const uint32_t sp = GPR_U32(ctx, 29) - 0xb0u;
    SET_GPR_S32(ctx, 29, sp);
    SET_GPR_U64(ctx, 5, LW(GPR_U32(ctx, 28) - 0x4ea4));
    for (unsigned i = 0; i < 5; ++i) WRITE64(sp + 0x50 + i * 16, GPR_U64(ctx, 16 + i));
    WRITE64(sp + 0xa0, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 18, 0);
    if (gtz64(GPR_U64(ctx, 5)) && !prepareProps(G_PASS)) return;
    SET_GPR_U64(ctx, 18, 0);
    if (gtz64(GPR_U64(ctx, 5)) && !advanceProps(G_PASS)) return;
    SET_GPR_U64(ctx, 31, READ64(sp + 0xa0));
    for (unsigned i = 5; i--;) SET_GPR_U64(ctx, 16 + i, READ64(sp + 0x50 + i * 16));
    SET_GPR_S32(ctx, 29, sp + 0xb0u);
    ctx->pc = GPR_U32(ctx, 31);
}

// Three small objects, with separate slots for the live skeleton,
// override table and frame allocations. Empty wall and floor lists keep
// movement checks away from level data. The view has no camera matrix.
constexpr SavedRegion kBeforeGlobals[] = {
    {kGameGp - 0x4ea4u, 4}, {kGameGp - 0x4f84u, 4}, {kGameGp - 0x7b24u, 4},
    {kViewportIndexPointer, 4}, {kMemdbPointerAddress, 4}, {kMemdbUsedAddress, 4},
    {0x01fd0df0u, 36}, {kErrnoAddress, 4},
};
constexpr uint32_t kBeforeGlobalCount = sizeof(kBeforeGlobals) / sizeof(kBeforeGlobals[0]);

void setupBeforeTick(TestRng &rng, R5900Context &, uint8_t *rdram)
{
    const auto put = [&](uint32_t address, uint32_t word) { writeTestWord(rdram, address, word); };
    constexpr uint32_t view = kScratch + 0xa80;
    std::memset(rdram + kScratch, 0, 0xb00);
    std::memset(rdram + kScratch + 0xb00, 0xa5, 0x100);
    put(kGameGp - 0x4ea4u, rng.next() % 5u - 1u);
    put(kGameGp - 0x4f84u, kScratch);
    put(kGameGp - 0x7b24u, 0x40490fdb);
    put(kViewportIndexPointer, view);
    put(view + 0x6e4, 0);
    put(kMemdbPointerAddress, kScratch + 0xc00);
    put(kMemdbUsedAddress, rng.next());
    for (unsigned i = 0; i < 3; ++i)
    {
        const uint32_t p = kScratch + i * 0x250, inst = kScratch + 0x700 + i * 0x100;
        const uint32_t model = kScratch + 0xa00 + i * 16;
        const uint32_t flags = rng.next();
        put(p + 4, i);
        put(p + 8, (flags & 1) ? 2 : 16);
        put(p + 0x10, (flags & 0x0f000100u) | ((flags & 14) ? 0 : 0x80000000u));
        put(p + 0x1c, rng.next());
        put(p + 0x20, inst);
        if (i && (flags & 16)) put(p + 0xbc, kScratch);
        put(inst, model);
        for (unsigned j = 1; j <= 7; ++j) put(inst + 4 * j, rng.next());
        put(inst + 0xf4, p);
        if (flags & 32) put(inst + 0xf8, kScratch + 0xb00 + 0x30 * i);
        put(model, 1);
        put(model + 4, rng.next() % 3);
        put(model + 8, rng.next() & 1);
        const unsigned change = rng.next() % 6;
        for (unsigned j = 0; j < 4; ++j)
        {
            const auto value = nearFloat(rng, float(i), j == 3 ? 180.f : 1.f);
            put(p + (j == 3 ? 0x4c : 0x30 + 4 * j), value);
            put(p + (j == 3 ? 0x80 : 0x70 + 4 * j), change == j ? value ^ 0x80000000u : value);
            if (j < 3) put(0x01fd0df0u + 12 * i + 4 * j, nearFloat(rng, 0.f, 10.f));
        }
    }
}

void nativePropUpdate(G_ARGS)
{
#if TS_XBOX60_QA
    ++propWork.updates;
#endif
    const uint32_t stack = GPR_U32(ctx, 29) - 0x30;
    SET_GPR_S32(ctx, 29, stack);
    WRITE64(stack + 0x10, GPR_U64(ctx, 16));
    WRITE64(stack + 0x20, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 4));
    uint32_t prop = GPR_U32(ctx, 16);
    if (!(READ32(prop + 0x10) & 0x40000000u))
    {
        // Stop at the first changed component. The room query sees the
        // original floating registers and the last comparison flag.
        auto same = [&](unsigned reg, uint32_t current, uint32_t previous) {
            ctx->f[reg] = LWC1(prop + current);
            ctx->f[0] = LWC1(prop + previous);
            const bool equal = FPU_C_EQ_S(ctx->f[reg], ctx->f[0]);
            ctx->fcr31 = conditionBit(ctx->fcr31, equal);
            return equal;
        };
        if (!same(5, 0x30, 0x70) || !same(4, 0x34, 0x74) || !same(3, 0x38, 0x78) ||
            !same(1, 0x4c, 0x80) || !READ32(prop + 0xb8))
        {
#if TS_XBOX60_QA
            ++propWork.recalc;
#endif
            SET_GPR_U64(ctx, 2, 0);
            SET_GPR_U64(ctx, 3, 0x40000000u);
            if (!guestCall(G_PASS, 0x269b30u, 0x269df4, 0x269dfc)) return;
            prop = GPR_U32(ctx, 16);
        }
    }
    const uint32_t type = READ32(prop + 8);
    if (type == 8)
    {
#if TS_XBOX60_QA
        ++propWork.characters;
#endif
        // The character path computes a distance and may emit an event.
        // Rejoin at the position reload, with the guest frame still live.
        ctx->pc = 0x269dfc;
        propUpdate_0x269d78(G_PASS);
        return;
    }
    SET_GPR_S32(ctx, 3, type);
    ctx->f[5] = LWC1(prop + 0x30);
    ctx->f[4] = LWC1(prop + 0x34);
    ctx->f[3] = LWC1(prop + 0x38);
    ctx->f[0] = LWC1(prop + 0x48);
    ctx->f[1] = LWC1(prop + 0x4c);
    ctx->f[2] = LWC1(prop + 0x58);
    const uint32_t flags = READ32(prop + 0x10);
    SET_GPR_S32(ctx, 2, flags);
    SWC1(prop + 0x70, ctx->f[5]);
    WRITE32(prop + 0x14, flags);
    SWC1(prop + 0x74, ctx->f[4]);
    SWC1(prop + 0x78, ctx->f[3]);
    SWC1(prop + 0x7c, ctx->f[0]);
    SWC1(prop + 0x80, ctx->f[1]);
    SWC1(prop + 0x84, ctx->f[2]);
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x20));
    SET_GPR_U64(ctx, 16, READ64(sp + 0x10));
    SET_GPR_S32(ctx, 29, sp + 0x30);
    ctx->pc = GPR_U32(ctx, 31);
}

template<bool attached>
bool tickPropPass(G_ARGS)
{
    SET_GPR_S32(ctx, 18, 0x80000100u);
    SET_GPR_U64(ctx, 19, 0);
    SET_GPR_U64(ctx, 20, attached ? 0x0f000000u : 8u);
    SET_GPR_U64(ctx, 21, attached ? 0x800u : 0x0f000000u);
    do
    {
        const uint32_t base = READ32(GPR_U32(ctx, 28) - 0x4f84);
        uint32_t prop = base + GPR_U32(ctx, 19);
        SET_GPR_S32(ctx, 3, base);
        SET_GPR_S32(ctx, 16, prop);
        if (!(READ32(prop + 0x10) & 0x80000100u) && (READ32(prop + 0xbc) != 0) == attached)
        {
#if TS_XBOX60_QA
            if (attached) ++propWork.attached;
            else ++propWork.regular;
#endif
            if (attached)
            {
                SET_GPR_U64(ctx, 2, LW(prop + 0xbc));
                SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                if (!guestCall(G_PASS, 0x26ff10u, 0x26fb34, 0x26fb3c)) return false;
                prop = GPR_U32(ctx, 16);
                if (READ32(prop + 8) == 0x800)
                {
                    SET_GPR_U64(ctx, 2, 0x800);
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!guestCall(G_PASS, 0x26b710u, 0x26fb48, 0x26fb50)) return false;
                    prop = GPR_U32(ctx, 16);
                }
            }
            const uint32_t callback = READ32(prop + 0x1a4);
            if (callback)
            {
#if TS_XBOX60_QA
                ++propWork.callbacks;
#endif
                constexpr uint32_t call = attached ? 0x26fb60 : 0x26fa5c;
                SET_GPR_S32(ctx, 2, callback);
                SET_GPR_U64(ctx, 5, LW(prop + 0x1ac));
                SET_GPR_U32(ctx, 31, call + 8);
                SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                ctx->pc = callback;
#if TS_INDIRECT_CACHE
                if (!ps2xIndirectCall(G_PASS, callback, call, call + 8)) return false;
#else
                if (!runtime->dispatchGuestBranch(G_PASS, callback, call, call + 8,
                                                  PS2Runtime::GuestBranchKind::IndirectCall, "JALR"))
                    return false;
#endif
                prop = GPR_U32(ctx, 16);
            }

            const uint32_t inst = READ32(prop + 0x20);
            const uint32_t object = READ32(inst);
            SET_GPR_S32(ctx, 2, object);
            SET_GPR_U64(ctx, 3, 0);
            if (READ32(object + 8))
            {
                const uint32_t flags = READ32(READ32(inst + 0xf4) + 0x10);
                SET_GPR_S32(ctx, 3, flags);
                SET_GPR_U64(ctx, 5, 0);
                bool light = false;
                if ((flags & 0x0f000000u) && !(flags & 0x100u))
                {
                    const uint32_t view = READ32(GPR_U32(ctx, 28) - 0x4dcc);
                    const uint32_t enabled = READ32(view + 0x6e4);
                    SET_GPR_S32(ctx, 3, enabled);
                    if (enabled)
                    {
#if TS_XBOX60_QA
                        ++propWork.lights;
#endif
                        SET_GPR_S32(ctx, 2, view);
                        SET_GPR_S32(ctx, 4, inst);
                        constexpr uint32_t call = attached ? 0x26fba8 : 0x26faa4;
                        if (!guestCall(G_PASS, 0x25c160u, call, call + 8)) return false;
                        SET_GPR_U64(ctx, 5, 1);
                        light = true;
                    }
                }
                if (!light)
                {
#if TS_XBOX60_QA
                    ++propWork.cleared;
#endif
                    SET_GPR_S32(ctx, 2, inst);
                    WRITE32(inst + 0x1c, 0);
                    WRITE32(inst + 0x18, 0);
                }
            }
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
            constexpr uint32_t update = attached ? 0x26fbc8 : 0x26fac4;
            if (!guestCall(G_PASS, 0x269d78u, update, update + 8)) return false;
            prop = GPR_U32(ctx, 16);
            if (attached)
            {
                if (READ32(prop + 0x1c) & 4)
                {
                    SET_GPR_U64(ctx, 2, 4);
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!guestCall(G_PASS, 0x26f460u, 0x26fbe0, 0x26fbe8)) return false;
                }
            }
            else if (READ32(prop + 8) == 8)
            {
                SET_GPR_U64(ctx, 2, 8);
                SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                if (!guestCall(G_PASS, 0x26e8d8u, 0x26fad8, 0x26fae0)) return false;
            }
            SET_GPR_U64(ctx, 4, LW(GPR_U32(ctx, 28) - 0x4ea4));
        }
        const uint64_t index = addiu(GPR_U64(ctx, 17), 1);
        SET_GPR_U64(ctx, 17, index);
        SET_GPR_U64(ctx, 19, addiu(GPR_U64(ctx, 19), 0x250));
        const bool more = slt(index, GPR_U64(ctx, 4));
        SET_GPR_U64(ctx, 2, more);
        if (!more) return true;
    } while (!loopCheckpoint(ctx, runtime, attached ? 0x26fb10 : 0x26fa28));
    return false;
}

void nativePropTickAfter(G_ARGS)
{
    const uint32_t stack = GPR_U32(ctx, 29) - 0x70;
    SET_GPR_S32(ctx, 29, stack);
    SET_GPR_U64(ctx, 4, LW(GPR_U32(ctx, 28) - 0x4ea4));
    for (unsigned i = 0; i < 6; ++i) WRITE64(stack + i * 16, GPR_U64(ctx, 16 + i));
    WRITE64(stack + 0x60, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 17, 0);
    if (gtz64(GPR_U64(ctx, 4)) && !tickPropPass<false>(G_PASS)) return;
    SET_GPR_U64(ctx, 17, 0);
    if (gtz64(GPR_U64(ctx, 4)) && !tickPropPass<true>(G_PASS)) return;
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x60));
    for (unsigned i = 6; i--;) SET_GPR_U64(ctx, 16 + i, READ64(sp + i * 16));
    SET_GPR_S32(ctx, 29, sp + 0x70);
    ctx->pc = GPR_U32(ctx, 31);
}

// A closed list of room props exercises all four change tests and the
// room count check. Type 2 resolves a room by ID without level tables.
// The view disables lighting, so the pass also checks cleared light slots.
constexpr SavedRegion kTickGlobals[] = {
    {kGameGp - 0x4ea4, 4}, {kGameGp - 0x4f84, 4}, {kGameGp - 0x6090, 4},
    {kViewportIndexPointer, 4}, {kErrnoAddress, 4},
};
constexpr uint32_t kTickGlobalCount = sizeof(kTickGlobals) / sizeof(kTickGlobals[0]);

void setupPropTick(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    constexpr uint32_t props = kScratch, instances = kScratch + 0xc00;
    constexpr uint32_t objects = kScratch + 0x1100, view = kScratch + 0x1180;
    auto put = [&](uint32_t at, uint32_t value) { writeTestWord(rdram, at, value); };
    std::memset(rdram + props, 0, 0x1200);
    put(kGameGp - 0x4ea4, rng.next() % 7u - 1u);
    put(kGameGp - 0x4f84, props);
    put(kGameGp - 0x6090, (rng.next() & 3) == 0 ? 0x66 : 1);
    put(kViewportIndexPointer, view);
    put(view + 0x6e4, 0);
    for (unsigned i = 0; i < 5; ++i)
    {
        const uint32_t p = props + i * 0x250, inst = instances + i * 0x100;
        const uint32_t object = objects + i * 16;
        const unsigned change = rng.next() % 7;
        put(p + 4, 0x201 + i);
        put(p + 8, 2);
        put(p + 0x10, (rng.next() & 0x41000000u) |
                      ((rng.next() & 3) ? 0u : (rng.next() & 1) ? 0x100u : 0x80000000u));
        put(p + 0x20, inst);
        put(p + 0xb8, rng.next() & 1);
        if (i && (rng.next() & 1)) put(p + 0xbc, instances);
        // fabsf is a leaf that changes registers without touching the list.
        if (rng.next() & 1) put(p + 0x1a4, 0x2dc5a0);
        put(p + 0x1ac, rng.next());
        put(inst, object);
        put(inst + 0x18, rng.next());
        put(inst + 0x1c, rng.next());
        put(inst + 0xf4, p);
        put(object + 8, rng.next() & 1);
        constexpr uint32_t fields[] = {0x30, 0x34, 0x38, 0x48, 0x4c, 0x58};
        for (unsigned j = 0; j < 6; ++j)
        {
            const uint32_t bits = nearFloat(rng, float(i), 1.f);
            put(p + fields[j], bits);
            put(p + 0x70 + j * 4, change == j ? bits ^ 0x80000000u : bits);
        }
    }
    setPointer(rng, c, 4, props);
}

void setupSingleProp(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    setupPropTick(rng, c, rdram);
    // Stationary character. Enter the distance calculation but never
    // send a movement event into the real game.
    if ((rng.next() & 7) == 0)
    {
        writeTestWord(rdram, kScratch + 8, 8);
        writeTestWord(rdram, kScratch + 0xb8, 1);
        std::memcpy(rdram + kScratch + 0x70, rdram + kScratch + 0x30, 12);
        writeTestWord(rdram, kScratch + 0x80, readTestWord(rdram, kScratch + 0x4c));
    }
}
