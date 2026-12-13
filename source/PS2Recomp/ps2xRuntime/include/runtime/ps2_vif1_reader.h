#pragma once
// The readers the VIF1 decoder helpers take (PS2Memory::vif1Unpack and
// vif1Stxx, src/xbox/PUSH-BC-PLAN.md W0-C; owned by C-VIF): a command's
// data read where it lies.
//   Vif1PieceReader  the VIF1 stream of a DMA chain as the pieces of guest
//                    memory the chain walk recorded (decodeVIF1Pieces);
//   Vif1SpanReader   one contiguous span (a records engine replaying a
//                    chain's commands from guest memory, ps2_vif1_records.h).
// Both offer the same interface, so the helpers are one body (explicitly
// instantiated for both in ps2_vif1_interpreter.cpp):
//   left()        unread bytes, every piece counted
//   has(n)        n bytes can be read (left(), counting a chain token ahead
//                 at its expanded size)
//   avail()       bytes readable in place from here() (the reader moves on
//                 to the next piece when this one is used up)
//   here()        where they lie; advance(n) past n <= avail() of them
//   word(v)       the next VIFcode; false at the end
//   read(d, n)    n <= left() bytes gathered; skip(n) past them
//   take(n, buf)  n <= left() bytes in one place: where they lie, or
//                 gathered into buf
// The piece reader, with TS_NATIVE_RECORDS (ps2_vif1_tokens.h), also:
//   tokenAhead()  at a command boundary: the token piece the next bytes
//                 would come from, consumed, else null; expandToken(e) puts
//                 a chain token's pieces in its place, readTokenAsNops(e)
//                 reads it as its 16 bytes
#include "ps2_memory.h"
#include "ps2_vif1_tokens.h"

#if defined(PLATFORM_XBOX)
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <xmmintrin.h>

// The Pentium III has no hardware prefetch and ~150 ns to memory, with four
// misses in flight. A chain's pieces are scattered (a tag's two VIFcodes
// here, its payload elsewhere), so each one read cold costs more than its
// decoding. The piece list is known in full: the reader asks for the pieces
// ahead itself (and the decoder for the lines ahead within a run of vectors).
inline void vif1PrefetchLine(const uint8_t *p)
{
    _mm_prefetch(reinterpret_cast<const char *>(p), _MM_HINT_T0);
}

// The VIF1 stream of a DMA chain, read where it lies: the pieces of guest
// memory the chain walk recorded, in order. The piece being read is
// [m_cur, m_end); the pieces after it hold m_tail bytes. A VIFcode or an
// UNPACK's data wholly inside the piece (nearly all of them) costs a
// pointer compare; what runs from one piece into the next is gathered.
class Vif1PieceReader
{
public:
    static constexpr uint32_t kCacheLine = 32u;
    static constexpr size_t kPrefetchPieces = 2; // pieces ahead of the one being read

    // bytes: the pieces' total. With TS_NATIVE_RECORDS the first piece is
    // loaded by the first read (tokenAhead, word or a data read), not here:
    // a token piece at the front (the batch before ended right at it) is a
    // command boundary's business, not a data read's.
    Vif1PieceReader(const PS2Memory::Vif1Piece *pieces, size_t count, uint32_t bytes)
        : m_tail(bytes), m_next(pieces), m_prefetch(pieces), m_last(pieces + count)
    {
#if !TS_NATIVE_RECORDS
        nextPiece();
#endif
    }

    uint32_t left() const { return static_cast<uint32_t>(m_end - m_cur) + m_tail; } // unread bytes, all pieces

