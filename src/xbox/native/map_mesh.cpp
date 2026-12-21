#include "map_routes.h"
#include <cstring>

namespace tsx {
// Each placed room owns one writable native buffer until linking. Bake the
// layout once so all views use the ordinary static room shader and queries.
bool TileTransform::place(Mesh &mesh,unsigned seals) const
{
    auto *base=reinterpret_cast<uint8_t *>(&mesh)+mesh.vertexStart;
    auto transform=[&](unsigned offset,unsigned count,bool reflect) {
        for (unsigned i=0;i<count;++i) {
            auto *v=base+offset+i*28;
            Point p;
            std::memcpy(&p,v,sizeof p);
            p=point(p);
            std::memcpy(v,&p,sizeof p);
            if (!reflect) continue;
            // Tile RGB is stored at half scale. The disc multiplies each
            // channel by its expanded byte and keeps the high byte.
            v[24]=(unsigned(v[24])*((tint>>8)&255))>>8;
            v[25]=(unsigned(v[25])*((tint>>16)&255))>>8;
            v[26]=(unsigned(v[26])*(tint>>24))>>8;
            v[27]=(unsigned(v[27])*255)>>8;
            Point uv;
            std::memcpy(&uv,v+12,sizeof uv);
            if (uv.z==0) {
                const auto n=direction({uv.x-.5f,0,uv.y-.5f});
                uv={n.x+.5f,n.z+.5f,1};
                std::memcpy(v+12,&uv,sizeof uv);
            }
        }
    };
    unsigned pool=0,end=0;
    for (unsigned i=0;i<mesh.drawCount;++i) {
        auto &d=mesh.draws()[i];
        if (d.glassGroup()) {
            if (d.vertexOffset<end) return false;
            transform(d.vertexOffset,d.vertexCount,false);
            end=d.vertexOffset+28*d.vertexCount;
            continue;
        }
        if (d.vertexOffset || (pool && pool!=d.vertexCount) || end>28*pool ||
            (d.material[2]&0x8000ffffu)!=Draw::tileTag) return false;
        pool=d.vertexCount;
        end=28*pool;
        const unsigned mask=(d.material[2]>>16)&255;
        if (mask && !(mask&seals)) d.layer=Draw::hidden;
        d.material[2]&=0x7f000000u;
    }
    transform(0,pool,true);
    auto box=[&](LocalBounds &b) {
        Point lo{b.minX,b.minY,b.minZ},hi{b.maxX,b.maxY,b.maxZ};
        bounds(lo,hi);
        b={lo.x,lo.y,lo.z,hi.x,hi.y,hi.z};
    };
    box(const_cast<LocalBounds &>(mesh.bounds()));
    const RoomTree tree(mesh.partCount-1);
    auto *boxes=const_cast<LocalBounds *>(mesh.roomBoxes());
    for (unsigned i=0;i<tree.boxes;++i) box(boxes[i]);
    auto *nodes=const_cast<AmbientNode *>(mesh.ambient().nodes());
    for (unsigned i=0;i<mesh.ambient().count;++i) {
        auto &node=nodes[i];
        Point lo{node.left,0,node.top},hi{node.right,0,node.bottom};
        bounds(lo,hi);
        node.left=lo.x;
        node.top=lo.z;
        node.right=hi.x;
        node.bottom=hi.z;
    }
    return true;
}
}
