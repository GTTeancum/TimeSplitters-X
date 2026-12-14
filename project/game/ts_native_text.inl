// HUD and menu text. Each character keeps the original dispatch and
// loop safe points. Special glyphs resume inside the same guest frame.
#if TS_XBOX60_QA
struct TextWork
{
    uint32_t strings, outlines, glyphs, sizes, offsets, pairs, fixed, spaces, special, clipped;
} textWork{};
void reportTextWork(XboxReportLine &line)
{
    static TextWork last{};
    const auto &s = textWork;
    line.add(" strings=%u outlines=%u glyphs=%u sizes=%u offsets=%u pairs=%u",
             s.strings - last.strings, s.outlines - last.outlines, s.glyphs - last.glyphs,
             s.sizes - last.sizes, s.offsets - last.offsets, s.pairs - last.pairs);
    line.add(" fixed=%u spaces=%u special=%u clipped=%u", s.fixed - last.fixed,
             s.spaces - last.spaces, s.special - last.special, s.clipped - last.clipped);
    last = s;
}
[[maybe_unused]] const bool textReport = xboxRegisterReportLine("[TS:text]", &reportTextWork);
#endif

// dlSetDitherMatrix. The two bytes between the length and address
// include a tag byte which must survive even when the mode changes.
void nativeTextDither(G_ARGS)
{
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint64_t old = LW(gp - 0x4b54), mode = GPR_U64(ctx, 4);
    if (mode != old && mode != ~0ull)
    {
        uint32_t list = READ32(gp - 0x6c60);
        if (mode <= 2)
        {
            const uint32_t ref = 0x380770 + 48u * lo32(mode);
            WRITE8(list + 3, 0x30);
            list = READ32(gp - 0x6c60);
            WRITE32(list + 4, ref);
            WRITE16(list, 3);
            list += 16;
            WRITE32(gp - 0x6c60, list);
            SET_GPR_U64(ctx, 3, ref);
            SET_GPR_U64(ctx, 5, 3);
        }
        SET_GPR_U64(ctx, 4, sext32(list));
        WRITE32(gp - 0x4b54, lo32(mode));
    }
    SET_GPR_U64(ctx, 6, mode);
    SET_GPR_U64(ctx, 7, old);
    SET_GPR_U64(ctx, 2, old);
    returnToCaller(ctx);
}

// GetXOffset. The font holds 96 records of three words. The first
// two select the pair adjustment and the third is the single bearing.
// Both byte lookups use the live language table. Preserve the unused
// register results too, including HI/LO after the last multiply.
void nativeTextOffset(G_ARGS)
{
#if TS_XBOX60_QA
    ++textWork.offsets;
#endif
    const uint64_t str = GPR_U64(ctx, 4);
    const uint64_t font = LW(GPR_U32(ctx, 28) - 0x6564);
    uint64_t v1 = LBU(lo32(str)), a1 = str;
    const uint64_t pairs = LW(lo32(font) + 4);
    uint64_t a0;
    if (v1 & 128u)
    {
        v1 = 0x319920u + (v1 & 127u);
        a0 = addiu(LBU(lo32(v1)), -32);
    }
    else a0 = addiu(v1, -32);
    uint64_t advance = 0;
    if (a0 < 96u && pairs)
    {
        v1 = mult(a0, 12u, ctx->lo, ctx->hi);
        const uint32_t entry = lo32(pairs) + lo32(v1);
        advance = LW(entry + 8);
        if (READ32(lo32(font) + 8))
        {
            v1 = LBU(lo32(str) + 1);
            a1 = mult(a0, 12u, ctx->lo, ctx->hi);
            const uint64_t right = LW(entry + 4);
            SET_GPR_U64(ctx, 9, right);
            if (v1 && v1 != 10u)
            {
                if (v1 & 128u)
                {
                    a0 = LBU(0x319920u + (lo32(v1) & 127u));
                    a1 = addiu(a0, -32);
                }
                else a1 = addiu(v1, -32);
                v1 = 12u;
                if (a1 < 96u)
                {
                    const uint32_t next = lo32(mult(a1, 12u, ctx->lo, ctx->hi));
                    a0 = mult(right, 11u, ctx->lo, ctx->hi);
                    const uint64_t index = addu(a0, LW(lo32(pairs) + next));
                    v1 = index < 121u;
                    a1 = LW(lo32(font) + 8);
                    if (v1)
                    {
                        v1 = LW(lo32(a1) + 4 * lo32(index));
                        advance = addu(advance, v1);
#if TS_XBOX60_QA
                        ++textWork.pairs;
#endif
                    }
                }
            }
        }
    }
    SET_GPR_U64(ctx, 2, advance);
    SET_GPR_U64(ctx, 3, v1);
    SET_GPR_U64(ctx, 4, a0);
    SET_GPR_U64(ctx, 5, a1);
    SET_GPR_U64(ctx, 6, pairs);
    SET_GPR_U64(ctx, 7, font);
    SET_GPR_U64(ctx, 8, advance);
    returnToCaller(ctx);
}

