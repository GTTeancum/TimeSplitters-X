#include "roster.h"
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
// Trail styles 1, 4, 5, 6, 2, 3 and free smoke in Xbox ARGB order.
constexpr uint32_t smokeColors[]={0x006f4f3f,0x005f3f3f,0x005f3f5f,0x003f3f5f,
                                  0x005f4f4f,0x005f6f2f,0x002f2f2f};
float rotation[2048];

// Four lanes hold x, y, z and w. Bound the homogeneous coordinates directly
// using the same multiply/add order as projection. This keeps boundary samples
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

// One lane per camera. Preserve the game's integer size and alpha decisions
// on the CPU. The NV2A still places, rotates and clips all four corners.
struct Projection {
    __m128 depth[4], divisor[4], zoom;
    Projection(const Camera *cameras,const PlayerView *views,unsigned players)
    {
        float z[4][4]{}, w[4][4]{}, scale[4]{};
        for (unsigned v=0;v<players;++v) {
            scale[v]=60/views[v].fov;
            for (unsigned k=0;k<4;++k) {
                const auto &row=cameras[v].view.projectionView.rows[k];
                z[k][v]=row.z;
                w[k][v]=row.w;
            }
        }
        zoom=_mm_loadu_ps(scale);
        for (unsigned k=0;k<4;++k) {
            depth[k]=_mm_loadu_ps(z[k]);
            divisor[k]=_mm_loadu_ps(w[k]);
        }
    }

    template<bool Smoke,bool Impact=false>
    unsigned sample(Point p,float radius,float opacity,float growth,unsigned mask,
                    Float4 **rows,unsigned index) const
    {
        const auto x=_mm_set1_ps(p.x), y=_mm_set1_ps(p.y), z=_mm_set1_ps(p.z);
        auto project=[&](const __m128 *m) {
            auto v=_mm_add_ps(_mm_mul_ps(x,m[0]),_mm_mul_ps(y,m[1]));
            return _mm_add_ps(_mm_add_ps(v,_mm_mul_ps(z,m[2])),m[3]);
        };
        const auto w=project(divisor), cz=project(depth);
        const auto zero=_mm_setzero_ps(), one=_mm_set1_ps(1);
        const auto positive=_mm_cmpgt_ps(w,zero);
        const auto safe=_mm_or_ps(_mm_and_ps(positive,w),_mm_andnot_ps(positive,one));
        const auto inv=_mm_div_ps(one,safe);
        auto ndc=_mm_mul_ps(cz,inv);
        const auto limit=Smoke ? w : one, coord=Smoke ? cz : ndc;
        const auto inside=_mm_and_ps(_mm_cmpge_ps(coord,_mm_sub_ps(zero,limit)),
                                     _mm_cmple_ps(coord,limit));
        unsigned accepted=mask & unsigned(_mm_movemask_ps(_mm_and_ps(positive,inside)));
        auto size=_mm_mul_ps(_mm_mul_ps(_mm_set1_ps(radius),zoom),inv);
        auto alpha=_mm_set1_ps(opacity);
        if constexpr (Smoke) {
            if constexpr (Impact) {
                // Free smoke uses clip Z for size and W for screen position.
                const auto valid=_mm_cmpneq_ps(cz,zero);
                accepted&=unsigned(_mm_movemask_ps(valid));
                const auto divisorZ=_mm_or_ps(_mm_and_ps(valid,cz),_mm_andnot_ps(valid,one));
                size=_mm_div_ps(_mm_mul_ps(_mm_set1_ps(radius),zoom),divisorZ);
            }
            size=_mm_mul_ps(size,_mm_set1_ps(growth));
            ndc=_mm_max_ps(_mm_set1_ps(-1),_mm_sub_ps(ndc,_mm_set1_ps(100.f/32767)));
            if constexpr (!Impact) {
                const auto reversed=_mm_sub_ps(_mm_set1_ps(32768),_mm_mul_ps(_mm_set1_ps(32767),ndc));
                alpha=_mm_min_ps(_mm_set1_ps(127),_mm_mul_ps(_mm_set1_ps(opacity*300),
                                 _mm_mul_ps(reversed,_mm_set1_ps(1.f/32768))));
            }
        }
        float sizes[4],alphas[4],depths[4];
        _mm_storeu_ps(sizes,size);
        _mm_storeu_ps(alphas,alpha);
        _mm_storeu_ps(depths,ndc);
        for (;mask;mask&=mask-1) {
            const unsigned v=__builtin_ctz(mask);
            auto &row=rows[v][index];
            const float extent=Impact ? std::fabs(sizes[v]) : sizes[v];
            if (!(accepted&(1u<<v)) || !(extent>= (Smoke ? 1.f : 2.f) && extent<2147483648.f) ||
                (Smoke && alphas[v]<1)) {
                row={};
                accepted&=~(1u<<v);
                continue;
            }
            const int width=int(sizes[v]);
            const float height=Smoke ? -width*(240.f/224) : -(width/2)*(480.f/224);
            row={float(width),height,unsigned(alphas[v])*(1.f/255),depths[v]};
        }
        return accepted;
    }
};
}

