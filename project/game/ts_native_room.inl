// The room list is live. Never sort, cache visibility across views or
// carry its count across a draw. The guest resumes at the normal return
// site after a yield, so publish argument and saved registers on calls.
constexpr uint32_t kRoomProps = 0x01fd48c8u;
constexpr uint32_t kRoomSizes = 0x01fe9598u;

#if TS_XBOX60_QA
struct RoomWork
{
    uint32_t passes, props, eligible, instances, visible, doublePass, clipped;
    uint32_t views, scanned, ordered, drawn;
} roomWork{};

void reportRoomWork(XboxReportLine &line)
{
    static RoomWork last{};
    static uint32_t frame;
    const auto &v = roomWork;
    line.add(" f=%u passes=%u props=%u eligible=%u instances=%u visible=%u double=%u clips=%u",
             g_nv2aTextureStats.gameFrames - frame, v.passes - last.passes, v.props - last.props,
             v.eligible - last.eligible, v.instances - last.instances, v.visible - last.visible,
             v.doublePass - last.doublePass, v.clipped - last.clipped);
    line.add(" views=%u scanned=%u ordered=%u drawn=%u", v.views - last.views, v.scanned - last.scanned,
             v.ordered - last.ordered, v.drawn - last.drawn);
    frame = g_nv2aTextureStats.gameFrames;
    last = v;
}
[[maybe_unused]] const bool roomReport = xboxRegisterReportLine("[TS:rooms]", &reportRoomWork);
#endif

