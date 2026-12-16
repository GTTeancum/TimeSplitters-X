#include "effects.h"
#include <algorithm>
#include <cmath>
#include <new>
#include <xmmintrin.h>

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

// Four lanes hold x, y, z and w. Bound the homogeneous coordinates directly
// using the same multiply/add order as draw(). This keeps boundary samples
// even when a span straddles the eye or a near-plane edge.
struct SmokeClip {
    __m128 rows[4];
    void load(const Camera &camera)
    {
        for (unsigned i=0;i<4;++i)
            rows[i]=_mm_loadu_ps(&camera.view.projectionView.rows[i].x);
    }
    bool intersects(Point low,Point high) const
    {
        const auto x0=_mm_mul_ps(rows[0],_mm_set1_ps(low.x));
        const auto x1=_mm_mul_ps(rows[0],_mm_set1_ps(high.x));
        const auto y0=_mm_mul_ps(rows[1],_mm_set1_ps(low.y));
        const auto y1=_mm_mul_ps(rows[1],_mm_set1_ps(high.y));
        const auto z0=_mm_mul_ps(rows[2],_mm_set1_ps(low.z));
        const auto z1=_mm_mul_ps(rows[2],_mm_set1_ps(high.z));
        auto minimum=_mm_add_ps(_mm_min_ps(x0,x1),_mm_min_ps(y0,y1));
        auto maximum=_mm_add_ps(_mm_max_ps(x0,x1),_mm_max_ps(y0,y1));
        minimum=_mm_add_ps(_mm_add_ps(minimum,_mm_min_ps(z0,z1)),rows[3]);
        maximum=_mm_add_ps(_mm_add_ps(maximum,_mm_max_ps(z0,z1)),rows[3]);
        const auto w=_mm_shuffle_ps(maximum,maximum,_MM_SHUFFLE(3,3,3,3));
        const auto outside=_mm_or_ps(_mm_cmpgt_ps(minimum,w),
                                     _mm_cmplt_ps(maximum,_mm_sub_ps(_mm_setzero_ps(),w)));
        return !_mm_movemask_ps(outside);
    }
};
}

bool Effects::open(const Textures &art)
{
    active=liveCount=0;
    firstTrail=trailCount=serial=puffCount=spans=smokeViews=0;
    stats={};
    Draw draw{};
    draw.material[0]=draw.material[1]=1;
    draw.texture=art.find(asset);
    if (draw.texture==Textures::None || !sparkBinding.resolve(art,draw,levelPass(1))) return false;
    draw.texture=art.find(smokeAsset);
    if (draw.texture==Textures::None || !smokeBinding.resolve(art,draw,levelPass(1))) return false;
    if (!groups) groups.reset(new(std::nothrow) Group[capacity]{});
    if (!trails) trails.reset(new(std::nothrow) Trail[trailLimit]);
    if (!frame) frame.reset(new(std::nothrow) Frame);
    for (unsigned i=0;i<2048;++i) rotation[i]=std::sin(i*0.0030679615757712823f);
    return groups && trails && frame;
}

