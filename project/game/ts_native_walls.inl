// Included after ts_native_slide.inl. A room supplies a null-terminated
// list of wall pointers, a collision mask and two different queries.
// Keep the original frame live at each call and the loop checkpoint.
#if TS_XBOX60_QA
struct WallWork
{
    uint32_t lists, walls, masked, moving, still, line, distance, normals;
    uint64_t cycles;
} wallWork{};

void reportWallWork(XboxReportLine &line)
{
    static WallWork prev{};
    const auto &w = wallWork;
    line.add(" lists=%u walls=%u masked=%u moving=%u still=%u line=%u distance=%u normals=%u wallK=%u",
             w.lists - prev.lists, w.walls - prev.walls, w.masked - prev.masked,
             w.moving - prev.moving, w.still - prev.still, w.line - prev.line,
             w.distance - prev.distance, w.normals - prev.normals, unsigned((w.cycles - prev.cycles) / 1000));
    prev = w;
}
[[maybe_unused]] const bool wallReport = xboxRegisterReportLine("[TS:wall]", &reportWallWork);
#endif

// DistFromWallSq (0x27cb68). Preserve the signed side test and both
// endpoint clamps. The game asks for a normal only on a closer contact.
void nativeWallDistance(G_ARGS)
{
#if TS_XBOX60_QA
    ++wallWork.distance;
#endif
    const uint32_t sp = GPR_U32(ctx, 29) - 0x50;
    const uint32_t from = GPR_U32(ctx, 4), wall = GPR_U32(ctx, 5);
    auto &f = ctx->f;
    SET_GPR_S32(ctx, 29, int32_t(sp));
    f[8] = 0.f;
    WRITE64(sp + 0x20, GPR_U64(ctx, 16));
    WRITE64(sp + 0x30, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 6));
    SWC1(sp + 0x40, f[20]);
    f[3] = LWC1(wall + 4);
    f[0] = LWC1(wall + 0x14);
    f[1] = LWC1(wall + 0x1c);
    f[2] = LWC1(wall + 0xc);
    f[6] = FPU_SUB_S(f[0], f[3]);
    f[4] = LWC1(from + 8);
    f[0] = LWC1(from);
    f[5] = FPU_SUB_S(f[1], f[2]);
    f[4] = FPU_SUB_S(f[4], f[2]);
    SWC1(sp + 0x10, f[6]);
    f[7] = FPU_SUB_S(f[0], f[3]);
    f[1] = FPU_NEG_S(f[6]);
    SWC1(sp + 0x14, f[5]);
    SWC1(sp + 4, f[4]);
    f[0] = FPU_MUL_S(f[5], f[7]);
    f[1] = FPU_MUL_S(f[1], f[4]);
    f[0] = FPU_ADD_S(f[0], f[1]);
    const bool behind = slideCondition(ctx, FPU_C_OLT_S(f[0], f[8]));
    SWC1(sp, f[7]);
    if (behind)
    {
        SET_GPR_U32(ctx, 2, 0x3b0000u);
        f[0] = LWC1(0x3af9d0u);
    }
    else
    {
        f[3] = FPU_MUL_S(f[7], f[6]);
        f[1] = FPU_MUL_S(f[4], f[5]);
        f[2] = FPU_MUL_S(f[6], f[6]);
        f[0] = FPU_MUL_S(f[5], f[5]);
        f[1] = FPU_ADD_S(f[3], f[1]);
        const bool forward = slideCondition(ctx, FPU_C_OLT_S(f[8], f[1]));
        f[12] = FPU_ADD_S(f[2], f[0]);
        if (forward)
        {
            if (slideCondition(ctx, FPU_C_OLE_S(f[12], f[1])))
            {
                f[0] = FPU_SUB_S(f[7], f[6]);
                f[1] = FPU_SUB_S(f[4], f[5]);
                SWC1(sp, f[0]);
                SWC1(sp + 4, f[1]);
            }
            else
            {
                f[1] = divS(f[1], f[12], ctx->fcr31);
                f[0] = FPU_MUL_S(f[1], f[5]);
                f[1] = FPU_MUL_S(f[1], f[6]);
                f[0] = FPU_SUB_S(f[4], f[0]);
                f[1] = FPU_SUB_S(f[7], f[1]);
                SWC1(sp + 4, f[0]);
                SWC1(sp, f[1]);
            }
        }
        f[1] = LWC1(sp);
        f[0] = LWC1(sp + 4);
        f[1] = FPU_MUL_S(f[1], f[1]);
        f[0] = FPU_MUL_S(f[0], f[0]);
        f[20] = FPU_ADD_S(f[1], f[0]);
        f[0] = f[20];
        if (GPR_U64(ctx, 16) && slideCondition(ctx, FPU_C_OLT_S(f[20], f[13])))
        {
#if TS_XBOX60_QA
            ++wallWork.normals;
#endif
            f[3] = FPU_SQRT_S(f[12]);
            const bool valid = slideCondition(ctx, FPU_C_EQ_S(f[3], f[3]));
            f[0] = LWC1(sp + 0x10);
            if (!valid)
            {
                if (!guestCall(G_PASS, 0x2d8398u, 0x27cc8cu, 0x27cc94u)) return;
                f[3] = f[0];
                f[0] = LWC1(sp + 0x10);
            }
            f[1] = LWC1(sp + 0x14);
            f[0] = FPU_NEG_S(f[0]);
            f[1] = divS(f[1], f[3], ctx->fcr31);
            f[0] = divS(f[0], f[3], ctx->fcr31);
            SWC1(GPR_U32(ctx, 16), f[1]);
            SWC1(GPR_U32(ctx, 16) + 4, f[0]);
            f[0] = f[20];
        }
    }
    SET_GPR_U64(ctx, 31, READ64(sp + 0x30));
    SET_GPR_U64(ctx, 16, READ64(sp + 0x20));
    f[20] = LWC1(sp + 0x40);
    SET_GPR_S32(ctx, 29, int32_t(sp + 0x50));
    ctx->pc = GPR_U32(ctx, 31);
}