// obInstGfx (0x262a60). Preserve both passes and the reverse handoff
// to the caller's blend, dither, depth and texture-buffer settings.
void nativeObInstGfx(G_ARGS)
{
#if TS_XBOX60_QA
    ++roomWork.instances;
#endif
    const uint32_t stack = GPR_U32(ctx, 29) - 0x60u;
    SET_GPR_S32(ctx, 29, stack);
    const uint32_t view = READ32(GPR_U32(ctx, 28) - 0x4dccu);
    SET_GPR_U64(ctx, 6, sext32(view));
    WRITE64(stack + 0x10, GPR_U64(ctx, 17));
    WRITE64(stack, GPR_U64(ctx, 16));
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 5));
    WRITE64(stack + 0x50, GPR_U64(ctx, 31));
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 4));
    WRITE64(stack + 0x40, GPR_U64(ctx, 20));
    WRITE64(stack + 0x30, GPR_U64(ctx, 19));
    WRITE64(stack + 0x20, GPR_U64(ctx, 18));

    const uint32_t instance = GPR_U32(ctx, 16);
    const uint32_t prop = READ32(instance + 0xf4);
    const uint32_t player = READ32(view);
    const uint32_t flags = READ32(prop + 0x10);
    const uint32_t bit = (0x01000000u << (player & 31u)) & flags;
    const uint32_t object = READ32(instance);
    SET_GPR_S32(ctx, 3, player);
    SET_GPR_S32(ctx, 4, flags);
    SET_GPR_S32(ctx, 7, object);
    SET_GPR_S32(ctx, 2, bit ? flags & 0x100u : 0);
    bool resetBuffer = false;
    if (bit && !(flags & 0x100u))
    {
#if TS_XBOX60_QA
        ++roomWork.visible;
#endif
        const uint32_t buffer = READ32(object + 0x28);
        SET_GPR_S32(ctx, 4, buffer);
        SET_GPR_S32(ctx, 19, -1);
        SET_GPR_S32(ctx, 20, -1);
        SET_GPR_S32(ctx, 18, -1);
        if (buffer && !guestCall(G_PASS, 0x2b6aa8u, 0x262ac8, 0x262ad0)) return;

        auto field = [&](uint32_t off) { return LW(GPR_U32(ctx, 16) + off); };
        SET_GPR_U64(ctx, 2, field(0x128));
        if (GPR_U64(ctx, 2) != GPR_U64(ctx, 18))
        {
            SET_GPR_U64(ctx, 4, field(0x134));
            if (!guestCall(G_PASS, 0x2b7ea0u, 0x262adc, 0x262ae4)) return;
            SET_GPR_U64(ctx, 4, field(0x128));
            if (!guestCall(G_PASS, 0x2b7ea8u, 0x262ae4, 0x262aec)) return;
            SET_GPR_U64(ctx, 19, GPR_U64(ctx, 2));
        }
        SET_GPR_U64(ctx, 4, field(0x12c));
        if (GPR_U64(ctx, 4) != GPR_U64(ctx, 18))
        {
            if (!guestCall(G_PASS, 0x2b7df0u, 0x262afc, 0x262b04)) return;
            SET_GPR_U64(ctx, 20, GPR_U64(ctx, 2));
        }
        SET_GPR_U64(ctx, 4, field(0x130));
        if (GPR_U64(ctx, 4) != GPR_U64(ctx, 18))
        {
            if (!guestCall(G_PASS, 0x2b7cd0u, 0x262b14, 0x262b1c)) return;
            SET_GPR_U64(ctx, 18, GPR_U64(ctx, 2));
        }
        // The original addiu/sltiu accepts blend -1 and 0.
        const bool ordinary = lo32(field(0x128)) + 1u < 2u;
        SET_GPR_U64(ctx, 2, ordinary);
        SET_GPR_U64(ctx, 6, GPR_U64(ctx, 17));
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
        SET_GPR_U64(ctx, 5, 0);
        if (!ordinary && GPR_U64(ctx, 17))
        {
#if TS_XBOX60_QA
            ++roomWork.doublePass;
#endif
            SET_GPR_U64(ctx, 6, 0);
            if (!guestCall(G_PASS, 0x260ae0u, 0x262b40, 0x262b48)) return;
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
            SET_GPR_U64(ctx, 5, 0);
            SET_GPR_U64(ctx, 6, 1);
            if (!guestCall(G_PASS, 0x260ae0u, 0x262b50, 0x262b58)) return;
        }
        else if (!guestCall(G_PASS, 0x260ae0u, 0x262b64, 0x262b6c)) return;

        SET_GPR_S32(ctx, 17, -1);
        if (GPR_U64(ctx, 19) != GPR_U64(ctx, 17))
        {
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 19));
            if (!guestCall(G_PASS, 0x2b7ea8u, 0x262b78, 0x262b80)) return;
        }
        if (GPR_U64(ctx, 20) != GPR_U64(ctx, 17))
        {
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 20));
            if (!guestCall(G_PASS, 0x2b7df0u, 0x262b88, 0x262b90)) return;
        }
        if (GPR_U64(ctx, 18) != GPR_U64(ctx, 17))
        {
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 18));
            if (!guestCall(G_PASS, 0x2b7cd0u, 0x262b98, 0x262ba0)) return;
        }
        SET_GPR_U64(ctx, 2, field(0));
        SET_GPR_U64(ctx, 3, LW(GPR_U32(ctx, 2) + 0x28));
        resetBuffer = GPR_U64(ctx, 3) != 0;
    }

    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x50));
    SET_GPR_U64(ctx, 20, READ64(sp + 0x40));
    SET_GPR_U64(ctx, 19, READ64(sp + 0x30));
    SET_GPR_U64(ctx, 18, READ64(sp + 0x20));
    SET_GPR_U64(ctx, 17, READ64(sp + 0x10));
    SET_GPR_U64(ctx, 16, READ64(sp));
    SET_GPR_S32(ctx, 29, sp + 0x60u);
    if (resetBuffer)
    {
        SET_GPR_U64(ctx, 4, 0);
        ctx->pc = 0x2b6aa8;
        emSelectTexBuffer_0x2b6aa8(G_PASS);
    }
    else ctx->pc = GPR_U32(ctx, 31);
}

