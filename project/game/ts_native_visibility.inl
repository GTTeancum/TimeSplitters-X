// Per-view portal visibility. Both graph walks keep their traversal
// stack in the game's own frames. The return from a child is local,
// including the write after the recursive back-face pass.
#if TS_XBOX60_QA
struct PortalWork
{
    uint32_t views, faces, links, open, visits, cycles, ordered, edges, clips, second, scanned;
} portalWork{};

void reportPortalWork(XboxReportLine &line)
{
    static PortalWork last{};
    const auto &p = portalWork;
    line.add(" views=%u faces=%u links=%u open=%u visits=%u cycles=%u ordered=%u edges=%u",
             p.views - last.views, p.faces - last.faces, p.links - last.links, p.open - last.open,
             p.visits - last.visits, p.cycles - last.cycles, p.ordered - last.ordered, p.edges - last.edges);
    line.add(" clips=%u second=%u", p.clips - last.clips, p.second - last.second);
    line.add(" scanned=%u", p.scanned - last.scanned);
    last = p;
}
[[maybe_unused]] const bool portalReport = xboxRegisterReportLine("[TS:visibility]", &reportPortalWork);
#endif

// bgPortalCalcInit (0x257680). Indices start at one. Preserve the
// untouched fields of each rectangle, including room zero.
void nativePortalInit(G_ARGS)
{
#if TS_XBOX60_QA
    ++portalWork.views;
#endif
    const uint32_t gp = GPR_U32(ctx, 28);
    const int32_t portals = int32_t(READ32(gp - 0x5d98));
    const uint32_t view = READ32(gp - 0x4dcc);
    SET_GPR_S32(ctx, 11, portals);
    SET_GPR_S32(ctx, 10, view);
    SET_GPR_U64(ctx, 14, 0x350000);
    if (portals > 0)
    {
        const uint32_t records = READ32(gp - 0x5dd0);
        SET_GPR_S32(ctx, 8, records);
        SET_GPR_S32(ctx, 7, -1);
        SET_GPR_U64(ctx, 4, 640);
        SET_GPR_U64(ctx, 5, 224);
        SET_GPR_U64(ctx, 3, 1);
        for (int32_t i = 0; i < portals; ++i)
        {
            const uint32_t dest = records + 48u * uint32_t(i + 1);
            WRITE32(dest + 0x24, ~0u);
            WRITE32(dest + 0x28, 1);
            WRITE32(dest + 0x18, 640);
            WRITE32(dest + 0x1c, 224);
            WRITE32(dest + 0x2c, 0);
            WRITE32(dest + 0x20, ~0u);
            if (i + 1 == portals || loopCheckpoint(ctx, runtime, 0x257698))
            {
                mult(i, 48, ctx->lo, ctx->hi);
                SET_GPR_S32(ctx, 2, dest);
                SET_GPR_U64(ctx, 6, i + 1 < portals);
                SET_GPR_S32(ctx, 9, i + 1);
                if (i + 1 < portals) return;
            }
        }
    }
    const int32_t rooms = int32_t(READ32(gp - 0x5d9c));
    SET_GPR_S32(ctx, 12, rooms);
    SET_GPR_U64(ctx, 9, 0);
    if (rooms > 0)
    {
        const uint32_t visited = READ32(gp - 0x476c);
        SET_GPR_S32(ctx, 11, visited);
        SET_GPR_U64(ctx, 13, 0x350000);
        SET_GPR_U64(ctx, 6, 0x357330);
        SET_GPR_S32(ctx, 8, -1);
        for (int32_t i = 0; i < rooms; ++i)
        {
            const uint32_t offset = 20u * uint32_t(i);
            WRITE32(READ32(0x357330 + 4 * READ32(view)) + offset + 20, ~0u);
            const uint32_t slot = 0x357330 + 4 * READ32(view);
            const uint32_t table = READ32(slot);
            WRITE32(table + offset + 32, ~0u);
            WRITE32(visited + 4u * uint32_t(i + 1), 0);
            if (i + 1 == rooms || loopCheckpoint(ctx, runtime, 0x257700))
            {
                mult(i, 20, ctx->lo, ctx->hi);
                SET_GPR_S32(ctx, 2, slot);
                SET_GPR_S32(ctx, 3, table);
                SET_GPR_S32(ctx, 4, table + offset);
                SET_GPR_S32(ctx, 5, visited + 4u * uint32_t(i));
                SET_GPR_U64(ctx, 7, i + 1 < rooms);
                SET_GPR_S32(ctx, 9, i + 1);
                if (i + 1 < rooms) return;
            }
        }
    }
    const uint32_t last = 0x357340 + 4 * READ32(view);
    SET_GPR_S32(ctx, 2, last);
    SET_GPR_U64(ctx, 3, 0x357340);
    SET_GPR_S32(ctx, 4, -1);
    WRITE32(last, ~0u);
    ctx->pc = GPR_U32(ctx, 31);
}

