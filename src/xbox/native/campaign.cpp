#include "campaign.h"
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <nxdk/mount.h>
#include "save_slot.h"
#include "run_log.h"

namespace tsx {
namespace {
constexpr const char *slots[]={
    "E:\\UDATA\\54530001\\story0.dat",
    "E:\\UDATA\\54530001\\story1.dat"
};
}

bool Campaign::saveAV(const AVSettings &settings)
{
    if (!settings.valid()) return false;
    if (!avDirty && settings==record.av) return true;
    record.av=settings;
    avDirty=true;
    return save();
}

bool WeaponSettings::valid() const
{
    if (selected>9 || armed>1) return false;
    bool empty=false;
    for (auto id:custom) {
        if (id>32 || (empty && id)) return false;
        if (!id) empty=true;
    }
    return true;
}

bool Campaign::saveWeapons(const WeaponSettings &settings)
{
    if (!settings.valid()) return false;
    record.weapons=settings;
    return save();
}

bool BotSettings::valid() const
{
    if (selected>10) return false;
    for (const auto &set:custom) for (auto id:set) if (id!=255 && id>=80) return false;
    for (auto slot:slots)
        if (!slot.team || slot.team>4 || slot.skill>4 || slot.enabled>1) return false;
    return true;
}

bool Campaign::saveBots(const BotSettings &settings)
{
    if (!settings.valid()) return false;
    record.bots=settings;
    return save();
}

uint32_t Campaign::Record::digest() const
{
    uint32_t h=2166136261u;
    auto bytes=reinterpret_cast<const unsigned char *>(this);
    const auto length=format==0x31535354 ? offsetof(Record,passed) :
                      format==0x32535354 ? offsetof(Record,bots) :
                      format==0x33535354 ? offsetof(Record,weapons) :
                      format==0x34535354 ? offsetof(Record,av) : offsetof(Record,checksum);
    for (unsigned i=0;i<length;++i) h=(h^bytes[i])*16777619u;
    return h;
}

bool Campaign::readProgress()
{
    return scanProgress(false);
}

bool Campaign::scanProgress(bool retry)
{
    writable=nxIsDriveMounted('E') || nxMountDrive('E',"\\Device\\Harddisk0\\Partition1\\");
    if (!writable) return false;
    SaveScan scan;
    bool current=false,conflict=false;
    for (unsigned slot=0;slot<2;++slot) {
        Record next{};
        const auto bytes=scan.readRecord(slots[slot],next);
        if (!bytes) continue;
        static_assert(sizeof(BotSettings)==64 && offsetof(Record,bots)==336);
        static_assert(offsetof(Record,weapons)==400 && offsetof(Record,av)==408 && sizeof(Record)==420);
        bool valid=bytes==sizeof next && next.bots.valid() && next.weapons.valid() &&
                   next.format==record.format && next.av.valid() && next.checksum==next.digest();
        if (bytes==offsetof(Record,av)+4 && next.format==0x34535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.av,sizeof checksum);
            valid=checksum==next.digest() && next.bots.valid() && next.weapons.valid();
            next.av=AVSettings{};
            next.format=record.format;
        }
        // The first save format ended with its checksum after the time table.
        if (bytes==offsetof(Record,passed)+4 && next.format==0x31535354) {
            valid=next.passed==next.digest();
            next.passed=0;
            next.format=record.format;
        }
        if (bytes==offsetof(Record,bots)+4 && next.format==0x32535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.bots,sizeof checksum);
            valid=checksum==next.digest();
            next.bots=BotSettings{};
            next.format=record.format;
        }
        if (bytes==offsetof(Record,weapons)+4 && next.format==0x33535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.weapons,sizeof checksum);
            valid=checksum==next.digest() && next.bots.valid();
            next.weapons=WeaponSettings{};
            next.format=record.format;
        }
        if (!valid || !next.generation || next.generation<record.generation) continue;
        // Compare the migrated representation with the last committed
        // record. Pending options must survive a retry without replacing
        // another writer's newer or conflicting settings.
        next.checksum=next.digest();
        if (retry && (next.generation!=record.generation || next.checksum!=record.checksum)) {
            conflict=true;
            continue;
        }
        if (current && next.generation==record.generation) continue;
        current=true;
        nextSlot=slot^1u;
        if (next.generation>record.generation) record=next;
    }
    writable=!conflict && scan.writable(current) && (current || !record.generation);
    char line[136];
    const int n=std::snprintf(line,sizeof line,
        "[TS:settings] generation=%u retry=%u writable=%u conflict=%u ioError=%u\n",
        record.generation,unsigned(retry),unsigned(writable),unsigned(conflict),unsigned(scan.failed));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    if (scan.failed) logStage("settings read error, protecting save slots");
    return writable;
}

bool Campaign::playable(const Playable &entry) const
{
    // chrPlayable requests the solo records from unlockedEx.
    switch (entry.kind) {
    case 1: return true;
    case 2: {
        const auto &times=combined.times[0][entry.key];
        if (entry.ticks) {
            const unsigned time=times[entry.difficulty];
            return time && time<=entry.ticks;
        }
        for (unsigned d=entry.difficulty;d<3;++d) if (times[d]) return true;
        return false;
    }
    case 3: case 4: case 5: {
        const unsigned start=(entry.kind-3)*3;
        for (unsigned i=start;i<start+3;++i) {
            const auto &times=combined.times[0][i];
            if (!times[0] && !times[1] && !times[2]) return false;
        }
        return true;
    }
    case 6: return challengeQualified(entry.key);
    default: return false;
    }
}

bool Campaign::challengeUnlocked(unsigned index) const
{
    static_assert([] {
        Campaign c{};
        for (unsigned i=0;i<27;++i) {
            c.combined.passed=1u<<i;
            if (!c.challengePassed(i) || c.challengeQualified(i)) return false;
            for (int score=-1;score<=1;score+=2) {
                c.combined.scores[i]=score;
                if (!c.challengeQualified(i) || c.challengeQualified((i+1)%27)) return false;
            }
            c.combined.scores[i]=0;
        }
        return !c.challengePassed(27) && !c.challengeQualified(27);
    }());
    if (index>=27) return false;
    // Challenge mode opens after a solo clear of the final story mission.
    bool cleared=false;
    for (unsigned i=0;i<9;++i) if (missions[i].number==27)
        for (auto time:combined.times[0][i]) cleared|=time!=0;
    if (!cleared) return false;
    if (index%3) return challengeQualified(index-1);
    unsigned groups=0;
    for (unsigned i=2;i<index;i+=3) groups+=challengeQualified(i);
    return groups+2>=index/3;
}

bool Campaign::save()
{
    if (record.generation==UINT32_MAX || (!writable && !scanProgress(true))) return false;
    // Keep the previous completed write intact until the next slot closes.
    Record next=record;
    ++next.generation;
    next.checksum=next.digest();
    if (!writeSaveSlot(slots[nextSlot],next)) return false;
    record=next;
    nextSlot^=1u;
    avDirty=false;
    return true;
}

bool Campaign::unlocked(unsigned players,unsigned mission,unsigned setting) const
{
    if (players<1 || players>2 || mission>=9 || setting>=3) return false;
    if (mission<3) return true;
    const unsigned start=mission<6 ? 0 : 3;
    for (unsigned i=start;i<start+3;++i) {
        const auto &times=combined.times[players-1][i];
        bool cleared=false;
        for (unsigned d=setting;d<3;++d) cleared |= times[d]!=0;
        if (!cleared) return false;
    }
    return true;
}
}