bool Effects::open(const World &world,unsigned players)
{
    if (!players || players>4) return false;
    viewCount=players;
    active=trailCount=serial=puffCount=0;
    stats={};
    materials=&world.materials();
    auto resolve=[&](const char *name,MaterialKey &key) {
        const auto id=world.art().find(name);
        key=materials->overlay(id);
        return id!=Textures::None && key.program()!=3;
    };
    if (!resolve(asset,sparkBinding) || !resolve(smokeAsset,smokeBinding) ||
        !resolve(starAsset,starBinding)) return false;
    for (unsigned i=0;i<4;++i)
        if (!resolve(streakAssets[i],streakBindings[i])) return false;
    streaks.reset();
    streaks.reset(new(std::nothrow) StreakView[players]);
    if (!pulses) pulses.reset(new(std::nothrow) Geometry::Pulse[flightLimit]);
    if (!streaks || !pulses) return false;
    if (!groups) groups.reset(new(std::nothrow) Group[capacity]{});
    if (!trails) trails.reset(new(std::nothrow) Trail[trailLimit]);
    if (!frame) frame.reset(new(std::nothrow) Frame);
    // Long smoke trails set the storage bound. An ember group lasts only
    // 42 ticks and fits at every split-screen emission rate.
    period=players==1 ? 1 : players==2 ? 2 : 4;
    trailCapacity=std::min(sampleLimit,1+(flightTicks-2)/period);
    const unsigned total=trailLimit*trailCapacity;
    rowsPerView=total+capacity*(69/period);
    samples.reset();
    screen.reset();
    samples.reset(new(std::nothrow) Puff[total]);
    screen.reset(new(std::nothrow) Float4[players*rowsPerView]);
    if (!groups || !trails || !frame || !samples || !screen) return false;
    for (unsigned i=0;i<trailLimit;++i) {
        trails[i]={samples.get()+i*trailCapacity,0,0,0,0};
        vacant[i]=uint8_t(i);
    }
    stats.storage=sizeof(Group)*capacity+sizeof(Trail)*trailLimit+sizeof(Frame)+
                  sizeof(Puff)*total+sizeof(Float4)*players*rowsPerView+sizeof(StreakView)*players;
    stats.storage+=flightLimit*sizeof(Geometry::Pulse);
    for (unsigned i=0;i<2048;++i) rotation[i]=std::sin(i*0.0030679615757712823f);
    return true;
}

void Effects::trail(Point center,unsigned kind,unsigned age,Random &random,
                    unsigned &handle)
{
    if (kind<8 || kind>12 || !age) return;
    const unsigned style=kind<10 ? 0 : kind-9;
    if ((age-1)%((style ? 3u : 1u)*period)) return;
    emitTrail(center,style,random,handle);
}

