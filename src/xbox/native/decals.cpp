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

struct Projection {
    Point center,u,v;
    Projection(Point position,Point normal,float radius,unsigned turn,bool mirror):center(position)
    {
        const Point up=std::fabs(normal.y)>.70710678f ? Point{1,0,0} : Point{0,1,0};
        u=cross(normal,up);
        u=scale(u,.70710678f/(radius*std::sqrt(dot(u,u))));
        v=cross(normal,u);
        if (turn&1) { std::swap(u,v); u=scale(u,-1); }
        if (turn&2) { u=scale(u,-1); v=scale(v,-1); }
        if (mirror) v=scale(v,-1);
    }
    Corner project(Point p) const {
        const auto offset=difference(p,center);
        return {p,{.5f+dot(offset,u),.5f+dot(offset,v)}};
    }
};

// Intersect an installed triangle or pane with the four sides of the mark. Carry
// world positions through the cuts so the fan stays on the rendered plane.
unsigned clipFace(Corner (&polygon)[8],unsigned count)
{
    Corner scratch[8];
    Corner *src=polygon,*dst=scratch;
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
                if (written==8) return 0;
                auto &v=dst[written++];
                const float t=da/(da-db);
                v.p={a.p.x+t*(b.p.x-a.p.x),a.p.y+t*(b.p.y-a.p.y),a.p.z+t*(b.p.z-a.p.z)};
                v.uv[axis]=edge;
                v.uv[1-axis]=a.uv[1-axis]+t*(b.uv[1-axis]-a.uv[1-axis]);
            }
            if (db>=0) {
                if (written==8) return 0;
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

// decalGetBulletTexScaleCol, converted to the Xbox vertex RGB layout.
// Large projectiles use twice the paint texture's 0.30 base radius.
struct Paint {
    uint32_t rgb;
    float radius;
};
Paint paintFor(unsigned kind)
{
    constexpr uint32_t colors[]={
        0xff3f00,0x003fff,0xffff00,0xff0000,0x00ff00,0x0000ff,
        0x3f00ff,0x3f00ff,0xff00ff,0xff00ff,0xff00ff,0xff00ff,
        0x00ff3f,0x00ff3f,0x00ff3f,0x00ffff,0x00ffff
    };
    return {kind>=2 && kind<=18 ? colors[kind-2] : colors[0],
            kind>=8 && kind<=18 ? .6f : .3f};
}

void writeFan(Geometry::SpriteVertex *vertices,const Corner *polygon,unsigned count,uint32_t rgb)
{
    for (unsigned k=0;k<count;++k) {
        const auto &c=polygon[k];
        vertices[k]={c.p.x,c.p.y,c.p.z,0x7f000000u|rgb,c.uv[0],c.uv[1],1};
    }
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

void World::unlinkDecal(unsigned index)
{
    auto &d=decals[index];
    if (d.previous) decals[d.previous].next=d.next;
    else decalHeads[d.room]=d.next;
    if (d.next) decals[d.next].previous=d.previous;
    // The room ring can replace a mark before the pane breaks. Clear
    // its handle so the old pane cannot fade the replacement.
    if (d.paneSlot) *d.paneSlot=0;
    d.paneSlot=nullptr;
    d.room=0;
}

World::Decal &World::newDecal(unsigned room)
{
    const unsigned group=room/8;
    auto &cursor=decalGroups[group].cursor;
    const unsigned index=1+group*decalsPerGroup+cursor;
    cursor=(cursor+1)%decalsPerGroup;
    auto &d=decals[index];
    if (d.room) {
        if (d.paneSlot) ++decalStats.glassEvicted;
        unlinkDecal(index);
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
    d.life=10;
    d.fade=Pane::fadeTicks;
    ++decalStats.fragments;
    return d;
}

void World::Decal::bound()
{
    Point center{};
    for (unsigned i=0;i<count;++i) {
        center.x+=vertices[i].x;
        center.y+=vertices[i].y;
        center.z+=vertices[i].z;
    }
    center=scale(center,1.f/count);
    float radius2=0;
    for (unsigned i=0;i<count;++i) {
        const auto &v=vertices[i];
        const auto delta=difference({v.x,v.y,v.z},center);
        radius2=std::max(radius2,dot(delta,delta));
    }
    sphere={center.x,center.y,center.z,std::sqrt(radius2)+.001f};
}

void World::Decal::updateAlpha()
{
    const unsigned value=127u*life*fade/(10*Pane::fadeTicks);
    if (value==alpha) return;
    alpha=uint8_t(value);
    for (unsigned i=0;i<count;++i) vertices[i].color=(vertices[i].color&0xffffffu)|(value<<24);
    packet.call=0;
}

void World::fadeGroup(unsigned group)
{
    const unsigned oldest=decalGroups[group].cursor;
    for (unsigned remaining=0;remaining<std::min(10u,decalsPerGroup);++remaining) {
        const unsigned slot=(oldest+remaining)%decalsPerGroup;
        auto &d=decals[1+group*decalsPerGroup+slot];
        if (!d.room) continue;
        d.life=uint8_t(remaining);
        d.updateAlpha();
    }
}

void World::markGlass(Pane &pane,Point center,Point normal,Random &random,unsigned kind)
{
    uint16_t *slot=nullptr;
    for (auto &index:pane.marks) if (!index) { slot=&index; break; }
    if (!slot) { ++decalStats.glassFull; return; }
    const auto mark=paintball ? paintFor(kind) : Paint{0xffffffu,.075f};
    const unsigned texture=paintball ? paintArt+(random.next()&1) :
                                      glassArt+random.next()%(paintArt-glassArt);
    const unsigned turn=random.next()&3;
    const Projection projection(center,normal,mark.radius,turn,(random.next()&1)!=0);
    // Installed glass uses strip order. Walk the perimeter once so a
    // mark crossing the diagonal occupies exactly one decal slot.
    constexpr unsigned order[]={0,1,3,2};
    Corner polygon[8];
    for (unsigned i=0;i<4;++i) polygon[i]=projection.project(pane.corners[order[i]]);
    const unsigned count=clipFace(polygon,4);
    if (!count) { ++decalStats.glassMissed; return; }
    auto &d=newDecal(pane.room);
    d.paneSlot=slot;
    *slot=uint16_t(&d-decals.get());
    d.count=uint8_t(count);
    d.material=decalMaterials[texture];
    writeFan(d.vertices,polygon,count,mark.rgb); d.bound();
    fadeGroup(pane.room/8);
    ++decalStats.glassAdded;
    if (paintball) ++decalStats.paintGlass;
}

void World::fadeGlass(Pane &pane,unsigned remaining)
{
    for (auto index:pane.marks) if (index) {
        if (!remaining) {
            unlinkDecal(index);
            ++decalStats.glassFaded;
        } else {
            auto &d=decals[index];
            d.fade=uint8_t(remaining);
            d.updateAlpha();
        }
    }
}

unsigned World::markSurface(Point center,Point normal,unsigned kind,Random &random)
{
    if (!loaded || !decals) return 0;
    unsigned family=0;
    float nearest=.051f;
    ++decalStats.contacts;
    const unsigned before=decalStats.fragments;
    const unsigned turn=random.next()&3;
    const bool mirror=(random.next()&1)!=0;
    const bool burn=kind>=5 && kind<=18;
    const unsigned texture=paintball ? paintArt+(random.next()&1) :
                           burn ? 2+random.next()%3 : random.next()&1;
    const auto material=decalMaterials[texture];
    const auto mark=paintball ? paintFor(kind) : Paint{0xffffffu,burn ? (kind<8 ? .15f : .5f) : .12f};
    const float radius=mark.radius;
    const Projection projection(center,normal,radius,turn,mirror);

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
                if (draw.layer==Draw::hidden) continue;
                Corner polygon[8];
                for (unsigned k=0;k<3;++k) {
                    Point position;
                    const auto *p=mesh.vertices(draw)+draw.stride()*mesh.index(draw,ref.index+k);
                    std::memcpy(&position,p,sizeof position);
                    polygon[k]=projection.project(position);
                }
                const auto a=polygon[0].p;
                const auto face=cross(difference(polygon[1].p,a),difference(polygon[2].p,a));
                const float alignment=dot(face,normal),square=dot(face,face);
                if (!square || alignment*alignment<.94f*square ||
                    std::fabs(dot(face,difference(center,a)))>tolerance*std::fabs(alignment)) continue;
                // Only the face under the contact owns its sound. Adjacent
                // triangles can receive a piece of the same mark.
                if (kind>=2 && kind<=4) {
                    const float distance=std::fabs(dot(face,difference(center,a))/alignment);
                    if (distance<nearest) {
                        bool negative=false,positive=false;
                        for (unsigned k=0;k<3;++k) {
                            const auto *u=polygon[k].uv,*v=polygon[(k+1)%3].uv;
                            const float side=(u[0]-.5f)*(v[1]-.5f)-(u[1]-.5f)*(v[0]-.5f);
                            negative|=side<-.00001f;
                            positive|=side>.00001f;
                        }
                        if (!(negative && positive)) {
                            family=draw.impactFamily();
                            nearest=distance;
                        }
                    }
                }
                const unsigned count=clipFace(polygon,3);
                if (!count) continue;
                auto &d=newDecal(id);
                d.count=uint8_t(count);
                d.material=material;
                writeFan(d.vertices,polygon,count,mark.rgb); d.bound();
            }
        }
    }
    if (decalStats.fragments==before) { ++decalStats.missed; return family; }
    if (paintball) ++decalStats.paintSurfaces;
    // Fade the next ten entries approaching eviction. Opacity changes
    // only on insertion, so every camera can use the same immutable fan.
    for (unsigned group=0;group<=rooms.size()/8;++group) fadeGroup(group);
    return family;
}