// propGfxRoom (0x26fe08). On rejected props the intermediate register
// values die inside the loop. Keep only those live on a call or yield.
void nativePropGfxRoom(G_ARGS)
{
#if TS_XBOX60_QA
    ++roomWork.passes;
#endif
    const uint32_t stack = GPR_U32(ctx, 29) - 0x80u;
    SET_GPR_S32(ctx, 29, stack);
    WRITE64(stack + 0x50, GPR_U64(ctx, 21));
    WRITE64(stack + 0x30, GPR_U64(ctx, 19));
    WRITE64(stack + 0x20, GPR_U64(ctx, 18));
    WRITE64(stack + 0x60, GPR_U64(ctx, 22));
    WRITE64(stack + 0x10, GPR_U64(ctx, 17));
    WRITE64(stack + 0x70, GPR_U64(ctx, 31));
    WRITE64(stack + 0x40, GPR_U64(ctx, 20));
    WRITE64(stack, GPR_U64(ctx, 16));
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 4));
    SET_GPR_U64(ctx, 22, GPR_U64(ctx, 5));
    SET_GPR_S32(ctx, 18, GPR_U32(ctx, 19) << 2);
    SET_GPR_U64(ctx, 21, kRoomSizes + 0x6a68u);
    const uint32_t sizeAddress = kRoomSizes + GPR_U32(ctx, 18);
    SET_GPR_S32(ctx, 2, sizeAddress);
    SET_GPR_U64(ctx, 3, LW(sizeAddress));
    SET_GPR_U64(ctx, 17, 0);
    if (gtz64(GPR_U64(ctx, 3)))
    {
        SET_GPR_U64(ctx, 20, kRoomProps & 0xffff0000u);
        do
        {
#if TS_XBOX60_QA
            ++roomWork.props;
#endif
            const uint32_t base = GPR_U32(ctx, 20) + 0x48c8u;
            const uint32_t offset = lo32(mult(GPR_U64(ctx, 19), 400, ctx->lo, ctx->hi));
            const uint32_t prop = READ32(base + offset + 4u * GPR_U32(ctx, 17));
            SET_GPR_S32(ctx, 16, prop);
            SET_GPR_U64(ctx, 6, 1);
            if ((READ64(prop + 0x10) & 0x80000001ull) == 1u)
            {
#if TS_XBOX60_QA
                ++roomWork.eligible;
#endif
                const uint64_t type = LW(prop + 4);
                SET_GPR_U64(ctx, 2, 0x136u);
                SET_GPR_U64(ctx, 3, type);
                SET_GPR_U64(ctx, 5, 0x80000001u);
                if (type == 0x136u)
                {
#if TS_XBOX60_QA
                    ++roomWork.clipped;
#endif
                    constexpr uint32_t rect = 0x3299f0u;
                    SET_GPR_U64(ctx, 2, 0x330000u);
                    SET_GPR_U64(ctx, 3, rect);
                    SET_GPR_U64(ctx, 4, LW(rect));
                    SET_GPR_U64(ctx, 7, LW(rect + 0x18));
                    SET_GPR_U64(ctx, 5, LW(rect + 0x14));
                    SET_GPR_U64(ctx, 6, LW(rect + 4));
                    if (!guestCall(G_PASS, 0x2b8050u, 0x26feb4, 0x26febc)) return;
                }
                SET_GPR_U64(ctx, 4, LW(GPR_U32(ctx, 16) + 0x20));
                SET_GPR_U64(ctx, 5, GPR_U64(ctx, 22));
                if (!guestCall(G_PASS, 0x262a60u, 0x26fec0, 0x26fec8)) return;
            }
            else
            {
                SET_GPR_S32(ctx, 4, base);
                SET_GPR_U64(ctx, 5, 0x80000001u);
            }
            const uint32_t sizes = GPR_U32(ctx, 21) - 0x6a68u + GPR_U32(ctx, 18);
            const uint64_t index = addiu(GPR_U64(ctx, 17), 1);
            SET_GPR_S32(ctx, 3, sizes);
            SET_GPR_U64(ctx, 17, index);
            SET_GPR_U64(ctx, 2, 400u);
            if (!slt(index, LW(sizes))) break;
            if (loopCheckpoint(ctx, runtime, 0x26fe58u)) return;
        } while (true);
    }
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x70));
    for (unsigned i = 7; i--;)
        SET_GPR_U64(ctx, 16 + i, READ64(sp + 16u * i));
    SET_GPR_S32(ctx, 29, sp + 0x80u);
    ctx->pc = GPR_U32(ctx, 31);
}

// bgGfx builds 25 depth lists per view. Preserve insertion order within
// each list, the per-room marker string on the guest stack and every
// checkpoint. Calls can change the active view and the room rectangles.
constexpr uint32_t kBgCounts = 0x01fc4a10u;
constexpr uint32_t kBgOrder = 0x01fc4a78u;
constexpr uint32_t kBgDepth = kViewportRoomTables + 16u;

