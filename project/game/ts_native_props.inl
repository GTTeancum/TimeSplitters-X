// propUpdate and propTickAfter. The object list is shared with callbacks.
// Each pass uses the current base, count and attachment status.
#if TS_XBOX60_QA
struct PropWork
{
    uint32_t regular, attached, callbacks, lights, cleared, updates, recalc, characters;
} propWork{};

void reportPropWork(XboxReportLine &line)
{
    static PropWork last{};
    const auto &v = propWork;
    line.add(" free=%u attached=%u callbacks=%u lit=%u cleared=%u updates=%u rooms=%u characters=%u",
             v.regular - last.regular, v.attached - last.attached, v.callbacks - last.callbacks,
             v.lights - last.lights, v.cleared - last.cleared, v.updates - last.updates,
             v.recalc - last.recalc, v.characters - last.characters);
    last = v;
}
[[maybe_unused]] const bool propReport = xboxRegisterReportLine("[TS:propwork]", &reportPropWork);
#endif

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