    // Bytes readable in place; moves on to the next piece when this one is used up.
    uint32_t avail()
    {
        if (m_cur == m_end)
            nextPiece();
        return static_cast<uint32_t>(m_end - m_cur);
    }
    const uint8_t *here() const { return m_cur; }
    void advance(uint32_t n) { m_cur += n; } // n <= avail()
    // No piece transitions. A token or split word belongs to the main loop.
    bool peekLocal(uint32_t &word) const
    {
        if (m_end - m_cur < 4) return false;
        std::memcpy(&word, m_cur, 4);
        return true;
    }
    // Called after a literal zero VIFcode. Stop short of a split word or
    // a piece boundary so that token recognition and carry stay intact.
    __attribute__((always_inline)) uint32_t skipZeroCodes()
    {
        const uint8_t *begin = m_cur;
        while (m_end - m_cur >= 4)
        {
            uint32_t next;
            std::memcpy(&next, m_cur, 4);
            if (next)
                break;
            m_cur += 4;
        }
        return uint32_t(m_cur - begin) / 4u;
    }
    // The piece after the one being read (the measurement build's decode
    // split by piece origin, runtime/ps2_measure.h).
    const PS2Memory::Vif1Piece *piece() const { return m_next; }

#if TS_NATIVE_RECORDS
    // At a command boundary only: when the piece being read is used up and
    // the next one is a token piece (the start of a token ring entry), that
    // token, consumed (its 16 bytes count as read). Null otherwise: the next
    // bytes are a VIFcode (word). A pointer compare per command; the ring
    // test only at a piece boundary.
    const Vif1TokenEntry *tokenAhead()
    {
        if (m_cur != m_end)
            return nullptr;
        loadNext();
        if (m_cur == m_end)
            return nullptr; // nothing left
        const Vif1TokenEntry *entry = g_vif1Tokens.entryOf(m_cur);
        if (entry)
            m_cur = m_end; // consumed
        return entry;
    }
    // Known three-REF sequences following a literal NOP. A matrix has
    // STCYCL 4/4 and four rows in the middle piece. A rectangle inherits
    // the cycle and starts its six rows with one at the end of the first
    // piece. Prove both remaining pieces and the call before consuming.
    const uint8_t *takeUploadCall(uint32_t cycle, const uint8_t *&head, uint32_t &upload, uint32_t &call,
                                  bool following = false)
    {
        if (m_savedNext) return nullptr;
        auto next = m_next;
        const uint8_t *start = m_cur;
        uint32_t left = uint32_t(m_end - m_cur);
        uint32_t extra = 0;
        if (following)
        {
            if (left) return nullptr;
#if TS_XBOX60_QA
            if (g_vif1Timing.cursorDiffs) return nullptr;
#endif
            // Chained call after finishUploadCall. Inspect the next complete
            // header without entering it. A token or any partial sequence
            // stays at its original command boundary for the outer loop.
            if (m_last - next < 3 || (next->second != 16 && next->second != 32) ||
                g_vif1Tokens.entryOf(next->first)) return nullptr;
            uint32_t nop;
            std::memcpy(&nop, next->first, 4);
            if (nop) return nullptr;
            extra = next->second;
            start = next->first + 4;
            left = extra - 4;
            ++next;
        }
        if ((left != 12 && left != 28) || m_last - next < 2 || next[1].second != 16)
            return nullptr;
        uint32_t header[3];
        std::memcpy(header, start, sizeof(header));
        if (header[0]) return nullptr;
        if (left == 12)
        {
            if (next[0].second != 64 || header[1] != 0x01000404u || (header[2] & 0xfffffc00u) != 0x6c048000u)
                return nullptr;
        }
        else if (next[0].second != 80 || header[1] || header[2] != 0x6c068000u ||
                 ((cycle ^ (cycle >> 8)) & 255u))
            return nullptr;
        const auto *rows = next[0].first;
        const auto *tail = next[1].first;
        if (g_vif1Tokens.entryOf(rows) || g_vif1Tokens.entryOf(tail)) return nullptr;
        std::memcpy(&call, tail, 4);
        if ((call & 0xffff0000u) != 0x14000000u) return nullptr;
        head = left == 12 ? nullptr : start + 12;
        upload = header[2];
#if TS_XBOX60_QA
        if (following && !(g_vif1Timing.following++ & 255u))
        {
            ++g_vif1Timing.cursorChecks;
            if (!checkFollowing(cycle, head, rows, upload, call, tail, next + 2,
                                m_tail - extra - next[0].second - 16))
            {
                ++g_vif1Timing.cursorDiffs;
                return nullptr;
            }
        }
#endif
        m_tail -= extra + next[0].second + 16;
        m_next = next + 2;
        m_end = tail + 16;
        m_cur = tail + 4;
        loadNext();
        return rows;
    }

#if TS_XBOX60_QA
    // Inspect a copy, never execute the program twice. All three pieces
    // have already been checked for tokens and exact lengths.
    __attribute__((noinline)) bool checkFollowing(uint32_t cycle, const uint8_t *head, const uint8_t *rows,
                                                  uint32_t upload, uint32_t call, const uint8_t *tail,
                                                  const PS2Memory::Vif1Piece *after, uint32_t unread) const
    {
        Vif1PieceReader scan = *this;
        uint32_t word;
        if (scan.tokenAhead() || !scan.word(word) || word || !scan.word(word) || word ||
            !scan.word(word) || word != (head ? 0u : 0x01000404u) ||
            !scan.word(word) || word != upload)
            return false;
        if (head)
        {
            if (((cycle ^ (cycle >> 8)) & 255u) || scan.avail() != 16 || scan.here() != head)
                return false;
            scan.advance(16);
        }
        const unsigned bytes = head ? 80 : 64;
        if (scan.avail() != bytes || scan.here() != rows) return false;
        scan.advance(bytes);
        return scan.word(word) && word == call && scan.here() == tail + 4 && scan.avail() == 12 &&
               scan.piece() == after && scan.left() == unread + 12;
    }
#endif