template <unsigned saved>
TS_INL void pushPortalFrame(G_ARGS)
{
    const uint32_t sp = GPR_U32(ctx, 29) - 16 * (saved + 1);
    SET_GPR_S32(ctx, 29, sp);
    for (unsigned i = 0; i < saved; ++i)
        WRITE64(sp + 16 * i, GPR_U64(ctx, 16 + i));
    WRITE64(sp + 16 * saved, GPR_U64(ctx, 31));
}

template <unsigned saved>
TS_INL void popPortalFrame(G_ARGS)
{
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 16 * saved));
    for (unsigned i = saved; i--;)
        SET_GPR_U64(ctx, 16 + i, READ64(sp + 16 * i));
    SET_GPR_S32(ctx, 29, sp + 16 * (saved + 1));
    ctx->pc = GPR_U32(ctx, 31);
}

// bgPortalCalcBackFace (0x2578f0). Keep the actual side test in the
// function table so its independently checked implementation is used.
void nativePortalFaces(G_ARGS)
{
    unsigned depth = 0;
    const uint32_t gp = GPR_U32(ctx, 28);
enterRoom:
    pushPortalFrame<7>(G_PASS);
    {
        const uint64_t room = GPR_U64(ctx, 4);
        SET_GPR_U64(ctx, 21, room);
        const uint32_t table = READ32(gp - 0x5dc0);
        SET_GPR_S32(ctx, 5, table);
        const uint32_t offset = lo32(mult(room, 44, ctx->lo, ctx->hi));
        const uint32_t list = READ32(table + offset + 4);
        const uint32_t flag = READ32(gp - 0x476c) + 4 * lo32(room);
        const uint32_t seen = READ32(flag);
        const int32_t count = int32_t(READ32(list));
        SET_GPR_S32(ctx, 3, list);
        SET_GPR_S32(ctx, 6, flag);
        SET_GPR_S32(ctx, 2, seen);
        SET_GPR_S32(ctx, 4, count);
        if (seen) goto leave;
        WRITE32(flag, 1);
        SET_GPR_U64(ctx, 2, 1);
#if TS_XBOX60_QA
        ++portalWork.faces;
#endif
        if (count <= 0) goto leave;
        SET_GPR_S32(ctx, 20, list + 4);
        SET_GPR_S32(ctx, 18, count);
        SET_GPR_U64(ctx, 22, 48);
    }
nextLink:
    {
#if TS_XBOX60_QA
        ++portalWork.links;
#endif
        const uint32_t id = READ32(GPR_U32(ctx, 20));
        const uint32_t slot = READ32(gp - 0x5dbc) + 4 * id;
        const uint64_t delta = mult(id, 48, ctx->lo, ctx->hi);
        const uint32_t portal = READ32(slot);
        const uint64_t side = LW(portal);
        const uint64_t room = GPR_U64(ctx, 21);
        SET_GPR_S32(ctx, 2, slot);
        SET_GPR_U64(ctx, 3, delta);
        SET_GPR_S32(ctx, 16, portal);
        SET_GPR_U64(ctx, 17, side == room ? LW(portal + 4) : side);
        SET_GPR_S32(ctx, 19, READ32(gp - 0x5dd0) + lo32(delta));
        SET_GPR_U64(ctx, 4, room);
        SET_GPR_S32(ctx, 5, READ32(gp - 0x4dcc) + 0x374);
        SET_GPR_S32(ctx, 6, portal);
        if (!guestCall(G_PASS, 0x257860, 0x257998, 0x2579a0)) return;
        if (!GPR_U64(ctx, 2))
        {
            const uint32_t disabled = READ16(GPR_U32(ctx, 16) + 0x16) & 1u;
            SET_GPR_U64(ctx, 2, disabled);
            if (!disabled)
            {
                SET_GPR_U32(ctx, 31, 0x2579c0);
                SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
                ++depth;
                goto enterRoom;
            }
        }
    }
advance:
    SET_GPR_U64(ctx, 18, addiu(GPR_U64(ctx, 18), -1));
    SET_GPR_U64(ctx, 20, addiu(GPR_U64(ctx, 20), 4));
    if (GPR_U64(ctx, 18))
    {
        if (loopCheckpoint(ctx, runtime, 0x257960)) return;
        goto nextLink;
    }
leave:
    popPortalFrame<7>(G_PASS);
    if (!depth || ctx->pc != 0x2579c0) return;
    --depth;
    WRITE32(GPR_U32(ctx, 19) + 0x28, 0);
#if TS_XBOX60_QA
    ++portalWork.open;
#endif
    goto advance;
}