inline bool groupViewRooms(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28), sp = GPR_U32(ctx, 29);
    const uint32_t view = READ32(gp - 0x4dccu);
    const uint32_t limit = kBgDepth + 4u * READ32(view);
    if (int32_t(READ32(limit)) > 24) WRITE32(limit, 24);
    const uint32_t liveLimit = kBgDepth + 4u * READ32(view);
    const int32_t last = int32_t(READ32(liveLimit));
    const uint32_t rooms = READ32(gp - 0x5d9cu);
    SET_GPR_S32(ctx, 8, view);
    SET_GPR_U64(ctx, 30, GPR_U64(ctx, 2));
    SET_GPR_U64(ctx, 5, kBgDepth);
    SET_GPR_S32(ctx, 6, view);
    SET_GPR_S32(ctx, 7, rooms);
    SET_GPR_U64(ctx, 19, 0x330000u);
    uint32_t cleared = 0;
    if (last >= 0)
    {
        SET_GPR_U64(ctx, 23, 0x1fc0000u);
        SET_GPR_U64(ctx, 4, kBgDepth);
        for (;;)
        {
            WRITE32(kBgCounts + 4u * cleared, 0);
            ++cleared;
            const uint32_t at = kBgDepth + 4u * READ32(view);
            if (int32_t(READ32(at)) < int32_t(cleared)) break;
            if (loopCheckpoint(ctx, runtime, 0x2568c0u))
            {
                SET_GPR_S32(ctx, 2, at);
                SET_GPR_S32(ctx, 3, cleared << 2);
                SET_GPR_S32(ctx, 18, cleared);
                return false;
            }
        }
        SET_GPR_S32(ctx, 3, cleared << 2);
    }
    else
    {
        SET_GPR_S32(ctx, 4, limit);
        SET_GPR_S32(ctx, 3, last);
    }
    SET_GPR_S32(ctx, 18, cleared);
    uint32_t player = READ32(view);
    if (!player) WRITE32(gp - 0x6cd0u, 0);
    SET_GPR_U64(ctx, 16, 1);
    SET_GPR_U64(ctx, 2, 0);
    if (int32_t(rooms + 1u) <= 1) return true;

    SET_GPR_U64(ctx, 22, 0x350000u);
    SET_GPR_U64(ctx, 23, 0x1fc0000u);
    uint32_t a2 = view;
    bool used = false;
    for (uint32_t room = 1;; ++room)
    {
        const uint32_t table = READ32(kViewportRoomTables + 4u * player);
        const uint32_t depth = READ32(table + 20u * room);
        if (depth < 25u)
        {
            const uint32_t address = kBgCounts + depth * 4u;
            const uint32_t index = READ32(address);
            WRITE32(address, index + 1u);
            WRITE8(kBgOrder + depth * 200u + index, uint8_t(room));
            used = true;
            a2 = kBgOrder;
        }
        else a2 = depth;
        const uint32_t digit = room % 10u;
        WRITE8(sp + room - 1u, digit == 9 ? ':' : '.');
#if TS_XBOX60_QA
        ++roomWork.scanned;
        roomWork.ordered += depth < 25u;
#endif
        const bool more = room < rooms;
        if (more)
        {
            player = READ32(view);
            if (!loopCheckpoint(ctx, runtime, 0x256928u)) continue;
        }
        // The intervening multiplies die at DIV. Only a yield or the last
        // iteration needs the quotient, remainder and temporary registers.
        ctx->lo = room / 10u;
        ctx->hi = digit;
        SET_GPR_U64(ctx, 2, more);
        SET_GPR_S32(ctx, 3, more ? player : 10u);
        SET_GPR_U64(ctx, 4, digit);
        SET_GPR_S32(ctx, 5, sp + room - 1u);
        SET_GPR_S32(ctx, 6, a2);
        SET_GPR_S32(ctx, 16, room + 1u);
        if (used) SET_GPR_U64(ctx, 21, 0x1fc0000u);
        return !more;
    }
}

