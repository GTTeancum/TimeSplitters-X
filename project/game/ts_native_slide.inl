// Wall sliding for local players and other characters (0x27db10).
// Each query may stop at a guest checkpoint. Publish the caller's
// arguments and intermediate results in its real frame before entry.
#if TS_XBOX60_QA
struct SlideWork
{
    uint32_t local, other, localRetry, otherRetry, projected, reset, direct;
} slideWork{};

void reportSlides(XboxReportLine &line)
{
    static SlideWork last{};
    const auto &v = slideWork;
    line.add(" local=%u other=%u localRetry=%u otherRetry=%u projected=%u reset=%u direct=%u",
             v.local - last.local, v.other - last.other, v.localRetry - last.localRetry,
             v.otherRetry - last.otherRetry, v.projected - last.projected,
             v.reset - last.reset, v.direct - last.direct);
    last = v;
}
[[maybe_unused]] const bool slideReport = xboxRegisterReportLine("[TS:slide]", &reportSlides);
#endif

TS_INL bool slideCondition(R5900Context *ctx, bool result)
{
    ctx->fcr31 = conditionBit(ctx->fcr31, result);
    return result;
}

inline bool querySlide(G_ARGS, uint32_t site)
{
    SET_GPR_U64(ctx, 8, GPR_U64(ctx, 22));
    SET_GPR_U64(ctx, 9, GPR_U64(ctx, 21));
#if TS_NATIVE_CALL_SLOTS && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS
    constexpr uint32_t slot = ps2SlotOf(0x27d0c0u);
    if constexpr (slot != PS2X_NO_FUNCTION_SLOT)
    {
        if (g_ps2RecompiledFunctionTable[slot] == &nativeMoveTest)
        {
#if TS_XBOX60_QA
            ++slideWork.direct;
#endif
            SET_GPR_U32(ctx, 31, site + 8u);
            PS2X_CALL_ENTRY(nativeMoveTest, 0x27d0c0u, site + 8u, return false);
            return true;
        }
    }
#endif
    return guestCall(G_PASS, 0x27d0c0u, site, site + 8u);
}

inline bool retrySlide(G_ARGS, uint32_t site, uint64_t output)
{
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 20));
    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 17));
    SET_GPR_U64(ctx, 6, GPR_U64(ctx, 29));
    SET_GPR_U64(ctx, 7, output);
    ctx->f[12] = ctx->f[20];
    ctx->f[13] = ctx->f[21];
    if (!querySlide(G_PASS, site)) return false;
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 2));
    return true;
}

// A second obstruction can change direction again. Project only the
// remaining requested displacement onto that direction. Keep both
// forward-progress checks and the game's order of single-precision ops.
bool projectSlide(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29);
    f[1] = LWC1(sp + 0x10);
    f[2] = f[6];
    f[5] = LWC1(sp + 8);
    f[0] = LWC1(sp + 0x18);
    if (slideCondition(ctx, FPU_C_EQ_S(f[6], f[1])))
    {
        SET_GPR_U32(ctx, 2, GPR_U32(ctx, 16) & 4u);
        if (slideCondition(ctx, FPU_C_EQ_S(f[5], f[0]))) return true;
    }
    f[3] = FPU_SUB_S(f[1], f[2]);
    f[2] = FPU_SUB_S(f[0], f[5]);
    f[1] = FPU_MUL_S(LWC1(sp + 0x30), f[3]);
    SWC1(sp + 0x60, f[3]);
    f[0] = FPU_MUL_S(LWC1(sp + 0x34), f[2]);
    f[1] = FPU_ADD_S(f[1], f[0]);
    SWC1(sp + 0x64, f[2]);
    if (!slideCondition(ctx, FPU_C_OLT_S(f[22], f[1]))) return true;

    f[0] = FPU_MUL_S(f[2], f[2]);
    f[1] = FPU_MUL_S(f[3], f[3]);
    f[12] = FPU_ADD_S(f[1], f[0]);
    f[0] = FPU_SQRT_S(f[12]);
    if (!slideCondition(ctx, FPU_C_EQ_S(f[0], f[0])))
    {
        if (!guestCall(G_PASS, 0x2d8398u, 0x27ddc8u, 0x27ddd0u)) return false;
        f[6] = LWC1(sp);
        f[5] = LWC1(sp + 8);
    }
    SET_GPR_U32(ctx, 1, 0x3f800000u);
    f[2] = divS(1.0f, f[0], ctx->fcr31);
    f[1] = FPU_SUB_S(LWC1(sp + 0x40), f[6]);
    f[0] = FPU_SUB_S(LWC1(sp + 0x48), f[5]);
    SWC1(sp + 0x70, f[1]);
    SWC1(sp + 0x74, f[0]);
    f[3] = FPU_MUL_S(LWC1(sp + 0x60), f[2]);
    f[4] = FPU_MUL_S(LWC1(sp + 0x64), f[2]);
    f[1] = FPU_MUL_S(f[1], f[3]);
    f[0] = FPU_MUL_S(f[0], f[4]);
    f[1] = FPU_ADD_S(f[1], f[0]);
    SWC1(sp + 0x60, f[3]);
    SWC1(sp + 0x64, f[4]);
    if (!slideCondition(ctx, FPU_C_OLT_S(f[22], f[1]))) return true;