// bgPortalCalcRoomDepth (0x2579f8). Store the longest path seen so far
// per room. The current path is a separate list, reused by siblings.
void nativePortalDepth(G_ARGS)
{
    unsigned depth = 0;
    const uint32_t gp = GPR_U32(ctx, 28);
enterRoom:
    pushPortalFrame<6>(G_PASS);
    {
#if TS_XBOX60_QA
        ++portalWork.visits;
#endif
        const uint64_t room = GPR_U64(ctx, 4);
        const uint64_t level = GPR_U64(ctx, 5);
        SET_GPR_U64(ctx, 20, room);
        SET_GPR_U64(ctx, 19, level);
        SET_GPR_U64(ctx, 17, 0);
        const uint32_t table = READ32(gp - 0x5dc0);
        const uint32_t record = table + lo32(mult(room, 44, ctx->lo, ctx->hi));
        const uint32_t list = READ32(record + 4);
        const int32_t count = int32_t(READ32(list));
        SET_GPR_S32(ctx, 7, list);
        SET_GPR_S32(ctx, 8, count);
        const uint32_t path = READ32(gp - 0x476c);
        SET_GPR_S32(ctx, 4, path);
        if (gtz64(level))
        {
            for (uint32_t i = 0;;)
            {
                const uint32_t addr = path + 4 * i;
                const uint64_t ancestor = LW(addr);
                ++i;
                if (ancestor == room)
                {
#if TS_XBOX60_QA
                    ++portalWork.cycles;
#endif
                    SET_GPR_S32(ctx, 2, addr);
                    SET_GPR_U64(ctx, 3, ancestor);
                    SET_GPR_S32(ctx, 17, i);
                    goto leave;
                }
                if (!slt(sext32(i), level)) break;
                if (loopCheckpoint(ctx, runtime, 0x257a48))
                {
                    SET_GPR_S32(ctx, 2, 4 * i);
                    SET_GPR_U64(ctx, 3, ancestor);
                    SET_GPR_S32(ctx, 17, i);
                    return;
                }
            }
        }
        const uint32_t view = READ32(gp - 0x4dcc);
        SET_GPR_S32(ctx, 6, view);
        WRITE32(path + 4 * lo32(level), lo32(room));
        SET_GPR_U64(ctx, 4, 0x357330);
        const uint32_t offset = lo32(mult(room, 20, ctx->lo, ctx->hi));
        const uint32_t values = READ32(0x357330 + 4 * READ32(view));
        const uint32_t order = values + offset;
        SET_GPR_S32(ctx, 3, values);
        SET_GPR_S32(ctx, 5, order);
        const uint64_t old = LW(order);
        const uint64_t further = slt(old, level);
        SET_GPR_U64(ctx, 2, further);
        if (!old) goto leave;
        SET_GPR_U64(ctx, 2, 0x350000);
        if (!further) goto leave;
#if TS_XBOX60_QA
        ++portalWork.ordered;
#endif
        WRITE32(order, lo32(level));
        const uint32_t index = 4 * READ32(view);
        const uint32_t last = 0x357340 + index;
        SET_GPR_S32(ctx, 3, index);
        SET_GPR_S32(ctx, 2, last);
        const uint64_t extend = slt(LW(last), level);
        SET_GPR_U64(ctx, 4, extend);
        if (extend) WRITE32(last, lo32(level));
        SET_GPR_S32(ctx, 18, list + 4);
        if (count <= 0) goto leave;
        SET_GPR_S32(ctx, 17, count);
        SET_GPR_U64(ctx, 21, 48);
    }
nextLink:
    {
#if TS_XBOX60_QA
        ++portalWork.edges;
#endif
        const uint32_t id = READ32(GPR_U32(ctx, 18));
        const uint32_t portals = READ32(gp - 0x5dbc);
        const uint64_t offset = mult(id, 48, ctx->lo, ctx->hi);
        const uint32_t flags = READ32(gp - 0x5dd0) + lo32(offset);
        const uint32_t portal = READ32(portals + 4 * id);
        const uint32_t closed = READ32(flags + 0x28);
        SET_GPR_S32(ctx, 3, portals);
        SET_GPR_U64(ctx, 5, offset);
        SET_GPR_S32(ctx, 16, portal);
        SET_GPR_S32(ctx, 4, flags);
        SET_GPR_S32(ctx, 2, closed);
        if (!closed)
        {
            SET_GPR_U64(ctx, 4, GPR_U64(ctx, 20));
            SET_GPR_S32(ctx, 5, READ32(gp - 0x4dcc) + 0x374);
            SET_GPR_S32(ctx, 6, portal);
            if (!guestCall(G_PASS, 0x257860, 0x257b28, 0x257b30)) return;
            if (!GPR_U64(ctx, 2))
            {
                const uint32_t current = GPR_U32(ctx, 16);
                const uint64_t side = LW(current);
                SET_GPR_U64(ctx, 4, side == GPR_U64(ctx, 20) ? LW(current + 4) : side);
                SET_GPR_U32(ctx, 31, 0x257b4c);
                SET_GPR_U64(ctx, 5, addiu(GPR_U64(ctx, 19), 1));
                ++depth;
                goto enterRoom;
            }
        }
    }
advance:
    SET_GPR_U64(ctx, 17, addiu(GPR_U64(ctx, 17), -1));
    SET_GPR_U64(ctx, 18, addiu(GPR_U64(ctx, 18), 4));
    if (GPR_U64(ctx, 17))
    {
        if (loopCheckpoint(ctx, runtime, 0x257af0)) return;
        goto nextLink;
    }
leave:
    popPortalFrame<6>(G_PASS);
    if (!depth || ctx->pc != 0x257b4c) return;
    --depth;
    goto advance;
}