inline bool drawViewRooms(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t view = READ32(gp - 0x4dccu);
    const uint32_t limit = kBgDepth + 4u * READ32(view);
    SET_GPR_S32(ctx, 2, view);
    SET_GPR_S32(ctx, 3, limit);
    SET_GPR_U64(ctx, 4, kBgDepth);
    SET_GPR_U64(ctx, 18, LW(limit));
    SET_GPR_U64(ctx, 23, 0x1fc0000u);
    if (neg64(GPR_U64(ctx, 18))) return true;
    SET_GPR_U64(ctx, 3, kBgCounts);
    for (;;)
    {
        const uint32_t at = kBgCounts + 4u * GPR_U32(ctx, 18);
        SET_GPR_S32(ctx, 2, at);
        SET_GPR_U64(ctx, 20, LW(at));
        SET_GPR_U64(ctx, 17, 0);
        SET_GPR_U64(ctx, 19, addiu(GPR_U64(ctx, 18), -1));
        if (gtz64(GPR_U64(ctx, 20)))
        {
            SET_GPR_U64(ctx, 22, 0x350000u);
            SET_GPR_U64(ctx, 21, 0x1fc0000u);
            do
            {
                const uint32_t slot = GPR_U32(ctx, 18) * 200u + GPR_U32(ctx, 17);
                const uint32_t room = READ8(kBgOrder + slot);
                const uint32_t player = READ32(READ32(gp - 0x4dccu));
                const uint32_t offset = 20u * room;
                const uint32_t rec = READ32(kViewportRoomTables + 4u * player) + offset;
                const int32_t right = int32_t(READ32(rec + 12u));
                const int32_t left = right < 0 ? 0 : int32_t(READ32(rec + 4u));
                ctx->lo = offset;
                ctx->hi = 0;
                SET_GPR_U64(ctx, 16, room);
                SET_GPR_S32(ctx, 4, right < 0 ? offset : uint32_t(left));
                SET_GPR_U64(ctx, 5, kViewportRoomTables);
                SET_GPR_U64(ctx, 6, kBgOrder);
                SET_GPR_S32(ctx, 7, player);
                if (right >= 0 && left < 640 && left < right)
                {
#if TS_XBOX60_QA
                    ++roomWork.drawn;
#endif
                    const uint32_t count = READ32(gp - 0x6cd0u) + (player == 0);
                    if (!player) WRITE32(gp - 0x6cd0u, count);
                    SET_GPR_S32(ctx, 2, count);
                    SET_GPR_S32(ctx, 3, right);
                    SET_GPR_U64(ctx, 4, 0);
                    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256b3c, 0x256b44)) return false;
                    SET_GPR_U64(ctx, 4, 3);
                    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256b44, 0x256b4c)) return false;
                    SET_GPR_U64(ctx, 4, 1);
                    if (!guestCall(G_PASS, 0x2b7df0u, 0x256b4c, 0x256b54)) return false;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    SET_GPR_U64(ctx, 5, 0);
                    if (!guestCall(G_PASS, 0x26fe08u, 0x256b58, 0x256b60)) return false;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!guestCall(G_PASS, 0x2a61c8u, 0x256b60, 0x256b68)) return false;
                    SET_GPR_U64(ctx, 4, 1);
                    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256b68, 0x256b70)) return false;
                    SET_GPR_U64(ctx, 4, 2);
                    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256b70, 0x256b78)) return false;
                    if (!guestCall(G_PASS, 0x226df8u, 0x256b78, 0x256b80)) return false;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 2));
                    if (!guestCall(G_PASS, 0x2b7df0u, 0x256b80, 0x256b88)) return false;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    SET_GPR_U64(ctx, 5, 1);
                    if (!guestCall(G_PASS, 0x26fe08u, 0x256b8c, 0x256b94)) return false;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    if (!guestCall(G_PASS, 0x258888u, 0x256b94, 0x256b9c)) return false;
                    const uint32_t id = GPR_U32(ctx, 16);
                    const uint32_t out = GPR_U32(ctx, 29) + id;
                    divide(id, 10, ctx->lo, ctx->hi);
                    SET_GPR_S32(ctx, 4, out);
                    WRITE8(out - 1u, uint8_t(ctx->hi + '0'));
                }
                SET_GPR_U64(ctx, 17, addiu(GPR_U64(ctx, 17), 1));
                const bool more = slt(GPR_U64(ctx, 17), GPR_U64(ctx, 20));
                SET_GPR_U64(ctx, 2, more);
                SET_GPR_U64(ctx, 3, 200);
                if (!more) break;
                if (loopCheckpoint(ctx, runtime, 0x256ad0u)) return false;
            } while (true);
        }
        SET_GPR_U64(ctx, 18, GPR_U64(ctx, 19));
        SET_GPR_U64(ctx, 3, kBgCounts);
        if (neg64(GPR_U64(ctx, 18))) return true;
        if (loopCheckpoint(ctx, runtime, 0x256aa8u)) return false;
    }
}

