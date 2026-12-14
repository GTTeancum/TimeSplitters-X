// The collision code asks for the highest floor below the sample.
// Keep the room table and both object lists live. A polygon query can
// return through the dispatcher at any iteration.
#if TS_XBOX60_QA
struct FloorWork
{
    uint32_t searches, rooms, props, polygons, higher, selected;
    uint64_t cycles;
} floorWork{};
void reportFloor(XboxReportLine &line)
{
    static FloorWork prev{};
    const auto &f = floorWork;
    line.add(" search=%u rooms=%u props=%u lists=%u higher=%u chosen=%u searchK=%u",
             f.searches - prev.searches, f.rooms - prev.rooms, f.props - prev.props,
             f.polygons - prev.polygons, f.higher - prev.higher, f.selected - prev.selected,
             unsigned((f.cycles - prev.cycles) / 1000));
    prev = f;
}
[[maybe_unused]] const bool floorReport = xboxRegisterReportLine("[TS:floor]", &reportFloor);
#endif

constexpr uint32_t kFloorProps[2] = {0x01fd2f60u, 0x01fd3410u};

// propFindFloorHeightRoom (0x2714e0). Keep the loop index and current
// pointer local across rejects. A nonmatching room can still contain
// a shared type-0x100 surface.
void nativePropFloor(G_ARGS)
{
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29) - 0xc0;
    SET_GPR_S32(ctx, 29, int32_t(sp));
    SWC1(sp + 0xb0, f[20]);
    WRITE64(sp + 0x90, GPR_U64(ctx, 30));
    for (unsigned i = 0; i < 8; ++i)
        WRITE64(sp + 0x80 - 16 * i, GPR_U64(ctx, 23 - i));
    WRITE64(sp + 0xa0, GPR_U64(ctx, 31));
    SET_GPR_U32(ctx, 30, 0);
    SET_GPR_U32(ctx, 23, 0);
    SET_GPR_U64(ctx, 22, GPR_U64(ctx, 4));
    SET_GPR_U64(ctx, 21, GPR_U64(ctx, 5));
    SET_GPR_U32(ctx, 3, 0);
    f[20] = LWC1(0x3af93cu);
    WRITE32(sp + 4, GPR_U32(ctx, 6));
    WRITE32(sp + 8, GPR_U32(ctx, 7));

    for (unsigned pass = 0; pass != 2; ++pass)
    {
        const uint32_t base = kFloorProps[pass];
        const int32_t count = int32_t(READ32(GPR_U32(ctx, 28) - 0x4708 + 4 * pass));
        SET_GPR_S32(ctx, 18, count);
        SET_GPR_U32(ctx, 20, base);
        SET_GPR_U32(ctx, 19, pass + 1);
        SET_GPR_U32(ctx, 17, 0);
        uint32_t item = 0;
        for (int32_t i = 0; i < count;)
        {
#if TS_XBOX60_QA
            ++floorWork.props;
#endif
            item = READ32(base + 4u * i);
            if (item && (READ32(item + 0x10) & 0x20u))
            {
                uint64_t value = LW(item + 0xc);
                SET_GPR_U32(ctx, 3, 0x100);
                const bool sameRoom = value == GPR_U64(ctx, 22);
                if (!sameRoom) value = LW(item + 8);
                if (sameRoom || value == 0x100u)
                {
                    const uint32_t surfaces = READ32(item + 0x1e0);
                    SET_GPR_S32(ctx, 4, int32_t(surfaces));
                    SET_GPR_U32(ctx, 5, 0);
                    if (surfaces)
                    {
#if TS_XBOX60_QA
                        ++floorWork.polygons;
#endif
                        SET_GPR_U64(ctx, 2, value);
                        SET_GPR_U32(ctx, 17, uint32_t(i));
                        SET_GPR_S32(ctx, 16, int32_t(item));
                        SET_GPR_U64(ctx, 6, GPR_U64(ctx, 21));
                        SET_GPR_U64(ctx, 7, GPR_U64(ctx, 29));
                        if (!guestCall(G_PASS, 0x27c578u, 0x2715b0u, 0x2715b8u)) return;
                        if (slideCondition(ctx, FPU_C_OLT_S(f[20], f[0])))
                        {
#if TS_XBOX60_QA
                            ++floorWork.higher;
#endif
                            SET_GPR_U64(ctx, 30, LW(sp));
                            f[20] = f[0];
                            SET_GPR_U64(ctx, 23, GPR_U64(ctx, 16));
                        }
                    }
                }
            }
            if (++i < count && runtime->eeCheckpointDue())
            {
                SET_GPR_S32(ctx, 16, int32_t(item));
                SET_GPR_U32(ctx, 17, uint32_t(i));
                SET_GPR_S32(ctx, 2, int32_t(uint32_t(i) << 2));
                ctx->pc = 0x271568u;
                return;
            }
        }
        if (count > 0)
        {
            SET_GPR_S32(ctx, 16, int32_t(item));
            SET_GPR_S32(ctx, 17, count);
        }
        SET_GPR_U32(ctx, 3, pass + 1);
        SET_GPR_U64(ctx, 2, LW(sp + 4));
        if (!pass && loopCheckpoint(ctx, runtime, 0x271538u)) return;
    }
    if (GPR_U64(ctx, 2)) WRITE32(GPR_U32(ctx, 2), GPR_U32(ctx, 30));
    SET_GPR_U64(ctx, 3, LW(sp + 8));
    if (GPR_U64(ctx, 3)) WRITE32(GPR_U32(ctx, 3), GPR_U32(ctx, 23));
    f[0] = f[20];
    SET_GPR_U64(ctx, 31, READ64(sp + 0xa0));
    SET_GPR_U64(ctx, 30, READ64(sp + 0x90));
    for (unsigned i = 0; i < 8; ++i)
        SET_GPR_U64(ctx, 23 - i, READ64(sp + 0x80 - 16 * i));
    f[20] = LWC1(sp + 0xb0);
    SET_GPR_S32(ctx, 29, int32_t(sp + 0xc0));
    ctx->pc = GPR_U32(ctx, 31);
}

