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
// Trail styles 1, 4, 5, 6, 2, 3, free smoke and 7 in Xbox ARGB order.
constexpr uint32_t smokeColors[]={0x006f4f3f,0x005f3f3f,0x005f3f5f,0x003f3f5f,
                                  0x005f4f4f,0x005f6f2f,0x002f2f2f,0x004f4f4f};
// Manual definitions 9 through 12. Ages and fades use 60 Hz game ticks.
struct Arrival {
    unsigned count,life;
    float rise,fall,size,growth,turn,horizontal,vertical;
    // particleManualGfx gives the rise precedence where the ramps overlap.
    // Match the whole alpha units used by the vertex shader for visibility.
    constexpr unsigned alpha(unsigned age) const {
        if (age>=life) return 0;
        const float fade=age<rise ? age/rise : std::min(1.f,(life-age)/fall);
        return unsigned(40*fade);
    }
};
constexpr Arrival arrivals[]={
    {20,138,3,102,60,1,360,-2.4f,-1.2f},
    {35,210,24,180,40,1.2f,300,.9f,.9f},
    {20,108,24,90,40,1.1f,300,0,0},
    {20,108,24,90,40,1.1f,300,0,0},
    {35,210,24,180,20,1,600,.48f,0} // Original manual group 16.
};
static_assert(arrivals[2].alpha(23)==38 && arrivals[2].alpha(24)==37 &&
              arrivals[3].alpha(90)==8 && arrivals[3].alpha(105)==1 &&
              !arrivals[3].alpha(106) && !arrivals[3].alpha(108));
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
        // particleExplosionGfx rejects centers outside any of the six
        // planes before computing the signed half-width, even for large quads.
        return !_mm_movemask_ps(outside);
    }
};

// Age is relative to the current trail length, even when paused.
// particleNewTrail scales the rate to an integer before particleTrailTick
// measures elapsed time since the last write. Each write resets the clock.
constexpr unsigned trailSamples(unsigned rate,unsigned period,unsigned elapsed)
{
    return (rate/period)*elapsed/60;
}
static_assert(trailSamples(10,4,24)==0 && trailSamples(10,4,30)==1 &&
              trailSamples(80,2,1)==0 && trailSamples(80,2,2)==1 &&
              trailSamples(80,1,1)==1 && trailSamples(60,4,4)==1 &&
              trailSamples(20,4,12)==1);

float sampleAge(unsigned styleAge,unsigned index,unsigned count,bool star,bool cloud)
{
    if (star) return float(styleAge);
    return cloud ? float(styleAge)-6.f*index : styleAge-30.f*index/count;
}

Float4 trailShape(float age,bool star,bool cloud)
{
    if (cloud) {
        const float fade=age<30 ? age/30 : age>60 ? (90-age)/30 : 1;
        return {150,1+age/60,40*fade,2};
    }
    const float opacity=star ? 1-age/42 :
        std::min(1.f,std::min(age/30.f,(300-age)/180.f));
    return {star ? 4.f : 100.f,star ? 1+age/42 : 1+1.2f*(age/300.f),
            opacity*300,-1};
}
}

bool Effects::open(const World &world,unsigned players,unsigned splitters,bool defense)
{
    if (!players || players>4) return false;
    viewCount=players;
    handCount=chargeCount=0;
    active=trailCount=serial=puffCount=0;
    stats={};
    variation={};
    guns.reset(new(std::nothrow) GunList[players]);
    if (!guns) return false;
    materials=&world.materials();
    auto resolve=[&](const char *name,MaterialKey &key) {
        const auto id=world.art().find(name);
        key=materials->overlay(id);
        return id!=Textures::None && key.program()!=3;
    };
    charges.reset();
    chargeLimit=std::min(splitters,effectLimit);
    if (chargeLimit) {
        charges.reset(new(std::nothrow) Charge[chargeLimit]);
        if (!charges || !resolve(handAsset,handBinding) || !resolve(electricAsset,electricBinding) ||
            !resolve(radiusAsset,radiusBinding)) return false;
        stats.storage+=chargeLimit*sizeof(Charge);
    }
    if ((defense || chargeLimit) && !resolve(barrelAsset,barrelBinding)) return false;
    if (defense && !resolve(baseStarAsset,baseStarBinding)) return false;
    if (!resolve(asset,sparkBinding) || !resolve(smokeAsset,smokeBinding) ||
        !resolve(starAsset,starBinding) || !resolve(gunAsset,gunBinding)) return false;
    for (unsigned i=0;i<4;++i)
        if (!resolve(streakAssets[i],streakBindings[i])) return false;
    streaks.reset();
    streaks.reset(new(std::nothrow) StreakView[players]);
    if (!segments) segments.reset(new(std::nothrow) Geometry::Streak[flightLimit]);
    if (!streaks || !segments) return false;
    if (!groups) groups.reset(new(std::nothrow) Group[capacity]{});
    if (!trails) trails.reset(new(std::nothrow) Trail[trailLimit]);
    if (!frame) frame.reset(new(std::nothrow) Frame);
    // Long smoke trails set the storage bound. A timed projectile lasts
    // at most 102 ticks, writing at most 100, 51 or 34 ember samples.
    period=players==1 ? 1 : players==2 ? 2 : 4;
    trailCapacity=std::min(sampleLimit,1+(flightTicks-2)/period);
    const unsigned total=trailLimit*trailCapacity;
    samples.reset();
    samples.reset(new(std::nothrow) Puff[total]);
    if (!groups || !trails || !frame || !samples) return false;
    for (unsigned i=0;i<trailLimit;++i) {
        trails[i]={samples.get()+i*trailCapacity,0,0,0,0};
        vacant[i]=uint8_t(i);
    }
    stats.storage+=sizeof(Group)*capacity+sizeof(Trail)*trailLimit+sizeof(Frame)+
                  sizeof(Puff)*total+sizeof(StreakView)*players;
    stats.storage+=flightLimit*sizeof(Geometry::Streak);
    for (unsigned i=0;i<2048;++i) rotation[i]=std::sin(i*0.0030679615757712823f);
    return true;
}

// The shared table is initialized once when opening the match.
float Effects::wave(float radians)
{
    return rotation[unsigned(int(radians*325.9493103027344f+.5f))&2047];
}

void Effects::trail(Point center,unsigned kind,unsigned age,Random &random,
                    unsigned &handle)
{
    if (kind<8 || kind>13 || !age) return;
    const unsigned style=kind<10 ? 0 : kind==13 ? 7 : kind-9;
    emitTrail(center,style,style ? 20 : 60,random,handle);
}

void Effects::timedTrail(Point center,unsigned age,Random &random,unsigned &smoke,unsigned &stars,
                         bool moving)
{
    if (!age) return;
    if (moving) emitTrail(center,4,10,random,smoke);
    emitTrail(center,ember,80,random,stars);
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
    t.lastSample=t.count=t.age=0;
    t.style=style;
    return t;
}