    // Recheck the trailing VIFcodes after MSCAL, which may have written
    // memory. Leave any other sequence for the regular command loop.
    bool finishUploadCall(bool split, uint32_t &finalCode)
    {
        uint32_t end[3];
        std::memcpy(end, m_cur, 12);
        if (end[1] || end[0] != (split ? 0x11000000u : 0u) || end[2] != (split ? 0u : 0x11000000u))
            return false;
        m_cur = m_end;
        finalCode = end[2];
        return true;
    }
    // A consumed token the decoder does not run (a dry decode, or an
    // executor that asked for its expansion): its pieces (the registry keeps
    // them) take the token piece's place in the stream, which then reads
    // exactly as the walked chain would. False when the token has no pieces
    // (a list token, or no registry): the caller reads it as NOPs.
    bool expandToken(const Vif1TokenEntry *entry)
    {
        size_t count = 0;
        const Vif1Piece *pieces = expansionOf(entry, count);
        if (!pieces || m_savedNext)
            return false; // (a chain's pieces never hold a token: no nesting)
        // The token's 16 bytes came off the tail when its piece was loaded;
        // the chain's bytes go on in their place. The main list resumes
        // after them (loadNext).
        m_mainTail = m_tail;
        m_tail += vif1PiecesTotal(pieces, count);
        m_cur = m_end; // nothing of the token piece itself is read
        m_savedNext = m_next;
        m_savedLast = m_last;
        m_next = pieces;
        m_last = pieces + count;
        m_prefetch = pieces;
        ++m_expansions;
        return true;
    }
    // A consumed token read as its 16 bytes: four VIF NOPs.
    void readTokenAsNops(const Vif1TokenEntry *entry)
    {
        m_cur = entry->piece;
        m_end = m_cur + sizeof(entry->piece);
    }
    // While an expanded token's pieces are read; and how many expansions
    // this reader has made (the decoder's carry, decodeVIF1Pieces).
    bool expanding() const { return m_savedNext != nullptr; }
    uint32_t expansions() const { return m_expansions; }
    // The main list's unread bytes (left() less what is unread of an
    // expansion being read): what a carry can be measured in.
    uint32_t mainLeft() const { return m_savedNext ? m_mainTail : left(); }
    // left() as the stream will read once the chain tokens ahead are
    // expanded (a token piece counts 16 bytes in left()): for a command
    // that does not fit what left() says, before it is declared short. A
    // pass over the pieces ahead, only then (a batch's or a chain's end).
    uint32_t leftExpanded() const
    {
        uint32_t bytes = left();
        if (g_vif1Tokens.pending() == 0u)
            return bytes; // no token since the last drain (records off: always)
        auto add =[&](const PS2Memory::Vif1Piece *p, const PS2Memory::Vif1Piece *last)
        {
            for (; p < last; ++p)
                if (const Vif1TokenEntry *entry = g_vif1Tokens.entryOf(p->first))
                {
                    size_t count = 0;
                    if (const Vif1Piece *pieces = expansionOf(entry, count))
                        bytes += vif1PiecesTotal(pieces, count) - p->second;
                }
        };
        add(m_next, m_last);
        if (m_savedNext)
            add(m_savedNext, m_savedLast);
        return bytes;
    }
    // n bytes can be read (a chain token ahead expanded, if need be).
    bool has(uint32_t n) const { return n <= left() || n <= leftExpanded(); }
#else
    bool has(uint32_t n) const { return n <= left(); }
    uint32_t leftExpanded() const { return left(); }
#endif