void Effects::timedTrail(Point center,unsigned age,Random &random,unsigned &smoke,unsigned &stars,
                         bool moving)
{
    if (!age) return;
    if (moving && (age-1)%(6*period)==0) emitTrail(center,4,random,smoke);
    // The authored rate is 80 samples per second before split-screen scaling.
    const unsigned rate=80/period;
    const unsigned n=age==1 ? 1 : ((age-1)*rate)/60-((age-2)*rate)/60;
    for (unsigned i=0;i<n;++i) emitTrail(center,ember,random,stars);
}

Effects::Trail &Effects::newTrail(unsigned style)
{
    if (trailCount==trailLimit) {
        const unsigned oldest=order[0];
        puffCount-=trails[oldest].count;
        --trailCount;
        for (unsigned i=0;i<trailCount;++i) order[i]=order[i+1];
        vacant[trailCount]=uint8_t(oldest);
        ++stats.smokeReplaced;
    }
    const unsigned slot=vacant[trailCount];
    order[trailCount++]=uint8_t(slot);
    if (serial>=~0u/trailLimit-1) serial=0;
    auto &t=trails[slot];
    t.serial=(++serial)*trailLimit+slot;
    t.count=t.age=0;
    t.style=style;
    return t;
}

void Effects::impactSmoke(Point center,Random &random)
{
    auto &t=newTrail(impact);
    t.count=5/period;
    for (unsigned j=0;j<t.count;++j) {
        auto &p=t.samples[j];
        p={};
        p.center=center;
        p.baseHeight=center.y;
        p.spin=(float(random.next())*0x1p-32f-.5f)*180;
    }
    puffCount+=t.count;
    ++stats.impacts;
    stats.impactSprites+=t.count;
    stats.smokeEmitted+=t.count;
    stats.smokePeak=std::max(stats.smokePeak,puffCount);
}

void Effects::emitTrail(Point center,unsigned style,Random &random,unsigned &handle)
{
    Trail *t=handle ? &trails[handle%trailLimit] : nullptr;
    if (!t || t->serial!=handle || t->count==trailCapacity || (style==ember && t->age>=42)) {
        t=&newTrail(style);
        handle=t->serial;
    }
    auto &p=t->samples[t->count++];
    ++puffCount;
    p={};
    p.center=center;
    p.spin=(float(random.next())*0x1p-32f-.5f)*(style ? 70.f : 100.f);
    const float x=float(random.next())*0x1p-32f-.5f;
    random.next();
    const float z=float(random.next())*0x1p-32f-.5f;
    if (style==ember) {
        p.driftX=.5f*x;
        p.driftZ=.5f*z;
        p.drift(t->age);
        ++stats.embers;
    }
    ++stats.smokeEmitted;
    stats.smokePeak=std::max(stats.smokePeak,puffCount);
}

void Effects::advanceSmoke(unsigned ticks)
{
    // Short-lived stars can expire before older smoke. Compact only the
    // ordered indices. Live handles and their sample addresses stay fixed.
    unsigned keep=0,free=trailCount;
    for (unsigned i=0;i<trailCount;++i) {
        const auto slot=order[i];
        auto &t=trails[slot];
        t.age+=ticks;
        const unsigned lifetime=t.style==ember ? 42u : t.style==impact ? 120u : 330u;
        if (t.age<lifetime) {
            if (t.style==ember)
                for (unsigned j=0;j<t.count;++j) t.samples[j].drift(ticks);
            order[keep++]=slot;
        } else {
            puffCount-=t.count;
            t.serial=0;
            vacant[--free]=slot;
        }
    }
    trailCount=keep;
}