TS_INL bool textOffsetCall(G_ARGS, uint32_t site)
{
#if TS_NATIVE_CALL_SLOTS && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS
    constexpr uint32_t slot = ps2SlotOf(0x2022a8u);
    if constexpr (slot != PS2X_NO_FUNCTION_SLOT)
        if (g_ps2RecompiledFunctionTable[slot] == &nativeTextOffset)
        {
            SET_GPR_U32(ctx, 31, site + 8);
            PS2X_CALL_ENTRY(nativeTextOffset, 0x2022a8u, site + 8, return false);
            return true;
        }
#endif
    return guestCall(G_PASS, 0x2022a8u, site, site + 8);
}

// The three text routines use 16-byte stack slots with only the low
// half saved. MOVN can change the upper half across a call.
template<unsigned size, unsigned first, unsigned count>
TS_INL uint32_t textFrame(G_ARGS)
{
    const uint32_t sp = GPR_U32(ctx, 29) - size;
    SET_GPR_U64(ctx, 29, sext32(sp));
#pragma clang loop unroll(full)
    for (unsigned i = 0; i < count; ++i)
        WRITE64(sp + first + 16 * i, GPR_U64(ctx, 16 + i));
    if constexpr (count == 8) WRITE64(sp + size - 32, GPR_U64(ctx, 30));
    WRITE64(sp + size - 16, GPR_U64(ctx, 31));
    return sp;
}

template<unsigned size, unsigned first, unsigned count>
TS_INL void closeTextFrame(G_ARGS)
{
    const uint32_t sp = GPR_U32(ctx, 29);
    SET_GPR_U64(ctx, 31, READ64(sp + size - 16));
    if constexpr (count == 8) SET_GPR_U64(ctx, 30, READ64(sp + size - 32));
#pragma clang loop unroll(full)
    for (unsigned i = 0; i < count; ++i)
        SET_GPR_U64(ctx, 16 + i, READ64(sp + first + 16 * i));
    SET_GPR_U64(ctx, 29, sext32(sp + size));
    returnToCaller(ctx);
}

