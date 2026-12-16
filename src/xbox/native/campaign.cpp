#include "campaign.h"
#include <cstdio>
#include <cstddef>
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

uint32_t Campaign::Record::digest() const
{
    uint32_t h=2166136261u;
    auto bytes=reinterpret_cast<const unsigned char *>(this);
    for (unsigned i=0;i<offsetof(Record,checksum);++i) h=(h^bytes[i])*16777619u;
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
        bool valid=std::fread(&next,sizeof next,1,f)==1 && std::fgetc(f)==EOF &&
                   next.format==record.format && next.checksum==next.digest();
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
