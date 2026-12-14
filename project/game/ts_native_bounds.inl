// The three room lists share the same 48-byte table. Each half is six
// floats (minimum XYZ followed by maximum XYZ). Keep their vertical
// predicates separate, including the floor search's one-sided check.
enum class RoomBounds { Floor, FloorXZ, Wall };

#if TS_XBOX60_QA
struct BoundsWork
{
    uint32_t calls[3], rooms, accepted, limited, stopped, slow;
    uint64_t cycles;
} boundsWork{};

void reportBounds(XboxReportLine &line)
{
    static BoundsWork old{};
    const auto &b = boundsWork;
    line.add(" floor=%u xz=%u wall=%u rooms=%u accepted=%u limited=%u stopped=%u slow=%u scanK=%u",
             b.calls[0] - old.calls[0], b.calls[1] - old.calls[1], b.calls[2] - old.calls[2],
             b.rooms - old.rooms, b.accepted - old.accepted, b.limited - old.limited,
             b.stopped - old.stopped, b.slow - old.slow, unsigned((b.cycles - old.cycles) / 1000));
    old = b;
}
[[maybe_unused]] const bool boundsReport = xboxRegisterReportLine("[TS:bounds]", &reportBounds);
#endif

template<RoomBounds mode>
void nativeRoomBounds(G_ARGS)
{
    constexpr bool wall = mode == RoomBounds::Wall;
    constexpr bool floor = mode == RoomBounds::Floor;
    constexpr uint32_t head = wall ? 0x2572d0u : floor ? 0x2570f0u : 0x2571e8u;
    constexpr auto original = wall ? &bgWallBBIntersection_0x2572b0 :
                              floor ? &bgFloorBBIntersection_0x2570d0 : &bgFloorBBIntersectionXZ_0x2571c8;
#if PS2X_WRITE_JOURNAL || TS_NATIVE_INPLACE || PS2X_STRICT_RETURN_DIAGNOSTICS
    original(G_PASS);
#else
    const uint32_t gp = GPR_U32(ctx, 28), query = GPR_U32(ctx, 4), out = GPR_U32(ctx, 5);
    const uint32_t countAddr = gp - 0x5d9c, tableAddr = gp - 0x5dcc;
    if (!Ps2XboxInRam<uint32_t>(countAddr) || !Ps2XboxInRam<uint32_t>(tableAddr))
        return original(G_PASS);
    const int32_t count = int32_t(READ32(countAddr));
    if (count <= 0)
    {
        SET_GPR_S32(ctx, 9, count);
        SET_GPR_U32(ctx, 11, 0);
        SET_GPR_U32(ctx, 3, 0);
        SET_GPR_U32(ctx, 8, 0);
        SET_GPR_U32(ctx, 2, 0);
        ctx->pc = GPR_U32(ctx, 31);
        return;
    }
    const uint32_t table = READ32(tableAddr);
    const uint64_t capacity = GPR_U64(ctx, 6);
    // A zero limit never compares equal after the first increment.
    const uint32_t n = uint32_t(count);
    const uint32_t outBytes = (capacity && capacity < n ? uint32_t(capacity) : n) * 4u;
    const uint32_t tableBytes = (n + 1u) * 48u;
    auto aliases = [&](uint32_t addr, uint32_t bytes) {
        return addr < out + outBytes && out < addr + bytes;
    };
    if (n > 4096 || !Ps2FastRangeIsContiguous(table, tableBytes) ||
        !Ps2XboxInRam<uint8_t[24]>(query) || !Ps2FastRangeIsContiguous(out, outBytes) ||
        aliases(query, 24) || aliases(table, tableBytes) || aliases(countAddr, 4))
    {
#if TS_XBOX60_QA
        ++boundsWork.slow;
#endif
        return original(G_PASS);
    }
#if TS_XBOX60_QA
    const uint64_t start = __builtin_ia32_rdtsc();
    ++boundsWork.calls[unsigned(mode)];
#endif
    // The two overlapping loads stay within six floats even in the
    // final wall record. Ignore the fourth comparison in each vector.
    auto upper = [](__m128 tail) { return _mm_shuffle_ps(tail, tail, _MM_SHUFFLE(0, 3, 2, 1)); };
    const __m128 qHi = upper(Ps2XboxLoad128(rdram, query + 8));
    const __m128 qLo = floor ? _mm_set_ps(0.f, LWC1(query + 8), LWC1(query + 16), LWC1(query))
                             : Ps2XboxLoad128(rdram, query);
    constexpr unsigned keepHigh = mode == RoomBounds::FloorXZ ? 5u : 7u;
    uint32_t index = 0, written = 0, last = 0;
    unsigned mask = 0, lastMask = 0;
    bool stopped = false, full = false;
    uint32_t box = table + 48 + (wall ? 24 : 0);
    for (;; box += 48)
    {
        const __m128 lo = Ps2XboxLoad128(rdram, box);
        const __m128 hi = upper(Ps2XboxLoad128(rdram, box + 8));
        const unsigned below = unsigned(_mm_movemask_ps(_mm_cmplt_ps(qHi, lo))) & 7u;
        const unsigned above = unsigned(_mm_movemask_ps(_mm_cmplt_ps(hi, qLo))) & keepHigh;
        mask = below | (above << 3);
        ++index;
        // A reject on the very first comparison leaves f1 untouched.
        // Remember the most recent room that actually wrote it.
        if (!(below & 1u))
        {
            last = box;
            lastMask = mask;
        }
        if (!mask)
        {
            WRITE32(out + 4 * written, index);
            if (++written == capacity)
            {
                full = true;
                break;
            }
        }
        if (index == n) break;
        if (runtime->eeCheckpointDue())
        {
            stopped = true;
            break;
        }
    }

    // Reconstruct the scalar exit at the first failed comparison.
    // The guest tests X-low, X-high, Y-low, optional Y-high, then Z.
    auto &f = ctx->f;
    f[2] = LWC1(query + 12);
    if (last)
    {
        if (lastMask & 8u)
        {
            f[1] = LWC1(last + 12);
            f[0] = LWC1(query);
        }
        else if (lastMask & 2u)
        {
            f[1] = LWC1(floor ? query + 16 : last + 4);
            f[0] = LWC1(floor ? last + 4 : query + 16);
        }
        else if (lastMask & 16u)
        {
            f[1] = LWC1(floor ? query + 16 : last + 16);
            f[0] = LWC1(floor ? last + 16 : query + 4);
        }
        else if (lastMask & 4u)
        {
            f[1] = LWC1(last + 8);
            f[0] = LWC1(query + 20);
        }
        else
        {
            f[1] = LWC1(last + 20);
            f[0] = LWC1(query + 8);
        }
    }
    if (mask & 1u) f[0] = LWC1(box);
    ctx->fcr31 = conditionBit(ctx->fcr31, mask != 0);
    ctx->lo = (index - 1u) * 48u;
    ctx->hi = 0;
    SET_GPR_U32(ctx, 11, 0);
    if (full)
    {
        SET_GPR_U32(ctx, 3, 1);
        SET_GPR_VEC(ctx, 11, GPR_VEC(ctx, 3)); // movz copies the high half too
    }
    SET_GPR_U32(ctx, 3, index);
    SET_GPR_U32(ctx, 7, index);
    SET_GPR_U32(ctx, 8, written);
    SET_GPR_U32(ctx, 9, n);
    SET_GPR_U32(ctx, 10, table);
    SET_GPR_U32(ctx, 2, stopped ? 48u : written);
    ctx->pc = stopped ? head : GPR_U32(ctx, 31);
#if TS_XBOX60_QA
    boundsWork.rooms += index;
    boundsWork.accepted += written;
    boundsWork.limited += full;
    boundsWork.stopped += stopped;
    boundsWork.cycles += __builtin_ia32_rdtsc() - start;
#endif
#endif
}