// moveFindFloorRoom (0x27c798). Static geometry wins equal heights.
void nativeRoomFloor(G_ARGS)
{
#if TS_XBOX60_QA
    ++floorWork.rooms;
#endif
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29) - 0x70;
    SET_GPR_S32(ctx, 29, int32_t(sp));
    for (unsigned i = 0; i < 4; ++i)
        WRITE64(sp + 0x10 + 16 * i, GPR_U64(ctx, 16 + i));
    SWC1(sp + 0x60, f[20]);
    WRITE64(sp + 0x50, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 4));
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 6));
    SET_GPR_U64(ctx, 18, GPR_U64(ctx, 7));
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 5));
    if (!guestCall(G_PASS, 0x2575f0u, 0x27c7c0u, 0x27c7c8u)) return;
    const uint32_t rooms = READ32(GPR_U32(ctx, 28) - 0x5d90);
    WRITE32(sp, 0);
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 2));
    const uint32_t entry = rooms + (GPR_U32(ctx, 16) << 2);
    SET_GPR_S32(ctx, 3, int32_t(entry));
    SET_GPR_U64(ctx, 6, GPR_U64(ctx, 17));
    const uint32_t room = READ32(entry);
    SET_GPR_U64(ctx, 7, GPR_U64(ctx, 29));
    SET_GPR_U64(ctx, 2, LW(room + 0x20));
    SET_GPR_ZE32(ctx, 5, READ16(GPR_U32(ctx, 2) + 0x124));
    if (!guestCall(G_PASS, 0x27c578u, 0x27c7ecu, 0x27c7f4u)) return;
    f[20] = f[0];
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 17));
    SET_GPR_U64(ctx, 6, GPR_U64(ctx, 29) | 4u);
    SET_GPR_U64(ctx, 7, GPR_U64(ctx, 29) | 8u);
    if (!guestCall(G_PASS, 0x2714e0u, 0x27c804u, 0x27c80cu)) return;
    const bool higher = slideCondition(ctx, FPU_C_OLT_S(f[20], f[0]));
    SET_GPR_U64(ctx, 2, LW(sp + 4));
    if (higher)
    {
#if TS_XBOX60_QA
        ++floorWork.selected;
#endif
        f[20] = f[0];
        WRITE32(sp, GPR_U32(ctx, 2));
        if (GPR_U64(ctx, 18))
        {
            SET_GPR_U64(ctx, 2, LW(sp + 8));
            WRITE32(GPR_U32(ctx, 18), GPR_U32(ctx, 2));
        }
    }
    else if (GPR_U64(ctx, 18))
        WRITE32(GPR_U32(ctx, 18), 0);
    SET_GPR_U64(ctx, 2, LW(sp));
    if (GPR_U64(ctx, 19)) WRITE32(GPR_U32(ctx, 19), GPR_U32(ctx, 2));
    f[0] = f[20];
    SET_GPR_U64(ctx, 31, READ64(sp + 0x50));
    for (unsigned i = 0; i < 4; ++i)
        SET_GPR_U64(ctx, 19 - i, READ64(sp + 0x40 - 16 * i));
    f[20] = LWC1(sp + 0x60);
    SET_GPR_S32(ctx, 29, int32_t(sp + 0x70));
    ctx->pc = GPR_U32(ctx, 31);
}