// bgRoomCalcClip (0x257b80). Room zero in the ordering covers the
// viewport. Other rooms take the union of visible incoming rectangles.
// If that union is empty, mark outgoing portals before the next room.
void nativeRoomClip(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t view = READ32(gp - 0x4dcc);
    const uint64_t room = GPR_U64(ctx, 4);
    const uint32_t sp = GPR_U32(ctx, 29) - 32;
    const uint32_t roomTable = READ32(gp - 0x5dc0);
    const uint32_t list = READ32(roomTable + 44 * lo32(room) + 4);
    const uint32_t offset = lo32(mult(room, 20, ctx->lo, ctx->hi));
    auto slot = [&] { return 0x357330u + 4 * READ32(view); };
    const uint32_t table = READ32(slot());
    const int32_t count = int32_t(READ32(list));
    SET_GPR_S32(ctx, 29, sp);
    SET_GPR_U64(ctx, 11, room);
    SET_GPR_S32(ctx, 13, view);
    SET_GPR_S32(ctx, 14, count);
    SET_GPR_S32(ctx, 15, list);
    SET_GPR_U64(ctx, 24, 0x350000);
    if (READ32(table + offset) == 0)
    {
        const uint32_t x0 = READ32(0x3299f0), y0 = READ32(0x329a04);
        const uint32_t x1 = READ32(0x3299f4), y1 = READ32(0x329a08);
        WRITE32(sp, x0);
        WRITE32(sp + 4, y0);
        WRITE32(sp + 16, x1);
        WRITE32(sp + 20, y1);
    }
    else
    {
        SET_GPR_S32(ctx, 5, roomTable);
        SET_GPR_S32(ctx, 6, table);
        WRITE32(sp + 4, 10000);
        WRITE32(sp + 20, ~0u);
        WRITE32(sp, 10000);
        WRITE32(sp + 16, ~0u);
        SET_GPR_U64(ctx, 8, 0);
        int32_t xmax = -1;
        SET_GPR_S32(ctx, 12, xmax);
        // The original revisits the list only when xmax stays negative.
        for (unsigned pass = 0; count > 0 && pass < 2 && xmax < 0; ++pass)
        {
#if TS_XBOX60_QA
            portalWork.second += pass;
#endif
            const uint32_t portals = READ32(gp - 0x5dbc);
            const uint32_t records = READ32(gp - 0x5dd0);
            SET_GPR_S32(ctx, 9, records);
            SET_GPR_S32(ctx, 10, portals);
            for (int32_t i = 0; i < count; ++i)
            {
                const uint32_t id = READ32(list + 4u * uint32_t(i + 1));
                const uint32_t record = records + 48 * id;
                const bool hidden = READ32(record + 0x2c) != 0;
                const uint32_t portal = READ32(portals + 4 * id);
                uint32_t current = 0, other = 0;
                if (!hidden)
                {
                    const uint64_t side = LW(portal);
                    const uint32_t neighbour = side == room ? READ32(portal + 4) : lo32(side);
                    const uint32_t base = READ32(slot());
                    other = base + 20 * neighbour;
                    current = base + offset;
                    const bool incoming = int32_t(READ32(other)) < int32_t(READ32(current));
                    if (!pass && incoming)
                    {
                        const int32_t x = int32_t(READ32(record + 0x18));
                        if (x < int32_t(READ32(sp))) WRITE32(sp, x);
                        const int32_t y = int32_t(READ32(record + 0x1c));
                        if (y < int32_t(READ32(sp + 4))) WRITE32(sp + 4, y);
                        const int32_t right = int32_t(READ32(record + 0x20));
                        if (right > xmax)
                        {
                            xmax = right;
                            WRITE32(sp + 16, right);
                        }
                        const int32_t bottom = int32_t(READ32(record + 0x24));
                        if (bottom > int32_t(READ32(sp + 20))) WRITE32(sp + 20, bottom);
                    }
                    else if (pass && !incoming)
                        WRITE32(record + 0x2c, 1);
                }
                SET_GPR_S32(ctx, 7, record);
                if (!hidden)
                {
                    SET_GPR_S32(ctx, 5, current);
                    SET_GPR_U64(ctx, 6, 0x357330);
                }
                if (i + 1 == count || loopCheckpoint(ctx, runtime, pass ? 0x257d28 : 0x257c30))
                {
                    SET_GPR_S32(ctx, 8, i + 1);
                    SET_GPR_S32(ctx, 12, xmax);
                    if (i + 1 < count)
                    {
                        if (hidden) mult(id, 48, ctx->lo, ctx->hi);
                        else mult(room, 20, ctx->lo, ctx->hi);
                        SET_GPR_U64(ctx, 2, 1);
                        SET_GPR_S32(ctx, 3, 4u * uint32_t(i + 1));
                        SET_GPR_S32(ctx, 4, hidden ? 48u : other);
                        return;
                    }
                }
            }
        }
    }
#if TS_XBOX60_QA
    ++portalWork.clips;
#endif
    WRITE32(READ32(slot()) + offset + 4, READ32(sp));
    WRITE32(READ32(slot()) + offset + 8, READ32(sp + 4));
    WRITE32(READ32(slot()) + offset + 12, READ32(sp + 16));
    const uint32_t finalSlot = slot();
    const uint32_t base = READ32(finalSlot);
    const uint32_t bottom = READ32(sp + 20);
    WRITE32(base + offset + 16, bottom);
    SET_GPR_S32(ctx, 2, base);
    SET_GPR_S32(ctx, 3, finalSlot);
    SET_GPR_S32(ctx, 4, base + offset);
    SET_GPR_S32(ctx, 5, bottom);
    SET_GPR_U64(ctx, 6, 0x357330);
    SET_GPR_S32(ctx, 29, sp + 32);
    ctx->pc = GPR_U32(ctx, 31);
}

