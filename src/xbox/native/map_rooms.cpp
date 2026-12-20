#include "map_routes.h"
#include "rooms.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>

namespace tsx {
TileTransform::TileTransform(const MapMaker &map,unsigned index)
{
    const auto &t=map.active.tiles[index];
    rotation=t.rotation;
    tint=((t.light<<1)&0xfefefe00u)|255;
    const auto &s=map.shapes[t.type][rotation];
    origin={5.f*t.x,4.f*t.y,5.f*t.z};
    if (rotation==1 || rotation==2) origin.x+=5*s.width;
    if (rotation==2 || rotation==3) origin.z+=5*s.depth;
}

Point TileTransform::direction(Point p) const
{
    switch (rotation) {
    case 1: return {-p.z,p.y,p.x};
    case 2: return {-p.x,p.y,-p.z};
    case 3: return {p.z,p.y,-p.x};
    default: return p;
    }
}

Point TileTransform::point(Point p) const
{
    p=direction(p);
    return {origin.x+p.x,origin.y+p.y,origin.z+p.z};
}

void TileTransform::bounds(Point &low,Point &high) const
{
    low=point(low);
    high=point(high);
    if (low.x>high.x) std::swap(low.x,high.x);
    if (low.z>high.z) std::swap(low.z,high.z);
}

namespace {
bool equal(Point a,Point b)
{
    return std::abs(a.x-b.x)<.01f && std::abs(a.y-b.y)<.01f && std::abs(a.z-b.z)<.01f;
}

int cell(Point p,unsigned axis)
{
    const float coord=axis==0?p.x:axis==1?p.y:p.z;
    return int(std::floor(coord*.25f));
}
}

// bgTileLoadLevel stores the reversed twelfth-cycle phase in every room.
// Advance only on a simulation tick. Flicker consumes one roll per room,
// independent of visibility, camera count and presentation frequency.
void Rooms::advanceLights(Random &random)
{
    if (!changing) return;
    constexpr float odds[]={.04f,.20f,.70f};
    constexpr float hz[]={.33f,1.f,3.f};
    for (unsigned i=0;i<count;++i) {
        auto &p=pulses[i];
        const unsigned type=p.effect;
        if (type>=4 && type<=6) {
            p.intensity=float(random.next())*0x1p-32f<odds[type-4] ? 255 : 16;
        } else if ((type>=8 && type<=10) || (type>=12 && type<=14)) {
            p.phase+=hz[type&3]/60.f;
            if (p.phase>=1.f) p.phase-=1.f;
            float f=type<12 ? float(p.phase>=.5f) : .5f+.5f*std::sin(p.phase*6.28318548f);
            p.intensity=16+unsigned(239*f);
        }
    }
}

// Compile once per layout into the same room, aperture and light tables used
// by authored levels. Preserve the original order of links within each room.
bool Rooms::assemble(MeshArchive &archive,const MapMaker &map,const MapRoutes &routes)
{
    const auto &m=map.active;
    if (!m.info.count || m.info.count>220 || m.info.theme>=5) return false;
    std::unique_ptr<Rooms[]> bank(new(std::nothrow) Rooms[21]);
    std::unique_ptr<uint16_t[]> starts(new(std::nothrow) uint16_t[m.info.count+1]);
    if (!bank || !starts) return false;
    Header h{{'X','R','G','3'}};
    unsigned exterior=0,closed=0;
    int last[3]{};
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &t=m.tiles[i];
        if (t.type>=21 || t.rotation>=4) return false;
        auto &src=bank[t.type];
        if (!src.count) {
            char name[48];
            unsigned a=m.info.theme+1,b=t.type+1;
            std::snprintf(name,sizeof name,"ob/tile%u_%u/tile%u_%u.raw",a,b,a,b);
            if (!src.load(archive,name) || src.count>32 || src.portals>128) return false;
        }
        starts[i]=h.rooms;
        h.rooms+=src.count;
        for (unsigned j=0;j<src.count;++j) h.links+=src.room[j].links;
        for (unsigned j=0;j<src.portals;++j) {
            const auto &p=src.portal[j];
            if (p.to<1 || (p.from==-1 && p.count!=4)) return false;
            exterior+=p.from==-1;
            ++h.portals;
            h.points+=p.count;
        }
        for (unsigned bits=routes.seals[i];bits;bits>>=1) closed+=bits&1;
        const TileTransform tr(map,i);
        for (unsigned j=0;j<src.lightCount && h.lights<300;++j) {
            Point pos=tr.point(src.lights[j].center);
            if (!(std::abs(pos.x)<4096 && std::abs(pos.y)<4096 && std::abs(pos.z)<4096)) return false;
            for (unsigned k=0;k<3;++k) {
                int c=cell(pos,k);
                if (!h.lights || c-5<h.axes[k].first) h.axes[k].first=c-5;
                if (!h.lights || c+5>last[k]) last[k]=c+5;
            }
            ++h.lights;
        }
    }
    if (exterior<closed || (exterior-closed)%2 || h.rooms>4096) return false;
    const unsigned pairs=(exterior-closed)/2;
    h.portals-=pairs;
    h.points-=4*pairs;
    const unsigned words=(h.lights+31)/32;
    unsigned bytes=sizeof(Header)+h.rooms*sizeof(Room)+4*h.links+h.portals*sizeof(Portal)
                   +h.points*sizeof(Point)+h.lights*sizeof(Light);
    if (h.lights) for (unsigned k=0;k<3;++k) {
        h.axes[k].count=last[k]-h.axes[k].first+1;
        bytes+=4*words*h.axes[k].count;
    }
    if (bytes>1024*1024) return false;
    std::unique_ptr<uint8_t[]> block(new(std::nothrow) uint8_t[bytes]{});
    if (!block) return false;
    auto *header=reinterpret_cast<Header *>(block.get());
    *header=h;
    auto *r=reinterpret_cast<Room *>(header+1);
    auto *edges=reinterpret_cast<uint32_t *>(r+h.rooms);
    auto *faces=reinterpret_cast<Portal *>(edges+h.links);
    auto *verts=reinterpret_cast<Point *>(faces+h.portals);
    auto *sources=reinterpret_cast<Light *>(verts+h.points);
    auto *table=reinterpret_cast<uint32_t *>(sources+h.lights);
    unsigned base=0,nf=0,np=0,ne=0,nl=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &src=bank[m.tiles[i].type];
        const TileTransform tr(map,i);
        const unsigned previous=nf;
        unsigned ids[128];
        for (unsigned j=0;j<src.portals;++j) {
            Portal p=src.portal[j];
            tr.bounds(p.lower,p.upper);
            p.normal=tr.direction(p.normal);
            p.to+=base;
            ids[j]=0;
            if (p.from>0) p.from+=base;
            else {
                // Exterior polygons are rectangular. Only identical openings
                // on opposing faces can join, including multi-cell doors.
                for (unsigned k=0;k<previous;++k) {
                    auto &q=faces[k];
                    if (q.from!=-1 || !equal(q.lower,p.lower) || !equal(q.upper,p.upper) ||
                        !equal(q.normal,{-p.normal.x,-p.normal.y,-p.normal.z})) continue;
                    q.from=p.to;
                    ids[j]=k+1;
                    break;
                }
            }
            if (ids[j]) continue;
            if (nf>=h.portals || p.count>h.points-np) return false;
            const unsigned first=p.first;
            p.first=np;
            for (unsigned k=0;k<p.count;++k) verts[np++]=tr.point(src.points[first+k]);
            faces[nf]=p;
            ids[j]=++nf;
        }
        for (unsigned j=0;j<src.count;++j) {
            auto &dest=r[base+j];
            dest=src.room[j];
            tr.bounds(dest.lower,dest.upper);
            dest.first=ne;
            for (unsigned k=0;k<dest.links;++k)
                edges[ne++]=ids[src.links[src.room[j].first+k]-1];
        }
        base+=src.count;
        for (unsigned j=0;j<src.lightCount && nl<h.lights;++j,++nl) {
            auto &light=sources[nl];
            light=src.lights[j];
            light.center=tr.point(light.center);
            light.normal=tr.direction(light.normal);
            auto *row=table;
            for (unsigned k=0;k<3;++k) {
                const unsigned center=cell(light.center,k)-h.axes[k].first;
                for (unsigned c=center-5;c<=center+5;++c) row[c*words+nl/32]|=1u<<(nl%32);
                row+=h.axes[k].count*words;
            }
        }
    }
    if (nf!=h.portals || np!=h.points || ne!=h.links || nl!=h.lights ||
        !install(block,bytes)) return false;
    std::unique_ptr<Pulse[]> effects(new(std::nothrow) Pulse[h.rooms]);
    if (!effects) return false;
    starts[m.info.count]=h.rooms;
    unsigned dark=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &tile=m.tiles[i];
        for (unsigned j=starts[i];j<starts[i+1];++j) {
            auto &p=effects[j];
            p.phase=(11-tile.phase)/12.f;
            p.effect=tile.pulse;
            p.intensity=p.effect==1 ? 16 : 255;
            dark+=p.effect==1;
            changing+=(p.effect>=4 && p.effect<=6) || (p.effect>=8 && p.effect<=10) ||
                      (p.effect>=12 && p.effect<=14);
        }
    }
    variableLight=changing || dark;
    pulses.swap(effects);
    tileStarts.swap(starts);
    tiles=m.info.count;
    char line[180];
    int n=std::snprintf(line,sizeof line,
        "[TS:maprooms] rooms=%u portals=%u joins=%u sealed=%u lights=%u bytes=%u animated=%u dark=%u\n",
        count,portals,pairs,closed,lightCount,bytes,changing,dark);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
