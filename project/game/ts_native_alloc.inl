// The frame allocator (0x201f78) only advances two guest words. Keep
// separate safe points and publish each result before the next request.
// An installed replacement must still see the original call sequence.
#if TS_NATIVE_CALL_SLOTS
TS_INL void reserveFrameBytes(G_ARGS)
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

TS_INL bool reserveFrameBlock(G_ARGS, uint32_t site, uint32_t *counter = nullptr)
{
#if TS_NATIVE_CALL_SLOTS && !TS_CALL_SLOT_CHECK && !PS2X_STRICT_RETURN_DIAGNOSTICS
    constexpr uint32_t slot = ps2SlotOf(0x201f78u);
    if constexpr (slot != PS2X_NO_FUNCTION_SLOT)
    {
        if (g_ps2RecompiledFunctionTable[slot] == &memdbAlloc_0x201f78)
        {
#if TS_XBOX60_QA
            if (counter) ++*counter;
#endif
            SET_GPR_U32(ctx, 31, site + 8u);
            PS2X_CALL_ENTRY(reserveFrameBytes, 0x201f78u, site + 8u, return false);
            return true;
        }
    }
#endif
    return guestCall(G_PASS, 0x201f78u, site, site + 8u);
}
