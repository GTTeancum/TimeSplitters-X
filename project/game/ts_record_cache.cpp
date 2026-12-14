// Native draw records, the chain registry and cache: see ts_record_desc.h.
//
// The registry: partPrecalcDmaData builds a part's static chain between
// dlPushDmaTag (its a0: the chain's first tag) and dlPopDmaTag (which writes
// the chain's RET); the push hook classifies the chain by partPrecalcDmaData's
// own return address (saved at 0x90($sp): 0x25FEBC, 0x25FF18, 0x260020 and
// 0x26007C are obPrecalcDbufGfxData's calls, the Dbuf origin; 0x25FC54 and
// 0x25FC68 the precalc origin), the pop hook registers it. A chain built
// again at the same address registers again, which drops its descriptor.
// memReset, memEnd and memMake (the level heap) empty the registry.
// Open addressing, 4,096 slots of 8 bytes; at most 3,072 chains (beyond:
// counted, walked).
//
// The cache: a chain's descriptor (ts_record_build.cpp) is built at the
// first CALL the walker offers. The arena is split into pages. A page
// referenced by a token stays pinned until that drain ends. Another page
// can be recycled in the same drain, and live descriptors never move.
// A failed allocation leaves only a size hint. It can reject a cache build
// in favour of the original walk but never authorizes replay.
//
// The spine's hooks (PS2Memory::setVif1RecordHooks) are this file's:
// admitCall and expand (the registry), execute (R1 / T0 by the token's
// level; a list token goes to its kind's executor, ts_list_tokens.cpp),
// admitListToken (ts_list_tokens.cpp), and the debt hooks C-XF hands in
// (tsRecordsSetDebtHooks).
#include "ts_record_desc.h"

#if defined(PLATFORM_XBOX)
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_vif1_tokens.h"
#include "ts_game_hooks.h"
#include "ts_knobs.h"
#include "ts_list_tokens_spine.h"

#include <cstring>

namespace
{
    using namespace ts_record;

    // ---- Knobs (frame boundaries).
    uint32_t s_level = 3;                     // records: 0 walk, 1 splice, 2 token->T0, 3 token->R1, 4 (R2) as 3
    uint32_t s_origins = kPrecalc;    // records.origins
    uint32_t s_checkEvery = TS_NATIVE_RECORD_SELFCHECK_EVERY; // records.check (TS_NATIVE_RECORD_SELFCHECK)

    // ---- The registry.
    constexpr uint32_t kSlots = 4096u;
    constexpr uint32_t kMaxChains = 3072u;
    constexpr uint32_t kWalkOnly = 1u; // a slot's handle: the builder refused the chain
    struct Slot
    {
        uint32_t key;    // the chain's first tag | its origin bits (low 4 bits; 0: free)
        uint32_t handle; // its descriptor in the arena (0: none yet; kWalkOnly)
    };
    Slot s_slots[kSlots];
    uint32_t s_chains = 0;

    inline uint32_t slotHash(uint32_t chain) { return ((chain >> 4) * 2654435761u) >> 20; }
    Slot *findSlot(uint32_t chain)
    {
        for (uint32_t i = slotHash(chain), n = 0; n < kSlots; ++n, i = (i + 1u) & (kSlots - 1u))
        {
            Slot &slot = s_slots[i];
            if (slot.key == 0u)
                return nullptr;
            if ((slot.key & ~15u) == chain)
                return &slot;
        }
        return nullptr;
    }
    Slot *insertSlot(uint32_t chain)
    {
        for (uint32_t i = slotHash(chain), n = 0; n < kSlots; ++n, i = (i + 1u) & (kSlots - 1u))
        {
            Slot &slot = s_slots[i];
            if (slot.key != 0u && (slot.key & ~15u) == chain)
                return &slot;
            if (slot.key == 0u)
            {
                if (s_chains >= kMaxChains)
                    return nullptr;
                ++s_chains;
                return &slot;
            }
        }
        return nullptr;
    }

    // ---- The arena.
    constexpr uint32_t kPageBytes = 16u * 1024u;
    constexpr uint32_t kPages = TS_RECORD_ARENA_KB / 16u;
    static_assert(kMaxBuildBytes <= kPageBytes);
    static_assert(kPages >= 1u && kPages <= 32u && TS_RECORD_ARENA_KB % 16u == 0u);

