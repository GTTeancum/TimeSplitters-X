#include "pickup_index.h"
#include <algorithm>
#include <cmath>
#include <new>

namespace tsx {
bool PickupIndex::open(unsigned count)
{
    entries.reset();
    cells.reset();
    returns.reset();
    pending.reset();
    stats={};
    std::fill_n(head,unsigned(types),end);
    first=queued=current=0;
    size=count;
    words=(size+31)/32;
    if (!size) return true;
    if (size>=end) return false;
    unsigned buckets=16;
    while (buckets<2*size) buckets*=2;
    cellMask=buckets-1;
    cells.reset(new(std::nothrow) uint16_t[buckets]);
    entries.reset(new(std::nothrow) Entry[size]);
    returns.reset(new(std::nothrow) uint16_t[size]);
    pending.reset(new(std::nothrow) uint32_t[words]);
    if (!cells || !entries || !returns || !pending) return false;
    std::fill_n(cells.get(),buckets,end);
    stats.bytes=buckets*sizeof(uint16_t)+size*(sizeof(Entry)+sizeof(uint16_t))+words*sizeof(uint32_t);
    return true;
}

unsigned PickupIndex::bucket(unsigned x,unsigned z) const
{
    // Two-unit cells. Only the low bits matter, including across zero.
    return (x*0x9e3779b1u+z*0x85ebca76u)&cellMask;
}

void PickupIndex::add(unsigned id,const Pickup &p,Point anchor)
{
    auto &entry=entries[id];
    unsigned type=types;
    if (p.category==1) type=bags;
    else if (p.category==16) type=goals;
    else if (p.category==4 || p.category==8) type=recovery;
    else if (p.category==2 && p.location && p.location->model>=-5 && p.location->model<=-1)
        type=equipment+unsigned(5+p.location->model);
    if (type!=types) {
        entry.typeNext=head[type];
        head[type]=uint16_t(id);
    }
    // A bag can move back to its base in the middle of resolving contacts.
    // Its current anchor must be read at its own turn in the item order.
    if (type==bags) return;
    const unsigned x=unsigned(int(std::floor(anchor.x)))>>1;
    const unsigned z=unsigned(int(std::floor(anchor.z)))>>1;
    auto &cell=cells[bucket(x,z)];
    entry.cellNext=cell;
    cell=uint16_t(id);
}

bool PickupIndex::schedule(unsigned id)
{
    if (queued>=size) return false;
    // All ordinary returns have the same 900 tick delay. The ring therefore
    // remains in deadline order even across unsigned simulation clock wrap.
    unsigned tail=first+queued;
    if (tail>=size) tail-=size;
    returns[tail]=uint16_t(id);
    ++queued;
    stats.peakQueued=std::max(stats.peakQueued,queued);
    return true;
}

void PickupIndex::due()
{
    mark(returns[first]);
    if (++first==size) first=0;
    --queued;
}

void PickupIndex::beginTick()
{
    ++stats.ticks;
    tickChecks=0;
    if (words) std::fill_n(pending.get(),words,0u);
    current=0;
}

bool PickupIndex::mark(unsigned id)
{
    const unsigned word=id/32;
    current=std::min(current,word);
    const uint32_t bit=1u<<(id%32);
    const bool fresh=!(pending[word]&bit);
    pending[word]|=bit;
    return fresh;
}

void PickupIndex::gather(unsigned slot,Point feet)
{
    if (!size) return;
    ++stats.queries;
    auto offer=[&](unsigned id) {
        ++stats.candidates;
        auto &entry=entries[id];
        if (mark(id)) for (auto &bits:entry.actors) bits=0;
        entry.actors[slot/32]|=1u<<(slot%32);
    };
    // A radius strictly below one reaches at most two cells per axis.
    // Floor before subtracting so a rounded (feet+1) cannot skip a cell.
    const unsigned x=(unsigned(int(std::floor(feet.x)))-1u)>>1;
    const unsigned z=(unsigned(int(std::floor(feet.z)))-1u)>>1;
    for (unsigned dz=0;dz<2;++dz) for (unsigned dx=0;dx<2;++dx)
        for (unsigned id=cells[bucket(x+dx,z+dz)];id!=end;id=entries[id].cellNext)
            offer(id);
    for (unsigned id:bagItems()) offer(id);
}

unsigned PickupIndex::nextItem()
{
    while (current<words && !pending[current]) ++current;
    if (current==words) return end;
    auto &bits=pending[current];
    const unsigned id=current*32+__builtin_ctz(bits);
    bits&=bits-1;
    return id;
}

unsigned PickupIndex::nextActor(unsigned id)
{
    auto *actors=entries[id].actors;
    for (unsigned i=0;i<(BodyPool::capacity+31)/32;++i) if (actors[i]) {
        ++stats.checks;
        stats.peakChecks=std::max(stats.peakChecks,++tickChecks);
        const unsigned slot=i*32+__builtin_ctz(actors[i]);
        actors[i]&=actors[i]-1;
        return slot;
    }
    return end;
}
}