// Measure the maximum pen extent, including additional lines and
// half-line shifts. Drawing and measuring have different punctuation
// advances. Keep the two sets of rules independent.
void nativeTextSize(G_ARGS)
{
#if TS_XBOX60_QA
    ++textWork.sizes;
#endif
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t sp = textFrame<0xc0, 0x20, 8>(G_PASS);
    const uint64_t font = LW(gp - 0x6564);
    SET_GPR_U64(ctx, 7, font);
    SET_GPR_U64(ctx, 21, 0);
    SET_GPR_U64(ctx, 20, 0);
    SET_GPR_U64(ctx, 19, 0);
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 6));
    WRITE32(sp, GPR_U32(ctx, 4));
    WRITE32(sp + 4, GPR_U32(ctx, 5));
    const uint32_t flags = READ8(gp - 0x654b);
    const unsigned shift = flags & 1u;
    const uint64_t line = sra32(LW(lo32(font) + 12), shift);
    SET_GPR_U64(ctx, 3, flags);
    SET_GPR_U64(ctx, 18, shift);
    SET_GPR_U64(ctx, 8, LW(lo32(font)));
    SET_GPR_U64(ctx, 2, line);
    WRITE32(sp + 8, lo32(line));
    if (!GPR_U64(ctx, 17))
    {
        WRITE32(GPR_U32(ctx, 4), 0);
        SET_GPR_U64(ctx, 2, LW(sp + 4));
        WRITE32(GPR_U32(ctx, 2), 0);
        return closeTextFrame<0xc0, 0x20, 8>(G_PASS);
    }
    SET_GPR_U64(ctx, 5, LBU(GPR_U32(ctx, 17)));
    SET_GPR_U64(ctx, 3, LW(sp + 8));
    if (GPR_U64(ctx, 5))
    {
        SET_GPR_U64(ctx, 30, 10);
        SET_GPR_U64(ctx, 23, 0);
        SET_GPR_U64(ctx, 22, 0);
        SET_GPR_U64(ctx, 3, sra32(GPR_U64(ctx, 3), 1));
        WRITE32(sp + 12, GPR_U32(ctx, 3));
        for (;;)
        {
            const uint32_t ch = READ8(GPR_U32(ctx, 17));
            if (ch == '^' || (ch & 128u) || ch != GPR_U32(ctx, 5))
            {
#if TS_XBOX60_QA
                ++textWork.special;
#endif
                ctx->pc = 0x202b20;
                return textSize_0x202a88(G_PASS);
            }
            SET_GPR_U64(ctx, 4, ch);
            SET_GPR_U64(ctx, 6, ch);
            if (ch == 10)
            {
                SET_GPR_U64(ctx, 19, 0);
                SET_GPR_U64(ctx, 22, addu(GPR_U64(ctx, 22), LW(sp + 8)));
            }
            else if (ch == 96)
            {
                SET_GPR_U64(ctx, 3, LW(sp + 12));
                SET_GPR_U64(ctx, 23, addu(GPR_U64(ctx, 23), GPR_U64(ctx, 3)));
            }
            else
            {
                const uint32_t glyph = GPR_U32(ctx, 8) + lo32(mult(ch, 10, ctx->lo, ctx->hi)) - 320;
                SET_GPR_U64(ctx, 16, sext32(glyph));
                uint64_t advance;
                if (READ8(gp - 0x654b) & 2u)
                {
                    if (ch == '/') advance = 6;
                    else if (ch == '.' || ch == ':') advance = 5;
                    else advance = sra32(LW(READ32(gp - 0x6564) + 20), shift);
                }
                else
                {
                    SET_GPR_U64(ctx, 2, 47);
                    SET_GPR_U64(ctx, 3, ch);
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17));
                    WRITE128(sp + 16, GPR_VEC(ctx, 8));
                    if (!textOffsetCall(G_PASS, 0x202cc0)) return;
                    const uint64_t width = LHU(GPR_U32(ctx, 16) + 4);
                    SET_GPR_VEC(ctx, 8, READ128(sp + 16));
                    advance = sra32(addu(width, GPR_U64(ctx, 2)), shift);
                }
                const uint32_t record = GPR_U32(ctx, 16);
                const uint64_t pen = addu(GPR_U64(ctx, 19), advance);
                const uint64_t right = addiu(pen, -1);
                const uint64_t bottom = sra32(addu(LB(record + 8), LHU(record + 6)), shift);
                const uint64_t y = addu(addu(GPR_U64(ctx, 22), GPR_U64(ctx, 23)), bottom);
                SET_GPR_U64(ctx, 19, pen);
                SET_GPR_U64(ctx, 3, bottom);
                SET_GPR_U64(ctx, 4, slt(GPR_U64(ctx, 21), right));
                SET_GPR_U64(ctx, 6, y);
                SET_GPR_U64(ctx, 2, right);
                if (GPR_U64(ctx, 4)) SET_GPR_VEC(ctx, 21, GPR_VEC(ctx, 2));
                if (slt(GPR_U64(ctx, 20), y)) SET_GPR_VEC(ctx, 20, GPR_VEC(ctx, 6));
            }
            SET_GPR_U64(ctx, 17, addiu(GPR_U64(ctx, 17), 1));
            const uint32_t next = READ8(GPR_U32(ctx, 17));
            SET_GPR_U64(ctx, 2, next);
            SET_GPR_U64(ctx, 5, next);
            if (!next) break;
            if (loopCheckpoint(ctx, runtime, 0x202b20)) return;
        }
    }
    SET_GPR_U64(ctx, 2, LW(sp));
    WRITE32(GPR_U32(ctx, 2), GPR_U32(ctx, 21));
    SET_GPR_U64(ctx, 3, LW(sp + 4));
    WRITE32(GPR_U32(ctx, 3), GPR_U32(ctx, 20));
    closeTextFrame<0xc0, 0x20, 8>(G_PASS);
}