bool World::drawDecals(Commands &out,unsigned camera,unsigned room,Clip clip)
{
    auto view=scene.view(camera);
    view.scale.z*=1.01f;
    view.bias.z*=1.01f;
    // A room can hold hundreds of persistent impact fans. Resolve its
    // portal planes once, before emitting any material or vertex commands.
    Float4 planes[4];
    const float offsets[]={view.bias.x-clip.left+2,clip.right-view.bias.x+2,
                           view.bias.y-clip.top+2,clip.bottom-view.bias.y+2};
    for (unsigned i=0;i<4;++i) {
        const auto *m=view.projectionView.rows;
        const float k=(i<2 ? view.scale.x : view.scale.y)*(i&1 ? -1.f : 1.f);
        auto edge=[&](Float4 r) { return (i<2 ? r.x : r.y)*k+offsets[i]*r.w; };
        const float x=edge(m[0]),y=edge(m[1]),z=edge(m[2]);
        const float inv=1.f/std::sqrt(x*x+y*y+z*z);
        planes[i]={x*inv,y*inv,z*inv,edge(m[3])*inv};
    }
    bool started=false;
    ResidentState state{};
    for (unsigned index=decalHeads[room];index;index=decals[index].next) {
        auto &d=decals[index];
        if (!d.alpha) continue;
        const auto &s=d.sphere;
        bool outside=false;
        for (const auto &p:planes)
            if (s.x*p.x+s.y*p.y+s.z*p.z+p.w < -s.w) { outside=true; break; }
        if (outside) { ++decalStats.culled; continue; }
        // The projection W column is the camera forward axis. Report
        // nearby fan bounds without treating them as measured pixel cost.
        const auto *m=view.projectionView.rows;
        const float depth=s.x*m[0].w+s.y*m[1].w+s.z*m[2].w+m[3].w;
        ++scene.stats.decalFans;
        scene.stats.closeFans+=depth-s.w<1.f;
        if (!started) {
            if (!out.reserve(30+Geometry::layoutWords) || !Geometry::setView(out,view)) return false;
            Geometry::spriteLayout(out);
            started=true;
        }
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
    if (started) scene.invalidateState();
    return true;
}
}