// Build the same six scratch words, including swaps for equal endpoints.
// The ordered comparisons below leave the exact delay-slot loads in f0
// and f1 even when an early axis rejects the wall.
TS_INL bool wallOverlaps(G_ARGS, uint32_t sp, uint32_t wall, bool &moving)
{
    auto &f = ctx->f;
    const uint32_t delta = GPR_U32(ctx, 19);
    const uint32_t from = GPR_U32(ctx, 17);
    const uint32_t swept = GPR_U32(ctx, 18);
    const float x0 = LWC1(wall + 4), x1 = LWC1(wall + 0x14);
    const bool xForward = FPU_C_OLT_S(x0, x1);
    SWC1(sp + 0x30, xForward ? x0 : x1);
    SWC1(sp + 0x3c, LWC1(wall + (xForward ? 0x14 : 4)));
    SWC1(sp + 0x34, LWC1(wall + 8));
    SWC1(sp + 0x40, LWC1(wall + 0x10));
    const float z0 = LWC1(wall + 0xc), z1 = LWC1(wall + 0x1c);
    const bool zForward = FPU_C_OLT_S(z0, z1);
    SWC1(sp + 0x38, zForward ? z0 : z1);
    SWC1(sp + 0x44, LWC1(wall + (zForward ? 0x1c : 0xc)));
    moving = !FPU_C_EQ_S(LWC1(delta), 0.f) || !FPU_C_EQ_S(LWC1(delta + 4), 0.f);
    if (moving)
    {
#if TS_XBOX60_QA
        ++wallWork.moving;
#endif
        f[1] = LWC1(swept + 12);
        f[0] = LWC1(sp + 0x30);
        bool hit = FPU_C_OLT_S(f[0], f[1]);
        f[0] = LWC1(sp + 0x3c);
        if (!hit) return slideCondition(ctx, false);
        f[1] = LWC1(swept);
        hit = FPU_C_OLT_S(f[1], f[0]);
        f[0] = LWC1(sp + 0x34);
        if (!hit) return slideCondition(ctx, false);
        f[1] = LWC1(swept + 16);
        hit = FPU_C_OLT_S(f[0], f[1]);
        f[0] = LWC1(sp + 0x40);
        if (!hit) return slideCondition(ctx, false);
        f[1] = LWC1(swept + 4);
        hit = FPU_C_OLT_S(f[1], f[0]);
        f[0] = LWC1(sp + 0x38);
        if (!hit) return slideCondition(ctx, false);
        f[1] = LWC1(swept + 20);
        hit = FPU_C_OLT_S(f[0], f[1]);
        f[0] = LWC1(sp + 0x44);
        if (!hit) return slideCondition(ctx, false);
        f[1] = LWC1(swept + 8);
        f[14] = f[22];
        return slideCondition(ctx, FPU_C_OLT_S(f[1], f[0]));
    }

#if TS_XBOX60_QA
    ++wallWork.still;
#endif
    f[1] = LWC1(sp + 0x30);
    f[2] = LWC1(from);
    bool hit = FPU_C_OLT_S(f[1], FPU_ADD_S(f[2], f[22]));
    f[0] = LWC1(sp + 0x3c);
    if (!hit) return slideCondition(ctx, false);
    hit = FPU_C_OLT_S(FPU_SUB_S(f[2], f[22]), f[0]);
    f[1] = LWC1(sp + 0x34);
    if (!hit) return slideCondition(ctx, false);
    f[2] = LWC1(from + 4);
    hit = FPU_C_OLT_S(f[1], FPU_ADD_S(f[2], f[23]));
    f[0] = LWC1(sp + 0x40);
    if (!hit) return slideCondition(ctx, false);
    hit = FPU_C_OLT_S(f[2], f[0]);
    f[1] = LWC1(sp + 0x38);
    if (!hit) return slideCondition(ctx, false);
    f[2] = LWC1(from + 8);
    hit = FPU_C_OLT_S(f[1], FPU_ADD_S(f[2], f[22]));
    f[0] = LWC1(sp + 0x44);
    if (!hit) return slideCondition(ctx, false);
    f[1] = FPU_SUB_S(f[2], f[22]);
    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 16));
    return slideCondition(ctx, FPU_C_OLT_S(f[1], f[0]));
}