constexpr SavedRegion kBoundsGlobals[] = {{kRoomCountAddress, 4u}, {kRoomBoxesAddress, 4u}};

void setupRoomBounds(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    R5900Context *ctx = &c;
    static unsigned index = 0;
    const unsigned k = index++ % 96;
    const uint32_t table = kScratch + 0x100 + (k % 4) * 4;
    const uint32_t query = kScratch, out = k % 19 ? kScratch + 0x80 : query;
    const int32_t count = k < 2 ? int32_t(k) - 1 : 1 + int32_t(k % 17);
    writeTestWord(rdram, kRoomCountAddress, uint32_t(count));
    writeTestWord(rdram, kRoomBoxesAddress, table);
    SET_GPR_U32(ctx, 28, kGameGp);
    SET_GPR_U32(ctx, 4, query);
    SET_GPR_U32(ctx, 5, out);
    SET_GPR_U64(ctx, 6, k % 5 == 4 ? 0x100000001ull : k % 5);
    for (unsigned axis = 0; axis < 3; ++axis)
    {
        writeTestWord(rdram, query + 4 * axis, bitsOf(-1.f));
        writeTestWord(rdram, query + 12 + 4 * axis, bitsOf(1.f));
    }
    for (int i = 1; i <= count; ++i)
        for (unsigned half = 0; half < 2; ++half)
        {
            const uint32_t box = table + 48 * i + 24 * half;
            const unsigned which = (k + i + half) % 10;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                float lo = -2.f, hi = 2.f;
                if (which == axis * 2) lo = 1.5f;
                if (which == axis * 2 + 1) hi = -1.5f;
                if (which == 6) lo = 1.f; // touching faces count
                if (which == 7 && axis == 1) hi = 0.f;
                if (which == 8) lo = floatOf(nearFloat(rng, 0.f, 4.f));
                writeTestWord(rdram, box + 4 * axis, bitsOf(lo));
                writeTestWord(rdram, box + 12 + 4 * axis, bitsOf(hi));
            }
        }
}
