#include "campaign.h"
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <nxdk/mount.h>
#define NOMINMAX
#include <windows.h>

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
    mounted=nxIsDriveMounted('E') || nxMountDrive('E',"\\Device\\Harddisk0\\Partition1\\");
    if (!mounted) return false;
    bool found=false;
    for (auto path : slots) {
        auto f=std::fopen(path,"rb");
        if (!f) continue;
        found=true;
        Record next{};
        const auto bytes=std::fread(&next,1,sizeof next,f);
        static_assert(sizeof(BotSettings)==64 && offsetof(Record,bots)==336);
        static_assert(offsetof(Record,weapons)==400 && offsetof(Record,av)==408 && sizeof(Record)==420);
        const bool exact=std::fgetc(f)==EOF && !std::ferror(f);
        bool valid=exact && bytes==sizeof next && next.bots.valid() && next.weapons.valid() &&
                   next.format==record.format && next.av.valid() && next.checksum==next.digest();
        if (exact && bytes==offsetof(Record,av)+4 && next.format==0x34535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.av,sizeof checksum);
            valid=checksum==next.digest() && next.bots.valid() && next.weapons.valid();
            next.av=AVSettings{};
            next.format=record.format;
        }
        // The first save format ended with its checksum after the time table.
        if (exact && bytes==offsetof(Record,passed)+4 && next.format==0x31535354) {
            valid=next.passed==next.digest();
            next.passed=0;
            next.format=record.format;
        }
        if (exact && bytes==offsetof(Record,bots)+4 && next.format==0x32535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.bots,sizeof checksum);
            valid=checksum==next.digest();
            next.bots=BotSettings{};
            next.format=record.format;
        }
        if (exact && bytes==offsetof(Record,weapons)+4 && next.format==0x33535354) {
            uint32_t checksum;
            std::memcpy(&checksum,&next.weapons,sizeof checksum);
            valid=checksum==next.digest() && next.bots.valid();
            next.weapons=WeaponSettings{};
            next.format=record.format;
        }
        std::fclose(f);
        if (valid && next.generation>record.generation) record=next;
    }
    if (found && !record.generation) mounted=false;
    return mounted;
}

bool Campaign::complete(unsigned players,unsigned ticks)
{
    if (!ticks || players<1 || players>2 || index>=9 || difficulty>=3) return false;
    auto &best=record.times[players-1][index][difficulty];
    if (!best || ticks<best) best=ticks;
    return save();
}

bool Campaign::playable(const Playable &entry) const
{
    // chrPlayable requests the solo records from unlockedEx.
    switch (entry.kind) {
    case 1: return true;
    case 2: {
        const auto &times=record.times[0][entry.key];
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
            const auto &times=record.times[0][i];
            if (!times[0] && !times[1] && !times[2]) return false;
        }
        return true;
    }
    case 6: return challengePassed(entry.key);
    default: return false;
    }
}

bool Campaign::challengeUnlocked(unsigned index) const
{
    if (index>=27) return false;
    // Challenge mode opens after a solo clear of the final story mission.
    bool cleared=false;
    for (unsigned i=0;i<9;++i) if (missions[i].number==27)
        for (auto time:record.times[0][i]) cleared|=time!=0;
    if (!cleared) return false;
    if (index%3) return challengePassed(index-1);
    unsigned groups=0;
    for (unsigned i=2;i<index;i+=3) groups+=challengePassed(i);
    return groups+2>=index/3;
}

bool Campaign::passChallenge(unsigned index,int score,unsigned comparison)
{
    if (index>=27 || comparison>4) return false;
    auto &best=record.scores[index];
    if (!challengePassed(index) || (comparison<2 && score<best) ||
        (comparison>2 && score>best)) best=score;
    record.passed|=1u<<index;
    return save();
}

bool Campaign::save()
{
    if (!mounted) return false;
    CreateDirectoryA("E:\\UDATA",nullptr);
    CreateDirectoryA("E:\\UDATA\\54530001",nullptr);
    // Keep the previous completed write intact until the next slot closes.
    Record next=record;
    ++next.generation;
    next.checksum=next.digest();
    auto f=std::fopen(slots[next.generation&1],"wb");
    if (!f) return false;
    bool ok=std::fwrite(&next,sizeof next,1,f)==1;
    if (std::fclose(f) || !ok) return false;
    record=next;
    avDirty=false;
    return true;
}

bool Campaign::unlocked(unsigned players,unsigned mission,unsigned setting) const
{
    if (players<1 || players>2 || mission>=9 || setting>=3) return false;
    if (mission<3) return true;
    const unsigned start=mission<6 ? 0 : 3;
    for (unsigned i=start;i<start+3;++i) {
        const auto &times=record.times[players-1][i];
        bool cleared=false;
        for (unsigned d=setting;d<3;++d) cleared |= times[d]!=0;
        if (!cleared) return false;
    }
    return true;
}
}