void Effects::prepare(const Camera *cameras,const PlayerView *views,unsigned players,bool advance)
{
    if (players!=viewCount) { viewCount=0; return; }
    Float4 *rows[4]{};
    for (unsigned v=0;v<players;++v) {
        auto &list=frame->lists[v];
        list.count=list.transparent=list.rows=0;
        rows[v]=list.screen=screen.get()+v*rowsPerView;
    }
    if (!active && !puffCount) return;
    const Projection projection(cameras,views,players);
    const unsigned all=(1u<<players)-1;
    unsigned spans=0;
    // A rejected camera commits no storage. Other cameras retain the same
    // world lanes, including zero-area rows, so they can share one GPU call.
    auto append=[&](unsigned trail,unsigned first,unsigned count,unsigned candidates,auto sample) {
        if (!candidates) return;
        stats.projected+=count;
        constexpr uint8_t lanes[]={0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
        stats.projectedViews+=count*lanes[candidates];
        unsigned visible=0;
        for (unsigned j=0;j<count;++j) {
            const unsigned accepted=sample(j);
            visible|=accepted;
            stats.depthAccepted+=lanes[accepted];
        }
        if (!visible) return;
        const bool shared=lanes[visible]>1;
        if (shared) ++stats.sharedSpans;
        frame->spans[spans]={uint16_t(first),uint8_t(trail),uint8_t(count),{0,0,0,shared}};
        for (unsigned m=visible;m;m&=m-1) {
            const unsigned v=__builtin_ctz(m);
            auto &list=frame->lists[v];
            list.indices[list.count++]=uint16_t(spans);
            rows[v]+=count;
            list.rows+=count;
            stats.peakRows=std::max(stats.peakRows,list.rows);
        }
        ++spans;
    };
    // Resolve alpha spans before additive light, preserving creation order
    // within the smoke pool even when cameras reject different spans.
    SmokeClip clip[4];
    if (puffCount) for (unsigned i=0;i<players;++i) clip[i].load(cameras[i]);
    for (unsigned i=0;i<trailCount;++i) {
        const unsigned slot=order[i];
        auto &t=trails[slot];
        // The age offset depends on the current trail length. Keep only
        // simulation state between frames, including across a pause.
        float ages[sampleLimit];
        const bool star=t.style==ember;
        const bool cloud=t.style==impact;
        unsigned first=t.count,end=0;
        for (unsigned j=0;j<t.count;++j) {
            const float age=star ? float(t.age) : cloud ? float(t.age)-6.f*j : t.age-30.f*j/t.count;
            if (!star && (age<=0 || age>=(cloud ? 90.f : 300.f))) continue;
            first=std::min(first,j);
            end=j+1;
            ages[j]=age;
            if (!advance) continue;
            auto &p=t.samples[j];
            const float angle=p.spin*(age/60.f);
            const float delta=angle-p.previousAngle;
            p.previousAngle=angle;
            if (star) continue;
            if (cloud) {
                p.center.y=p.baseHeight+.01f*std::fabs(angle);
                continue;
            }
            p.center.x+=delta*.002f;
            p.center.z+=delta*.002f;
            p.center.y+=std::fabs(delta)*(t.style ? .015f : .005f);
        }
        if (first>=end) continue;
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
            append(slot,first,limit-first,mask,[&](unsigned j) {
                const float age=ages[first+j];
                if (cloud) {
                    const float fade=age<30 ? age/30 : age>60 ? (90-age)/30 : 1;
                    return projection.sample<true,true>(t.samples[first+j].center,150,40*fade,
                                                       1+age/60,mask,rows,j);
                }
                if (star) return projection.sample<true>(t.samples[first+j].center,4,
                                                         1-age/42,1+age/42,mask,rows,j);
                const float opacity=std::min(1.f,std::min(age/30.f,(300-age)/180.f));
                return projection.sample<true>(t.samples[first+j].center,100,opacity,
                                               1+1.2f*(age/300.f),mask,rows,j);
            });
        }
    }
    for (unsigned v=0;v<players;++v) frame->lists[v].transparent=frame->lists[v].count;
    unsigned liveCount=0;
    for (unsigned i=0;i<active;++i) {
        const auto &g=groups[i];
        for (unsigned j=0;j<g.count;++j)
            if (g.sprites[j].radius) frame->live[liveCount++]=g.sprites+j;
    }
    for (unsigned first=0;first<liveCount;first+=spanLength) {
        append(trailLimit,first,std::min(spanLength,liveCount-first),all,[&](unsigned j) {
            const auto &s=*frame->live[first+j];
            return projection.sample<false>(s.center,s.radius,float(s.color>>24),1,all,rows,j);
        });
    }
}