void Effects::trail(Point center,unsigned kind,unsigned age,unsigned players,Random &random,
                    unsigned &handle)
{
    if (kind<8 || kind>12 || !age) return;
    const unsigned style=kind<10 ? 0 : kind-9;
    const unsigned period=(style ? 3u : 1u)*(players==1 ? 1u : players==2 ? 2u : 4u);
    if ((age-1)%period) return;
    Trail *t=handle ? &trails[handle%trailLimit] : nullptr;
    if (!t || t->serial!=handle || t->count==sampleLimit) {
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

void Effects::prepare(const Camera *cameras,unsigned players,bool advance)
{
    liveCount=0;
    for (unsigned i=0;i<active;++i) {
        const auto &g=groups[i];
        for (unsigned j=0;j<g.count;++j)
            if (g.sprites[j].radius) frame->live[liveCount++]=g.sprites+j;
    }
    for (unsigned i=0;i<liveCount;i+=spanLength)
        frame->bursts[i/spanLength]={0,0,0,players>1};
    spans=smokeViews=0;
    if (!puffCount) return;
    SmokeClip clip[4];
    for (unsigned i=0;i<players;++i) clip[i].load(cameras[i]);
    for (unsigned i=0;i<trailCount;++i) {
        const unsigned slot=(firstTrail+i)%trailLimit;
        auto &t=trails[slot];
        // The authored half-second offset uses the current group length,
        // so even earlier samples change phase while a trail grows.
        if (advance) for (unsigned j=0;j<t.count;++j) {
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
        // Live ages form a single interval in each trail. Remove both
        // inactive ends once, including when the simulation is paused.
        unsigned first=0,end=t.count;
        while (first<end && !t.samples[first].opacity) ++first;
        while (end>first && !t.samples[end-1].opacity) --end;
        stats.smokeCandidates+=(end-first)*players;
        for (;first<end;first+=spanLength) {
            const unsigned limit=std::min(end,first+spanLength);
            Point low=t.samples[first].center,high=low;
            for (unsigned j=first+1;j<limit;++j) {
                const auto p=t.samples[j].center;
                low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
                high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
            }
            unsigned mask=0;
            for (unsigned v=0;v<players;++v) {
                if (clip[v].intersects(low,high)) mask|=1u<<v;
                else stats.smokeCulled+=limit-first;
            }
            if (!mask) continue;
            smokeViews|=mask;
            frame->visible[spans++]={uint8_t(slot),uint8_t(first),uint8_t(limit),uint8_t(mask),
                                    {0,0,0,(mask&(mask-1))!=0}};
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

bool Effects::draw(Commands &out,const Camera &camera,unsigned slot,float fov)
{
    const unsigned viewBit=1u<<slot;
    if (!liveCount && !(smokeViews&viewBit)) return true;
    const auto *m=camera.view.projectionView.rows;
    const float zoom=60/fov;
    MaterialState state{};
    Geometry::BillboardBatch batch;
    bool started=false;
    // GPU corner offsets are in display pixels. Keep the source's integer
    // width, half-height and depth-based alpha calculations for each eye.
    auto depth=[&](Point p,float &inv,float &z,bool smoke) {
        float w=p.x*m[0].w+p.y*m[1].w+p.z*m[2].w+m[3].w;
        if (w<=0) return false;
        float cz=p.x*m[0].z+p.y*m[1].z+p.z*m[2].z+m[3].z;
        inv=1/w;
        z=cz*inv;
        return smoke ? std::fabs(cz)<=w : z>=-1 && z<=1;
    };
    auto submit=[&](ConstantPacket &packet,unsigned count,bool smoke,auto fill) {
        if (!started) {
            if (!Geometry::beginBillboards(out,camera.view,smoke) || !out.reserve(128) ||
                !state.bind(out,smoke ? smokeBinding : sparkBinding,levelPass(1),camera.viewport))
                return false;
            started=true;
        }
        // Reservation can retire the packet used by an earlier viewport.
        // Decide whether to reconstruct world rows only after reservation.
        if (!out.reserve(batch.words(count))) return false;
        const bool replay=out.canReplay(packet,batch.rowWords(2*count));
        if (!replay) fill();
        auto *start=out.cursor;
        if (!batch.submit(out,count,packet)) return false;
        if (replay) ++stats.worldReplays;
        else if (packet.call) ++stats.worldPackets;
        ++stats.batches;
        stats.billboardWords+=unsigned(out.cursor-start);
        stats.submitted+=count;
        if (smoke) stats.smokeSubmitted+=count;
        return true;
    };
    for (unsigned first=0;first<liveCount;first+=spanLength) {
        const unsigned count=std::min(spanLength,liveCount-first);
        unsigned accepted=0;
        for (unsigned i=0;i<count;++i) {
            const auto &s=*frame->live[first+i];
            auto &row=batch.screen[i];
            row={};
            float inv,z;
            if (!depth(s.center,inv,z,false)) continue;
            const int size=int(s.radius*zoom*inv);
            if (size<2) continue;
            row={float(size),-(size/2)*(480.f/224),(s.color>>24)*(1.f/255),z};
            ++accepted;
        }
        if (!accepted) continue;
        stats.depthAccepted+=accepted;
        if (!submit(frame->bursts[first/spanLength],count,false,[&] {
            for (unsigned i=0;i<count;++i) {
                const auto &s=*frame->live[first+i];
                const auto p=s.center;
                batch.put(i,p.x,p.y,p.z,1,0,s.color);
            }
        })) return false;
    }
    if (!(smokeViews&viewBit)) return true;
    started=false;
    for (unsigned i=0;i<spans;++i) {
        auto &range=frame->visible[i];
        if (!(range.views&viewBit)) continue;
        const auto &t=trails[range.trail];
        const auto *samples=t.samples+range.first;
        const unsigned count=range.end-range.first;
        unsigned accepted=0;
        for (unsigned j=0;j<count;++j) {
            const auto &s=samples[j];
            auto &row=batch.screen[j];
            row={};
            float inv,z;
            if (!depth(s.center,inv,z,true)) continue;
            z=std::max(-1.f,z-100.f/32767);
            const float reversed=32768.f-32767.f*z;
            const unsigned alpha=unsigned(std::min(127.f,s.opacity*300.f*(reversed/32768.f)));
            const int size=int(100.f*zoom*inv*(1+1.2f*(s.age/300.f)));
            if (!alpha || !size) continue;
            row={float(size),-size*(240.f/224),alpha*(1.f/255),z};
            ++accepted;
        }
        if (!accepted) continue;
        stats.depthAccepted+=accepted;
        if (!submit(range.packet,count,true,[&] {
            for (unsigned j=0;j<count;++j) {
                const auto &s=samples[j];
                const auto p=s.center;
                batch.put(j,p.x,p.y,p.z,s.cosine,s.sine,smokeColors[t.style]);
            }
        })) return false;
    }
    return true;
}
}
