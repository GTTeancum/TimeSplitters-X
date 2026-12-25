#pragma once
#include <cstdint>

namespace tsx {
void formatGameTime(char (&duration)[32],unsigned ticks);
struct Challenge {
    struct Member { uint8_t character,team,pad[2]; float incoming,outgoing; };
    struct Condition {
        uint8_t role,metric,subject,compare;
        int32_t target;
    };
    char title[40], brief[256];
    uint8_t level,mode,count,checks;
    uint32_t flags;
    int32_t start;
    enum Counter : uint8_t { None, Heads, Glass, Barrels, BagsLost };
    uint8_t items[5],choice,displayRank;
    Counter counter;
    Member cast[11];
    Condition conditions[5];
    bool read(unsigned index,uint8_t (*comparisons)[27]=nullptr);
    bool valid() const;
    const Condition &score() const;
    unsigned deadline() const;
    // challengeMessagesTick uses only a time failure, never a time
    // condition that asks for the standings at the end of a round.
    constexpr bool hurry(unsigned tick) const {
        for (unsigned i=0;i<checks;++i) {
            const auto &c=conditions[i];
            if (!c.metric && (c.role&1) && c.target-int(tick)<600) return true;
        }
        return false;
    }
    void format(char *out,unsigned length,int value) const;
};
static_assert(sizeof(Challenge)==488);
}