void Effects::explode(Point center,unsigned style,Random &random)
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
    g.count=69/period;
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

void Effects::prepareStreaks(const Camera *cameras,const PlayerView *views,const Flight *flights,
                             unsigned count,unsigned tick)
{
    pulseCode=worldCode={};
    for (unsigned v=0;v<viewCount;++v) {
        auto &list=streaks[v];
        list.count=list.lineCount=list.pulseCount=0;
        list.zoom=60/views[v].fov;
    }
    if (count>flightLimit) { viewCount=0; return; }
    if (!count || !viewCount) return;
    // Transform the origin and velocity once across four camera lanes.
    // The NV2A expands the entire pulse from this line equation.
    __m128 m[4][4];
    for (unsigned i=0;i<4;++i) {
        for (unsigned v=0;v<4;++v)
            m[i][v]=_mm_loadu_ps(&cameras[v<viewCount ? v : 0].view.projectionView.rows[i].x);
        _MM_TRANSPOSE4_PS(m[i][0],m[i][1],m[i][2],m[i][3]);
    }
    auto project=[&](Point p,unsigned axis) {
        auto xy=_mm_add_ps(_mm_mul_ps(m[0][axis],_mm_set1_ps(p.x)),
                           _mm_mul_ps(m[1][axis],_mm_set1_ps(p.y)));
        return _mm_add_ps(xy,_mm_mul_ps(m[2][axis],_mm_set1_ps(p.z)));
    };
    struct Screen { float x,y,q,z; uint16_t depth; };
    auto pixel=[](float a) { return int16_t(std::clamp(a,-32767.f,32767.f)); };
    const unsigned all=(1u<<viewCount)-1;
    for (unsigned i=0;i<count;++i) {
        const auto &f=flights[i];
        if (f.kind<2 || f.kind>7 || !f.age) continue;
        ++stats.movingSegments;
        const bool line=f.kind<=4;
        const unsigned style=line ? 0 : f.kind-4;
        __m128 base[4],delta[4];
        for (unsigned axis=0;axis<4;++axis) {
            base[axis]=_mm_add_ps(project(f.origin,axis),m[3][axis]);
            delta[axis]=project(f.velocity,axis);
        }
        if (!line) {
            // Reject only segments entirely beyond the same plane. The
            // GPU tests each sample, including segments crossing the eye.
            constexpr float lastStep=(Geometry::Pulse::samples-1)*.05f;
            __m128 last[4];
            for (unsigned axis=0;axis<4;++axis)
                last[axis]=_mm_add_ps(base[axis],_mm_mul_ps(delta[axis],_mm_set1_ps(lastStep)));
            auto reject=_mm_setzero_ps();
            for (unsigned axis=0;axis<3;++axis) {
                const auto above=_mm_and_ps(_mm_cmpgt_ps(base[axis],base[3]),
                                            _mm_cmpgt_ps(last[axis],last[3]));
                const auto below=_mm_and_ps(_mm_cmplt_ps(base[axis],_mm_sub_ps(_mm_setzero_ps(),base[3])),
                                            _mm_cmplt_ps(last[axis],_mm_sub_ps(_mm_setzero_ps(),last[3])));
                reject=_mm_or_ps(reject,_mm_or_ps(above,below));
            }
            unsigned mask=all&~unsigned(_mm_movemask_ps(reject));
            if (!mask) { ++stats.pulseCulled; continue; }
            auto &pulse=pulses[i];
            pulse.packet={0,0,0,bool(mask&(mask-1))};
            for (unsigned j=0;j<Geometry::Pulse::samples;++j) {
                uint32_t seed=tick*1664525u+i*1013904223u+j*2654435761u;
                seed=(seed^(seed>>16))*2246822519u;
                const unsigned angle=seed>>21;
                pulse.rows[j]={rotation[(angle+512)&2047],rotation[angle],j*.05f,float(50+j)};
            }
            _MM_TRANSPOSE4_PS(base[0],base[1],base[2],base[3]);
            _MM_TRANSPOSE4_PS(delta[0],delta[1],delta[2],delta[3]);
            for (;mask;mask&=mask-1) {
                const unsigned v=__builtin_ctz(mask);
                auto &list=streaks[v];
                auto &segment=list.segments[list.pulseCount++];
                segment.index=i;
                _mm_storeu_ps(&segment.clip[0].x,base[v]);
                _mm_storeu_ps(&segment.clip[1].x,delta[v]);
                list.append(style);
                stats.pulseQuads+=Geometry::Pulse::samples;
            }
            continue;
        }
        unsigned firstMask=0;
        Screen start[4]{};
        for (unsigned j=0;j<2;++j) {
            const auto step=_mm_set1_ps(j*1.1f);
            auto at=[&](unsigned axis) { return _mm_add_ps(base[axis],_mm_mul_ps(delta[axis],step)); };
            const auto x=at(0),y=at(1),z=at(2),w=at(3);
            const auto limit=_mm_add_ps(w,w);
            auto inside=[](__m128 a,__m128 b) {
                return _mm_and_ps(_mm_cmple_ps(a,b),_mm_cmpge_ps(a,_mm_sub_ps(_mm_setzero_ps(),b)));
            };
            const auto valid=_mm_and_ps(_mm_cmpgt_ps(w,_mm_setzero_ps()),
                _mm_and_ps(inside(z,w),_mm_and_ps(inside(x,limit),inside(y,limit))));
            unsigned mask=unsigned(_mm_movemask_ps(valid))&all;
            if (j) mask&=firstMask;
            if (!mask) break;
            float cx[4],cy[4],cz[4],cw[4];
            _mm_storeu_ps(cx,x); _mm_storeu_ps(cy,y); _mm_storeu_ps(cz,z); _mm_storeu_ps(cw,w);
            for (;mask;mask&=mask-1) {
                const unsigned v=__builtin_ctz(mask);
                const auto &view=cameras[v].view;
                const float q=1/cw[v],zoom=60/views[v].fov;
                const Screen p{view.bias.x+view.scale.x*(cx[v]*q),
                    (view.bias.y+view.scale.y*(cy[v]*q))*(224.f/480),q,cz[v],
                    uint16_t(32768-32767*(cz[v]*q))};
                auto &list=streaks[v];
                if (!j) { start[v]=p; firstMask|=1u<<v; continue; }
                const auto &a=start[v];
                const float dx=p.x-a.x,dy=p.y-a.y,d2=dx*dx+dy*dy;
                if (!(d2>0)) continue;
                const float scale=30*zoom/std::sqrt(d2);
                const float u=(dx+dy)*scale,t=(dx-dy)*scale;
                const float head=1/(5+a.z),tail=1/(5+p.z);
                auto *vertices=list.lines+4*list.lineCount++;
                auto put=[&](unsigned k,float px,float py) {
                    const auto &end=k>=2 ? p : a;
                    vertices[k]={float(pixel(px)),float(pixel(py)),256.f*end.depth,0x80ffffffu,
                                 k>=2 ? end.q : 0,(k==1 || k==2) ? end.q : 0,end.q};
                };
                put(0,a.x-t*head,a.y-u*head*.5f);
                put(1,a.x-u*head,a.y+t*head*.5f);
                put(2,p.x+t*tail,p.y+u*tail*.5f);
                put(3,p.x+u*tail,p.y-t*tail*.5f);
                ++stats.streakQuads;
                list.append(style);
            }
        }
    }
}