// Keep the pen and caller-owned output pointers distinct. A newline
// resets to the original x, even after an earlier line crossed the edge.
void nativeTextPrint(G_ARGS)
{
#if TS_XBOX60_QA
    ++textWork.strings;
#endif
    const uint32_t gp = GPR_U32(ctx, 28);
    const uint32_t sp = textFrame<0xf0, 0x50, 8>(G_PASS);
    const uint32_t font = READ32(gp - 0x6564);
    SET_GPR_U64(ctx, 22, GPR_U64(ctx, 6));
    WRITE32(sp + 16, GPR_U32(ctx, 4));
    WRITE32(sp + 20, GPR_U32(ctx, 5));
    const uint32_t flags = READ8(gp - 0x654b);
    const unsigned shift = flags & 1u;
    SET_GPR_U64(ctx, 3, flags);
    SET_GPR_U64(ctx, 20, shift);
    WRITE32(sp + 24, GPR_U32(ctx, 7));
    WRITE32(sp + 32, READ32(font));
    SET_GPR_U64(ctx, 2, LW(GPR_U32(ctx, 5)));
    SET_GPR_U64(ctx, 21, LW(GPR_U32(ctx, 4)));
    WRITE32(sp + 28, GPR_U32(ctx, 2));
    if (!GPR_U64(ctx, 22)) return closeTextFrame<0xf0, 0x50, 8>(G_PASS);

    SET_GPR_U64(ctx, 2, flags & 8u);
    if (!(flags & 8u))
    {
        SET_GPR_U64(ctx, 4, 2);
        if (!guestCall(G_PASS, 0x2b7df0u, 0x20255c, 0x202564)) return;
        WRITE32(sp + 40, GPR_U32(ctx, 2));
    }
    SET_GPR_U64(ctx, 4, 0);
    if (!callSpriteDepth(G_PASS, 0x202568)) return;
    WRITE32(sp + 36, GPR_U32(ctx, 2));
    SET_GPR_U64(ctx, 2, LW(gp - 0x6564));
    SET_GPR_U64(ctx, 4, LW(GPR_U32(ctx, 2) + 16));
    if (!guestCall(G_PASS, 0x2b7ad0u, 0x202578, 0x202580)) return;

    uint32_t ch = READ8(GPR_U32(ctx, 22));
    SET_GPR_U64(ctx, 5, ch);
    SET_GPR_U64(ctx, 4, ch);
    SET_GPR_U64(ctx, 6, LW(sp + 16));
    while (ch)
    {
        if (ch == '^' || (ch & 128u))
        {
#if TS_XBOX60_QA
            ++textWork.special;
#endif
            ctx->pc = 0x202590;
            return textPrint_0x2024f0(G_PASS);
        }
        SET_GPR_U64(ctx, 3, ch);
        SET_GPR_U64(ctx, 2, slti(GPR_U64(ctx, 21), 640));
        if (ch == 10)
        {
            SET_GPR_U64(ctx, 3, LW(gp - 0x6564));
            SET_GPR_U64(ctx, 2, sra32(LW(GPR_U32(ctx, 3) + 12), shift));
            SET_GPR_U64(ctx, 6, LW(sp + 16));
            SET_GPR_U64(ctx, 21, LW(GPR_U32(ctx, 6)));
            SET_GPR_U64(ctx, 7, addu(LW(sp + 28), GPR_U64(ctx, 2)));
            WRITE32(sp + 28, GPR_U32(ctx, 7));
        }
        else
        {
            SET_GPR_U64(ctx, 9, LW(sp + 28));
            if (!GPR_U64(ctx, 2) || !slti(GPR_U64(ctx, 9), 224))
            {
#if TS_XBOX60_QA
                ++textWork.clipped;
#endif
                break;
            }
            SET_GPR_U64(ctx, 6, 0x320000);
            SET_GPR_U64(ctx, 17, ch);
            SET_GPR_U64(ctx, 4, 10);
            SET_GPR_U64(ctx, 7, LW(sp + 32));
            const uint64_t offset = addiu(mult(ch, 10, ctx->lo, ctx->hi), -320);
            SET_GPR_U64(ctx, 16, addu(GPR_U64(ctx, 7), offset));
            SET_GPR_U64(ctx, 3, 32);
            const bool fixed = (READ8(gp - 0x654b) & 2u) != 0;
            if (ch == ' ')
            {
#if TS_XBOX60_QA
                ++textWork.spaces;
#endif
                if (fixed) SET_GPR_U64(ctx, 3, LW(READ32(gp - 0x6564) + 20));
                const auto width = fixed ? GPR_U64(ctx, 3) : LHU(GPR_U32(ctx, 16) + 4);
                SET_GPR_U64(ctx, 23, sra32(width, shift));
            }
            else
            {
#if TS_XBOX60_QA
                ++textWork.glyphs;
                textWork.fixed += fixed;
#endif
                uint64_t advance;
                if (fixed)
                {
                    if (ch == '.' || ch == ':') advance = 5;
                    else if (ch == '/')
                    {
                        SET_GPR_U64(ctx, 21, addiu(GPR_U64(ctx, 21), -1));
                        advance = 7;
                    }
                    else
                    {
                        advance = sra32(LW(READ32(gp - 0x6564) + 20), shift);
                        if (ch == '1')
                        {
                            SET_GPR_U64(ctx, 21, addiu(GPR_U64(ctx, 21), 4));
                            advance = addiu(advance, -4);
                        }
                    }
                }
                else
                {
                    SET_GPR_U64(ctx, 2, 49);
                    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 22));
                    if (!textOffsetCall(G_PASS, 0x202768)) return;
                    advance = sra32(addu(LHU(GPR_U32(ctx, 16) + 4), GPR_U64(ctx, 2)), shift);
                }
                SET_GPR_U64(ctx, 23, advance);
                const uint32_t glyph = GPR_U32(ctx, 16);
                const uint64_t x = GPR_U64(ctx, 21), y = LW(sp + 28);
                const uint64_t u = LHU(glyph), v = LHU(glyph + 2);
                const uint64_t w = LHU(glyph + 4), h = LHU(glyph + 6), top = LB(glyph + 8);
                SET_GPR_U64(ctx, 2, y);
                SET_GPR_U64(ctx, 3, LW(sp + 24));
                SET_GPR_U64(ctx, 4, x);
                SET_GPR_U64(ctx, 5, addu(y, sra32(top, shift)));
                SET_GPR_U64(ctx, 6, addu(x, sra32(w, shift)));
                SET_GPR_U64(ctx, 7, addu(y, sra32(addu(top, h), shift)));
                SET_GPR_U64(ctx, 8, sll32(u, 4));
                SET_GPR_U64(ctx, 9, sll32(v, 4));
                SET_GPR_U64(ctx, 10, sll32(u + w, 4));
                SET_GPR_U64(ctx, 11, sll32(v + h - 1, 4));
                WRITE32(sp, GPR_U32(ctx, 3));
                if (!guestCall(G_PASS, 0x2b8c08u, 0x2027d0, 0x2027d8)) return;
            }
            const uint64_t language = LW(gp - 0x6cac);
            if (language)
            {
                const uint32_t current = READ8(GPR_U32(ctx, 22));
                if (current & 128u)
                {
                    ctx->pc = 0x2027d8;
                    return textPrint_0x2024f0(G_PASS);
                }
                SET_GPR_U64(ctx, 3, current);
                SET_GPR_U64(ctx, 2, current);
            }
            else SET_GPR_U64(ctx, 2, 0);
            SET_GPR_U64(ctx, 21, addu(GPR_U64(ctx, 21), GPR_U64(ctx, 23)));
        }
        SET_GPR_U64(ctx, 22, addiu(GPR_U64(ctx, 22), 1));
        ch = READ8(GPR_U32(ctx, 22));
        SET_GPR_U64(ctx, 4, ch);
        SET_GPR_U64(ctx, 5, ch);
        if (ch && loopCheckpoint(ctx, runtime, 0x202590)) return;
    }

    SET_GPR_U64(ctx, 6, LW(sp + 16));
    WRITE32(GPR_U32(ctx, 6), GPR_U32(ctx, 21));
    SET_GPR_U64(ctx, 9, LW(sp + 28));
    SET_GPR_U64(ctx, 7, LW(sp + 20));
    WRITE32(GPR_U32(ctx, 7), GPR_U32(ctx, 9));
    SET_GPR_U64(ctx, 2, READ8(gp - 0x654b) & 8u);
    if (!GPR_U64(ctx, 2))
    {
        SET_GPR_U64(ctx, 4, LW(sp + 40));
        if (!guestCall(G_PASS, 0x2b7df0u, 0x2029c8, 0x2029d0)) return;
    }
    SET_GPR_U64(ctx, 4, LW(sp + 36));
    closeTextFrame<0xf0, 0x50, 8>(G_PASS);
    restoreSpriteDepth(G_PASS);
}