    // The next VIFcode; false at the chain's end. Inlined into the
    // command loop, the piece boundary (wordNext) a call: folded in,
    // it made this too big to inline and every command paid a call.
    __attribute__((always_inline)) bool word(uint32_t &value)
    {
        if (static_cast<size_t>(m_end - m_cur) >= 4u)
        {
            std::memcpy(&value, m_cur, sizeof(value));
            m_cur += 4u;
            return true;
        }
        return wordNext(value);
    }
    void read(void *destination, uint32_t n) // n <= left()
    {
        uint8_t *out = static_cast<uint8_t *>(destination);
        while (n != 0u)
        {
            const uint32_t chunk = std::min(n, avail());
            std::memcpy(out, m_cur, chunk);
            out += chunk;
            m_cur += chunk;
            n -= chunk;
        }
    }
    void skip(uint32_t n) // n <= left()
    {
        while (n != 0u)
        {
            const uint32_t chunk = std::min(n, avail());
            m_cur += chunk;
            n -= chunk;
        }
    }
    // n bytes (n <= left()) in one place: where they lie, or gathered into buffer.
    const uint8_t *take(uint32_t n, uint8_t *buffer)
    {
        if (avail() >= n)
        {
            const uint8_t *data = m_cur;
            m_cur += n;
            return data;
        }
        ++g_vif1StreamStats.splits;
        read(buffer, n);
        return buffer;
    }

private:
#if TS_NATIVE_RECORDS
    // A chain token's pieces (null: a list token, or no registry).
    static const Vif1Piece *expansionOf(const Vif1TokenEntry *entry, size_t &count)
    {
        const Vif1RecordHooks &hooks = PS2Memory::vif1RecordHooks();
        if (entry->token.kind != Vif1TokenKind::Chain || !hooks.expand)
            return nullptr;
        const Vif1Piece *pieces = hooks.expand(hooks.owner, entry->token, count);
        return pieces && count != 0u ? pieces : nullptr;
    }
#endif
    // The piece is used up: on to the next one that holds anything, and
    // the first lines of the pieces behind it are asked for. At the end of
    // an expanded token's pieces the main list resumes.
    void loadNext()
    {
        for (;;)
        {
            while (m_cur == m_end && m_next != m_last)
            {
                m_cur = m_next->first;
                m_end = m_cur + m_next->second;
                m_tail -= m_next->second;
                ++m_next;
            }
#if TS_NATIVE_RECORDS
            if (m_cur == m_end && m_savedNext)
            {
                m_next = m_savedNext;
                m_last = m_savedLast;
                m_prefetch = m_next;
                m_savedNext = m_savedLast = nullptr;
                continue;
            }
#endif
            break;
        }
        // Two pieces, two lines each: as many as the four fill buffers hold.
        if (m_prefetch < m_next)
            m_prefetch = m_next;
        const PS2Memory::Vif1Piece *until = m_next + std::min<size_t>(kPrefetchPieces, m_last - m_next);
        for (; m_prefetch < until; ++m_prefetch)
        {
            vif1PrefetchLine(m_prefetch->first);
            if (m_prefetch->second > kCacheLine)
                vif1PrefetchLine(m_prefetch->first + kCacheLine);
        }
    }
    // A data read (or a VIFcode's second half) used the piece up: the next
    // one. A token piece reached this way lies inside a command's data
    // (tokmid): a chain token is expanded, so the read goes on through the
    // chain's bytes exactly as the walk would have recorded them; a list
    // token cannot be, and its 16 bytes are read as four NOPs (counted;
    // fatal in check builds, src/xbox/PUSH-BC-PLAN.md D1).
    void nextPiece()
    {
        loadNext();
#if TS_NATIVE_RECORDS
        if (m_cur != m_end)
            if (const Vif1TokenEntry *entry = g_vif1Tokens.entryOf(m_cur))
                midToken(entry);
#endif
    }
#if TS_NATIVE_RECORDS
    __attribute__((noinline)) void midToken(const Vif1TokenEntry *entry)
    {
        ++g_renderCounters.tokMid;
        if (!g_vif1DryDecode)
            ++g_vif1Tokens.executed;
        m_cur = m_end; // the token piece is loaded: consumed either way
        if (expandToken(entry))
            loadNext();
        else
        {
            ++g_renderCounters.tokMidBad;
            readTokenAsNops(entry); // its NOPs, as data
        }
    }
#endif
    // A VIFcode at a piece boundary: the next piece holds it whole (a
    // tag's two VIFcodes are one piece) or, rarely, it is split.
    __attribute__((noinline)) bool wordNext(uint32_t &value)
    {
        if (m_cur == m_end)
            nextPiece();
        if (static_cast<size_t>(m_end - m_cur) >= 4u)
        {
            std::memcpy(&value, m_cur, sizeof(value));
            m_cur += 4u;
            return true;
        }
        if (left() < 4u)
            return false;
        uint8_t buffer[4];
        std::memcpy(&value, take(4u, buffer), sizeof(value));
        return true;
    }