// The line query supplies a time of impact and a contact vector. The
// minimum distance and the earliest hit can come from different walls.
inline bool wallContact(G_ARGS, uint32_t sp, uint32_t wall, bool moving)
{
    auto &f = ctx->f;
    if (moving)
    {
#if TS_XBOX60_QA
        ++wallWork.line;
#endif
        const uint32_t from = GPR_U32(ctx, 17), delta = GPR_U32(ctx, 19);
        f[0] = LWC1(wall + 0x1c);
        f[12] = LWC1(from);
        SET_GPR_S32(ctx, 4, int32_t(sp + 0x50));
        SWC1(sp, f[0]);
        f[13] = LWC1(from + 8);
        f[15] = LWC1(delta);
        f[16] = LWC1(delta + 4);
        f[17] = LWC1(wall + 4);
        f[18] = LWC1(wall + 0xc);
        f[19] = LWC1(wall + 0x14);
        if (!guestCall(G_PASS, 0x209150u, 0x27cf5cu, 0x27cf64u)) return false;
        f[20] = f[0];
        SET_GPR_U32(ctx, 1, 0x3f800000u);
        f[0] = 1.f;
        SET_GPR_U64(ctx, 5, GPR_U64(ctx, 16));
        if (!slideCondition(ctx, FPU_C_OLT_S(f[0], f[20])))
        {
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
            if (!slideCondition(ctx, FPU_C_OLT_S(f[20], f[24]))) return true;
            f[12] = f[23];
            SET_GPR_S32(ctx, 6, int32_t(sp + 0x70));
            f[13] = f[21];
            f[24] = f[20];
            if (!guestCall(G_PASS, 0x27cb68u, 0x27cfccu, 0x27cfd4u)) return false;
            f[2] = f[0];
            f[1] = LWC1(sp + 0x54);
            f[0] = LWC1(sp + 0x50);
            const bool closer = slideCondition(ctx, FPU_C_OLT_S(f[2], f[21]));
            SWC1(sp + 0x14, f[1]);
            SWC1(sp + 0x10, f[0]);
            if (!closer) return true;
            f[1] = LWC1(sp + 0x70);
            f[21] = f[2];
            f[0] = LWC1(sp + 0x74);
            SWC1(sp + 0x20, f[1]);
            SWC1(sp + 0x24, f[0]);
            return true;
        }
    }

    const uint32_t normal = sp + (moving ? 0x60 : 0x50);
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
    f[12] = f[23];
    SET_GPR_S32(ctx, 6, int32_t(normal));
    f[13] = f[21];
    if (moving)
    {
        if (!guestCall(G_PASS, 0x27cb68u, 0x27cf8cu, 0x27cf94u)) return false;
    }
    else if (!guestCall(G_PASS, 0x27cb68u, 0x27ce98u, 0x27cea0u)) return false;
    const bool closer = slideCondition(ctx, FPU_C_OLT_S(f[0], f[21]));
    f[1] = LWC1(normal);
    if (closer)
    {
        f[21] = f[0];
        f[0] = LWC1(normal + 4);
        SWC1(sp + 0x20, f[1]);
        SWC1(sp + 0x24, f[0]);
    }
    return true;
}