    // A handle is a nonzero 16-bit generation followed by the arena
    // offset in units of eight bytes. Generation zero denotes a miss.
    struct Page
    {
        uint32_t used = 0, pin = 0, touched = 0, generation = 1;
    };
    Page s_pages[kPages];
    alignas(8) uint8_t s_arena[kPages][kPageBytes];
    uint32_t s_cur = 0, s_clock = 0;

    constexpr uint32_t pageOf(uint32_t handle)
    {
        return ((handle & 0xffffu) * 8u) / kPageBytes;
    }

    const RecDesc *descOf(uint32_t handle)
    {
        const uint32_t generation = handle >> 16;
        if (!generation)
            return nullptr;
        const uint32_t page = pageOf(handle);
        if (s_pages[page].generation != generation)
            return nullptr;
        const uint32_t offset = (handle * 8u) & (kPageBytes - 1u);
        return reinterpret_cast<const RecDesc *>(s_arena[page] + offset);
    }

    void recycle(uint32_t page)
    {
        Page &p = s_pages[page];
        if (++p.generation > 0xffffu)
        {
            // Old handles in cold registry slots must never become valid
            // again after a long session.
            for (Slot &slot : s_slots)
                if ((slot.handle >> 16) && pageOf(slot.handle) == page)
                    slot.handle = 0;
            p.generation = 1;
        }
        p.used = p.pin = p.touched = 0;
    }

    // Append even to a pinned page. When no tail fits, choose the
    // least recently touched page outside the current token lifetime.
    uint32_t pageFor(uint32_t bytes)
    {
        const uint32_t size = (bytes + 7u) & ~7u;
        if (s_pages[s_cur].used + size <= kPageBytes)
            return s_cur;
        uint32_t best = kPages;
        for (uint32_t i = 0; i < kPages; ++i)
        {
            const Page &p = s_pages[i];
            if (p.used + size <= kPageBytes)
                return i;
            if (p.pin == g_vif1Tokens.drain && g_vif1Tokens.pending())
                continue;
            if (best == kPages || s_clock - p.touched > s_clock - s_pages[best].touched)
                best = i;
        }
        return best;
    }

    uint32_t place(const void *desc, uint32_t bytes)
    {
        const uint32_t page = pageFor(bytes);
        if (page == kPages)
            return 0;
        s_cur = page;
        Page &p = s_pages[page];
        const uint32_t size = (bytes + 7u) & ~7u;
        if (p.used + size > kPageBytes)
            recycle(page);
        const uint32_t offset = p.used;
        std::memcpy(s_arena[page] + offset, desc, bytes);
        p.used += size;
        return (p.generation << 16) | ((page * kPageBytes + offset) >> 3);
    }

    void emptyArena()
    {
        for (uint32_t i = 0; i < kPages; ++i)
            recycle(i);
        s_cur = 0;
    }

    // ---- Building and auditing.
    alignas(8) uint8_t s_scratch[kMaxBuildBytes];
    uint32_t s_auditTick = 0;
#if TS_NATIVE_RECORD_SELFCHECK
    uint32_t s_checkTick = 0;
    bool s_replayMismatch = false;
#endif
    PS2Memory *s_memory = nullptr;

