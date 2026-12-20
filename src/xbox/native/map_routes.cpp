#include "map_routes.h"
#include "collision.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace tsx {
namespace {
struct Opening { uint8_t side,x,z,floor,width; };
struct DoorSet { unsigned count; Opening entries[8]; };
struct Entry { unsigned offset; uint16_t nodes,links; };
struct Index { char magic[4]; DoorSet doors[21]; Entry rooms[5][21]; };
struct PadRecord { uint16_t ref; uint8_t flags,group; uint16_t mask,pad; Point position; float yaw; };
struct Edge { uint16_t a,b,flags; };
struct Range { unsigned start=0,size=0; };
struct Gate {
    int x,z,y;
    unsigned tile,id,side,width;
    bool matches(const Gate &b) const {
        return tile!=b.tile && (side^2)==b.side && width==b.width &&
               x==b.x && y==b.y && z==b.z;
    }
};

static_assert(sizeof(Index)==1768 && sizeof(PadRecord)==24 && sizeof(Edge)==6);

// A three-cell opening must meet another entire three-cell opening.
// Rotate doubled midpoints so the center stays exact at every width.
bool makeSeals(const MapMaker &map,const Index &index,uint8_t *seals)
{
    const auto &m=map.active;
    std::unique_ptr<Gate[]> gates(new(std::nothrow) Gate[8*m.info.count]);
    if (!gates) return false;
    unsigned count=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &t=m.tiles[i];
        const auto &set=index.doors[t.type];
        if (!set.count || set.count>8) return false;
        seals[i]=(1u<<set.count)-1;
        for (unsigned j=0;j<set.count;++j) {
            const auto &p=set.entries[j];
            const auto &s=map.shapes[t.type][0];
            if (!p.side || p.side>4 || !p.width || p.floor>=s.height) return false;
            int x=2*p.x+(p.side%2 ? p.width : 0),z=2*p.z+(p.side%2 ? 0 : p.width);
            for (int r=0;r<t.rotation;++r) {
                const int next=2*map.shapes[t.type][r].depth-z;
                z=x;
                x=next;
            }
            Gate g{x+2*t.x,z+2*t.z,t.y+p.floor,i,j,(p.side-1u+t.rotation)%4,p.width};
            for (unsigned k=0;k<count;++k) if (g.matches(gates[k])) {
                const auto &other=gates[k];
                seals[other.tile]&=~(1u<<other.id);
                seals[i]&=~(1u<<j);
                break;
            }
            gates[count++]=g;
        }
    }
    return true;
}

struct Catalog {
    Index index;
    struct Tile { std::unique_ptr<PadRecord[]> pads; std::unique_ptr<Edge[]> edges; } tiles[21];
    bool load(const MapMaker::Layout &m)
    {
        std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
            std::fopen("D:\\levels\\maproutes.xmr","rb"),std::fclose);
        if (!file || std::fread(&index,sizeof index,1,file.get())!=1 ||
            std::memcmp(index.magic,"XMR1",4) || m.info.theme>=5) return false;
        for (unsigned i=0;i<m.info.count;++i) {
            const unsigned type=m.tiles[i].type;
            if (type>=21 || m.tiles[i].rotation>=4) return false;
            auto &t=tiles[type];
            if (t.pads) continue;
            const auto &e=index.rooms[m.info.theme][type];
            if (!e.nodes || e.nodes>256 || e.links>512 || e.offset>1024*1024) return false;
            t.pads.reset(new(std::nothrow) PadRecord[e.nodes]);
            t.edges.reset(new(std::nothrow) Edge[e.links]);
            if (!t.pads || !t.edges || std::fseek(file.get(),sizeof(Index)+e.offset,SEEK_SET) ||
                std::fread(t.pads.get(),sizeof(PadRecord),e.nodes,file.get())!=e.nodes ||
                std::fread(t.edges.get(),sizeof(Edge),e.links,file.get())!=e.links) return false;
            for (unsigned j=0;j<e.links;++j)
                if (t.edges[j].a>=e.nodes || t.edges[j].b>=e.nodes) return false;
        }
        return true;
    }
};
}