#if TS_XBOX60_QA
    ++slideWork.projected;
#endif
    f[0] = FPU_MUL_S(f[1], f[4]);
    f[1] = FPU_MUL_S(f[1], f[3]);
    f[0] = FPU_ADD_S(f[5], f[0]);
    f[1] = FPU_ADD_S(f[6], f[1]);
    SET_GPR_U32(ctx, 2, 1);
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 20));
    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 29));
    SET_GPR_U64(ctx, 6, GPR_U64(ctx, 30));
    SET_GPR_U64(ctx, 7, 0);
    f[12] = f[20];
    f[13] = f[21];
    SWC1(sp + 0x18, f[0]);
    WRITE32(sp + 0x8c, 1);
    SWC1(sp + 0x10, f[1]);
    if (!querySlide(G_PASS, 0x27de70u)) return false;
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 2));
    f[1] = LWC1(sp + 0x10);
    f[2] = LWC1(sp + 0x18);
    f[0] = LWC1(sp + 0x14);
    f[6] = f[1];
    f[5] = f[2];
    SWC1(sp, f[1]);
    SWC1(sp + 4, f[0]);
    SWC1(sp + 8, f[2]);
    return true;
}

bool slideLocalPlayer(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29), to = GPR_U32(ctx, 17), gp = GPR_U32(ctx, 28);
    f[2] = LWC1(to);
    f[4] = f[6];
    f[3] = LWC1(to + 8);
    f[5] = LWC1(sp + 8);
    if (slideCondition(ctx, FPU_C_EQ_S(f[2], f[6])) &&
        slideCondition(ctx, FPU_C_EQ_S(f[3], f[5]))) return true;

    const unsigned contact = GPR_U32(ctx, 16) & 4u;
    SET_GPR_U32(ctx, 2, contact);
    if (contact)
    {
        SET_GPR_U32(ctx, 3, 1);
        WRITE32(sp + 0x84, 1);
        WRITE32(sp + 0x20, READ32(gp - 0x46d8));
        WRITE32(sp + 0x24, READ32(gp - 0x46d4));
    }
    f[2] = FPU_SUB_S(f[4], f[2]);
    f[3] = FPU_SUB_S(f[5], f[3]);
    f[22] = 0.f;
    f[0] = FPU_MUL_S(LWC1(sp + 0x30), f[2]);
    f[1] = FPU_MUL_S(LWC1(sp + 0x34), f[3]);
    f[0] = FPU_ADD_S(f[0], f[1]);
    SWC1(sp + 0x50, f[2]);
    SWC1(sp + 0x54, f[3]);
    if (!slideCondition(ctx, FPU_C_OLT_S(f[22], f[0]))) return true;

#if TS_XBOX60_QA
    ++slideWork.localRetry;