    // ---- The spine's hooks.
    bool admitCall(void *, uint32_t chain, Vif1CallAdmit &out)
    {
        const uint32_t level = s_level;
        if (level == 0u)
            return false;
        Slot *slot = findSlot(chain);
        if (!slot || ((slot->key & 15u) & s_origins) == 0u || slot->handle == kWalkOnly)
            return false;
        uint8_t *const rdram = s_memory->getRDRAM();
        const RecDesc *desc = descOf(slot->handle);
        uint32_t built = 0; // a build waiting in s_scratch
        // The replay check is independent of invalidation. The precalc
        // hooks still invalidate on every rebuild. Sample for unexpected
        // mutations even when the comparison build is active.
        if (desc && (++s_auditTick & 255u) == 0u)
        {
            ++g_renderCounters.recAudits;
            built = buildDescriptor(rdram, chain, static_cast<uint8_t>(slot->key & 15u), s_scratch);
            if (built == desc->bytes && std::memcmp(s_scratch, desc, built) == 0)
                built = 0;
            else
            {
                ++g_renderCounters.recStale;
                desc = nullptr;
                slot->handle = 0u;
            }
        }
        if (!desc)
        {
            // Slot registration clears the hint along with the handle.
            // If even the smallest descriptor cannot fit, skip a first
            // build too. The walker will decode current bytes as usual.
            const uint32_t hint = slot->handle >> 16 ? 0u : slot->handle;
            if (!built && pageFor(hint ? hint : sizeof(RecDesc)) == kPages)
            {
                ++g_renderCounters.recArenaFull;
                return false;
            }
            if (built == 0u)
                built = buildDescriptor(rdram, chain, static_cast<uint8_t>(slot->key & 15u), s_scratch);
            ++g_renderCounters.recBuilds;
            if (built == 0u)
            {
                slot->handle = kWalkOnly;
                ++g_renderCounters.recUnspliceable;
                return false;
            }
            if ((reinterpret_cast<const RecDesc *>(s_scratch)->flags & kReplayable) == 0u)
                ++g_renderCounters.recUnrecordable;
            const uint32_t handle = place(s_scratch, built);
            if (handle == 0u)
            {
                slot->handle = built;
                ++g_renderCounters.recArenaFull;
                return false;
            }
            slot->handle = handle;
            desc = descOf(handle);
        }
        Page &owner = s_pages[pageOf(slot->handle)];
        owner.touched = ++s_clock;
        if (level >= 2u && (desc->flags & kReplayable) != 0u && desc->pieceBytes != 0u)
        {
            // The caller takes the token immediately, or copies its
            // pieces immediately when the token ring is full.
            owner.pin = g_vif1Tokens.drain;
            out.pieces = nullptr;
            out.pieceCount = 0;
            out.pieceBytes = 0;
            out.token.id = static_cast<uint32_t>(slot - s_slots);
            out.token.kind = Vif1TokenKind::Chain;
            out.token.listKind = 0;
            out.token.flags = static_cast<uint16_t>(level);
            out.token.guestAddr = chain;
            out.token.info = desc;
            return true;
        }
        out.pieces = desc->pieces(); // (not null, even for a chain of no pieces)
        out.pieceCount = desc->pieceCount;
        out.pieceBytes = desc->pieceBytes;
        return true;
    }

    const Vif1Piece *expand(void *, const Vif1Token &token, size_t &count)
    {
        const RecDesc *desc = static_cast<const RecDesc *>(token.info);
        if (token.kind != Vif1TokenKind::Chain || !desc)
        {
            count = 0;
            return nullptr;
        }
        count = desc->pieceCount;
        return desc->pieces();
    }

    Vif1ExecResult execute(void *, PS2Memory &memory, const Vif1Token &token, bool dry,
                           Vif1RecordWindow &window)
    {
        if (token.kind == Vif1TokenKind::List)
        {
            window.finish(memory);
            return tsListTokenRun(memory, token, dry);
        }
        const RecDesc *desc = static_cast<const RecDesc *>(token.info);
        if (dry || !desc)
            return Vif1ExecResult::Expand;
        if (token.flags >= 3u && recordEntryHolds(memory, *desc))
        {
#if TS_NATIVE_RECORD_SELFCHECK
            if (s_replayMismatch)
            {
                ++g_renderCounters.recT0;
                return Vif1ExecResult::Expand;
            }
            if (s_checkEvery != 0u && ++s_checkTick >= s_checkEvery)
            {
                s_checkTick = 0;
                window.finish(memory);
                if (!recordSelfCheck(memory, *desc))
                {
                    // Both dry runs have restored the live machine. All
                    // already-issued tokens also go through T0 from now on.
                    s_replayMismatch = true;
                    ++g_renderCounters.recT0;
                    return Vif1ExecResult::Expand;
                }
            }
#endif
            if (replayRecord(memory, *desc, &window))
            {
                ++g_renderCounters.recR1;
                return Vif1ExecResult::Done;
            }
        }
        ++g_renderCounters.recT0;
        return Vif1ExecResult::Expand; // T0: the chain's pieces, decoded in its place
    }

    bool admitListToken(void *, uint32_t tagAddr, uint32_t addrField, Vif1Token &out)
    {
        return tsListTokenAdmit(tagAddr, addrField, out);
    }

    // The debt hooks (C-XF's; none until R2).
    void (*s_debtBeforeWrite)(void *, uint32_t, uint32_t, bool) = nullptr;
    void (*s_debtBeforeProgram)(void *, uint32_t, uint32_t) = nullptr;
    void (*s_listEnd)(void *) = nullptr;

    void installSpineHooks()
    {
        if (!s_memory)
            return;
        Vif1RecordHooks hooks;
        hooks.owner = nullptr;
        hooks.admitCall = &admitCall;
        hooks.admitListToken = &admitListToken;
        hooks.execute = &execute;
#if !TS_VU1_DEBT_SITES && TS_MSCAL_FAST && !TS_DET
        hooks.uploadMatrix = &uploadMatrix;
#endif
        hooks.expand = &expand;
        hooks.debtBeforeWrite = s_debtBeforeWrite;
        hooks.debtBeforeProgram = s_debtBeforeProgram;
        hooks.listEnd = s_listEnd;
        s_memory->setVif1RecordHooks(hooks);
    }