// bgPortalTick (0x2586c0). Keep the game's room order. Between calls
// only the room index changes, so defer the multiplication result and
// volatile registers for skipped rooms until a call, yield or loop exit.
void nativePortalTick(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t stack = GPR_U32(ctx, 29) - 0xa0;
    SET_GPR_S32(ctx, 29, stack);
    const uint32_t player = READ32(gp - 0x4dcc);
    WRITE64(stack + 0x90, GPR_U64(ctx, 31));
    for (unsigned i = 0; i < 5; ++i)
        WRITE64(stack + 0x40 + i * 16, GPR_U64(ctx, 16 + i));
    const uint32_t primary = READ32(player + 0x380);
    SET_GPR_S32(ctx, 16, primary ? primary : READ32(player + 0x384));
    SET_GPR_S32(ctx, 2, player);
    SET_GPR_S32(ctx, 6, READ32(player + 0x6e4));
    SET_GPR_S32(ctx, 4, stack);
    SET_GPR_S32(ctx, 5, READ32(player + 0x6e0));
    if (!guestCall(G_PASS, 0x2d5e98, 0x2586f4, 0x2586fc)) return;
    if (!guestCall(G_PASS, 0x257680, 0x2586fc, 0x258704)) return;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
    if (!guestCall(G_PASS, 0x2578f0, 0x258704, 0x25870c)) return;
    const int32_t rooms = int32_t(READ32(gp - 0x5d9c));
    SET_GPR_S32(ctx, 6, rooms);
    SET_GPR_U64(ctx, 20, 0x350000);
    if (rooms > 0)
    {
        const uint32_t path = READ32(gp - 0x476c);
        SET_GPR_S32(ctx, 5, path);
        for (int32_t i = 0; i < rooms; ++i)
        {
            const uint32_t entry = path + 4u * uint32_t(i);
            WRITE32(entry + 4, 0);
            if (i + 1 == rooms || loopCheckpoint(ctx, runtime, 0x258720))
            {
                SET_GPR_S32(ctx, 2, entry);
                SET_GPR_U64(ctx, 3, i + 1 < rooms);
                SET_GPR_S32(ctx, 4, i + 1);
                if (i + 1 < rooms) return;
            }
        }
    }
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
    SET_GPR_U64(ctx, 5, 0);
    if (!guestCall(G_PASS, 0x2579f8, 0x25874c, 0x258754)) return;
    uint32_t view = READ32(gp - 0x4dcc);
    const uint32_t last = 0x357340 + 4 * READ32(view);
    const int32_t highest = int32_t(READ32(last));
    SET_GPR_S32(ctx, 7, view);
    SET_GPR_U64(ctx, 2, 0x357340);
    SET_GPR_S32(ctx, 3, last);
    SET_GPR_S32(ctx, 4, highest);
    SET_GPR_U64(ctx, 18, 0);
    if (highest >= 0)
    {
        uint32_t count = READ32(gp - 0x5d9c);
        SET_GPR_S32(ctx, 6, count);
        SET_GPR_U64(ctx, 16, 1);
        for (uint32_t level = 0;;)
        {
            SET_GPR_U64(ctx, 19, 0x350000);
            SET_GPR_S32(ctx, 17, level + 1);
            uint32_t index = READ32(view);
            uint32_t slot = 0x357330 + 4 * index;
            uint32_t table = int32_t(count + 1) > 1 ? READ32(slot) : 0;
            for (uint32_t id = 1; int32_t(id) < int32_t(count + 1);)
            {
#if TS_XBOX60_QA
                ++portalWork.scanned;
#endif
                const uint32_t order = READ32(table + 20 * id);
                const bool selected = order == level;
                if (selected)
                {
                    mult(id, 20, ctx->lo, ctx->hi);
                    SET_GPR_S32(ctx, 16, id);
                    SET_GPR_S32(ctx, 2, order);
                    SET_GPR_S32(ctx, 3, table);
                    SET_GPR_S32(ctx, 4, id);
                    SET_GPR_U64(ctx, 5, 0x357330);
                    if (!guestCall(G_PASS, 0x257b80, 0x2587c0, 0x2587c8)) return;
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16));
                    SET_GPR_U64(ctx, 5, GPR_U64(ctx, 29));
                    if (!guestCall(G_PASS, 0x258108, 0x2587cc, 0x2587d4)) return;
                    view = READ32(gp - 0x4dcc);
                    count = READ32(gp - 0x5d9c);
                    SET_GPR_S32(ctx, 7, view);
                    SET_GPR_S32(ctx, 6, count);
                    index = READ32(view);
                }
                ++id;
                const bool more = int32_t(id) < int32_t(count + 1);
                if (!more || loopCheckpoint(ctx, runtime, 0x258798))
                {
                    if (!selected)
                    {
                        mult(id - 1, 20, ctx->lo, ctx->hi);
                        SET_GPR_S32(ctx, 3, table);
                        SET_GPR_S32(ctx, 4, table + 20 * (id - 1));
                        SET_GPR_U64(ctx, 5, 0x357330);
                    }
                    SET_GPR_S32(ctx, 2, index);
                    SET_GPR_S32(ctx, 16, id);
                    if (more) return;
                    break;
                }
                if (selected)
                {
                    slot = 0x357330 + 4 * index;
                    table = READ32(slot);
                }
            }
            const uint32_t limit = 0x357340 + 4 * index;
            ++level;
            const bool done = int32_t(READ32(limit)) < int32_t(level);
            SET_GPR_U64(ctx, 4, 0x357340);
            SET_GPR_S32(ctx, 18, level);
            SET_GPR_S32(ctx, 2, limit);
            SET_GPR_U64(ctx, 3, done);
            SET_GPR_U64(ctx, 16, 1);
            if (done) break;
            if (loopCheckpoint(ctx, runtime, 0x258780)) return;
        }
    }
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + 0x90));
    for (unsigned i = 5; i--;) SET_GPR_U64(ctx, 16 + i, READ64(sp + 0x40 + i * 16));
    SET_GPR_S32(ctx, 29, sp + 0xa0);
    ctx->pc = GPR_U32(ctx, 31);
}