bool Effects::drawStreaks(Commands &out,const Camera &camera,unsigned slot)
{
    const auto &list=streaks[slot];
    if (!list.count) return true;
    if (!Geometry::overlay(out)) return false;
    stats.peakPulses=std::max(stats.peakPulses,list.pulseCount);
    if (list.pulseCount && !Geometry::pulseProgram(out,pulseCode,&camera.view,list.zoom)) return false;
    ResidentState state{};
    unsigned pulse=0,line=0;
    bool packed=false;
    for (unsigned i=0;i<list.count;++i) {
        const auto [style,count]=list.runs[i];
        if (!out.reserve(ResidentState::maxWords) ||
            !state.bind(out,*materials,streakBindings[style],materials->raster[MaterialBank::Additive],
                        camera.viewport,stats.materialCalls)) return false;
        if (!style) {
            if ((packed && !Geometry::overlay(out)) || !out.reserve(5+28*count) ||
                !Geometry::sprites(out,list.lines+4*line,count)) return false;
            packed=false;
            line+=count;
            ++stats.streakBatches;
            continue;
        }
        if (!Geometry::pulseLayout(out,style,!packed)) return false;
        packed=true;
        for (unsigned j=0;j<count;++j) {
            const auto &segment=list.segments[pulse++];
            auto &batch=pulses[segment.index];
            const auto previous=batch.packet;
            if (!batch.submit(out,segment.clip)) return false;
            if (previous.call && previous.generation==out.generation) ++stats.pulseCopies;
            else if (batch.packet.call) ++stats.pulsePackets;
            ++stats.streakBatches;
            ++stats.pulseRuns;
        }
    }
    if (list.pulseCount && !Geometry::pulseProgram(out,worldCode,nullptr,0)) return false;
    return line==list.lineCount && pulse==list.pulseCount;
}