void nativeBgGfx(G_ARGS)
{
#if TS_XBOX60_QA
    ++roomWork.views;
#endif
    const uint32_t stack = GPR_U32(ctx, 29) - 0x490u;
    SET_GPR_S32(ctx, 29, stack);
    WRITE64(stack + 0x470, GPR_U64(ctx, 30));
    WRITE64(stack + 0x480, GPR_U64(ctx, 31));
    for (unsigned i = 0; i < 8; ++i)
        WRITE64(stack + 0x3f0 + 16u * i, GPR_U64(ctx, 16 + i));
    SET_GPR_U64(ctx, 17, 0x350000u);
    SET_GPR_U64(ctx, 4, 0);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256860, 0x256868)) return;
    if (!groupViewRooms(G_PASS)) return;
    SET_GPR_U64(ctx, 4, 0);
    if (!guestCall(G_PASS, 0x2b7ea8u, 0x2569d0, 0x2569d8)) return;
    SET_GPR_U64(ctx, 3, kViewportAddress);
    SET_GPR_U64(ctx, 4, LW(kViewportAddress));
    SET_GPR_U64(ctx, 7, LW(kViewportAddress + 0x18));
    SET_GPR_U64(ctx, 5, LW(kViewportAddress + 0x14));
    SET_GPR_U64(ctx, 6, LW(kViewportAddress + 4));
    if (!guestCall(G_PASS, 0x2b8050u, 0x2569e8, 0x2569f0)) return;
    const uint32_t view = READ32(GPR_U32(ctx, 28) - 0x4dccu);
    SET_GPR_S32(ctx, 4, view);
    SET_GPR_U64(ctx, 2, LW(view + 0x184u));
    SET_GPR_U64(ctx, 5, 0);
    if (GPR_U64(ctx, 2))
    {
        SET_GPR_S32(ctx, 4, READ32(view) + 0xcdu);
        if (!guestCall(G_PASS, 0x26fe08u, 0x256a04, 0x256a0c)) return;
    }

    // Special rooms have independent pass order before and after
    // the regular depth lists. Restore the initial depth mode last.
    SET_GPR_U64(ctx, 4, 1);
    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256a0c, 0x256a14)) return;
    SET_GPR_U64(ctx, 4, 2);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256a14, 0x256a1c)) return;
    SET_GPR_U64(ctx, 4, 0xd3);
    SET_GPR_U64(ctx, 5, 1);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256a20, 0x256a28)) return;
    SET_GPR_U64(ctx, 4, 3);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256a28, 0x256a30)) return;
    SET_GPR_U64(ctx, 4, 0xd1);
    SET_GPR_U64(ctx, 5, 0);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256a34, 0x256a3c)) return;
    SET_GPR_U64(ctx, 4, 0xd1);
    SET_GPR_U64(ctx, 5, 1);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256a40, 0x256a48)) return;
    SET_GPR_U64(ctx, 4, 0);
    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256a48, 0x256a50)) return;
    SET_GPR_U64(ctx, 4, 3);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256a50, 0x256a58)) return;
    SET_GPR_U64(ctx, 4, 0xd4);
    SET_GPR_U64(ctx, 5, 0);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256a5c, 0x256a64)) return;
    SET_GPR_U64(ctx, 4, 1);
    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256a64, 0x256a6c)) return;
    SET_GPR_U64(ctx, 4, 2);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256a6c, 0x256a74)) return;
    SET_GPR_U64(ctx, 4, 0xd4);
    SET_GPR_U64(ctx, 5, 1);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256a78, 0x256a80)) return;

    if (!drawViewRooms(G_PASS)) return;
    if (!guestCall(G_PASS, 0x2a6250u, 0x256be4, 0x256bec)) return;
    SET_GPR_U64(ctx, 4, 1);
    if (!guestCall(G_PASS, 0x2b7ea8u, 0x256bec, 0x256bf4)) return;
    SET_GPR_U64(ctx, 4, 3);
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256bf4, 0x256bfc)) return;
    SET_GPR_U64(ctx, 4, 0xd2);
    SET_GPR_U64(ctx, 5, 0);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256c00, 0x256c08)) return;
    SET_GPR_U64(ctx, 4, 0xd2);
    SET_GPR_U64(ctx, 5, 1);
    if (!guestCall(G_PASS, 0x26fe08u, 0x256c0c, 0x256c14)) return;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 30));
    if (!guestCall(G_PASS, 0x2b7cd0u, 0x256c14, 0x256c1c)) return;

    const uint32_t sp = GPR_U32(ctx, 29);
    const uint32_t n = READ32(GPR_U32(ctx, 28) - 0x5d9cu);
    SET_GPR_S32(ctx, 3, n);
    SET_GPR_S32(ctx, 2, sp + n);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x480));
    SET_GPR_U64(ctx, 30, READ64(sp + 0x470));
    for (unsigned i = 8; i--;)
        SET_GPR_U64(ctx, 16 + i, READ64(sp + 0x3f0 + 16u * i));
    WRITE8(sp + n, 0);
    SET_GPR_S32(ctx, 29, sp + 0x490u);
    ctx->pc = GPR_U32(ctx, 31);
}

