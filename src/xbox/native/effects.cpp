#include "effects.h"
#include <algorithm>
#include <cmath>
#include <new>

namespace tsx {
namespace {
struct Definition { unsigned red,green,blue; float size; };
constexpr Definition definitions[]={
    {255,88,56,500},{255,88,56,200},{56,88,255,500},
    {40,40,255,500},{255,40,40,400},{40,255,40,400}
};
// Trail styles 1, 4, 5 and 6 in Xbox ARGB order.
constexpr uint32_t smokeColors[]={0x006f4f3f,0x005f3f3f,0x005f3f5f,0x003f3f5f};
float rotation[2048];
}

bool Effects::open(const Textures &art)
{
    active=0;
    firstTrail=trailCount=serial=puffCount=0;
    stats={};
    texture=art.find(asset);
    smokeTexture=art.find(smokeAsset);
    Surface surface{};
    if (!art.surface(texture,surface) || !art.surface(smokeTexture,surface)) return false;
    if (!groups) groups.reset(new(std::nothrow) Group[capacity]{});
    if (!trails) trails.reset(new(std::nothrow) Trail[trailLimit]);
    for (unsigned i=0;i<2048;++i) rotation[i]=std::sin(i*0.0030679615757712823f);
    return groups && trails;
}

void Effects::trail(Point center,unsigned kind,unsigned age,unsigned players,Random &random,
                    unsigned &handle)
{
    if (kind<8 || kind>12 || !age) return;
    const unsigned style=kind<10 ? 0 : kind-9;
    const unsigned period=(style ? 3u : 1u)*(players==1 ? 1u : players==2 ? 2u : 4u);
    if ((age-1)%period) return;
    Trail *t=handle ? &trails[handle%trailLimit] : nullptr;
    if (!t || t->serial!=handle || t->count==100) {
        if (trailCount==trailLimit) {
            puffCount-=trails[firstTrail].count;
            firstTrail=(firstTrail+1)%trailLimit;
            --trailCount;
            ++stats.smokeReplaced;
        }
        handle=serial++ + trailLimit;
        t=&trails[handle%trailLimit];
        t->serial=handle;
        t->count=t->age=0;
        t->style=style;
        ++trailCount;
    }
    auto &p=t->samples[t->count++];
    ++puffCount;
    p={};
    p.center=center;
    p.spin=(float(random.next())*0x1p-32f-.5f)*(style ? 70.f : 100.f);
    // The three velocity ranges are zero for these styles, but the shared
    // random stream also drives subsequent gameplay events.
    for (unsigned i=0;i<3;++i) random.next();
    ++stats.smokeEmitted;
    stats.smokePeak=std::max(stats.smokePeak,puffCount);
}

void Effects::advanceSmoke(unsigned ticks)
{
    // FIFO order makes expiration independent of the number of cameras.
    while (trailCount && ticks>=330u-trails[firstTrail].age) {
        puffCount-=trails[firstTrail].count;
        trails[firstTrail].serial=0;
        firstTrail=(firstTrail+1)%trailLimit;
        --trailCount;
    }
    for (unsigned i=0;i<trailCount;++i)
        trails[(firstTrail+i)%trailLimit].age+=ticks;
}

void Effects::prepareSmoke()
{
    for (unsigned i=0;i<trailCount;++i) {
        auto &t=trails[(firstTrail+i)%trailLimit];
        // The authored half-second offset uses the current group length,
        // so even earlier samples change phase while a trail grows.
        for (unsigned j=0;j<t.count;++j) {
            auto &p=t.samples[j];
            p.age=t.age-30.f*j/t.count;
            if (p.age<=0 || p.age>=300) { p.opacity=0; continue; }
            const float angle=p.spin*(p.age/60.f);
            const unsigned index=unsigned(int(angle*(2048.f/360.f)+.5f))&2047u;
            p.cosine=rotation[(index+512)&2047u];
            p.sine=rotation[index];
            const float delta=angle-p.previousAngle;
            p.previousAngle=angle;
            p.center.x+=delta*.002f;
            p.center.z+=delta*.002f;
            p.center.y+=std::fabs(delta)*(t.style ? .015f : .005f);
            p.opacity=std::min(1.f,std::min(p.age/30.f,(300-p.age)/180.f));
        }
    }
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
    advanceSmoke(ticks);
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
    if (!active && !puffCount) return true;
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
    if (!flush()) return false;
    draw.texture=smokeTexture;
    for (unsigned i=0;i<trailCount;++i) {
        const auto &t=trails[(firstTrail+i)%trailLimit];
        for (unsigned j=0;j<t.count;++j) {
            const auto &s=t.samples[j];
            if (!s.opacity) continue;
            const auto &p=s.center;
            const float w=p.x*m[0].w+p.y*m[1].w+p.z*m[2].w+m[3].w;
            if (w<=0) continue;
            const float cx=p.x*m[0].x+p.y*m[1].x+p.z*m[2].x+m[3].x;
            const float cy=p.x*m[0].y+p.y*m[1].y+p.z*m[2].y+m[3].y;
            const float cz=p.x*m[0].z+p.y*m[1].z+p.z*m[2].z+m[3].z;
            if (std::fabs(cx)>w || std::fabs(cy)>w || std::fabs(cz)>w) continue;
            const float inv=1/w, x=cx*inv, y=cy*inv;
            const float z=std::max(-1.f,cz*inv-100.f/32767);
            const float depth=32768.f-32767.f*z;
            // Source opacity is proportional to reversed depth, fading distant
            // smoke even when the particle itself is at full intensity.
            const unsigned alpha=unsigned(std::min(127.f,s.opacity*300.f*(depth/32768.f)));
            const int size=int(100.f*(60/fov)*inv*(1+1.2f*(s.age/300.f)));
            if (!alpha || !size) continue;
            const uint32_t color=smokeColors[t.style]|(alpha<<24);
            const float dx=size/view.scale.x, dy=-size*(240.f/224)/view.scale.y;
            const float ax=s.cosine*dx, ay=s.sine*dy, bx=s.sine*dx, by=s.cosine*dy;
            auto *v=buffer+4*count++;
            v[0]={x-ax-bx,y+by-ay,z,color,0,0,1};
            v[1]={x+ax-bx,y+by+ay,z,color,1,0,1};
            v[2]={x+ax+bx,y-by+ay,z,color,1,1,1};
            v[3]={x-ax+bx,y-by-ay,z,color,0,1,1};
            ++stats.smokeDrawn;
            if (count==16 && !flush()) return false;
        }
    }
    return flush();
}
}
