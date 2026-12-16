#include "roster.h"
#include <cmath>

namespace tsx {
namespace {
Point offset(Point p,Point d,float t)
{
    return {p.x+t*d.x,p.y+t*d.y,p.z+t*d.z};
}
float dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
}

void Roster::hitBase(unsigned base,float power)
{
    auto &game=session.game();
    if (game.defenseDamage(base)>=1) return;
    game.damageDefense(base,power);
    if (game.defenseDamage(base)<1) return;
    const bool blue=game.defenseModel(base)==201;
    if (blue) {
        session.effect(24,1,1);
        delayedCues[base]=10;
    } else session.effect(98+session.sequence().next()%6,1,1);
    effects.explode(game.defenseCenter(base),blue ? 2 : 5,session.sequence());
}

bool Roster::advanceBurstFlight(Flight &f)
{
    auto &game=session.game();
    const auto &collision=game.environment().collision();
    const Point before=f.origin, d=f.velocity;
    const bool timed=f.kind==10;
    const bool accelerating=f.kind<=9;
    ++f.age;
    if (accelerating && f.age>=Effects::flightTicks) { ++actions.expired; return false; }
    SegmentHit hit{};
    bool impact=collision.blocked(f.origin,offset(f.origin,d,1),114,&hit);
    if (!timed) {
        const float reach=3+std::sqrt(dot(d,d));
        auto nearby=contactCandidates(f.origin,f.origin,reach);
        for (unsigned i=nearby.next();i<count;i=nearby.next()) {
            ++actions.bodyCandidates;
            if (!actors[i].active || i==f.source) continue;
            const auto p=actors[i].feet;
            const Point delta{p.x-f.origin.x,p.y+1-f.origin.y,p.z-f.origin.z};
            if (dot(delta,delta)>reach*reach) continue;
            unsigned region=0;
            const float t=traceActor(i,f.origin,d,region);
            if (t<=hit.fraction) {
                hit.fraction=t;
                impact=true;
            }
        }
        for (unsigned i=0;i<game.defenseCount();++i) {
            if (game.defenseDamage(i)>=1) continue;
            const float t=game.defenseContact(i,f.origin,d);
            if (t<=hit.fraction) {
                hit.fraction=t;
                impact=true;
            }
        }
    }
    if (game.environment().glassLeft()) hitGlass(f.origin,offset(f.origin,d,hit.fraction),f.power);
    if ((impact && !timed) || f.age>=Effects::flightTicks) {
        const Point center=offset(f.origin,d,impact ? hit.fraction : 0);
        auto &rng=session.sequence();
        session.effect(98+rng.next()%6,1,1);
        const unsigned style=accelerating ? 0 : timed ? 4 : f.kind==11 ? 2 : 3;
        effects.explode(center,style,rng);
        // Each flight can generate at most one event before leaving the
        // 50-slot pool. Gameplay survives replacement of visual particles.
        auto &batch=bursts[burstCursor];
        batch.events[batch.count++]={center,f.source,f.kind};
        ++actions.bursts;
        return false;
    }
    if (impact) {
        f.origin=offset(offset(f.origin,d,hit.fraction),hit.normal,.01f);
        const Point reflected=offset(d,hit.normal,-2*dot(d,hit.normal));
        f.velocity=offset({},reflected,.7f);
        if (dot(f.velocity,f.velocity)<.0025f) f.velocity={};
        else {
            f.velocity.y-=1.f/120;
            if (f.rebounds<4) session.effect(179+f.rebounds,1,1);
            ++f.rebounds;
            ++actions.rebounds;
        }
    } else {
        f.origin=offset(f.origin,d,1);
        if (accelerating) {
            f.velocity=offset({},d,1.02f);
            f.velocity.y+=.0005f;
        } else {
            f.velocity.y-=1.f/120;
            f.velocity=offset({},f.velocity,.99f);
            // The authored tumbling pose chooses a new axis on free
            // movement. Consume this sequence even outside all cameras.
            auto next=[&] { return float(session.sequence().next())*0x1p-32f; };
            const Point axis{next(),next(),next()};
            const float length2=dot(axis,axis);
            if (length2>0) f.axis=offset({},axis,1.f/std::sqrt(length2));
        }
    }
    if (f.spin>0) {
        f.spin*=.95f;
        f.angle+=f.spin;
        if (f.angle>360.f) f.angle-=360.f;
    }
    const Point delta{f.origin.x-before.x,f.origin.y-before.y,f.origin.z-before.z};
    const auto room=game.environment().graph().follow(f.room,before,delta);
    if (room!=f.room) ++actions.flightCrossings;
    f.room=uint16_t(room);
    effects.trail(f.origin,f.kind,f.age,session.sequence(),f.trailHandle);
    return true;
}

bool Roster::placeFlights(unsigned &placements)
{
    // Simulation may compact the pool several times before a display.
    // Publish stable pose and clip addresses only after the final tick.
    for (unsigned i=0;i<flying;++i) {
        const auto &f=flights[i];
        if (f.kind<8 || f.kind>12) continue;
        // The authored axis roll has the opposite sine signs to yaw.
        const float angle=(f.kind<10 ? f.angle : -f.angle)*.017453292519943295f;
        const float c=std::cos(angle),s=std::sin(angle),t=1-c;
        const auto [x,y,z]=f.axis;
        const Matrix root{{{c+t*x*x,t*x*y+s*z,t*x*z-s*y,0},
                           {t*y*x-s*z,c+t*y*y,t*y*z+s*x,0},
                           {t*z*x+s*y,t*z*y-s*x,c+t*z*z,0},
                           {f.origin.x,f.origin.y,f.origin.z,1}}};
        auto &entry=flightPoses[i];
        if (!session.game().placeFlight(objects[placements],entry.pose,entry.windows,f.room,
                                        f.kind,root)) return false;
        ++actions.flightPlacements;
        ++placements;
    }
    return true;
}

void Roster::advanceBursts()
{
    auto &game=session.game();
    auto &rng=session.sequence();
    const auto &collision=game.environment().collision();
    // Read only the three due cohorts, once per simulation tick across
    // all views. Keep event ages independent of frame rate and sprite life.
    constexpr float weights[]={1,.15f,.05f};
    for (unsigned phase=0;phase<3;++phase) {
        const unsigned age=6+30*phase;
        const auto &batch=bursts[(burstCursor+burstHistory-age)%burstHistory];
        for (unsigned i=0;i<batch.count;++i) {
            const auto &b=batch.events[i];
            ++actions.pulses;
            const float radius=b.kind<=9 ? 3.f : 4.f;
            const float energy=2.3f*weights[phase]*(.8f+.2f*float(rng.next())*0x1p-32f);
            auto strength=[&](Point p) {
                const Point delta{b.center.x-p.x,b.center.y-p.y,b.center.z-p.z};
                const float square=dot(delta,delta);
                if (square>=radius*radius) return 0.f;
                if (collision.blocked(p,offset(p,delta,.95f),0xfffd)) {
                    ++actions.obstructed;
                    return 0.f;
                }
                return energy*(1-std::sqrt(square)/radius);
            };
            auto nearby=contactCandidates(b.center,b.center,radius);
            for (unsigned j=nearby.next();j<count;j=nearby.next()) {
                ++actions.bodyCandidates;
                if (!actors[j].active) continue;
                Point p=actors[j].feet;
                p.y+=1.5f;
                const float amount=strength(p);
                if (amount>0 && damage(j,{b.source,amount,int(b.kind),0,true,false}))
                    ++actions.affected;
            }
            for (unsigned j=0;j<game.defenseCount();++j) {
                if (game.defenseDamage(j)>=1) continue;
                const float amount=strength(game.defenseCenter(j));
                if (amount>0) hitBase(j,.5f*amount);
            }
        }
    }
    burstCursor=(burstCursor+1)%burstHistory;
    bursts[burstCursor].count=0;
}
}