void nativeTestWalls(G_ARGS)
{
#if TS_XBOX60_QA
    struct Timer
    {
        uint64_t start = __builtin_ia32_rdtsc();
        ~Timer() { wallWork.cycles += __builtin_ia32_rdtsc() - start; }
    } timer;
    ++wallWork.lists;
#endif
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29) - 0x160;
    SET_GPR_S32(ctx, 29, int32_t(sp));
    WRITE64(sp + 0x110, GPR_U64(ctx, 30));
    WRITE64(sp + 0x100, GPR_U64(ctx, 23));
    SET_GPR_U64(ctx, 30, GPR_U64(ctx, 5));
    WRITE64(sp + 0xf0, GPR_U64(ctx, 22));
    SET_GPR_U64(ctx, 23, GPR_U64(ctx, 9));
    WRITE64(sp + 0xe0, GPR_U64(ctx, 21));
    WRITE64(sp + 0xc0, GPR_U64(ctx, 19));
    SET_GPR_U64(ctx, 21, GPR_U64(ctx, 10));
    WRITE64(sp + 0xb0, GPR_U64(ctx, 18));
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 8));
    WRITE64(sp + 0xa0, GPR_U64(ctx, 17));
    SET_GPR_U64(ctx, 18, GPR_U64(ctx, 6));
    SWC1(sp + 0x150, f[24]);
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 7));
    SWC1(sp + 0x148, f[23]);
    SWC1(sp + 0x140, f[22]);
    f[23] = f[13];
    SWC1(sp + 0x138, f[21]);
    f[22] = f[12];
    WRITE64(sp + 0x120, GPR_U64(ctx, 31));
    f[21] = FPU_MUL_S(f[22], f[22]);
    WRITE64(sp + 0xd0, GPR_U64(ctx, 20));
    SWC1(sp + 0x130, f[20]);
    WRITE64(sp + 0x90, GPR_U64(ctx, 16));
    uint32_t wall = READ32(GPR_U32(ctx, 4));
    SET_GPR_S32(ctx, 16, int32_t(wall));
    WRITE32(sp + 0x80, GPR_U32(ctx, 11));
    SET_GPR_U32(ctx, 1, 0x3f800000u);
    f[24] = 1.f;
    SET_GPR_S32(ctx, 22, int32_t(READ32(sp + 0x160)));
    if (wall)
    {
        SET_GPR_U64(ctx, 20, GPR_U64(ctx, 4));
        uint32_t flags = READ16(wall);
        for (;;)
        {
#if TS_XBOX60_QA
            ++wallWork.walls;
#endif
            const uint32_t enabled = flags & GPR_U32(ctx, 30);
            SET_GPR_ZE32(ctx, 2, enabled);
            if (!flags || enabled)
            {
                bool moving;
                if (wallOverlaps(G_PASS, sp, wall, moving) && !wallContact(G_PASS, sp, wall, moving))
                    return;
            }
#if TS_XBOX60_QA
            else ++wallWork.masked;
#endif
            const uint32_t next = GPR_U32(ctx, 20) + 4;
            SET_GPR_S32(ctx, 20, int32_t(next));
            wall = READ32(next);
            SET_GPR_S32(ctx, 16, int32_t(wall));
            if (!wall) break;
            flags = READ16(wall);
            SET_GPR_ZE32(ctx, 2, flags);
            if (loopCheckpoint(ctx, runtime, 0x27cd68u)) return;
        }
    }

    if (GPR_U64(ctx, 23)) SWC1(GPR_U32(ctx, 23), f[24]);
    f[0] = LWC1(sp + 0x10);
    if (GPR_U64(ctx, 21))
    {
        f[1] = LWC1(sp + 0x14);
        SWC1(GPR_U32(ctx, 21), f[0]);
        SWC1(GPR_U32(ctx, 21) + 4, f[1]);
    }
    SET_GPR_S32(ctx, 2, int32_t(READ32(sp + 0x80)));
    if (GPR_U64(ctx, 2))
    {
        f[0] = FPU_SQRT_S(f[21]);
        if (!slideCondition(ctx, FPU_C_EQ_S(f[0], f[0])))
        {
            f[12] = f[21];
            if (!guestCall(G_PASS, 0x2d8398u, 0x27d058u, 0x27d060u)) return;
            SET_GPR_S32(ctx, 2, int32_t(READ32(sp + 0x80)));
        }
        SWC1(GPR_U32(ctx, 2), f[0]);
    }
    f[0] = LWC1(sp + 0x20);
    if (GPR_U64(ctx, 22))
    {
        f[1] = LWC1(sp + 0x24);
        SWC1(GPR_U32(ctx, 22), f[0]);
        SWC1(GPR_U32(ctx, 22) + 4, f[1]);
    }
    SET_GPR_U64(ctx, 31, READ64(sp + 0x120));
    SET_GPR_U64(ctx, 30, READ64(sp + 0x110));
    for (unsigned i = 0; i < 8; ++i)
        SET_GPR_U64(ctx, 23 - i, READ64(sp + 0x100 - 16 * i));
    for (unsigned i = 0; i < 5; ++i)
        f[24 - i] = LWC1(sp + 0x150 - 8 * i);
    SET_GPR_S32(ctx, 29, int32_t(sp + 0x160));
    ctx->pc = GPR_U32(ctx, 31);
}