#endif
    SET_GPR_S32(ctx, 30, sp + 0x10);
    if (!retrySlide(G_PASS, 0x27dd20u, GPR_U64(ctx, 30))) return false;
    SET_GPR_U32(ctx, 2, GPR_U32(ctx, 16) & 2u);
    f[6] = LWC1(sp);
    if (GPR_U32(ctx, 2)) return projectSlide(G_PASS);
    f[5] = LWC1(sp + 8);
    return true;
}

// The small-movement threshold depends on whether the two contacts
// changed direction and whether a projected move actually ran.
inline void finishPlayerSlide(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29), gp = GPR_U32(ctx, 28);
    const uint32_t from = GPR_U32(ctx, 19), to = GPR_U32(ctx, 17);
    f[0] = LWC1(sp + 4);
    SWC1(to, f[6]);
    SWC1(to + 8, f[5]);
    SWC1(to + 4, f[0]);
    f[7] = LWC1(from);
    f[0] = LWC1(from + 8);
    f[6] = FPU_SUB_S(f[7], f[6]);
    f[5] = FPU_SUB_S(f[0], f[5]);

    bool turn = false;
    if (GPR_U32(ctx, 16) & 4u)
    {
        SET_GPR_S32(ctx, 3, READ32(sp + 0x84));
        if (GPR_U32(ctx, 3))
        {
            f[0] = FPU_MUL_S(LWC1(sp + 0x20), LWC1(gp - 0x46d8));
            f[3] = LWC1(gp - 0x46d4);
            f[4] = LWC1(gp - 0x783c);
            f[1] = FPU_MUL_S(LWC1(sp + 0x24), f[3]);
            f[0] = FPU_ADD_S(f[0], f[1]);
            turn = FPU_C_OLT_S(f[0], f[4]);
        }
    }
    const unsigned threshold = turn ? 0x7838u : READ32(sp + 0x8c) ? 0x7830u : 0x7834u;
    f[2] = LWC1(gp - threshold);
    f[0] = FPU_MUL_S(f[6], f[6]);
    f[1] = FPU_MUL_S(f[5], f[5]);
    f[0] = FPU_ADD_S(f[0], f[1]);
    if (!slideCondition(ctx, FPU_C_OLT_S(f[0], f[2]))) return;

#if TS_XBOX60_QA
    ++slideWork.reset;
#endif
    SWC1(to, f[7]);
    f[0] = LWC1(from + 4);
    SWC1(to + 4, f[0]);
    f[1] = LWC1(from + 8);
    SWC1(to + 8, f[1]);
    SET_GPR_S32(ctx, 3, READ32(sp + 0x80));
    if (!GPR_U32(ctx, 3)) return;

    const uint32_t actor = GPR_U32(ctx, 18);
    SWC1(actor + 0x1198, f[24]);
    SWC1(to + 4, f[24]);
    WRITE32(actor + 0x119c, GPR_U32(ctx, 3));
    if (GPR_U64(ctx, 22)) WRITE32(GPR_U32(ctx, 22), GPR_U32(ctx, 3));
    f[0] = LWC1(to + 4);
    if (slideCondition(ctx, FPU_C_OLT_S(f[0], f[23])))
        SWC1(to + 4, f[23]);
    else
        SET_GPR_U64(ctx, 16, GPR_U64(ctx, 16) | 1u);
}

inline bool slideOtherCharacter(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29), to = GPR_U32(ctx, 17);
    if (GPR_U32(ctx, 2))
    {
        f[0] = LWC1(to);
        f[5] = LWC1(sp + 8);
        bool same = slideCondition(ctx, FPU_C_EQ_S(f[0], f[6]));
        if (same)
        {
            f[0] = LWC1(to + 8);
            same = slideCondition(ctx, FPU_C_EQ_S(f[0], f[5]));
            f[0] = LWC1(sp + 4);
        }
        if (!same)
        {
#if TS_XBOX60_QA
            ++slideWork.otherRetry;
#endif
            if (!retrySlide(G_PASS, 0x27dc3cu, 0)) return false;
            f[6] = LWC1(sp);
        }
    }
    f[5] = LWC1(sp + 8);
    f[0] = LWC1(sp + 4);
    SWC1(to + 8, f[5]);
    SWC1(to, f[6]);
    SWC1(to + 4, f[0]);
    return true;
}

