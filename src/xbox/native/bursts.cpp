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
    const Point d=f.velocity;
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
        }
    }
    effects.trail(f.origin,f.kind,f.age,session.sequence(),f.trailHandle);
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
