#include "world.h"
#include <cstring>
#include <algorithm>

namespace tsx {
namespace {
Float4 modulate(Float4 c,unsigned intensity)
{
    if (intensity==255) return c;
    const float gain=intensity/256.f;
    auto channel=[&](float v) {
        constexpr float base=15.f/255;
        return std::min(v,base+(v-base)*gain);
    };
    return {channel(c.x),channel(c.y),channel(c.z),c.w};
}
}
void World::shadeRoom(Instance &object,unsigned id) const
{
    auto &color=object.lightColors.rows[3];
    color=modulate(color,rooms.intensity(id));
}

bool World::sampleRoom(unsigned id, Point origin, Float4 &color)
{
    const auto &mesh=*assets[id-1].mesh;
    const auto &tree=mesh.ambient();
    float highest=-FLT_MAX;
    uint32_t order=~0u;
    for (unsigned i=0;i<tree.count;) {
        const auto &node=tree.nodes()[i];
        ++ambientStats.nodes;
        if (origin.x<node.left || origin.z<node.top || origin.x>node.right || origin.z>node.bottom) {
            i=node.end();
            continue;
        }
        ++i;
        for (unsigned j=0;j<node.size();++j) {
            const auto &ref=tree.refs()[node.first+j];
            const auto &draw=mesh.draws()[ref.draw];
            if (draw.layer==Draw::hidden) continue;
            const auto *base=mesh.vertices(draw);
            const unsigned stride=draw.stride();
            const auto *a=base+stride*mesh.index(draw,ref.index);
            const auto *b=base+stride*mesh.index(draw,ref.index+1);
            const auto *c=base+stride*mesh.index(draw,ref.index+2);
            Point p,q,r;
            std::memcpy(&p,a,sizeof p);
            std::memcpy(&q,b,sizeof q);
            std::memcpy(&r,c,sizeof r);
            ++ambientStats.triangles;
            const float bx=q.x-p.x, bz=q.z-p.z, cx=r.x-p.x, cz=r.z-p.z;
            const float dx=origin.x-p.x, dz=origin.z-p.z;
            const float det=bx*cz-bz*cx;
            if (!det) continue;
            const float inverse=1/det;
            const float u=(dx*cz-dz*cx)*inverse, v=(dz*bx-dx*bz)*inverse;
            if (u<0 || v<0 || u+v>1) continue;
            const float y=p.y+u*(q.y-p.y)+v*(r.y-p.y);
            // Preserve authored draw order for coplanar triangles even though
            // the installer sorted the lookup tree by spatial position.
            const uint32_t key=(uint32_t(ref.draw)<<16)|ref.index;
            if (y>origin.y || y<highest || (y==highest && key>=order)) continue;
            highest=y;
            order=key;
            // All native vertex layouts have BGRA at byte 24.
            auto channel=[&](unsigned k) {
                return ((1-u-v)*a[k]+u*b[k]+v*c[k])*(1.f/255.f);
            };
            color={channel(26),channel(25),channel(24),0};
        }
    }
    return order!=~0u;
}

void World::shadeActor(Instance &object,ActorLighting &lighting,unsigned home)
{
    const auto &base=object.motion->base.rows[3];
    const Point p{base.x,base.y,base.z};
    if (object.mesh->lighting && (lighting.ambientRoom!=home ||
        p.x!=lighting.ambientPosition.x || p.y!=lighting.ambientPosition.y ||
        p.z!=lighting.ambientPosition.z)) {
        lighting.ambientPosition=p;
        lighting.ambientRoom=home;
        lighting.ambientColor=ambient(p,home);
    }
    object.lightDirections=&lighting.sources.directions;
    object.lightColors=rooms.lightPalette(lighting.sources);
    auto &ambient=object.lightColors.rows[3];
    ambient=modulate(lighting.ambientColor,rooms.intensity(home));
    const auto c=lighting.spawnColor;
    if (c.w>0) {
        ambient.x+=(c.x-ambient.x)*c.w;
        ambient.y+=(c.y-ambient.y)*c.w;
        ambient.z+=(c.z-ambient.z)*c.w;
    }
}

Float4 World::ambient(Point anchor, unsigned id)
{
    ++ambientStats.queries;
    Float4 result{.3f,.3f,.3f,0};
    if (loaded && id && id<=rooms.size()) {
        Point origin{anchor.x,anchor.y+.2f,anchor.z};
        if (sampleRoom(id,origin,result)) {
            ++ambientStats.hits;
            return result;
        }
        const unsigned below=rooms.follow(id,anchor,{0,-10,0});
        if (below && below!=id && sampleRoom(below,origin,result)) {
            ++ambientStats.portalHits;
            return result;
        }
    }
    ++ambientStats.misses;
    return result;
}
}