// moveFindFloor (0x27c9f0). The caller's room result list holds 20 IDs.
void nativeFindFloor(G_ARGS)
{
#if TS_XBOX60_QA
    struct Timer
    {
        uint64_t start = __builtin_ia32_rdtsc();
        ~Timer() { floorWork.cycles += __builtin_ia32_rdtsc() - start; }
    } timer;
    ++floorWork.searches;
#endif
    auto &f = ctx->f;
    const uint32_t sp = GPR_U32(ctx, 29) - 0x150;
    SET_GPR_S32(ctx, 29, int32_t(sp));
    SET_GPR_U32(ctx, 2, 0x3b0000u);
    WRITE64(sp + 0x120, GPR_U64(ctx, 30));
    for (unsigned i = 0; i < 8; ++i)
        WRITE64(sp + 0x110 - 16 * i, GPR_U64(ctx, 23 - i));
    SWC1(sp + 0x148, f[21]);
    SWC1(sp + 0x140, f[20]);
    WRITE64(sp + 0x130, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 30, GPR_U64(ctx, 5));
    SET_GPR_U64(ctx, 23, GPR_U64(ctx, 6));
    SET_GPR_U32(ctx, 6, 20);
    SET_GPR_S32(ctx, 21, int32_t(sp + 0x30));
    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 21));
    SET_GPR_U32(ctx, 22, 0);
    SET_GPR_U32(ctx, 17, 0);
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 4));
    SET_GPR_S32(ctx, 4, int32_t(sp + 0x10));
    SET_GPR_U32(ctx, 20, 0);
    f[20] = f[12];
    f[21] = LWC1(0x3af9ccu);
    const uint32_t from = GPR_U32(ctx, 16);
    f[0] = LWC1(from);
    f[1] = LWC1(from + 8);
    f[5] = LWC1(from + 4);
    f[2] = FPU_ADD_S(f[0], f[13]);
    f[4] = FPU_ADD_S(f[1], f[13]);
    f[3] = FPU_ADD_S(f[5], f[20]);
    SWC1(sp + 0x14, f[5]);
    f[0] = FPU_SUB_S(f[0], f[13]);
    SWC1(sp + 0x1c, f[2]);
    f[1] = FPU_SUB_S(f[1], f[13]);
    SWC1(sp + 0x24, f[4]);
    SWC1(sp + 0x20, f[3]);
    SWC1(sp + 0x10, f[0]);
    SWC1(sp + 0x18, f[1]);
    if (!guestCall(G_PASS, 0x2571c8u, 0x27ca8cu, 0x27ca94u)) return;
    f[0] = LWC1(from + 4);
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 2));
    f[2] = LWC1(from + 8);
    f[0] = FPU_ADD_S(f[0], f[20]);
    f[1] = LWC1(from);
    SWC1(sp + 8, f[2]);
    SWC1(sp, f[1]);
    SWC1(sp + 4, f[0]);
    if (GPR_S64(ctx, 19) > 0)
    {
        SET_GPR_S32(ctx, 18, int32_t(sp + 0x90));
        SET_GPR_S32(ctx, 16, int32_t(sp + 0x94));
        WRITE32(sp + 0x90, 0);
        for (;;)
        {
            WRITE32(sp + 0x94, 0);
            const uint32_t room = GPR_U32(ctx, 21) + (GPR_U32(ctx, 17) << 2);
            SET_GPR_S32(ctx, 2, int32_t(room));
            SET_GPR_U64(ctx, 5, GPR_U64(ctx, 29));
            SET_GPR_U64(ctx, 6, GPR_U64(ctx, 18));
            SET_GPR_U64(ctx, 4, LW(room));
            SET_GPR_U64(ctx, 7, GPR_U64(ctx, 16));
            if (!guestCall(G_PASS, 0x27c798u, 0x27cae0u, 0x27cae8u)) return;
            const bool higher = slideCondition(ctx, FPU_C_OLT_S(f[21], f[0]));
            SET_GPR_U64(ctx, 17, addiu(GPR_U64(ctx, 17), 1));
            if (higher)
            {
                SET_GPR_U64(ctx, 20, LW(sp + 0x90));
                f[21] = f[0];
                SET_GPR_U64(ctx, 22, LW(sp + 0x94));
            }
            const bool more = GPR_S64(ctx, 17) < GPR_S64(ctx, 19);
            SET_GPR_U32(ctx, 2, unsigned(more));
            if (!more) break;
            WRITE32(sp + 0x90, 0);
            if (loopCheckpoint(ctx, runtime, 0x27cac8u)) return;
        }
    }
    if (GPR_U64(ctx, 30)) WRITE32(GPR_U32(ctx, 30), GPR_U32(ctx, 20));
    if (GPR_U64(ctx, 23)) WRITE32(GPR_U32(ctx, 23), GPR_U32(ctx, 22));
    SET_GPR_S32(ctx, 1, int32_t(0xbf800000u));
    f[0] = GPR_U64(ctx, 20) ? f[21] : -1.f;
    SET_GPR_U64(ctx, 31, READ64(sp + 0x130));
    SET_GPR_U64(ctx, 30, READ64(sp + 0x120));
    for (unsigned i = 0; i < 8; ++i)
        SET_GPR_U64(ctx, 23 - i, READ64(sp + 0x110 - 16 * i));
    f[21] = LWC1(sp + 0x148);
    f[20] = LWC1(sp + 0x140);
    SET_GPR_S32(ctx, 29, int32_t(sp + 0x150));
    ctx->pc = GPR_U32(ctx, 31);
}