// Burst 15 is evaluated from its starting position and age in seconds.
// It has no floor or ballistic tick, unlike the two prop debris groups.
void Effects::gunSmoke(Point center,Random &random)
{
    auto &t=newTrail(gunCloud);
    t.origin=center;
    t.count=5/period;
    auto unit=[&]() { return float(random.next())*0x1p-32f; };
    for (unsigned i=0;i<t.count;++i) {
        auto &p=t.samples[i];
        p.center=center;
        p.driftX=.7f*unit()-.35f;
        p.speedY=.7f*unit()-.35f;
        p.driftZ=.7f*unit()-.35f;
        p.angularSpeed=70.f*(unit()-.5f);
    }
    puffCount+=t.count;
    stats.smokeEmitted+=t.count;
}

// Original particle groups 18 and 19 share launch and rebound parameters.
void Effects::debris(Point center,float floor,bool blue,Random &random)
{
    auto &t=newTrail(blue ? baseBurst : barrelBurst);
    t.origin={center.x,floor,center.z};
    t.count=(blue ? 40u : 25u)/period;
    auto unit=[&]() { return float(random.next())*0x1p-32f; };
    for (unsigned i=0;i<t.count;++i) {
        auto &p=t.samples[i];
        p.center=center;
        p.driftX=.1f*unit()-.05f;
        p.speedY=.3f+(.3f*unit()-.15f);
        p.driftZ=.1f*unit()-.05f;
        p.angularSpeed=(unit()-.5f)*70;
    }
    puffCount+=t.count;
    ++stats.debrisGroups;
    stats.debrisSprites+=t.count;
}

void Effects::arrivalCloud(Point origin,unsigned style,unsigned color,bool reverse,Random &random)
{
    constexpr uint32_t sphereColors[]={0x7f4f2f,0x5f5f2f,0x2f4f7f,0x2f7f2f};
    constexpr uint32_t starColors[]={0x7f5f2f,0x5f5f2f,0x2f3f7f,0x3f7f3f};
    constexpr unsigned ringColors[][3]={{127,60,30},{100,100,30},{30,30,127},{30,127,30}};
    auto &t=newTrail(style);
    t.origin=origin;
    if (style!=pickupStars) t.origin.y+=style>=ring ? 1.2f : .9f;
    t.count=arrivals[style-planet].count/period;
    auto unit=[&]() { return float(random.next())*0x1p-32f; };
    for (unsigned i=0;i<t.count;++i) {
        auto &p=t.samples[i];
        p={};
        p.spin=reverse ? -1.f : 1.f;
        if (style==planet) {
            p.tint=0xffffff;
            p.center={origin.x+13*(2*unit()-1),t.origin.y+14*unit(),origin.z+13*(2*unit()-1)};
        } else if (style==sphere) {
            // The sphere starts with a uniform 0.1 scale on the local scatter.
            p.tint=sphereColors[color];
            p.center={origin.x+.17f*(unit()-.5f),t.origin.y+.2f*unit(),origin.z+.17f*(unit()-.5f)};
        } else {
            if (style==ring || style==pickupStars) {
                // Pickup variant three shares the first palette.
                const unsigned palette=style==pickupStars && color==3 ? 0 : color;
                p.tint=0;
                for (unsigned channel:ringColors[palette])
                    p.tint=(p.tint<<8)|unsigned(channel-10*unit());
            } else p.tint=starColors[color];
            if (style==pickupStars) {
                const float fraction=float(i)/t.count;
                const unsigned k=unsigned(fraction*fraction*2048+.5f)&2047;
                constexpr float radius=.85f*.11f;
                p.center={origin.x+radius*rotation[(k+512)&2047],origin.y,
                          origin.z+radius*rotation[k]};
                p.spin=(1-fraction)*60;
                continue;
            }
            p.center={origin.x+.8f*(unit()-.5f),t.origin.y+2.2f*(unit()-.5f),
                      origin.z+.8f*(unit()-.5f)};
        }
    }
    puffCount+=t.count;
    if (style==planet) { ++stats.planetGroups; stats.planetSprites+=t.count; }
    else if (style==sphere) ++stats.sphereGroups;
    else if (style==pickupStars) ++stats.returnGroups;
    else ++stats.ringGroups;
}

