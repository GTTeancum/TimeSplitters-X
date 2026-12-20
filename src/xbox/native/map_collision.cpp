#include "collision.h"
#include "map_routes.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <new>

namespace tsx {
// Compile active surfaces once. Fixed levels and custom maps then use the
// same ordered trees for movement, line of sight, bullets and floor queries.
bool Collision::assemble(MeshArchive &archive,const MapMaker &map,const MapRoutes &routes,
                         const Rooms &rooms,unsigned budget)
{
    const auto &m=map.active;
    if (!m.info.count || m.info.count!=rooms.tileCount() || m.info.count>220) return false;
    std::unique_ptr<Collision[]> bank(new(std::nothrow) Collision[21]);
    if (!bank) return false;
    Header h{{'X','C','L','2'},rooms.size()};
    unsigned ng=0,nw=0,caps=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const unsigned type=m.tiles[i].type;
        if (type>=21 || m.tiles[i].rotation>=4) return false;
        auto &src=bank[type];
        const unsigned n=rooms.tileStart(i+1)-rooms.tileStart(i);
        if (!src.bytes) {
            char name[48];
            unsigned a=m.info.theme+1,b=type+1;
            std::snprintf(name,sizeof name,"ob/tile%u_%u/tile%u_%u.raw",a,b,a,b);
            if (!src.load(archive,name,n,std::min(budget,1024u*1024))) return false;
        }
        const auto &s=*reinterpret_cast<const Header *>(src.storage.get());
        if (s.rooms!=n || !s.groundNodes) return false;
        h.floors+=s.floors;
        h.points+=s.points;
        ng+=(s.groundNodes+1)/2;
        for (unsigned j=0;j<s.floors;++j) if (src.floors[j].mask) return false;
    }