// Cover the whole view, including the real blend/depth packets, an
// empty glass list, both decal passes and room markers. Limit fixtures
// to twelve rooms at three depths so the saved order spans stay small.
constexpr uint32_t kBgDecals = 0x01fe9d48u;
constexpr SavedRegion kBgGlobals[] = {
    {kViewportIndexPointer, 4}, {kViewportRoomTables, 32}, {kViewportAddress, 28},
    {kRoomCountAddress, 4}, {kRoomTableAddress, 4}, {kBgCounts, 100},
    {kBgOrder, 12}, {kBgOrder + 200u, 12}, {kBgOrder + 24u * 200u, 12},
    {kRoomSizes, 13 * 4}, {kRoomSizes + 205u * 4, 8 * 4}, {kBgDecals, 13 * 4},
    {kGameGp - 0x4cf4u, 4}, {kGameGp - 0x6090u, 4}, {kGameGp - 0x6cd0u, 4},
    {kGameGp - 0x4b5cu, 12}, {kDlListAddress, 4}, {kMemdbPointerAddress, 4}, {kMemdbUsedAddress, 4},
};
constexpr uint32_t kBgGlobalCount = sizeof(kBgGlobals) / sizeof(kBgGlobals[0]);

void setupBgGfx(TestRng &rng, R5900Context &, uint8_t *rdram)
{
    auto put = [&](uint32_t at, uint32_t value) { writeTestWord(rdram, at, value); };
    constexpr uint32_t view = kScratch, order = kScratch + 0x200, rooms = kScratch + 0x340;
    constexpr uint32_t matrix = kScratch + 0x600, empty = kScratch + 0x640;
    const unsigned player = rng.next() & 3u;
    const int limits[] = {-1, 0, 1, 24, 25};
    const int limit = limits[rng.next() % 5];
    const unsigned count = rng.next() % 13;
    put(kViewportIndexPointer, view);
    put(view, player);
    put(view + 0x184, rng.next() & 1u);
    put(view + 0x6e4, matrix);
    put(kViewportRoomTables + 4 * player, order);
    put(kBgDepth + 4 * player, uint32_t(limit));
    put(kRoomTableAddress, rooms);
    put(kRoomCountAddress, count);
    put(kViewportAddress, 320 * (player & 1u));
    put(kViewportAddress + 4, 320 * (1 + (player & 1u)));
    put(kViewportAddress + 20, 112 * (player >> 1));
    put(kViewportAddress + 24, 112 * (1 + (player >> 1)));
    put(kGameGp - 0x6cd0u, rng.next());
    put(kGameGp - 0x4cf4u, 0);
    put(kGameGp - 0x6090u, (rng.next() & 1u) ? 23 : 0);
    put(kGameGp - 0x4b5cu, rng.next() % 4);
    put(kGameGp - 0x4b58u, rng.next() % 3);
    put(kGameGp - 0x4b54u, rng.next() % 3);
    put(kDlListAddress, kScratch + 0x800);
    put(kMemdbPointerAddress, kScratch + 0x1100);
    put(kMemdbUsedAddress, 0);
    put(empty, 0);
    put(kBgDecals, 0);
    for (unsigned i = 205; i <= 212; ++i) put(kRoomSizes + 4u * i, 0);
    for (unsigned i = 1; i <= count; ++i)
    {
        const int depth[] = {0, 0, 1, 24, 25, -1};
        const int d = depth[rng.next() % 6];
        const uint32_t rec = order + i * 20u;
        put(rec, d <= limit || d == 25 ? uint32_t(d) : ~0u);
        // Bound display list writes even if all six eligible rooms pass.
        const int left[] = {-1, 0, 639, 640, 320, 32};
        const int right[] = {0, -1, 640, 641, 320, 600};
        const unsigned pair = i > 6 ? 1 : rng.next() % 6;
        put(rec + 4, uint32_t(left[pair]));
        put(rec + 12, uint32_t(right[pair]));
        put(kRoomSizes + 4u * i, 0);
        put(kBgDecals + 4u * i, 0);
        put(rooms + 44u * i + 16u, empty);
    }
}

// Use the normal guest call table for children. One eligible prop can
// change all four render settings. A masked root stops after the game's
// per-player part selection, leaving space for packets in the scratch.
constexpr SavedRegion kRoomGlobals[] = {
    {kRoomProps, 8 * 4}, {kRoomSizes, 4}, {kViewportIndexPointer, 4}, {kViewportAddress, 28},
    {kDlListAddress, 4}, {kMemdbPointerAddress, 4}, {kMemdbUsedAddress, 4},
    {kTextureTableAddress, 4}, {kGameGp - 0x4b5cu, 12}, {kGameGp - 0x464cu, 4},
};
constexpr uint32_t kRoomGlobalCount = sizeof(kRoomGlobals) / sizeof(kRoomGlobals[0]);