// A small cyclic level, an alternate connection and a disconnected
// room. All tables, records, path entries and frames fit in the scratch.
constexpr SavedRegion kVisibilityGlobals[] = {
    {kViewportIndexPointer, 4}, {kViewportRoomTables, 32}, {kRoomTableAddress, 4},
    {kPortalTableAddress, 4}, {kPortalRecordsAddress, 4}, {kRoomCountAddress, 8},
    {kGameGp - 0x476c, 4}, {kViewportAddress, 40}, {kClipPlanesAddress, 24},
};
constexpr unsigned kVisibilityCount = sizeof(kVisibilityGlobals) / sizeof(kVisibilityGlobals[0]);

void setupPortalGraph(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    constexpr uint32_t view = kScratch, rooms = view + 0x400, lists = view + 0x560;
    constexpr uint32_t portals = view + 0x700, geometry = view + 0x800, records = view + 0xa00;
    constexpr uint32_t order = view + 0xc00, path = view + 0xd00;
    const unsigned player = rng.next() % 4;
    const bool coplanar = (rng.next() & 3u) == 0;
    auto put = [&](uint32_t addr, uint32_t value) { writeTestWord(rdram, addr, value); };
    put(kViewportAddress, 10);
    put(kViewportAddress + 4, 320);
    put(kViewportAddress + 20, 12);
    put(kViewportAddress + 24, 224);
    put(kViewportIndexPointer, view);
    put(view, player);
    put(kViewportRoomTables + 4 * player, order);
    put(kViewportRoomTables + 16 + 4 * player, ~0u);
    put(kRoomTableAddress, rooms);
    put(kPortalTableAddress, portals);
    put(kPortalRecordsAddress, records);
    put(kRoomCountAddress, rng.next() % 8 - 1u);
    put(kRoomCountAddress + 4, rng.next() % 8 - 1u);
    put(kGameGp - 0x476c, path);
    for (unsigned k = 0; k < 3; ++k)
        put(view + 0x374 + 4 * k, coplanar ? 0 : nearFloat(rng, 0.f, 3.f));
    for (unsigned room = 1; room <= 6; ++room)
    {
        put(rooms + 44 * room + 4, lists + 32 * room);
        put(lists + 32 * room, 0);
        put(order + 20 * room, (rng.next() & 7) ? ~0u : rng.next() % 3);
        put(path + 4 * room, 0);
    }
    auto connect = [&](unsigned room, unsigned id) {
        const uint32_t list = lists + 32 * room;
        const uint32_t count = readTestWord(rdram, list) + 1;
        put(list, count);
        put(list + 4 * count, id);
    };
    for (unsigned id = 1; id <= 6; ++id)
    {
        const unsigned a = id == 6 ? 2 : id, b = id == 6 ? 4 : id % 5 + 1;
        const uint32_t portal = geometry + 64 * id;
        connect(a, id);
        connect(b, id);
        put(portals + 4 * id, portal);
        put(portal, a);
        put(portal + 4, b);
        put(portal + 0x14, (rng.next() & 7) == 0 ? 0x10000u : 0);
        for (unsigned k = 0; k < 3; ++k)
        {
            put(portal + 8 + 4 * k, nearFloat(rng, 0.f, 1.f));
            put(portal + 0x18 + 4 * k, coplanar ? 0 : nearFloat(rng, 0.f, 2.f));
        }
        const uint32_t rect = records + 48 * id;
        put(rect + 0x18, rng.next() % 320);
        put(rect + 0x1c, rng.next() % 224);
        put(rect + 0x20, (rng.next() & 3) ? 320 + rng.next() % 320 : ~0u);
        put(rect + 0x24, 224 + rng.next() % 224);
        put(rect + 0x28, (rng.next() & 7) == 0);
        put(rect + 0x2c, (rng.next() & 3) == 0);
    }
    R5900Context *ctx = &c;
    const uint32_t start = 1 + rng.next() % 6;
    if (rng.next() & 1)
    {
        put(order + 20 * start, rng.next() % 5);
        put(order + 20 * (start % 5 + 1), 0);
    }
    SET_GPR_U32(ctx, 4, start);
    SET_GPR_U32(ctx, 5, rng.next() % 3);
    put(path, (rng.next() & 3) == 0 ? start : 0);
    if ((rng.next() & 7) == 0) put(path + 4 * start, 1);
}

