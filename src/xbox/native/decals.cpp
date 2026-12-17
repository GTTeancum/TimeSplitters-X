#include "world.h"
#include "level.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
namespace {
Point difference(Point a,Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Point scale(Point a,float k) { return {a.x*k,a.y*k,a.z*k}; }
float dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Point cross(Point a,Point b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}

struct Corner { Point p; float uv[2]; };

// Intersect an installed triangle with the four sides of the mark. Carry
// world positions through the cuts so the fan stays on the rendered plane.
unsigned clipFace(Corner (&polygon)[7])
{
    Corner scratch[7];
    Corner *src=polygon,*dst=scratch;
    unsigned count=3;
    for (unsigned side=0;side<4;++side) {
        const unsigned axis=side/2;
        const float edge=float(side&1);
        unsigned written=0;
        auto distance=[&](const Corner &v) {
            return edge ? 1-v.uv[axis] : v.uv[axis];
        };
        for (unsigned i=0,previous=count-1;i<count;previous=i++) {
            const Corner &a=src[previous],&b=src[i];
            const float da=distance(a),db=distance(b);
            if ((da<0 && db>0) || (da>0 && db<0)) {
                if (written==7) return 0;
                auto &v=dst[written++];
                const float t=da/(da-db);
                v.p={a.p.x+t*(b.p.x-a.p.x),a.p.y+t*(b.p.y-a.p.y),a.p.z+t*(b.p.z-a.p.z)};
                v.uv[axis]=edge;
                v.uv[1-axis]=a.uv[1-axis]+t*(b.uv[1-axis]-a.uv[1-axis]);
            }
            if (db>=0) {
                if (written==7) return 0;
                dst[written++]=b;
            }
        }
        if (written<3) return 0;
        count=written;
        std::swap(src,dst);
    }
    // Four swaps leave the polygon in the input buffer.
    float area=0;
    for (unsigned i=0,j=count-1;i<count;j=i++)
        area+=src[j].uv[0]*src[i].uv[1]-src[i].uv[0]*src[j].uv[1];
    return std::fabs(area)>1.e-7f ? count : 0;
}
}

bool World::loadDecals(unsigned players,unsigned &budget)
{
    constexpr unsigned limits[]={500,400,265,200};
    if (!players || players>4) return false;
    // Room IDs start at one. The first group contains rooms 1 through 7.
    const unsigned groups=rooms.size()/8+1;
    decalsPerGroup=std::min(75u,limits[players-1]/groups);
    const unsigned count=groups*decalsPerGroup;
    const unsigned bytes=(count+1)*sizeof(Decal)+groups*sizeof(DecalGroup)+
                         (rooms.size()+1)*sizeof(uint16_t);
    if (!count || bytes>budget) return false;
    decals.reset(new(std::nothrow) Decal[count+1]{});
    decalGroups.reset(new(std::nothrow) DecalGroup[groups]{});
    decalHeads.reset(new(std::nothrow) uint16_t[rooms.size()+1]{});
    if (!decals || !decalGroups || !decalHeads) return false;
    budget-=bytes;
    decalStats={};
    return true;
}

World::Decal &World::newDecal(unsigned room)
{
    const unsigned group=room/8;
    auto &cursor=decalGroups[group].cursor;
    const unsigned index=1+group*decalsPerGroup+cursor;
    cursor=(cursor+1)%decalsPerGroup;
    auto &d=decals[index];
    if (d.room) {
        if (d.previous) decals[d.previous].next=d.next;
        else decalHeads[d.room]=d.next;
        if (d.next) decals[d.next].previous=d.previous;
        ++decalStats.replaced;
    }
    d.room=uint16_t(room);
    d.previous=0;
    d.next=decalHeads[room];
    if (d.next) decals[d.next].previous=uint16_t(index);
    decalHeads[room]=uint16_t(index);
    d.packet={};
    d.packet.shared=true;
    d.alpha=127;
    ++decalStats.fragments;
    return d;
}

void World::markSurface(Point center,Point normal,unsigned kind,Random &random)
{
    if (!loaded || !decals) return;
    ++decalStats.contacts;
    const unsigned before=decalStats.fragments;
    const unsigned turn=random.next()&3;
    const bool mirror=(random.next()&1)!=0;
    const bool burn=kind>=5 && kind<=18;
    const unsigned texture=burn ? 2+random.next()%3 : random.next()&1;
    const auto material=materialBank.overlay(textures.find(decalArt[texture]));
    const float radius=burn ? (kind<8 ? .15f : .5f) : .12f;
    const Point up=std::fabs(normal.y)>.70710678f ? Point{1,0,0} : Point{0,1,0};
    Point u=cross(normal,up);
    u=scale(u,.70710678f/(radius*std::sqrt(dot(u,u))));
    Point v=cross(normal,u);
    if (turn&1) { std::swap(u,v); u=scale(u,-1); }
    if (turn&2) { u=scale(u,-1); v=scale(v,-1); }
    if (mirror) v=scale(v,-1);

    // Collision and render surfaces are separate meshes. Accept nearby
    // parallel faces and clip each triangle, including across room seams.
    constexpr float tolerance=.05f;
    const float reach=radius+tolerance;
    for (unsigned id=1;id<=rooms.size();++id) {
        const auto &room=rooms.get(id);
        if (center.x+reach<room.lower.x || center.x-reach>room.upper.x ||
            center.y+reach<room.lower.y || center.y-reach>room.upper.y ||
            center.z+reach<room.lower.z || center.z-reach>room.upper.z) continue;
        const auto &mesh=*assets[id-1].mesh;
        const auto &tree=mesh.ambient();
        for (unsigned i=0;i<tree.count;) {
            const auto &node=tree.nodes()[i++];
            if (center.x+reach<node.left || center.x-reach>node.right ||
                center.z+reach<node.top || center.z-reach>node.bottom) {
                i=node.end();
                continue;
            }
            for (unsigned j=0;j<node.size();++j) {
                ++decalStats.candidates;
                const auto &ref=tree.refs()[node.first+j];
                const auto &draw=mesh.draws()[ref.draw];
                Corner polygon[7];
                for (unsigned k=0;k<3;++k) {
                    auto &c=polygon[k];
                    const auto *p=mesh.vertices(draw)+draw.stride()*mesh.index(draw,ref.index+k);
                    std::memcpy(&c.p,p,sizeof c.p);
                    const auto offset=difference(c.p,center);
                    c.uv[0]=.5f+dot(offset,u);
                    c.uv[1]=.5f+dot(offset,v);
                }
                const auto a=polygon[0].p;
                const auto face=cross(difference(polygon[1].p,a),difference(polygon[2].p,a));
                const float alignment=dot(face,normal),square=dot(face,face);
                if (!square || alignment*alignment<.94f*square ||
                    std::fabs(dot(face,difference(center,a)))>tolerance*std::fabs(alignment)) continue;
                const unsigned count=clipFace(polygon);
                if (!count) continue;
                auto &d=newDecal(id);
                d.count=uint8_t(count);
                d.material=material;
                for (unsigned k=0;k<count;++k) {
                    const auto &c=polygon[k];
                    d.vertices[k]={c.p.x,c.p.y,c.p.z,0x7fffffffu,c.uv[0],c.uv[1],1};
                }
            }
        }
    }
    if (decalStats.fragments==before) { ++decalStats.missed; return; }
    // Fade the next ten entries approaching eviction. Opacity changes
    // only on insertion, so every camera can use the same immutable fan.
    for (unsigned group=0;group<=rooms.size()/8;++group) {
        const unsigned oldest=decalGroups[group].cursor;
        for (unsigned remaining=0;remaining<std::min(10u,decalsPerGroup);++remaining) {
            const unsigned slot=(oldest+remaining)%decalsPerGroup;
            auto &d=decals[1+group*decalsPerGroup+slot];
            const unsigned alpha=remaining*127/10;
            if (!d.room || d.alpha==alpha) continue;
            d.alpha=uint8_t(alpha);
            for (unsigned i=0;i<d.count;++i) d.vertices[i].color=0xffffffu|(alpha<<24);
            d.packet.call=0;
        }
    }
}

bool World::drawDecals(Commands &out,unsigned camera,unsigned room,Clip clip)
{
    auto view=scene.view(camera);
    view.scale.z*=1.01f;
    view.bias.z*=1.01f;
    if (!out.reserve(30+Geometry::layoutWords) || !Geometry::setView(out,view)) return false;
    Geometry::spriteLayout(out);
    ResidentState state{};
    for (unsigned index=decalHeads[room];index;index=decals[index].next) {
        auto &d=decals[index];
        if (!d.alpha) continue;
        if (!out.reserve(ResidentState::maxWords) ||
            !state.bind(out,materialBank,d.material,materialBank.raster[MaterialBank::Transparent],
                        clip,scene.stats.materialCalls)) return false;
        const auto previous=d.packet;
        if (!Geometry::decal(out,d.vertices,d.count,d.packet)) return false;
        if (previous.call && previous.generation==out.generation) ++decalStats.replays;
        else ++decalStats.packets;
        ++scene.stats.draws;
        scene.stats.triangles+=d.count-2;
    }
    scene.invalidateState();
    return true;
}
}