void setupWallDistance(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    R5900Context *ctx = &c;
    constexpr uint32_t from = kScratch, wall = kScratch + 0x40;
    static unsigned index = 0;
    const unsigned k = index++ % 96;
    SET_GPR_U32(ctx, 4, from);
    SET_GPR_U32(ctx, 5, wall);
    SET_GPR_U32(ctx, 6, (k & 8) ? 0 : kScratch + 0x80);
    writeTestWord(rdram, from, nearFloat(rng, 0.f, 5.f));
    writeTestWord(rdram, from + 8, bitsOf(float(int(k % 7) - 3)));
    writeTestWord(rdram, wall + 4, bitsOf(-2.f));
    writeTestWord(rdram, wall + 0xc, bitsOf(0.f));
    writeTestWord(rdram, wall + 0x14, bitsOf(k % 12 ? 2.f : -2.f));
    writeTestWord(rdram, wall + 0x1c, bitsOf((k & 4) ? 0.f : 1.f));
    c.f[13] = (k & 16) ? 0.25f : 16.f;
}

void setupWallList(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    R5900Context *ctx = &c;
    constexpr uint32_t list = kScratch, bounds = list + 0x40, from = list + 0x60;
    constexpr uint32_t delta = list + 0x80, out = list + 0xa0, sp = kScratch + kScratchBytes - 0x20;
    static unsigned index = 0;
    const unsigned k = index++ % 96;
    const bool moving = k & 1;
    const uint32_t count = (k / 2) % 8;
    SET_GPR_U32(ctx, 4, list);
    SET_GPR_U32(ctx, 5, (k & 16) ? 0x1u : 0xffffu);
    SET_GPR_U32(ctx, 6, bounds);
    SET_GPR_U32(ctx, 7, from);
    SET_GPR_U32(ctx, 8, delta);
    SET_GPR_U32(ctx, 9, (k & 2) ? 0 : out);
    SET_GPR_U32(ctx, 10, (k & 4) ? 0 : out + 4);
    SET_GPR_U32(ctx, 11, (k & 8) ? 0 : out + 12);
    SET_GPR_U32(ctx, 29, sp);
    writeTestWord(rdram, sp, (k & 32) ? 0 : out + 16);
    c.f[12] = 0.75f;
    c.f[13] = 2.f;
    for (unsigned i = 0; i < 3; ++i)
    {
        writeTestWord(rdram, bounds + 4 * i, bitsOf(-1.f));
        writeTestWord(rdram, bounds + 12 + 4 * i, bitsOf(3.f));
        writeTestWord(rdram, from + 4 * i, bitsOf(0.f));
    }
    writeTestWord(rdram, delta, bitsOf(moving && k % 3 ? 1.f : 0.f));
    writeTestWord(rdram, delta + 4, bitsOf(moving ? 2.f : -0.f));
    for (unsigned i = 0; i < count; ++i)
    {
        const uint32_t wall = list + 0x100 + i * 0x20;
        writeTestWord(rdram, list + i * 4, wall);
        writeTestWord(rdram, wall, i % 3);
        const float z = i ? floatOf(nearFloat(rng, 0.f, 5.f)) : 0.5f;
        const float x = (k & 32) ? 2.f : -2.f;
        writeTestWord(rdram, wall + 4, bitsOf(x));
        writeTestWord(rdram, wall + 8, bitsOf(i == 3 ? 3.f : -1.f));
        writeTestWord(rdram, wall + 0xc, bitsOf(z));
        writeTestWord(rdram, wall + 0x10, bitsOf(5.f));
        writeTestWord(rdram, wall + 0x14, bitsOf(-x));
        writeTestWord(rdram, wall + 0x1c, bitsOf(i & 1 ? -z : z));
    }
    writeTestWord(rdram, list + count * 4, 0);
}