    // Door bits belong to each individual tile, never to the caller's
    // query mask. Preserve authored bevels, recesses and partial heights.
    auto visitWalls=[&](auto emit) {
        for (unsigned i=0;i<m.info.count;++i) {
            const auto &src=bank[m.tiles[i].type];
            const TileTransform tr(map,i);
            unsigned cursor=0;
            for (unsigned room=rooms.tileStart(i)+1;room<=rooms.tileStart(i+1);++room) {
                while (cursor<src.barriers.size) {
                    const Node &node=src.barriers.nodes[cursor];
                    if (node.size && rooms.tileStart(i)+node.room>room) break;
                    ++cursor;
                    for (unsigned k=0;k<node.size;++k) {
                        Barrier w=src.walls[node.first+k];
                        if (w.mask && !(w.mask&routes.seals[i])) continue;
                        w.mask=0;
                        Point a=tr.point({w.a.x,w.low,w.a.z}),b=tr.point({w.b.x,w.high,w.b.z});
                        w.a={a.x,a.z};
                        w.b={b.x,b.z};
                        w.low=a.y;
                        w.high=b.y;
                        emit(room,w,false);
                    }
                }
                // Some source tiles omit a seal segment. Close the exterior
                // plane behind the authored trim, facing into the room.
                for (unsigned k=0;k<rooms.get(room).links;++k) {
                    const auto &p=rooms.opening(room,k);
                    if (p.from!=-1) continue;
                    XZ a{p.lower.x,p.lower.z},b{p.upper.x,p.upper.z};
                    if ((b.z-a.z)*p.normal.x-(b.x-a.x)*p.normal.z<0) std::swap(a,b);
                    emit(room,Barrier{0,0,a,b,p.lower.y,p.upper.y},true);
                }
            }
        }
    };
    unsigned last=0,span=0;
    visitWalls([&](unsigned room,const Barrier &,bool cap) {
        if (room!=last || span==8) { ++nw; last=room; span=0; }
        ++span;
        ++h.walls;
        caps+=cap;
    });
    if (!ng || !nw) return false;
    h.groundNodes=2*ng-1;
    h.wallNodes=2*nw-1;
    const unsigned size=sizeof(Header)+(h.groundNodes+h.wallNodes)*sizeof(Node)
                       +h.floors*sizeof(Floor)+h.walls*sizeof(Barrier)+h.points*sizeof(XZ);
    if (size>budget) return false;
    std::unique_ptr<uint8_t[]> block(new(std::nothrow) uint8_t[size]);
    std::unique_ptr<Node[]> leaves(new(std::nothrow) Node[std::max(ng,nw)]);
    if (!block || !leaves) return false;
    auto *header=reinterpret_cast<Header *>(block.get());
    *header=h;
    auto *g=reinterpret_cast<Node *>(header+1);
    auto *w=g+h.groundNodes;
    auto *f=reinterpret_cast<Floor *>(w+h.wallNodes);
    auto *wall=reinterpret_cast<Barrier *>(f+h.floors);
    auto *pt=reinterpret_cast<XZ *>(wall+h.walls);
    auto tree=[&](auto &self,Node *out,unsigned pos,unsigned first,unsigned count)->void {
        auto &node=out[pos];
        if (count==1) {
            node=leaves[first];
            node.escape=pos+1;
            return;
        }
        const unsigned half=count/2,right=pos+2*half;
        self(self,out,pos+1,first,half);
        self(self,out,right,first+half,count-half);
        const auto &a=out[pos+1],&b=out[right];
        node={{std::min(a.low.x,b.low.x),std::min(a.low.y,b.low.y),std::min(a.low.z,b.low.z)},
              {std::max(a.high.x,b.high.x),std::max(a.high.y,b.high.y),std::max(a.high.z,b.high.z)},
              pos+2*count-1,0,0,0};
    };
    unsigned nf=0,np=0,nl=0;
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &src=bank[m.tiles[i].type];
        const auto &s=*reinterpret_cast<const Header *>(src.storage.get());
        const TileTransform tr(map,i);
        for (unsigned j=0;j<s.groundNodes;++j) {
            Node node=src.ground.nodes[j];
            if (!node.size) continue;
            node.room+=rooms.tileStart(i);
            node.first+=nf;
            tr.bounds(node.low,node.high);
            leaves[nl++]=node;
        }
        for (unsigned j=0;j<s.floors;++j) {
            auto &floor=f[nf++];
            floor=src.floors[j];
            floor.first+=np;
            floor.normal=tr.direction(floor.normal);
            const auto &n=floor.normal;
            floor.constant+=(floor.flags&16) ? tr.origin.y :
                n.x*tr.origin.x+n.y*tr.origin.y+n.z*tr.origin.z;
        }
        for (unsigned j=0;j<s.points;++j) {
            auto v=tr.point({src.points[j].x,0,src.points[j].z});
            pt[np++]={v.x,v.z};
        }
    }
    if (nl!=ng || nf!=h.floors || np!=h.points) return false;
    tree(tree,g,0,0,ng);
    nl=0;
    unsigned used=0;
    visitWalls([&](unsigned room,const Barrier &b,bool) {
        if (!nl || leaves[nl-1].room!=room || leaves[nl-1].size==8)
            leaves[nl++]={{FLT_MAX,FLT_MAX,FLT_MAX},{-FLT_MAX,-FLT_MAX,-FLT_MAX},
                          0,used,uint16_t(room),0};
        auto &node=leaves[nl-1];
        ++node.size;
        node.low={std::min(node.low.x,std::min(b.a.x,b.b.x)),std::min(node.low.y,b.low),
                  std::min(node.low.z,std::min(b.a.z,b.b.z))};
        node.high={std::max(node.high.x,std::max(b.a.x,b.b.x)),std::max(node.high.y,b.high),
                   std::max(node.high.z,std::max(b.a.z,b.b.z))};
        wall[used++]=b;
    });
    if (nl!=nw || used!=h.walls) return false;
    tree(tree,w,0,0,nw);
    if (!install(block,size,h.rooms)) return false;
    char line[160];
    int n=std::snprintf(line,sizeof line,
        "[TS:mapcollision] rooms=%u floors=%u walls=%u caps=%u bytes=%u\n",
        h.rooms,h.floors,h.walls,caps,size);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