constexpr SavedRegion kFloorGlobals[] = {
    {kRoomCountAddress, 4}, {kRoomBoxesAddress, 4}, {kRoomTableAddress, 4}, {kRoomArrayAddress, 4},
    {kPropCountsAddress, 8}, {kFloorProps[0], 16}, {kFloorProps[1], 16}, {kErrnoAddress, 4},
};
constexpr unsigned kFloorRegions = sizeof(kFloorGlobals) / sizeof(kFloorGlobals[0]);
static_assert(regionBytes(kFloorGlobals, kFloorRegions) <= kExtraBytesMax);

template<bool search>
void setupFloorSearch(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    R5900Context *ctx = &c;
    static unsigned sample = 0;
    const unsigned k = sample++ % 96;
    constexpr uint32_t point = kScratch, boxes = point + 0x200, table = point + 0x300;
    constexpr uint32_t rooms = point + 0x400, room = point + 0x480, inst = point + 0x500;
    constexpr uint32_t lists = point + 0x700, polygons = point + 0x780;
    auto put = [&](uint32_t address, uint32_t value) { writeTestWord(rdram, address, value); };
    put(kRoomCountAddress, k % 4);
    put(kRoomBoxesAddress, boxes);
    put(kRoomTableAddress, table);
    put(kRoomArrayAddress, rooms);
    put(room + 0x20, inst);
    put(inst + 0x124, 0xffff);
    for (unsigned i = 1; i <= 3; ++i)
    {
        put(rooms + i * 4, room);
        put(table + i * 44 + 8, lists + 8 * (i - 1));
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            put(boxes + 48 * i + axis * 4, bitsOf(-3.f));
            put(boxes + 48 * i + 12 + axis * 4, bitsOf(3.f));
        }
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        const uint32_t poly = polygons + i * 0x40;
        put(lists + 8 * i, (k + i) % 9 ? poly : 0);
        put(lists + 8 * i + 4, 0);
        put(poly, 4);
        put(poly + 4, 0);
        const float y = k & 16 ? 0.5f : float(i) * 0.5f;
        for (unsigned v = 0; v < 4; ++v)
        {
            put(poly + 8 + v * 12, bitsOf(v == 1 || v == 2 ? 2.f : -2.f));
            put(poly + 12 + v * 12, bitsOf(y));
            put(poly + 16 + v * 12, bitsOf(v < 2 ? -2.f : 2.f));
        }
        const uint32_t prop = point + 0x900 + 0x200 * i;
        put(prop + 8, i == 2 ? 0x100 : 4);
        put(prop + 0xc, i + 1);
        put(prop + 0x10, (k + i) % 7 ? 0x20 : 0);
        put(prop + 0x1e0, (k + i) % 6 ? lists + 8 * (3 - i) : 0);
        put(kFloorProps[0] + 4 * i, i == 1 ? 0 : prop);
        put(kFloorProps[1] + 4 * (3 - i), i == 0 ? 0 : prop);
    }
    put(kPropCountsAddress, (k / 4) % 5);
    put(kPropCountsAddress + 4, (k / 5) % 5);
    put(point, nearFloat(rng, 0.f, 2.5f));
    put(point + 4, bitsOf(search ? 0.f : 2.f));
    put(point + 8, nearFloat(rng, 0.f, 2.5f));
    const uint32_t surface = k & 4 ? point + 0x30 : 0;
    const uint32_t object = k & 8 ? point + 0x34 : 0;
    SET_GPR_U32(ctx, 28, kGameGp);
    SET_GPR_U32(ctx, 4, search ? point : 1 + k % 3);
    SET_GPR_U32(ctx, 5, search ? surface : point);
    SET_GPR_U32(ctx, 6, search ? object : surface);
    if (!search) SET_GPR_U32(ctx, 7, object);
    c.f[12] = 2.f;
    c.f[13] = 0.5f;
}