    const uint8_t *m_cur = nullptr, *m_end = nullptr;
    uint32_t m_tail = 0;
    const PS2Memory::Vif1Piece *m_next, *m_prefetch, *m_last;
#if TS_NATIVE_RECORDS
    // The main list's place while an expanded token's pieces are read, and
    // its unread bytes then.
    const PS2Memory::Vif1Piece *m_savedNext = nullptr, *m_savedLast = nullptr;
    uint32_t m_mainTail = 0;
    uint32_t m_expansions = 0;
#endif
};

// One contiguous span [data, data + bytes): a command's VIFcode and data in
// one place (a records engine replaying a chain's commands from guest
// memory). Nothing is ever gathered: take returns where the bytes lie.
class Vif1SpanReader
{
public:
    Vif1SpanReader(const uint8_t *data, uint32_t bytes) : m_cur(data), m_end(data + bytes) {}

    uint32_t left() const { return static_cast<uint32_t>(m_end - m_cur); }
    bool has(uint32_t n) const { return n <= left(); }
    uint32_t leftExpanded() const { return left(); }
    uint32_t avail() const { return static_cast<uint32_t>(m_end - m_cur); }
    const uint8_t *here() const { return m_cur; }
    void advance(uint32_t n) { m_cur += n; } // n <= avail()
    bool word(uint32_t &value)
    {
        if (static_cast<size_t>(m_end - m_cur) < 4u)
            return false;
        std::memcpy(&value, m_cur, sizeof(value));
        m_cur += 4u;
        return true;
    }
    void read(void *destination, uint32_t n) // n <= left()
    {
        std::memcpy(destination, m_cur, n);
        m_cur += n;
    }
    void skip(uint32_t n) { m_cur += n; } // n <= left()
    const uint8_t *take(uint32_t n, uint8_t *buffer) // n <= left()
    {
        (void)buffer;
        const uint8_t *data = m_cur;
        m_cur += n;
        return data;
    }

private:
    const uint8_t *m_cur, *m_end;
};
#endif // PLATFORM_XBOX
