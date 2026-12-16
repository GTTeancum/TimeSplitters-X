#include "effects.h"
#include <algorithm>
#include <new>

namespace tsx {
namespace {
struct Definition { unsigned red,green,blue; float size; };
constexpr Definition definitions[]={
    {255,88,56,500},{255,88,56,200},{56,88,255,500},
    {40,40,255,500},{255,40,40,400},{40,255,40,400}
};
}

bool Effects::open(const Textures &art)
{
    active=0;
    stats={};
    texture=art.find(asset);
    Surface surface{};
    if (!art.surface(texture,surface)) return false;
    if (!groups) groups.reset(new(std::nothrow) Group[capacity]{});
    return bool(groups);
}

void Effects::explode(Point center,unsigned style,unsigned players,Random &random)
{
    if (!groups || style>=6) return;
    unsigned slot=active;
    if (active==capacity) {
        slot=0;
        for (unsigned i=1;i<active;++i)
            if (groups[i].ticks>groups[slot].ticks) slot=i;
        ++stats.replaced;
    } else ++active;
    ++stats.spawned;
    stats.peak=std::max(stats.peak,active);
    Group &g=groups[slot];
    g.center=center;
    g.style=style;
    g.count=69/(players==1 ? 1 : players==2 ? 2 : 4);
    g.ticks=0;
    g.energy=0;
    auto unit=[&]() { return float(random.next())*0x1p-32f; };
    for (unsigned i=0;i<g.count;++i) {
        auto &s=g.sprites[i];
        bool core=i<g.count/3;
        float spread=definitions[style].size/500*(core ? .6f : 1.f);
        s.delay=unit()*(core ? .5f : 1.f);
        s.center={center.x+(unit()-.5f)*spread,center.y+(unit()-.5f)*spread,
                  center.z+(unit()-.5f)*spread};
        s.radius=0;
        s.color=0;
    }
}

void Effects::update(Group &g)
{
    const auto &d=definitions[g.style];
    float seconds=g.ticks/60.f;
    g.energy=0;
    for (unsigned i=0;i<g.count;++i) {
        auto &s=g.sprites[i];
        float age=2*(seconds-s.delay);
        s.radius=0;
        if (age<=0 || age>=1) continue;
        float fade=age<=.5f ? 1 : 2*(1-age);
        g.energy+=fade;
        s.radius=age*d.size;
        s.color=(unsigned(fade*.75f*127)<<24)|(d.red<<16)|(d.green<<8)|d.blue;
    }
    g.energy*=4.f/g.count;
}

void Effects::advance(unsigned ticks)
{
    if (!ticks) return;
    for (unsigned i=0;i<active;) {
        auto &g=groups[i];
        g.ticks+=ticks;
        if (g.ticks>=126) {
            --active;
            if (i!=active) g=groups[active];
            continue;
        }
        update(g);
        ++i;
    }
}

void Effects::light(World &world)
{
    for (unsigned i=0;i<active;++i) {
        const auto &g=groups[i];
        if (!g.energy) continue;
        const auto &d=definitions[g.style];
        float k=g.energy/255;
        world.addLight({{g.center.x,g.center.y,g.center.z,1},{k*d.red,k*d.green,k*d.blue,0},true});
        ++stats.lights;
    }
}

bool Effects::draw(Commands &out,const Camera &camera,const Textures &art,float fov)
{
    if (!active) return true;
    if (!Geometry::overlay(out) || !out.reserve(30) || !Geometry::setView(out,camera.view)) return false;
    const auto &view=camera.view;
    const auto *m=view.projectionView.rows;
    MaterialState state{};
    Draw draw{};
    draw.texture=texture;
    draw.material[0]=draw.material[1]=1;
    Pass pass{};
    pass.blend=Blend::Alpha;
    pass.depthWrite=false;
    Geometry::SpriteVertex buffer[64];
    unsigned count=0;
    auto flush=[&]() {
        if (!count) return true;
        if (!out.reserve(133+28*count) || !state.bind(out,art,draw,pass,camera.viewport) ||
            !Geometry::sprites(out,buffer,count)) return false;
        ++stats.batches;
        stats.submitted+=count;
        count=0;
        return true;
    };
    // Work in normalized clip space. The same viewport and reversed depth
    // scale as the room pass keep sprites behind foreground geometry.
    for (unsigned i=0;i<active;++i) {
        const auto &g=groups[i];
        for (unsigned j=0;j<g.count;++j) {
            const auto &s=g.sprites[j];
            if (!s.radius) continue;
            const auto &p=s.center;
            float w=p.x*m[0].w+p.y*m[1].w+p.z*m[2].w+m[3].w;
            if (w<=0) continue;
            float inv=1/w;
            float z=(p.x*m[0].z+p.y*m[1].z+p.z*m[2].z+m[3].z)*inv;
            if (z< -1 || z>1) continue;
            float x=(p.x*m[0].x+p.y*m[1].x+p.z*m[2].x+m[3].x)*inv;
            float y=(p.x*m[0].y+p.y*m[1].y+p.z*m[2].y+m[3].y)*inv;
            int size=int(s.radius*(60/fov)*inv);
            if (size<2) continue;
            float dx=size/view.scale.x, dy=-(size/2)*(480.f/224)/view.scale.y;
            if (x+dx< -1 || x-dx>1 || y+dy< -1 || y-dy>1) continue;
            auto *v=buffer+4*count++;
            v[0]={x-dx,y+dy,z,s.color,0,0,1};
            v[1]={x+dx,y+dy,z,s.color,1,0,1};
            v[2]={x+dx,y-dy,z,s.color,1,1,1};
            v[3]={x-dx,y-dy,z,s.color,0,1,1};
            if (count==16 && !flush()) return false;
        }
    }
    return flush();
}
}