void setupInstanceDraw(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    constexpr uint32_t inst = kScratch + 0x200, prop = kScratch + 0x380, part = kScratch + 0x400;
    constexpr uint32_t object = part + 80, levels = kScratch + 0x500, view = kScratch + 0x540;
    std::memset(rdram + inst, 0, 0x380);
    auto put = [&](uint32_t at, uint32_t value) { writeTestWord(rdram, at, value); };
    const uint32_t player = rng.next() % 4;
    put(kViewportIndexPointer, view);
    put(view, player);
    put(kViewportAddress, rng.next() % 320);
    put(kViewportAddress + 4, rng.next() % 240);
    put(kViewportAddress + 0x14, 320 + rng.next() % 320);
    put(kViewportAddress + 0x18, 240 + rng.next() % 240);
    put(inst, object);
    put(inst + 0xf4, prop);
    put(prop + 4, (rng.next() & 3) ? 7u : 0x136u);
    put(prop + 0x10, 1u | ((rng.next() & 3) ? 0x01000000u << player : 0u) |
                        ((rng.next() & 7) ? 0u : 0x100u));
    put(prop + 0x20, inst);
    put(object, 1);
    put(object + 0x28, rng.next() & 1);
    for (unsigned i = 0; i < 4; ++i) put(object + 0x14 + i * 4, levels);
    put(part + 0x44, 1);
    rdram[part + 3] = rdram[part + 4] = 0xff;
    for (unsigned i = 0; i < 3; ++i)
    {
        put(inst + 0x128 + 4 * i, (rng.next() & 1) ? rng.next() % 3 : 0xffffffffu);
        put(kGameGp - 0x4b5cu + 4 * i, rng.next() % 3);
    }
    put(inst + 0x134, rng.next());
    put(kGameGp - 0x464cu, rng.next());
    put(kTextureTableAddress, kScratch + 0x700);
    put(kDlListAddress, kScratch + 0x800);
    put(kMemdbPointerAddress, kScratch + 0xb00);
    put(kMemdbUsedAddress, 0);
    setPointer(rng, c, 4, inst);
    R5900Context *ctx = &c;
    SET_GPR_U64(ctx, 5, rng.next() & 1);
}

void setupRoomDraw(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    setupInstanceDraw(rng, c, rdram);
    const unsigned n = rng.next() % 9, selected = rng.next() % 8;
    writeTestWord(rdram, kRoomSizes, n);
    for (unsigned i = 0; i < n; ++i)
    {
        const uint32_t inactive = kScratch + 0x600 + 0x20 * i;
        writeTestWord(rdram, inactive + 0x10, (rng.next() & 1) ? 0x80000001u : 0u);
        writeTestWord(rdram, kRoomProps + i * 4, selected == i ? kScratch + 0x380 : inactive);
    }
    R5900Context *ctx = &c;
    SET_GPR_U64(ctx, 4, 0);
}

// Exercise both return sites, including a sibling after a child. Four
// stacked guest frames fit above the input tables in the scratch.
void setupPartTree(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    setupInstanceDraw(rng, c, rdram);
    constexpr uint32_t parts = kScratch + 0x400, object = parts + 4 * 80;
    constexpr uint32_t levels = kScratch + 0x590, view = kScratch + 0x5c0;
    std::memset(rdram + parts, 0, 0x1d0);
    writeTestWord(rdram, kScratch + 0x200, object);
    writeTestWord(rdram, object, 4);
    writeTestWord(rdram, view, rng.next() % 4);
    writeTestWord(rdram, kViewportIndexPointer, view);
    for (unsigned i = 0; i < 4; ++i)
    {
        writeTestWord(rdram, object + 0x14 + 4 * i, levels);
        auto *part = rdram + parts + i * 80;
        part[0] = rng.next() % 3;
        part[3] = part[4] = 0xff;
        part[0x44] = 1;
        if (i != 3) part[3 + (rng.next() & 1)] = uint8_t(i + 1);
    }
    if (rng.next() & 1)
    {
        rdram[parts + 3] = 1;
        rdram[parts + 4] = 3;
        rdram[parts + 2 * 80 + 3] = rdram[parts + 2 * 80 + 4] = 0xff;
    }
    R5900Context *ctx = &c;
    SET_GPR_U64(ctx, 5, 0);
    SET_GPR_U64(ctx, 6, rng.next() & 1);
}