// Four shadow passes followed by the foreground. Each call receives a
// fresh pen, and the icon suppression bit is cleared only on pass five.
void nativeTextOutline(G_ARGS)
{
#if TS_XBOX60_QA
    ++textWork.outlines;
#endif
    const uint32_t flags = GPR_U32(ctx, 28) - 0x654b;
    const uint32_t sp = textFrame<0x90, 0x10, 7>(G_PASS);
    SET_GPR_U64(ctx, 18, GPR_U64(ctx, 5));
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 4));
    SET_GPR_U64(ctx, 22, GPR_U64(ctx, 7));
    SET_GPR_U64(ctx, 20, GPR_U64(ctx, 6));
    SET_GPR_U64(ctx, 19, GPR_U64(ctx, 8));
    WRITE32(sp, GPR_U32(ctx, 17));
    WRITE32(sp + 4, GPR_U32(ctx, 18));
    SET_GPR_U64(ctx, 4, 2);
    if (!guestCall(G_PASS, 0x2b7df0u, 0x2023f0, 0x2023f8)) return;
    SET_GPR_U64(ctx, 3, READ8(flags) | 12u);
    SET_GPR_U64(ctx, 16, sext32(sp + 4));
    SET_GPR_U64(ctx, 21, GPR_U64(ctx, 2));
    WRITE8(flags, GPR_U32(ctx, 3));
    constexpr int dx[] = {-2, 0, 2, 0, 0}, dy[] = {0, -1, 0, 1, 0};
    constexpr uint32_t sites[] = {0x202424, 0x202444, 0x202464, 0x202484, 0x2024ac};
    for (unsigned i = 0; i < 5; ++i)
    {
        const uint64_t x = addiu(GPR_U64(ctx, 17), dx[i]);
        const uint64_t y = addiu(GPR_U64(ctx, 18), dy[i]);
        WRITE32(sp, lo32(x));
        WRITE32(sp + 4, lo32(y));
        if (i == 4)
        {
            SET_GPR_U64(ctx, 2, READ8(flags) & 0xfbu);
            WRITE8(flags, GPR_U32(ctx, 2));
        }
        else if (i) SET_GPR_U64(ctx, 2, i == 2 ? x : y);
        SET_GPR_U64(ctx, 4, GPR_U64(ctx, 29));
        SET_GPR_U64(ctx, 5, GPR_U64(ctx, 16));
        SET_GPR_U64(ctx, 6, GPR_U64(ctx, 20));
        SET_GPR_U64(ctx, 7, i == 4 ? GPR_U64(ctx, 22) : GPR_U64(ctx, 19));
        if (!guestCall(G_PASS, 0x2024f0u, sites[i], sites[i] + 8)) return;
    }
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 21));
    if (!guestCall(G_PASS, 0x2b7df0u, 0x2024b4, 0x2024bc)) return;
    SET_GPR_U64(ctx, 3, READ8(flags) & 0xf7u);
    WRITE8(flags, GPR_U32(ctx, 3));
    closeTextFrame<0x90, 0x10, 7>(G_PASS);
}