void Effects::impactSmoke(Point center,Random &random)
{
    auto &t=newTrail(impact);
    t.origin=center;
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

void Effects::emitTrail(Point center,unsigned style,unsigned rate,Random &random,unsigned &handle)
{
    Trail *t=handle ? &trails[handle%trailLimit] : nullptr;
    if (!t || t->serial!=handle || t->count==trailCapacity) {
        t=&newTrail(style);
        handle=t->serial;
    } else if (!trailSamples(rate,period,t->age-t->lastSample)) return;
    // Called once per 60 Hz simulation step. Even the maximum rate (80)
    // emits one sample per step because the write consumes the interval.
    t->lastSample=t->age;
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

void Effects::handParticle(unsigned &handle,Point center,bool radius,Random &random)
{
    auto *t=&trails[handle%trailLimit];
    if (!handle || t->serial!=handle) {
        t=&newTrail(radius ? handStar : handGlow);
        handle=t->serial;
    }
    if (t->count>=trailCapacity) return;
    auto velocity=[&]() { return float(random.next())*0x1p-32f-.5f; };
    auto &p=t->samples[t->count++];
    p.born=t->age;
    p.driftX=velocity()*1.25f;
    p.speedY=velocity()*.1f-3.5f/60;
    p.driftZ=velocity()*1.25f;
    random.next(); // Zero spin range still takes a draw.
    p.center={center.x+p.driftX/60,center.y+.25f+p.speedY/60,center.z+p.driftZ/60};
    ++puffCount;
    ++stats.chargeEmitted;
}

void Effects::startVents(const Level &map)
{
    ventCount=stats.ventSites=map.smokeVents();
    for (unsigned i=0;i<ventCount;++i) vents[i]={map.smokeVent(i),map.smokePhase(i),0,0,0};
}

// specialfxOccasionalRocketSmokeTick feeds type 8 into particleStreamTick.
// The simulation advances one 60 Hz tick at a time even during catch-up.
void Effects::tickVents(Session &session)
{
    if (!ventCount) return;
    const unsigned span=session.updateSpan();
    const unsigned modulus=span ? 2040/span : 0;
    auto &rng=session.sequence();
    for (unsigned i=0;i<ventCount;++i) {
        auto &v=vents[i];
        if (v.handle && trails[v.handle%trailLimit].serial!=v.handle) v.handle=0;
        if (!v.handle) {
            if (!span) {
                ++stats.ventContinuations;
                continue;
            }
            ++stats.ventChecks;
            if (rng.next()%modulus!=unsigned(v.target*1999.f+.5f)) continue;
            v.target=float(rng.next())*0x1p-32f;
            v.age=0;
            v.credit=30; // Round cumulative particles to the nearest whole sample.
            auto &t=newTrail(ventSmoke);
            t.origin=v.origin;
            v.handle=t.serial;
            ++stats.ventBursts;
            session.effectAt(13,v.origin,40);
            session.effectAt(10,v.origin,40);
        }
        // Keep the emitter occupied until the final puff has expired.
        if (v.age>=120) continue;
        const unsigned rate=unsigned(1.5f+25*wave(v.age*0.02617993878f));
        ++v.age;
        v.credit+=(rate+period/2)/period;
        if (v.credit<60) continue;
        v.credit-=60;
        auto &t=trails[v.handle%trailLimit];
        if (t.count>=trailCapacity) continue;
        auto &p=t.samples[t.count++];
        p.born=t.age;
        p.driftX=(float(rng.next())*0x1p-32f-.5f)*3;
        rng.next(); // Zero vertical spread.
        p.driftZ=(float(rng.next())*0x1p-32f-.5f)*3;
        p.spin=(float(rng.next())*0x1p-32f-.5f)*70;
        p.center={v.origin.x+p.driftX/60,v.origin.y+(-1.f+.4f/60)/60,v.origin.z+p.driftZ/60};
        ++stats.ventPuffs;
        ++puffCount;
        stats.smokePeak=std::max(stats.smokePeak,puffCount);
    }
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
        const unsigned lifetime=t.style==gunCloud ? 300 : t.style==baseBurst ? 84 : t.style==barrelBurst ? 120 :
                                t.style==ventSmoke ? (t.count ? t.samples[t.count-1].born+240 : 120) :
                                t.style>=handGlow ? t.samples[t.count-1].born+60 :
                                t.style>=planet ? arrivals[t.style-planet].life :
                                t.style==ember ? t.lastSample+84u : t.style==impact ? 120u : 330u;
        if (t.age<lifetime) {
            if (t.style==ventSmoke) {
                for (unsigned j=0;j<t.count;++j) {
                    auto &p=t.samples[j];
                    const float age=float(t.age-p.born);
                    // Vertical acceleration is applied before movement. The
                    // renderer adds the authored base velocity again by age.
                    const float dt=(age+1)/60;
                    p.center={t.origin.x+p.driftX*dt,
                              t.origin.y-dt+.2f*dt*(age+2)/60-age/60,
                              t.origin.z+p.driftZ*dt};
                }
            }
            if (t.style==ember && t.age<42)
                for (unsigned j=0;j<t.count;++j) t.samples[j].drift(ticks);
            if (t.style==gunCloud) {
                const float age=t.age/60.f;
                for (unsigned j=0;j<t.count;++j) {
                    auto &p=t.samples[j];
                    p.center={t.origin.x+p.driftX*age,t.origin.y+p.speedY*age,t.origin.z+p.driftZ*age};
                }
            } else if (t.style>=barrelBurst) {
                for (unsigned j=0;j<t.count;++j) {
                    auto &p=t.samples[j];
                    for (unsigned k=0;k<ticks;++k) {
                        p.center.x+=p.driftX;
                        p.center.y+=p.speedY;
                        p.center.z+=p.driftZ;
                        p.speedY-=.02f;
                        if (p.center.y<t.origin.y) {
                            p.center.y=t.origin.y;
                            p.speedY*=-.5f;
                            p.driftX*=.7f;
                            p.driftZ*=.7f;
                            ++stats.debrisBounces;
                        }
                    }
                }
            } else if (t.style>=handGlow) {
                for (unsigned j=0;j<t.count;++j) {
                    auto &p=t.samples[j];
                    if (t.age-p.born>=60) continue;
                    for (unsigned k=0;k<ticks;++k) {
                        p.speedY-=3.5f/60;
                        p.center.x+=p.driftX/60;
                        p.center.y+=p.speedY/60;
                        p.center.z+=p.driftZ/60;
                    }
                }
            } else if (t.style>=planet) {
                // Apply the original incremental scale and yaw once per game update.
                const auto &d=arrivals[t.style-planet];
                const float dt=ticks/60.f;
                const float direction=t.style==pickupStars ? 1.f : t.samples[0].spin;
                const float angle=direction*d.turn*.01745329252f*dt;
                const float c=std::cos(angle)*(1+d.horizontal*dt),s=std::sin(angle)*(1+d.horizontal*dt);
                for (unsigned j=0;j<t.count;++j) {
                    auto &p=t.samples[j].center;
                    const float x=p.x-t.origin.x,z=p.z-t.origin.z;
                    p={t.origin.x+c*x+s*z,t.origin.y+(p.y-t.origin.y)*(1+d.vertical*dt),
                       t.origin.z+c*z-s*x};
                }
            }
            order[keep++]=slot;
        } else {
            puffCount-=t.count;
            t.serial=0;
            vacant[--free]=slot;
        }
    }
    trailCount=keep;
}

// specialfxTimeSplitterHandsGfx uses the same screen projection as
// additive arrival sprites. Both hands share one clock across all views.
void Effects::charge(const ActorPalette &actor,float seconds,Point feet,const Point *hands)
{
    if (chargeCount>=chargeLimit) return;
    auto &group=charges[chargeCount++];
    group.actor=&actor;
    group.total=group.electric=0;
    auto quad=[&](Point a,Point b,Point c,Point d,uint32_t color,uint32_t edge) {
        auto &q=group.quads[group.total++];
        q.packet={0,0,0,true};
        q.corners[0]={a.x,a.y,a.z,color,0,0,1};
        q.corners[1]={b.x,b.y,b.z,edge,1,0,1};
        q.corners[2]={d.x,d.y,d.z,edge,1,1,1};
        q.corners[3]={c.x,c.y,c.z,color,0,1,1};
    };
    if (hands) {
        if (seconds>=1.5f && seconds<2.1f) {
            const float t=(seconds-1.5f)/.6f;
            const auto tint=0x007f7f7fu|(unsigned(90*(1-t*t))<<24);
            auto a=hands[0],b=hands[1];
            a.y+=.4f;
            b.y+=.4f;
            quad(a,b,hands[0],hands[1],tint,tint);
            group.electric=1;
        }
        if (seconds>=1.7f && seconds<2.3f) {
            const float t=(seconds-1.7f)/.6f;
            const float width=600.f*std::sqrt(t);
            for (unsigned i=0;i<2;++i) {
                auto p=hands[i];
                p.y+=.25f;
                frame->hands[handCount++]={p,width,127.f*(1-t),&actor};
            }
        }
        return;
    }
    // specialfxTimeSplitterRadiusGfx rotates six tapered arcs over two
    // seconds. Three independent blast fronts expand along the ground.
    if (seconds>=1.2f && seconds<3.2f) {
        const float t=(seconds-1.2f)*.5f;
        const float root=std::sqrt(t);
        const float lift=wave(root*3.14159265f);
        const float width=25-10*lift;
        const auto tint=0x007f6a4fu|(unsigned(127*(1-t*t))<<24);
        auto point=[&](float angle,float radius,float y) {
            const float r=angle*.01745329252f;
            return Point{feet.x+radius*wave(r),feet.y+y,feet.z+radius*wave(r+1.57079633f)};
        };
        for (unsigned j=0;j<6;++j) {
            const float center=60*j+180*t;
            quad(point(center-25,.3f,0),point(center-width,2.5f*root,2.5f*lift),
                 point(center+25,.3f,0),point(center+width,2.5f*root,2.5f*lift),
                 tint,0x007f6a4fu);
        }
        group.electric=6;
    }
    auto blast=[&](float start,float duration) {
        const float t=(seconds-start)/duration;
        if (t<0 || t>=1) return;
        const float r=3*t,x=feet.x,y=feet.y+.05f,z=feet.z;
        const auto tint=0x007f6a3fu|(unsigned(127*(1-t))<<24);
        quad({x-r,y,z+r},{x+r,y,z+r},{x-r,y,z-r},{x+r,y,z-r},tint,tint);
    };
    blast(.7f,1.5f);
    blast(1,1.5f);
    blast(1.4f,1.9f);
}

namespace {
// particleNewSmoke and particleNewExplosion assign rooms from fixed spawn
// bounds. Edge contact counts even when only the upper smoke plume touches.
constexpr bool overlapsEffect(const Room &room,Point center,bool smoke)
{
    const float reach=smoke ? 2.f : 3.5f;
    return center.x+reach>=room.lower.x && center.x-reach<=room.upper.x &&
           center.y+3.5f>=room.lower.y && center.y-reach<=room.upper.y &&
           center.z+reach>=room.lower.z && center.z-reach<=room.upper.z;
}
static_assert([] {
    constexpr Room box{{0,0,0},{1,1,1},0,0};
    return overlapsEffect(box,{3,-3.5f,3},true) && !overlapsEffect(box,{3.01f,0,0},true) &&
           !overlapsEffect(box,{0,3.01f,0},true) && overlapsEffect(box,{0,4.5f,0},false) &&
           overlapsEffect(box,{4.5f,-3.5f,-3.5f},false) && !overlapsEffect(box,{0,0,-3.51f},false);
}());

// Intersect once per group with the union of active rooms. A room can
// contribute several players and a group can span several distinct rooms.
template<class Graph>
constexpr unsigned effectViews(const Graph &rooms,Point center,bool smoke,unsigned all)
{
    unsigned result=0;
    for (unsigned i=0;i<rooms.activeRooms() && result!=all;++i) {
        const unsigned id=rooms.activeRoom(i);
        const unsigned candidates=rooms.viewMask(id)&all&~result;
        if (candidates && overlapsEffect(rooms.get(id),center,smoke)) result|=candidates;
    }
    return result;
}

static_assert([] {
    struct TestRooms {
        constexpr unsigned activeRooms() const { return 3; }
        constexpr unsigned activeRoom(unsigned i) const { return 3-i; }
        constexpr unsigned viewMask(unsigned id) const { return id==1 ? 3 : id==2 ? 6 : 8; }
        constexpr Room get(unsigned id) const {
            const float x=id==1 ? 0 : id==2 ? 3 : 7;
            return {{x,0,0},{x+1,1,1},0,0};
        }
    } graph;
    return effectViews(graph,{0,0,0},true,15)==3 &&
           effectViews(graph,{0,0,0},false,15)==7 &&
           effectViews(graph,{1,0,0},true,15)==7 &&
           effectViews(graph,{5,0,0},true,15)==14 &&
           effectViews(graph,{5,0,0},true,3)==2 &&
           effectViews(graph,{5,0,0},true,1)==0 &&
           effectViews(graph,{10,0,0},true,15)==8 &&
           effectViews(graph,{12,0,0},false,15)==0;
}());
}

void Effects::prepare(const Camera *cameras,const PlayerView *views,unsigned players,bool advance,const Rooms &rooms,const Collision &collision)
{
    trailBounds=explosionPixels=0;
    spherePixels=impactBounds=sphereClips=ringPixels=starPixels=0;
    // Ordinary play uses the GPU projection only. Per-sprite CPU coverage
    // estimates are reserved for explicitly requested diagnostic runs.
    const bool diagnostics=Display::particleDiagnostics();
    if (players!=viewCount) { viewCount=0; return; }
    for (unsigned v=0;v<players;++v) {
        auto &list=frame->lists[v];
        list.count=list.transparent=list.explosions=0;
        list.zoom=60/views[v].fov;
    }
    particleCode=explosionCode=worldCode={};
    if (!active && !puffCount && !handCount) return;
    unsigned spans=0;
    // Keep the same lane order for every camera. Each list references
    // complete draws. The shader clips individual samples in each view.
    auto append=[&](unsigned trail,unsigned first,unsigned count,unsigned mask) {
        if (!mask) return;
        const bool shared=(mask&(mask-1))!=0;
        if (shared) ++stats.sharedSpans;
        stats.uniqueSprites+=count;
        frame->spans[spans]={uint16_t(first),uint8_t(trail),uint8_t(count),{0,0,0,shared}};
        for (;mask;mask&=mask-1) {
            auto &list=frame->lists[__builtin_ctz(mask)];
            list.indices[list.count++]=uint16_t(spans);
            stats.peakSpans=std::max(stats.peakSpans,list.count);
        }
        ++spans;
    };
    SmokeClip clip[4];
    for (unsigned i=0;i<players;++i) clip[i].load(cameras[i]);
    const unsigned all=(1u<<players)-1;
    auto select=[&](unsigned trail,unsigned first,unsigned count,unsigned candidates,auto center) {
        if (!candidates) return;
        Point low=center(first),high=low;
        for (unsigned j=1;j<count;++j) {
            const auto p=center(first+j);
            low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
            high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
        }
        unsigned mask=0;
        for (unsigned v=0;v<players;++v) {
            if (!(candidates&(1u<<v))) continue;
            if (clip[v].intersects(low,high)) {
                mask|=1u<<v;
                if (!diagnostics) continue;
                const bool explosion=trail==trailLimit;
                const auto *t=explosion ? nullptr : &trails[trail];
                const unsigned style=explosion ? 0 : t->style;
                const bool arrival=style>=planet && style<=stars;
                if (!arrival && style>=ventSmoke) continue;
                // Group 11 precedes the stars in every paired spawn. Its
                // center cannot establish visibility of the group 12 art.
                const bool target=advance && arrival && style!=ring && t->age>=18 &&
                    Display::needsSpawnSample();
                // Estimate overlapping areas before texture/depth tests.
                // Impact rotates inside the enclosing square.
                const auto &view=cameras[v].view;
                const auto &r=clip[v].rows;
                const auto bounds=cameras[v].viewport.raster();
                for (unsigned j=first;j<first+count;++j) {
                    const auto p=center(j);
                    auto q=_mm_add_ps(_mm_mul_ps(r[0],_mm_set1_ps(p.x)),_mm_mul_ps(r[1],_mm_set1_ps(p.y)));
                    q=_mm_add_ps(_mm_add_ps(q,_mm_mul_ps(r[2],_mm_set1_ps(p.z))),r[3]);
                    Float4 h;
                    _mm_storeu_ps(&h.x,q);
                    if (h.w<=0 || std::fabs(h.x)>h.w || std::fabs(h.y)>h.w || std::fabs(h.z)>h.w) continue;
                    float size,growth,divisor=h.z;
                    if (explosion) {
                        const auto &spark=*frame->live[j];
                        if (!(spark.color>>24)) continue;
                        size=spark.radius;
                        growth=1;
                    } else if (arrival) {
                        const auto &d=arrivals[style-planet];
                        if (!d.alpha(t->age)) continue;
                        size=d.size;
                        growth=1+d.growth*(t->age/60.f);
                    } else {
                        const bool star=style==ember,cloud=style==impact;
                        const auto shape=trailShape(sampleAge(t->age,j,t->count,star,cloud),star,cloud);
                        float alpha=shape.z;
                        if (!cloud) {
                            divisor/=h.w;
                            const float depth=std::max(-1.f,divisor-100.f/32767);
                            alpha*=1-depth*(32767.f/32768);
                        }
                        if (alpha<1) continue;
                        size=shape.x;
                        growth=shape.y;
                    }
                    const float radius=size*frame->lists[v].zoom /
                        std::max(1.e-20f,std::fabs(divisor))*growth;
                    if (!(radius>=(explosion ? 2 : 1) && radius<2147483648.f)) continue;
                    const float x=(view.bias.x+view.scale.x*h.x/h.w)*outputMode.x+outputMode.shift();
                    const float y=(view.bias.y+view.scale.y*h.y/h.w)*outputMode.y;
                    const int whole=int(radius);
                    const float w=whole*outputMode.y;
                    const float height=explosion ? (whole/2)*(outputMode.height/224.f) :
                                                   whole*(outputMode.height/448.f);
                    if (target && Display::needsSpawnSample()) {
                        // An in-frustum particle can be in another room behind
                        // a wall. Require a nearby, unobstructed center before
                        // consuming either of the two diagnostic captures.
                        // Keep the luminous core in the crop. A partial
                        // outer arm or halo can extend beyond the viewport.
                        const float margin=std::min(12.f,w*.5f);
                        if (w>=8 && w<=144 && x-margin>=bounds.left &&
                            x+margin<bounds.right && y-margin>=bounds.top && y+margin<bounds.bottom &&
                            !collision.blocked(views[v].eye,p,120))
                            Display::targetSpawn(v,style,t->age,int(x),int(y),bounds);
                    }
                    if (style==planet) continue;
                    const float dx=std::min(x+w,float(bounds.right))-std::max(x-w,float(bounds.left));
                    const float dy=std::min(y+height,float(bounds.bottom))-std::max(y-height,float(bounds.top));
                    if (dx<=0 || dy<=0) continue;
                    if (arrival) {
                        // Integrate the unrotated diamond in four quadrants.
                        // The missing triangle starts at |u|+|v|=1.
                        auto area=[](float u,float v) {
                            u=std::min(1.f,std::max(0.f,u));
                            v=std::min(1.f,std::max(0.f,v));
                            const float cut=std::max(0.f,u+v-1);
                            return u*v-.5f*cut*cut;
                        };
                        const float l=(x-bounds.left)/w,rgt=(bounds.right-x)/w;
                        const float top=(y-bounds.top)/height,bot=(bounds.bottom-y)/height;
                        auto &pixels=style==ring ? ringPixels : style==stars ? starPixels : spherePixels;
                        pixels+=unsigned((area(l,top)+area(l,bot)+area(rgt,top)+area(rgt,bot))*w*height);
                    } else if (explosion) explosionPixels+=unsigned(dx*dy);
                    else if (style==impact) impactBounds+=unsigned(dx*dy);
                    else trailBounds+=unsigned(dx*dy);
                    if (style==sphere && (dx+5<2*w || dy+5<2*height)) ++sphereClips;
                }
            }
            else if (trail==trailLimit) stats.sparkCulled+=count;
            else stats.smokeCulled+=count;
        }
        append(trail,first,count,mask);
    };
    // Resolve alpha spans before additive light, preserving creation order
    // within the smoke pool even when cameras reject different spans.
    for (unsigned i=0;i<trailCount;++i) {
        const unsigned slot=order[i];
        auto &t=trails[slot];
        if (t.style==barrelBurst || t.style==gunCloud) {
            for (unsigned first=0;first<t.count;first+=spanLength)
                select(slot,first,std::min(spanLength,t.count-first),all,
                       [&](unsigned j) { return t.samples[j].center; });
            continue;
        }
        if (t.style>=planet) continue;
        // The age offset depends on the current trail length. Keep only
        // simulation state between frames, including across a pause.
        if (t.style==ventSmoke) {
            unsigned first=0;
            while (first<t.count && t.age-t.samples[first].born>=240) ++first;
            stats.smokeCandidates+=(t.count-first)*players;
            for (;first<t.count;first+=spanLength)
                select(slot,first,std::min(spanLength,t.count-first),all,
                       [&](unsigned j) { return t.samples[j].center; });
            continue;
        }
        const bool star=t.style==ember;
        // The emitter can still own its group after the shared fade ends.
        // Starting a new group here would cause a second visible flare.
        if (star && t.age>=42) continue;
        const bool cloud=t.style==impact;
        unsigned first=t.count,end=0;
        for (unsigned j=0;j<t.count;++j) {
            const float age=sampleAge(t.age,j,t.count,star,cloud);
            if (!star && (age<=0 || age>=(cloud ? 90.f : 300.f))) continue;
            first=std::min(first,j);
            end=j+1;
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
        const unsigned candidates=cloud ? effectViews(rooms,t.origin,true,all) : all;
        if (candidates!=all) {
            const unsigned hidden=(end-first)*__builtin_popcount(all^candidates);
            stats.hiddenCloudViews+=hidden;
            stats.smokeCulled+=hidden;
        }
        for (;first<end;first+=spanLength) {
            const unsigned limit=std::min(end,first+spanLength);
            select(slot,first,limit-first,candidates,[&](unsigned j) { return t.samples[j].center; });
        }
    }
    for (unsigned v=0;v<players;++v) frame->lists[v].transparent=frame->lists[v].count;
    // Manual arrival particles share smoke projection but use additive blending.
    for (unsigned i=0;i<trailCount;++i) {
        const unsigned slot=order[i];
        const auto &t=trails[slot];
        if (t.style<planet || t.style==barrelBurst || t.style==gunCloud || (!t.age && t.style<handGlow)) continue;
        unsigned first=0;
        if (t.style>=handGlow && t.style<barrelBurst)
            while (first<t.count && t.age-t.samples[first].born>=60) ++first;
        for (;first<t.count;first+=spanLength)
            select(slot,first,std::min(spanLength,t.count-first),all,
                   [&](unsigned j) { return t.samples[j].center; });
    }
    for (unsigned first=0;first<handCount;first+=2)
        append(trailLimit+1,first,2,frame->hands[first].actor->visibleViews&((1u<<players)-1));
    for (unsigned v=0;v<players;++v) frame->lists[v].explosions=frame->lists[v].count;
    // Keep adjacent explosions in one span only when their view sets agree.
    unsigned liveCount=0,first=0,mask=0;
    auto finish=[&] {
        while (first<liveCount) {
            const unsigned count=std::min(spanLength,liveCount-first);
            select(trailLimit,first,count,mask,[&](unsigned j) { return frame->live[j]->center; });
            first+=count;
        }
    };
    for (unsigned i=0;i<active;++i) {
        const auto &g=groups[i];
        const unsigned candidates=effectViews(rooms,g.center,false,all);
        if (mask!=candidates) { finish(); mask=candidates; }
        const unsigned before=liveCount;
        for (unsigned j=0;j<g.count;++j)
            if (g.sprites[j].radius) frame->live[liveCount++]=g.sprites+j;
        if (candidates!=all) {
            const unsigned hidden=(liveCount-before)*__builtin_popcount(all^candidates);
            stats.hiddenExplosionViews+=hidden;
            stats.sparkCulled+=hidden;
        }
    }
    finish();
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

void Effects::gunSparks(unsigned slot,Point center,Point movement)
{
    if (slot>=viewCount) return;
    auto &list=guns[slot];
    if (list.count==13) {
        list.first=(list.first+1)%13;
        --list.count;
    }
    auto &g=list.at(list.count++);
    g.age=0;
    g.count=10/period;
    g.rows[0]={center.x,center.y,center.z,127.f/255};
    auto speed=[&]() { return float(variation.next())*0x1p-32f*1.5f; };
    for (unsigned i=0;i<g.count;++i) {
        g.rows[i+2]={movement.x+speed()-.75f,movement.y+speed(),
                     movement.z+speed()-.75f,.075f*.5f};
    }
    ++stats.gunGroups;
}

void Effects::advance(unsigned ticks)
{
    if (!ticks) return;
    advanceSmoke(ticks);
    for (unsigned i=0;i<viewCount;++i) {
        auto &list=guns[i];
        for (unsigned j=0;j<list.count;++j) list.at(j).age+=ticks;
        while (list.count && list.at(0).age>=18) {
            list.first=(list.first+1)%13;
            --list.count;
        }
    }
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

void Effects::prepareStreaks(const Camera *cameras,const Flight *flights,unsigned count,unsigned tick)
{
    lineCode=pulseCode={};
    for (unsigned v=0;v<viewCount;++v)
        streaks[v].count=streaks[v].pulseCount=streaks[v].runs=0;
    if (count>flightLimit) { viewCount=0; return; }
    if (!count || !viewCount) return;
    // Four camera lanes produce one mask per segment. No screen positions,
    // corner vertices or camera-specific constants are stored per flight.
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
    const auto zero=_mm_setzero_ps();
    const unsigned all=(1u<<viewCount)-1;
    for (unsigned i=0;i<count;++i) {
        const auto &f=flights[i];
        if (f.kind<2 || f.kind>7 || !f.age) continue;
        ++stats.movingSegments;
        const bool line=f.kind<=4;
        const unsigned style=line ? 0 : f.kind-4;
        const auto step=_mm_set1_ps(line ? 1.1f : (Geometry::Streak::samples-1)*.05f);
        const unsigned owner=f.source<viewCount ? 1u<<f.source : 0;
        const Point carried{f.origin.x+f.observerOffset.x,f.origin.y+f.observerOffset.y,
                            f.origin.z+f.observerOffset.z};
        const auto ownerLane=_mm_cmpeq_ps(_mm_setr_ps(1,2,4,8),_mm_set1_ps(float(owner)));
        __m128 first[4],last[4];
        for (unsigned axis=0;axis<4;++axis) {
            auto start=project(carried,axis);
            if (owner && viewCount>1)
                start=_mm_or_ps(_mm_and_ps(ownerLane,project(f.origin,axis)),_mm_andnot_ps(ownerLane,start));
            first[axis]=_mm_add_ps(start,m[3][axis]);
            last[axis]=_mm_add_ps(first[axis],_mm_mul_ps(project(f.velocity,axis),step));
        }
        // Lines require both endpoints in the enlarged window. Pulses
        // survive unless both ends lie beyond the same frustum plane.
        auto rejected=[&](__m128 a,__m128 b) {
            return line ? _mm_or_ps(a,b) : _mm_and_ps(a,b);
        };
        auto reject=rejected(_mm_cmple_ps(first[3],zero),_mm_cmple_ps(last[3],zero));
        for (unsigned axis=0;axis<3;++axis) {
            const bool wide=line && axis<2;
            const auto a=wide ? _mm_add_ps(first[3],first[3]) : first[3];
            const auto b=wide ? _mm_add_ps(last[3],last[3]) : last[3];
            const auto above=rejected(_mm_cmpgt_ps(first[axis],a),_mm_cmpgt_ps(last[axis],b));
            const auto below=rejected(_mm_cmplt_ps(first[axis],_mm_sub_ps(zero,a)),
                                      _mm_cmplt_ps(last[axis],_mm_sub_ps(zero,b)));
            reject=_mm_or_ps(reject,_mm_or_ps(above,below));
        }
        unsigned mask=all&~unsigned(_mm_movemask_ps(reject));
        if (!mask) {
            if (line) ++stats.lineCulled;
            else ++stats.pulseCulled;
            continue;
        }
        auto &segment=segments[i];
        const unsigned observers=mask&~owner;
        segment.packet={0,0,0,bool(observers&(observers-1))};
        segment.personal={f.origin.x,f.origin.y,f.origin.z,1};
        segment.rows[0]={carried.x,carried.y,carried.z,1};
        segment.rows[1]={f.velocity.x,f.velocity.y,f.velocity.z,0};
        if (!line) for (unsigned j=0;j<Geometry::Streak::samples;++j) {
            uint32_t seed=tick*1664525u+i*1013904223u+j*2654435761u;
            seed=(seed^(seed>>16))*2246822519u;
            const unsigned angle=seed>>21;
            segment.rows[j+2]={rotation[(angle+512)&2047],rotation[angle],j*.05f,float(50+j)};
        }
        for (;mask;mask&=mask-1) {
            auto &list=streaks[__builtin_ctz(mask)];
            if (!list.count || bool(list.entries[list.count-1].style)!=bool(style))
                ++list.runs;
            const bool personal=(mask&-mask)==owner;
            list.entries[list.count++]={uint8_t(style),uint8_t(i),personal};
            if (!line) ++list.pulseCount;
        }
    }
}

bool Effects::drawViews(Commands &out,const Camera *cameras,unsigned players)
{
    if (!viewCount || players!=viewCount) return false;
    // Actor visibility is final after World::prepare. Submit world fans
    // before the billboard shader occupies the shared program slots.
    for (unsigned v=0;v<players && chargeCount;++v) {
        ResidentState state{};
        bool started=false;
        for (unsigned i=0;i<chargeCount;++i) {
            auto &group=charges[i];
            if (!group.total || !(group.actor->visibleViews&(1u<<v))) continue;
            if (!started) {
                if (!out.reserve(30+Geometry::layoutWords) || !Geometry::setView(out,cameras[v].view)) return false;
                Geometry::spriteLayout(out);
                started=true;
            }
            for (unsigned j=0;j<group.total;++j) {
                if (j==0 || j==group.electric) {
                    const auto binding=j<group.electric ? electricBinding : handBinding;
                    if (!out.reserve(ResidentState::maxWords) ||
                        !state.bind(out,*materials,binding,materials->raster[MaterialBank::Additive],
                                    cameras[v].viewport,stats.materialCalls)) return false;
                }
                auto &q=group.quads[j];
                if (!Geometry::decal(out,q.corners,4,q.packet)) return false;
            }
        }
    }
    bool particles=false,pulse=false;
    unsigned longest=0;
    for (unsigned v=0;v<players;++v) {
        const auto &list=streaks[v];
        if (list.runs>longest) {
            longest=list.runs;
            pulse=list.entries[0].style!=0;
        }
        stats.peakPulses=std::max(stats.peakPulses,list.pulseCount);
        if (frame->lists[v].count || list.count || guns[v].count) ++stats.activeViews;
    }
    // Disjoint viewports keep their blend order. Load each projection
    // program once across all seats and skip empty passes entirely.
    for (bool explosions:{false,true}) {
        auto *code=explosions ? &explosionCode : &particleCode;
        for (unsigned v=0;v<players;++v) {
            const auto &list=frame->lists[v];
            if (explosions ? list.count==list.explosions : !list.explosions) continue;
            if (!Geometry::beginBillboards(out,cameras[v].view,code,explosions)) return false;
            if (code) ++stats.particleLoads;
            code=nullptr;
            particles=true;
            if (!drawParticles(out,cameras[v],v,explosions)) return false;
        }
    }
    bool loaded=false;
    for (unsigned v=0;v<players;++v) {
        auto &list=guns[v];
        if (!list.count) continue;
        ResidentState state{};
        if (!Geometry::beginStreaks(out,cameras[v].view,frame->lists[v].zoom) ||
            !out.reserve(ResidentState::maxWords) ||
            !state.bind(out,*materials,gunBinding,materials->raster[MaterialBank::Additive],
                        cameras[v].viewport,stats.materialCalls)) return false;
        for (unsigned i=0;i<list.count;++i) {
            auto &g=list.at(i);
            const float t=g.age/60.f,tail=t-.06f;
            g.rows[0].w=(.3f-t)*127.f/(.3f*255);
            g.rows[1]={t,tail,-1.5f*t*t,-1.5f*tail*tail};
            if (!Geometry::gunSparks(out,g.rows,g.count,!loaded)) return false;
            loaded=true;
            ++stats.gunDraws;
            stats.gunQuads+=g.count;
        }
        stats.gunMask|=1u<<v;
    }
    if (!particles && !longest && !loaded) return true;

    // Each camera alternates between line and pulse programs. Starting with
    // the longest sequence fits every shorter sequence even if it skips
    // the first pass. A tie with opposite starts needs one additional pass.
    unsigned cursor[4]{};
    bool pending=longest!=0;
    while (pending) {
        pending=false;
        auto *program=pulse ? &pulseCode : &lineCode;
        for (unsigned v=0;v<players;++v) {
            const auto &list=streaks[v];
            if (cursor[v]==list.count) continue;
            if (bool(list.entries[cursor[v]].style)==pulse) {
                if (!drawRun(out,cameras[v],v,cursor[v],pulse,program)) return false;
                if (program) ++stats.streakLoads;
                program=nullptr;
            }
            if (cursor[v]<list.count) pending=true;
        }
        pulse=!pulse;
    }
    if (!Geometry::restoreWorld(out,worldCode)) return false;
    ++stats.worldRestores;
    return true;
}

bool Effects::drawRun(Commands &out,const Camera &camera,unsigned slot,unsigned &cursor,
                      bool pulse,ConstantPacket *program)
{
    const auto &list=streaks[slot];
    if (!Geometry::beginStreaks(out,camera.view,frame->lists[slot].zoom)) return false;
    ResidentState state{};
    unsigned previousStyle=4;
    for (;cursor<list.count;++cursor) {
        const auto [style,index,personal]=list.entries[cursor];
        if (bool(style)!=pulse) break;
        if (style!=previousStyle) {
            if (!out.reserve(ResidentState::maxWords) ||
                !state.bind(out,*materials,streakBindings[style],materials->raster[MaterialBank::Additive],
                            camera.viewport,stats.materialCalls)) return false;
            if (!Geometry::streakStyle(out,style,program)) return false;
            program=nullptr;
            previousStyle=style;
        }
        auto &segment=segments[index];
        const auto previous=personal ? ConstantPacket{} : segment.packet;
        if (!segment.submit(out,!style,stats.streakWords,personal)) return false;
        if (personal) ++stats.personalShots;
        else ++stats.carriedShots;
        const bool replay=previous.call && previous.generation==out.generation;
        if (style) {
            if (replay) ++stats.pulseCopies;
            else if (!personal && segment.packet.call) ++stats.pulsePackets;
            ++stats.pulseRuns;
            stats.pulseQuads+=Geometry::Streak::samples;
        } else {
            if (replay) ++stats.lineCopies;
            else if (!personal && segment.packet.call) ++stats.linePackets;
            ++stats.streakQuads;
        }
        ++stats.streakBatches;
    }
    return true;
}

bool Effects::drawParticles(Commands &out,const Camera &camera,unsigned slot,bool explosions)
{
    const auto &list=frame->lists[slot];
    ResidentState state{};
    Geometry::BillboardBatch batch;
    Float4 shapes[spanLength];
    // particleRender assigns UV 00, 01, 10, 11 to +X, +Y, -Y, -X.
    // Fold the rotation into the two shared coefficients once per sprite.
    auto axial=[&](unsigned j,Point p,unsigned k,uint32_t color) {
        const float c=rotation[(k+512)&2047],sn=rotation[k];
        batch.put(j,p.x,p.y,p.z,-.5f*(c+sn),.5f*(sn-c),color);
    };
    const unsigned end=explosions ? list.count : list.explosions;
    for (unsigned i=explosions ? list.explosions : 0;i<end;++i) {
        const bool smoke=i<list.transparent;
        auto &span=frame->spans[list.indices[i]];
        const bool manual=!smoke && i<list.explosions;
        const unsigned style=span.trail<trailLimit ? trails[span.trail].style : 0;
        const bool hands=span.trail==trailLimit+1;
        const auto binding=hands ? handBinding :
                           (style==barrelBurst || style==handGlow) ? barrelBinding :
                           style==baseBurst ? baseStarBinding : style==handStar ? radiusBinding :
                           manual ? (style>=stars ? starBinding : streakBindings[3]) :
                           smoke ? (style==ember ? starBinding : smokeBinding) : sparkBinding;
        const bool layout=!i || i==list.transparent || i==list.explosions;
        if (layout && !Geometry::particlePass(out,list.zoom,smoke || manual)) return false;
        if (layout || state.binding.value!=binding.value) {
            if (!out.reserve(ResidentState::maxWords) ||
                !state.bind(out,*materials,binding,
                            materials->raster[smoke ? MaterialBank::Transparent : MaterialBank::Additive],
                            camera.viewport,stats.materialCalls))
                return false;
        }
        const unsigned count=span.count;
        // A reserve can rewind the push buffer. Check generation after it.
        const unsigned words=batch.packetWords(count);
        if (!out.reserve(words+3)) return false;
        const bool replay=out.canReplay(span.packet,words);
        if (!replay && hands) {
            for (unsigned j=0;j<count;++j) {
                const auto &hand=frame->hands[span.first+j];
                const auto p=hand.position;
                batch.put(j,p.x,p.y,p.z,1,0,0x003f3f7f);
                shapes[j]={hand.width,1,hand.opacity,1};
            }
        } else if (!replay && style>=barrelBurst) {
            const auto &t=trails[span.trail];
            const bool blue=style==baseBurst;
            const bool cloud=style==gunCloud;
            const float life=cloud ? 300.f : blue ? 84.f : 120.f;
            const float fade=cloud ? std::min(t.age/30.f,std::min(1.f,(life-t.age)/180.f)) :
                                    std::min(1.f,(life-t.age)/(blue ? 60.f : 96.f));
            for (unsigned j=0;j<count;++j) {
                const auto &p=t.samples[span.first+j];
                const auto k=unsigned(int(p.angularSpeed*(t.age/60.f)*(2048.f/360.f)+.5f))&2047;
                axial(j,p.center,k,
                          cloud ? 0x004f4f4f : blue ? 0x00151525 : 0x002f7f2f);
                shapes[j]={cloud ? 120.f : 10.f,1+t.age/life,40*fade,0};
            }
        } else if (!replay && style>=handGlow) {
            const auto &t=trails[span.trail];
            const bool star=style==handStar;
            for (unsigned j=0;j<count;++j) {
                const auto &sample=t.samples[span.first+j];
                const auto p=sample.center;
                const float age=float(t.age-sample.born)/60;
                axial(j,p,0,star ? 0x007f4f2f : 0x006f6f7f);
                shapes[j]={star ? 20.f : 10.f,1+age,40*std::min(1.f,2*(1-age)),0};
            }
        } else if (!replay && manual) {
            const auto &t=trails[span.trail];
            const auto &d=arrivals[style-planet];
            const float alpha=float(d.alpha(t.age));
            for (unsigned j=0;j<count;++j) {
                const auto &sample=t.samples[span.first+j];
                const auto p=sample.center;
                const unsigned k=style==pickupStars ?
                    unsigned(sample.spin*(t.age/60.f)*(2048.f/360.f)+.5f)&2047 : 0;
                axial(j,p,k,sample.tint);
                shapes[j]={d.size,1+d.growth*(t.age/60.f),alpha,2};
            }
        } else if (!replay && style==ventSmoke) {
            const auto &t=trails[span.trail];
            for (unsigned j=0;j<count;++j) {
                const auto &p=t.samples[span.first+j];
                const float seconds=(t.age-p.born)/60.f;
                const unsigned k=unsigned(int(p.spin*seconds*(2048.f/360.f)+.5f))&2047;
                axial(j,p.center,k,0x006f6f6f);
                const float fade=seconds<.5f ? seconds*2 : (4-seconds)/3.5f;
                shapes[j]={200,1+seconds*.5f,40*fade,0};
            }
        } else if (!replay && smoke) {
            const auto &trail=trails[span.trail];
            for (unsigned j=0;j<count;++j) {
                const auto &s=trail.samples[span.first+j];
                const unsigned k=unsigned(int(s.previousAngle*(2048.f/360.f)+.5f))&2047u;
                const auto p=s.center;
                axial(j,p,k,smokeColors[trail.style]);
                const bool star=trail.style==ember,cloud=trail.style==impact;
                const float age=sampleAge(trail.age,span.first+j,trail.count,star,cloud);
                shapes[j]=trailShape(age,star,cloud);
            }
        } else if (!replay) {
            for (unsigned j=0;j<count;++j) {
                const auto &s=*frame->live[span.first+j];
                const auto p=s.center;
                batch.put(j,p.x,p.y,p.z,1,0,s.color);
                // Project the radius with clip Z, not the center's W.
                shapes[j]={s.radius,1,float(s.color>>24),1};
            }
        }
        auto *start=out.cursor;
        if (!batch.submit(out,count,span.packet,shapes)) return false;
        if (replay) ++stats.worldReplays;
        else if (span.packet.call) ++stats.worldPackets;
        ++stats.batches;
        stats.billboardWords+=unsigned(out.cursor-start);
        stats.submitted+=count;
        if (!smoke && !manual) stats.explosionViews+=count;
        if (style==barrelBurst || style==baseBurst) stats.debrisViews+=count;
        else if (manual && !hands) {
            if (style>=handGlow) stats.chargeViews+=count;
            else if (style==planet) stats.planetViews+=count;
            else if (style==sphere) stats.sphereViews+=count;
            else if (style==pickupStars) stats.returnViews+=count;
            else stats.ringViews+=count;
        }
        if (style==handGlow) stats.handViews+=count;
        if (style==handStar) stats.radiusViews+=count;
        if (style==gunCloud) stats.gunCloudViews+=count;
        if (smoke && style<planet && style!=ventSmoke && style!=impact) stats.trailViews+=count;
        if (smoke && style==ventSmoke) stats.ventViews+=count;
        if (smoke && style!=barrelBurst) stats.smokeSubmitted+=count;
        if (smoke && trails[span.trail].style==impact) stats.impactViews+=count;
    }
    return true;
}
}
