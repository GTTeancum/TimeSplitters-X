#pragma once
#include "level.h"

namespace tsx {
// A single index serves collection, respawns and bot destinations. Item
// numbers always refer to the order chosen by Level::selectItems.
class PickupIndex {
    static constexpr uint16_t end=0xffff;
    enum { bags, goals, recovery, equipment, types=equipment+5 };
    struct Entry {
        uint16_t cellNext, typeNext;
        uint32_t actors[4]; // Original roster has up to 108 slots.
    };
    std::unique_ptr<Entry[]> entries;
    std::unique_ptr<uint16_t[]> cells, returns;
    std::unique_ptr<uint32_t[]> pending;
    uint16_t head[types]{};
    unsigned size=0, cellMask=0, words=0, current=0;
    unsigned first=0, queued=0, tickChecks=0;
    unsigned bucket(unsigned x,unsigned z) const;
    bool mark(unsigned id);
public:
    struct Stats {
        unsigned ticks, queries, candidates, checks, peakChecks, peakQueued, bytes;
    } stats{};
    bool open(unsigned count);
    void add(unsigned id,const Pickup &p,Point anchor);
    struct List {
        const Entry *entries;
        uint16_t id;
        List begin() const { return *this; }
        List end() const { return {entries,PickupIndex::end}; }
        bool operator!=(const List &other) const { return id!=other.id; }
        unsigned operator*() const { return id; }
        void operator++() { id=entries[id].typeNext; }
    };
    List bagItems() const { return {entries.get(),head[bags]}; }
    List deliveryPoints() const { return {entries.get(),head[goals]}; }
    List supplies() const { return {entries.get(),head[recovery]}; }
    List equipmentSlot(unsigned slot) const { return {entries.get(),head[equipment+slot]}; }
    bool schedule(unsigned id);
    unsigned nextReturn() const { return queued ? returns[first] : end; }
    void due();
    void beginTick();
    void gather(unsigned slot,Point feet);
    unsigned nextItem();
    unsigned nextActor(unsigned id);
};
}