// Exercise both camera room fields, the empty scan and selection at
// different positions. Keep this fixture independent of the live level's
// polygon pool. Multi-room edges are covered by the graph cases above.
void setupPortalTick(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    setupPortalGraph(rng, c, rdram);
    const uint32_t start = 1 + rng.next() % 6;
    const uint32_t view = kScratch, matrix = kScratch + 0xe00;
    auto put = [&](uint32_t addr, uint32_t value) { writeTestWord(rdram, addr, value); };
    put(view + 0x380, rng.next() & 1 ? start : 0);
    put(view + 0x384, start);
    put(view + 0x6e0, matrix);
    put(view + 0x6e4, matrix + 64);
    fillMatrix(rng, rdram, matrix);
    fillMatrix(rng, rdram, matrix + 64);
    put(kViewportAddress + 8, 0);
    put(kViewportAddress + 16, 320);
    put(kViewportAddress + 28, 0);
    put(kViewportAddress + 36, 224);
    put(kRoomCountAddress, rng.next() & 7 ? 6 : 0);
    put(kRoomCountAddress + 4, 0);
    const uint32_t rooms = readTestWord(rdram, kRoomTableAddress);
    const uint32_t order = readTestWord(rdram, kViewportRoomTables + 4 * readTestWord(rdram, view));
    for (unsigned room = 1; room <= 6; ++room)
    {
        const uint32_t list = readTestWord(rdram, rooms + 44 * room + 4);
        put(list, 0);
        put(order + 20 * room, ~0u);
    }
}