bool MapRoutes::build(const MapMaker &map)
{
    const auto &m=map.active;
    if (!m.info.count || !map.validate(m)) return false;
    std::unique_ptr<Catalog> bank(new(std::nothrow) Catalog{});
    if (!bank || !bank->load(m) || !makeSeals(map,bank->index,seals)) return false;
    auto *entries=bank->index.rooms[m.info.theme];
    count=links=joins=groups=connections=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &e=entries[m.tiles[i].type];
        first[i]=count;
        count+=e.nodes;
        links+=e.links;
    }
    if (count>65535 || links+count/2>65535) return false;
    first[m.info.count]=count;
    nodes.reset(new(std::nothrow) Waypoint[count]{});
    std::unique_ptr<Edge[]> edges(new(std::nothrow) Edge[links+count/2]);
    std::unique_ptr<unsigned[]> plugs(new(std::nothrow) unsigned[count]);
    if (!nodes || !edges || !plugs) return false;
    unsigned used=0,ports=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &t=m.tiles[i];
        const auto &e=entries[t.type];
        const auto &src=bank->tiles[t.type];
        const TileTransform transform(map,i);
        unsigned span=0;
        for (unsigned j=0;j<e.nodes;++j) {
            const auto &p=src.pads[j];
            auto &w=nodes[first[i]+j];
            w.reference=1001+first[i]+j;
            w.flags=p.flags;
            if (groups+p.group>32767) return false;
            w.group=groups+p.group;
            span=std::max(span,1u+p.group);
            auto a=p.position;
            if (!std::isfinite(a.x+a.y+a.z+p.yaw)) return false;
            w.position=transform.point(a);
            w.yaw=p.yaw-90*t.rotation;
            if (w.yaw<0) w.yaw+=360;
            if (p.mask && !(p.mask&seals[i])) {
                if (w.yaw==0) w.flags|=0x80;
                else if (w.yaw==90) w.flags|=0x40;
                else if (w.yaw==180) w.flags|=0x20;
                else if (w.yaw==270) w.flags|=0x100;
                else return false;
                plugs[ports++]=first[i]+j;
            }
        }
        groups+=span;
        for (unsigned j=t.start;j<t.start+t.count;++j) {
            unsigned k=0;
            while (k<e.nodes && src.pads[k].ref!=m.items[j].location) ++k;
            if (k==e.nodes) return false;
            itemNode[j]=first[i]+k;
        }
        for (unsigned j=0;j<e.links;++j) {
            auto edge=src.edges[j];
            edge.a+=first[i];
            edge.b+=first[i];
            edges[used++]=edge;
        }
    }
    bank.reset();
    // padLinkTileSetPads pairs the nearest opposite-facing doorway
    // outside the source group, strictly inside the 3.5-unit radius.
    for (unsigned i=0;i<ports;++i) {
        auto &a=nodes[plugs[i]];
        if (a.flags&0x200) continue;
        const unsigned want=((a.flags&0x60)<<2)|((a.flags&0x180)>>2);
        float best=3.5f*3.5f;
        unsigned dest=count;
        for (unsigned j=0;j<ports;++j) {
            const auto &b=nodes[plugs[j]];
            if (!(b.flags&want) || (b.flags&0x200) || b.group==a.group) continue;
            const float x=a.position.x-b.position.x,y=a.position.y-b.position.y,z=a.position.z-b.position.z;
            const float d=x*x+y*y+z*z;
            if (d<best) { best=d; dest=plugs[j]; }
        }
        if (dest==count) continue;
        a.flags|=0x200;
        nodes[dest].flags|=0x200;
        edges[used++]={uint16_t(plugs[i]),uint16_t(dest),1};
        ++joins;
    }
    links=used;
    plugs.reset();
    std::unique_ptr<Range[]> exits(new(std::nothrow) Range[groups]{});
    if (!exits) return false;
    // The native planner consumes per-node adjacency and a second list
    // of all outbound links for each group. Preserve original edge order.
    for (int pass=0;pass<2;++pass) {
        for (unsigned j=0;j<links;++j) {
            const auto &e=edges[j];
            auto add=[&](unsigned from,unsigned to) {
                auto &w=nodes[from];
                auto &r=exits[w.group];
                const bool crosses=w.group!=nodes[to].group;
                if (!pass) {
                    ++w.neighbors;
                    if (crosses) ++r.size;
                    return;
                }
                const Connection arc{uint16_t(from),uint16_t(to),uint16_t(j),e.flags};
                arcs[w.first+w.neighbors++]=arc;
                if (crosses) arcs[r.start+r.size++]=arc;
            };
            add(e.a,e.b);
            if (!(e.flags&2)) add(e.b,e.a);
        }
        if (pass) break;
        for (unsigned i=0;i<groups;++i) {
            exits[i].start=connections;
            connections+=exits[i].size;
        }
        for (unsigned i=0;i<count;++i) {
            auto &w=nodes[i];
            const auto &r=exits[w.group];
            if (r.size>65535) return false;
            w.firstExit=r.start;
            w.exits=r.size;
            w.first=connections;
            connections+=w.neighbors;
            w.neighbors=0;
        }
        for (unsigned i=0;i<groups;++i) exits[i].size=0;
        arcs.reset(new(std::nothrow) Connection[connections]);
        if (!arcs) return false;
    }
    return true;
}

bool MapRoutes::inspect(MapMaker &map) const
{
    const auto &m=map.active;
    std::unique_ptr<uint16_t[]> queue(new(std::nothrow) uint16_t[count]);
    std::unique_ptr<bool[]> seen(new(std::nothrow) bool[count]{});
    if (!queue || !seen || !count) return false;
    MeshArchive archive;
    Rooms rooms;
    std::unique_ptr<Collision> surfaces(new(std::nothrow) Collision);
    if (!surfaces || !archive.open() || !rooms.assemble(archive,map,*this) ||
        !surfaces->assemble(archive,map,*this,rooms,4*1024*1024)) return false;
    unsigned start=0;
    for (unsigned i=0;i<m.info.items;++i)
        if (m.items[i].kind<=4) { start=itemNode[i]; break; }
    unsigned tail=1;
    queue[0]=start;
    seen[start]=true;
    for (unsigned head=0;head<tail;++head) {
        const auto &node=nodes[queue[head]];
        for (unsigned j=0;j<node.neighbors;++j) {
            const auto &arc=arcs[node.first+j];
            if (!(arc.flags&1) || seen[arc.to]) continue;
            seen[arc.to]=true;
            queue[tail++]=arc.to;
        }
    }
    unsigned reachable=0;
    for (unsigned i=0;i<m.info.count;++i) {
        map.reached[i]=false;
        for (unsigned j=first[i];j<first[i+1];++j) map.reached[i]|=seen[j];
        reachable+=map.reached[i];
    }
    map.reachedTiles=reachable;
    map.reachedItems=0;
    for (unsigned i=0;i<m.info.items;++i) map.reachedItems+=seen[itemNode[i]];
    char line[180];
    const int n=std::snprintf(line,sizeof line,
        "[TS:maproutes] pads=%u links=%u joins=%u groups=%u reachable=%u tiles=%u/%u items=%u/%u\n",
        count,links,joins,groups,tail,reachable,m.info.count,map.reachedItems,m.info.items);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
