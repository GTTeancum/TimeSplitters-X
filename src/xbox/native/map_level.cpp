#include "map_routes.h"
#include "../xbox_log.h"
#include <cstdio>
#include <cstring>
#include <new>

namespace tsx {
namespace {
// lvGetTuneNum uses the saved choice first. Zero means the tile set's
// default. Resolve it when starting play so edits keep the Default choice.
constexpr unsigned mapTrack(unsigned theme,unsigned choice)
{
    constexpr unsigned tracks[]={3,2,1,5,4}; // Virtual, Industrial, Gothic, Alien, Spaceport
    return choice ? choice : theme<5 ? tracks[theme] : 0;
}
static_assert(mapTrack(0,0)==3 && mapTrack(1,0)==2 && mapTrack(2,0)==1 &&
              mapTrack(3,0)==5 && mapTrack(4,0)==4 && mapTrack(1,27)==27);
}

bool Level::assemble(const MapMaker &map,const MapRoutes &routes,Rules settings,
                     unsigned budget,std::unique_ptr<uint8_t[]> &data,unsigned &size)
{
    const auto &m=map.active;
    if (!routes.count || !(m.info.modes&settings.creationMask()) || m.info.theme>=5)
        return false;
    unsigned spawn=0;
    for (unsigned i=0;i<m.info.items;++i) {
        if (unsigned(m.items[i].kind)>=20 || routes.itemNode[i]>=routes.count) return false;
        spawn+=m.items[i].kind<=4;
    }
    const unsigned objects=m.info.items-spawn;
    size=sizeof(Header)+routes.count*sizeof(Waypoint)+routes.connections*sizeof(Connection)
         +spawn*sizeof(Start)+objects*sizeof(PickupLocation)+sizeof(Catalog);
    if (size>budget || spawn>256) return false;
    data.reset(new(std::nothrow) uint8_t[size]{});
    if (!data) return false;
    auto *h=reinterpret_cast<Header *>(data.get());
    std::memcpy(h->magic,"XLVN",4);
    h->level=100;
    h->track=mapTrack(m.info.theme,m.info.tune);
    h->nodes=routes.count;
    h->arcs=routes.connections;
    h->starts=spawn;
    h->pickups=objects;
    auto *pads=reinterpret_cast<Waypoint *>(h+1);
    auto *edges=reinterpret_cast<Connection *>(pads+h->nodes);
    auto *start=reinterpret_cast<Start *>(edges+h->arcs);
    auto *item=reinterpret_cast<PickupLocation *>(start+spawn);
    auto *table=reinterpret_cast<Catalog *>(item+objects);
    std::memcpy(pads,routes.nodes.get(),h->nodes*sizeof(Waypoint));
    if (h->arcs) std::memcpy(edges,routes.arcs.get(),h->arcs*sizeof(Connection));
    struct ThemeItems {
        char magic[4];
        float restore[2];
        uint32_t bag[5],low[5],high[5];
        char armour[2][48];
    } theme;
    static_assert(sizeof theme==168);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
        std::fopen("D:\\levels\\mapplay.xmp","rb"),std::fclose);
    if (!file || std::fread(&theme,sizeof theme,1,file.get())!=1 ||
        std::memcmp(theme.magic,"XMP4",4) || std::fread(table,sizeof *table,1,file.get())!=1 ||
        std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
    const unsigned t=m.info.theme;
    if (theme.restore[0]!=.5f || theme.restore[1]!=1.f || theme.bag[t]<320 ||
        theme.bag[t]>384 || theme.high[t]!=theme.low[t]+1 ||
        (theme.low[t]!=240 && theme.low[t]!=354 && theme.low[t]!=356 && theme.low[t]!=358))
        return false;
    for (const auto &name:theme.armour) if (!name[0] || name[47]) return false;
    std::memcpy(mapArmour,theme.armour,sizeof mapArmour);
    table->armour=theme.low[t];
    // lvCreateTileSetSetup uses distinct start-role and pickup-mode masks.
    constexpr unsigned roles[]={127,7,11,19,35};
    for (unsigned i=0;i<m.info.items;++i) {
        unsigned k=m.items[i].kind;
        if (k<=4) {
            *start++={63,routes.itemNode[i],roles[k]};
            continue;
        }
        auto &p=*item++;
        p.waypoint=routes.itemNode[i];
        p.model=map.kinds[k].model;
        p.modes=63;
        p.transform[3]=.17f;
        if (k<=8) {
            p.category=16;
            p.modes=18;
            p.settings[1]=k-4;
        } else if (k<=13) p.category=2;
        else if (k<=15) {
            p.category=1;
            p.modes=k==14 ? 1 : 16;
            p.model=theme.bag[t];
            if (p.model!=325) p.transform[3]=.47f;
        } else {
            p.category=k<=17 ? 4 : 8;
            p.restore=theme.restore[k&1];
        }
    }
    char line[208];
    int n=std::snprintf(line,sizeof line,
        "[TS:mapplay] map=%u mode=%u starts=%u items=%u nodes=%u arcs=%u bytes=%u theme=%u tune=%u track=%u generation=%u\n",
        map.selected+1,settings.mode,spawn,objects,h->nodes,h->arcs,size,m.info.theme,
        m.info.tune,h->track,map.selected>=10 ? map.generations[map.selected-10] : 0);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