constexpr SavedRegion kTextExtra[] = {
    {kDlListAddress, 4}, {kMemdbPointerAddress, 4}, {kMemdbUsedAddress, 4},
    {kDepthMode, 4}, {kGameGp - 0x4b54, 4}, {kGameGp - 0x654c, 4}
};

enum class TextEntry { Dither, Offset, Size, Print, Outline };

template<TextEntry routine>
void setupText(TestRng &rng, R5900Context &c, uint8_t *rdram)
{
    constexpr uint32_t pen = kScratch + 0x90, font = kScratch + 0x100;
    constexpr uint32_t glyphs = kScratch + 0x200, bearings = kScratch + 0x600;
    constexpr uint32_t pairs = kScratch + 0xb00, textures = kScratch + 0xd00;
    constexpr uint32_t str = kScratch + 0xdc0, list = kScratch + 0xe00, packets = kScratch + 0x1200;
    // Fifteen rectangles at most, plus texture selects, depth and dither.
    static_assert(list + 15 * 48 + 5 * 32 + 4 * 16 <= packets);
    static_assert(packets + 15 * 80 <= kScratch + kScratchBytes - 0x230);
    writeTestWord(rdram, kDlListAddress, list);
    writeTestWord(rdram, kGameGp - 0x4b54, rng.next() % 4 - 1);
    if constexpr (routine == TextEntry::Dither)
    {
        setSmall(rng, c, 4, -2, 3);
        return;
    }
    writeTestWord(rdram, kMemdbPointerAddress, packets);
    writeTestWord(rdram, kMemdbUsedAddress, rng.next() & 0xfff0u);
    writeTestWord(rdram, kDepthMode, rng.next() % 4 - 1);
    writeTestWord(rdram, kTextureTable, textures);
    writeTestWord(rdram, textures + 4, textures + 16);
    for (unsigned i = 0; i < 3; ++i)
    {
        writeTestWord(rdram, textures + 16 + 40 * i, 0x0010000c);
        writeTestWord(rdram, textures + 48 + 40 * i, rng.next());
    }
    writeTestWord(rdram, kGameGp - 0x6564, font);
    writeTestWord(rdram, kGameGp - 0x6cac, rng.next() & 1);
    rdram[kGameGp - 0x654b] = rng.next() & 15;
    rdram[0x319920] = 'A';
    rdram[0x3199a0] = 0;
    writeTestWord(rdram, 0x319a48, 2);
    writeTestWord(rdram, font, glyphs);
    writeTestWord(rdram, font + 4, rng.next() % 4 ? bearings : 0);
    writeTestWord(rdram, font + 8, rng.next() % 4 ? pairs : 0);
    writeTestWord(rdram, font + 12, rng.next() & 1 ? 8 : 16);
    writeTestWord(rdram, font + 16, 1);
    writeTestWord(rdram, font + 20, 6 + rng.next() % 9);
    // Only initialise the glyphs used below. The scratch also records
    // untouched bytes in the command stream and saved guest frames.
    constexpr char samples[][4] = {"1:/", "A.V", "A B", "9\n1", "A^1", "A\x80", "\x80" "Z",
                                    "", "V1A", "A\x60" "B", "B ", "\n9", "0:1", "A1/", "V.A", "AV"};
    const auto &sample = samples[rng.next() & 15];
    std::memcpy(rdram + str, sample, sizeof(sample));
    for (unsigned char ch : sample)
    {
        if (ch == 128) ch = 'A';
        if (ch < 32) continue;
        const unsigned i = ch - 32;
        writeTestWord(rdram, glyphs + i * 10, rng.next() & 0xff00ffu);
        const uint32_t width = 2 + rng.next() % 13, height = 6 + rng.next() % 15;
        writeTestWord(rdram, glyphs + i * 10 + 4, width | (height << 16));
        rdram[glyphs + i * 10 + 8] = uint8_t(rng.next() % 11 - 5);
        writeTestWord(rdram, bearings + i * 12, rng.next() % 11);
        writeTestWord(rdram, bearings + i * 12 + 4, rng.next() % 13);
        writeTestWord(rdram, bearings + i * 12 + 8, rng.next() % 5 - 2);
    }
    for (unsigned i = 0; i < 121; ++i) writeTestWord(rdram, pairs + 4 * i, rng.next() % 5 - 2);
    if constexpr (routine == TextEntry::Offset)
    {
        setPointer(rng, c, 4, str);
        return;
    }
    R5900Context *ctx = &c;
    if ((rng.next() & 15) == 0) SET_GPR_U64(ctx, 6, 0);
    else setPointer(rng, c, 6, str);
    const uint32_t x = rng.next() % 6 ? rng.next() % 600 - 10 : 639;
    const uint32_t y = rng.next() % 6 ? rng.next() % 220 - 10 : 224;
    if constexpr (routine == TextEntry::Outline)
    {
        SET_GPR_U64(ctx, 4, sext32(x));
        SET_GPR_U64(ctx, 5, sext32(y));
    }
    else
    {
        setPointer(rng, c, 4, pen);
        setPointer(rng, c, 5, pen + 4);
        writeTestWord(rdram, pen, x);
        writeTestWord(rdram, pen + 4, y);
    }
}