void nativeMoveTestDoSlide(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29) - 0x160;
    SET_GPR_S32(ctx, 29, sp);
    for (unsigned i = 0; i < 8; ++i) WRITE64(sp + 0x90 + 16 * i, GPR_U64(ctx, 16 + i));
    WRITE64(sp + 0x110, GPR_U64(ctx, 30));
    WRITE64(sp + 0x120, GPR_U64(ctx, 31));
    for (unsigned i = 0; i < 5; ++i) SWC1(sp + 0x130 + 8 * i, f[20 + i]);

    SET_GPR_U64(ctx, 20, GPR_U64(ctx, 4));
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 5));
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 6));
    SET_GPR_U64(ctx, 22, GPR_U64(ctx, 7));
    SET_GPR_U64(ctx, 21, GPR_U64(ctx, 8));
    const uint64_t offset = mult(GPR_U64(ctx, 20), 0x1210, ctx->lo, ctx->hi);
    SET_GPR_U64(ctx, 3, offset);
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t actor = READ32(gp - 0x4dc8) + lo32(offset);
    SET_GPR_S32(ctx, 18, actor);
    SET_GPR_U64(ctx, 7, GPR_U64(ctx, 29));
    f[20] = f[12];
    f[21] = f[13];
    const uint32_t from = GPR_U32(ctx, 19), to = GPR_U32(ctx, 17);
    f[2] = LWC1(to);
    f[3] = LWC1(to + 8);
    f[0] = FPU_SUB_S(f[2], LWC1(from));
    f[23] = LWC1(to + 4);
    f[1] = FPU_SUB_S(f[3], LWC1(from + 8));
    SET_GPR_S32(ctx, 2, READ32(actor + 0x119c));
    f[24] = LWC1(actor + 0x1198);
    WRITE32(sp + 0x80, GPR_U32(ctx, 2));
    SWC1(sp + 0x30, f[0]);
    SWC1(sp + 0x34, f[1]);
    SWC1(sp + 0x40, f[2]);
    SWC1(sp + 0x48, f[3]);
    SWC1(sp + 0x44, f[23]);
    WRITE32(sp + 0x84, 0);
    if (!querySlide(G_PASS, 0x27dbc4u)) return;
    WRITE32(sp + 0x8c, 0);
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 2));
    const bool local = slt(GPR_U64(ctx, 20), LW(gp - 0x608c)) != 0;
    SET_GPR_S32(ctx, 3, READ32(actor + 0x11bc));
    SET_GPR_S32(ctx, 23, READ32(actor + 0x11b8));
    WRITE32(sp + 0x88, GPR_U32(ctx, 3));

    SET_GPR_U32(ctx, 2, GPR_U32(ctx, 16) & 2u);
    f[6] = LWC1(sp);
    if (local)
    {
#if TS_XBOX60_QA
        ++slideWork.local;
#endif
        if (GPR_U32(ctx, 2))
        {
            if (!slideLocalPlayer(G_PASS)) return;
        }
        else f[5] = LWC1(sp + 8);
        finishPlayerSlide(G_PASS);
    }
    else
    {
#if TS_XBOX60_QA
        ++slideWork.other;
#endif
        if (!slideOtherCharacter(G_PASS)) return;
    }

    // A retry can clear the original pair of contact fields.
    if (GPR_U64(ctx, 23) && !READ32(actor + 0x11b8))
    {
        const uint32_t saved = READ32(sp + 0x88);
        WRITE32(actor + 0x11b8, GPR_U32(ctx, 23));
        WRITE32(actor + 0x11bc, saved);
    }
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 16));
    SET_GPR_U64(ctx, 31, READ64(sp + 0x120));
    SET_GPR_U64(ctx, 30, READ64(sp + 0x110));
    for (unsigned i = 8; i--;) SET_GPR_U64(ctx, 16 + i, READ64(sp + 0x90 + 16 * i));
    for (unsigned i = 5; i--;) f[20 + i] = LWC1(sp + 0x130 + 8 * i);
    SET_GPR_S32(ctx, 29, sp + 0x160);
    ctx->pc = GPR_U32(ctx, 31);
}