bool Effects::draw(Commands &out,const Camera &camera,unsigned slot)
{
    if (slot>=viewCount) return false;
    const auto &list=frame->lists[slot];
    if (!list.count) return drawStreaks(out,camera,slot);
    ResidentState state{};
    Geometry::BillboardBatch batch;
    const Float4 *rows=list.screen;
    for (unsigned i=0;i<list.count;++i) {
        const bool smoke=i<list.transparent;
        auto &span=frame->spans[list.indices[i]];
        const auto binding=smoke ? (trails[span.trail].style==ember ? starBinding : smokeBinding)
                                 : sparkBinding;
        const bool layout=!i || i==list.transparent;
        if (layout && !Geometry::beginBillboards(out,camera.view,smoke)) return false;
        if (layout || state.binding.value!=binding.value) {
            if (!out.reserve(ResidentState::maxWords) ||
                !state.bind(out,*materials,binding,
                            materials->raster[smoke ? MaterialBank::Transparent : MaterialBank::Additive],
                            camera.viewport,stats.materialCalls))
                return false;
        }
        const unsigned count=span.count;
        // A rewind can expire an earlier camera's world packet. Recreate
        // only its world rows, never the camera projections.
        if (!out.reserve(batch.words(count))) return false;
        const bool replay=out.canReplay(span.packet,batch.rowWords(2*count));
        if (!replay && smoke) {
            const auto &trail=trails[span.trail];
            for (unsigned j=0;j<count;++j) {
                const auto &s=trail.samples[span.first+j];
                const unsigned k=unsigned(int(s.previousAngle*(2048.f/360.f)+.5f))&2047u;
                const auto p=s.center;
                const float c=rotation[(k+512)&2047],sn=rotation[k];
                // Free smoke uses four axial points around the center.
                if (trail.style==impact)
                    batch.put(j,p.x,p.y,p.z,-.5f*(c+sn),.5f*(sn-c),smokeColors[impact]);
                else batch.put(j,p.x,p.y,p.z,c,sn,smokeColors[trail.style]);
            }
        } else if (!replay) {
            for (unsigned j=0;j<count;++j) {
                const auto &s=*frame->live[span.first+j];
                const auto p=s.center;
                batch.put(j,p.x,p.y,p.z,1,0,s.color);
            }
        }
        auto *start=out.cursor;
        if (!batch.submit(out,count,span.packet,rows)) return false;
        rows+=count;
        if (replay) ++stats.worldReplays;
        else if (span.packet.call) ++stats.worldPackets;
        ++stats.batches;
        stats.billboardWords+=unsigned(out.cursor-start);
        stats.submitted+=count;
        if (smoke) stats.smokeSubmitted+=count;
        if (smoke && trails[span.trail].style==impact) stats.impactViews+=count;
    }
    return rows==list.screen+list.rows && drawStreaks(out,camera,slot);
}
}