    // ---- The game hooks.
    inline uint32_t rd32(const uint8_t *rdram, uint32_t addr)
    {
        uint32_t value;
        std::memcpy(&value, rdram + (addr & PS2_RAM_MASK & ~3u), sizeof(value));
        return value;
    }
    // The chain partPrecalcDmaData has open (push seen, pop not yet).
    struct OpenChain
    {
        uint32_t chain = 0;
        uint8_t origin = 0;
        bool open = false;
    } s_open;

    uint8_t originOf(uint32_t ra)
    {
        switch (ra)
        {
        case 0x25FEBCu:
        case 0x25FF18u:
        case 0x260020u:
        case 0x26007Cu:
            return kDbuf;
        case 0x25FC54u:
        case 0x25FC68u:
            return kPrecalc;
        default:
            return 0u; // another caller: not registered
        }
    }

    void onPush(void *, uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        // dlPushDmaTag is a leaf: $sp is partPrecalcDmaData's, which saved
        // its own return address at 0x90($sp) on entry.
        const uint32_t ra = rd32(rdram, GPR_U32(ctx, 29) + 0x90u);
        s_open.chain = GPR_U32(ctx, 4) & 0x7FFFFFFFu;
        s_open.origin = originOf(ra);
        s_open.open = s_open.origin != 0u;
    }

    void onPop(void *, uint8_t *, R5900Context *, PS2Runtime *)
    {
        if (!s_open.open)
            return;
        s_open.open = false;
        const uint32_t chain = s_open.chain;
        if ((chain & 15u) != 0u || chain == 0u)
            return;
        Slot *slot = insertSlot(chain);
        if (!slot)
        {
            ++g_renderCounters.recRegFull;
            return;
        }
        slot->key = chain | s_open.origin;
        slot->handle = 0u; // (built again: the old descriptor is dropped)
        ++g_renderCounters.recRegistered;
    }

    void onLevelReset(void *, uint8_t *, R5900Context *, PS2Runtime *)
    {
        s_open.open = false;
        if (s_chains == 0u)
            return; // (nothing registered: no 32 KB clear)
        std::memset(s_slots, 0, sizeof(s_slots));
        s_chains = 0;
        s_open.open = false;
        if (g_vif1Tokens.pending() == 0u)
            emptyArena();
    }
}

void tsRecordsSetDebtHooks(void (*beforeWrite)(void *, uint32_t, uint32_t, bool),
                           void (*beforeProgram)(void *, uint32_t, uint32_t), void (*listEnd)(void *))
{
    s_debtBeforeWrite = beforeWrite;
    s_debtBeforeProgram = beforeProgram;
    s_listEnd = listEnd;
    installSpineHooks();
}

void registerTsRecords(PS2Runtime &runtime)
{
    s_memory = &runtime.memory();
#if TS_NATIVE_RECORD_SELFCHECK
    s_replayMismatch = false;
    s_checkTick = 0;
#endif
    static bool registered = false; // the knob and hook registries keep theirs across game loads
    if (!registered)
    {
        registered = true;
        tsKnobRegister("records", &s_level, 3u);
        tsKnobRegister("records.origins", &s_origins, kPrecalc);
#if TS_NATIVE_RECORD_SELFCHECK
        tsKnobRegister("records.check", &s_checkEvery, TS_NATIVE_RECORD_SELFCHECK_EVERY);
#endif
        tsGameHookOn(TsGameFn::dlPushDmaTag, TsHookPhase::Before, &onPush);
        tsGameHookOn(TsGameFn::dlPopDmaTag, TsHookPhase::Before, &onPop);
        tsGameHookOn(TsGameFn::memReset, TsHookPhase::Before, &onLevelReset);
        tsGameHookOn(TsGameFn::memEnd, TsHookPhase::Before, &onLevelReset);
        tsGameHookOn(TsGameFn::memMake, TsHookPhase::Before, &onLevelReset);
        tsListTokensInstall();
    }
    // The registry starts empty for a game (re)load.
    std::memset(s_slots, 0, sizeof(s_slots));
    s_chains = 0;
    s_open.open = false;
    emptyArena();
    installSpineHooks();
}
#else
void registerTsRecords(PS2Runtime &runtime)
{
    (void)runtime;
}
#endif
