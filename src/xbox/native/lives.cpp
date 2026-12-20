#include "roster.h"
#include <algorithm>
#include <cmath>

namespace tsx {
bool Roster::damage(unsigned victim, const Hit &hit)
{
    if (victim>=count || !actors[victim].active || !(hit.amount>0) ||
        !std::isfinite(hit.amount) || objective.outcome!=ObjectiveState::Playing) return false;
    auto &a = actors[victim];
    if (hit.source<count && hit.source!=victim && (rules.flags&9)==1 &&
        actors[hit.source].settings.team==a.settings.team) {
        ++a.blockedHits;
        return false;
    }
    auto &inv = equipment(victim);
    ++a.hits;
    // propDamage records direct contacts before armor absorbs the hit.
    // Splash and falls have no body-part intersection.
    if (hit.source<count && hit.source!=victim) {
        auto &stats=actors[hit.source].stats;
        if (hit.animationClass==1) {
            ++stats.punches;
            ++a.stats.punched;
        } else if (hit.part && !hit.blast) {
            if (stats.connected<stats.fired) ++stats.connected;
            switch (hit.part) {
            case 1: ++stats.body; break;
            case 2: ++stats.head; break;
            case 3: case 4: ++stats.arms; break;
            case 5: case 6: ++stats.legs; break;
            }
        }
    }
    // propDamage requires a player attacker and a non-player victim.
    if (hit.part==2 && !hit.blast && hit.source<local && victim>=local &&
        !a.detached && a.headModel!=~0u) detach(victim,hit.direction);
    a.lastSource = hit.source;
    float amount=hit.amount;
    // propDamage excludes head contacts and bulletTypeExplosive (8..18).
    if ((rules.flags&0x10000) && victim<local && hit.part!=2 &&
        (hit.animationClass<8 || hit.animationClass>18)) {
        constexpr float scale[]={.161505535f,.401877493f,.833333313f,1.f,1.2f,2.48832035f,6.19173861f};
        if (a.settings.handicap<7) amount*=scale[a.settings.handicap];
    }
    if (scenario) {
        if (victim<scenario->count) amount*=scenario->cast[victim].incoming;
        if (hit.source<scenario->count) amount*=scenario->cast[hit.source].outgoing;
    }
    // propDamage uses the impact type before armour subtraction.
    if (victim<local) {
        const int kind=hit.animationClass;
        if (kind<0) {
            a.impact=std::min(1.f,4*amount);
            a.impactDecay=.7f;
        } else if (kind>=8 && kind<=18) {
            a.impact=5*amount;
            a.impactDecay=.95f;
        } else {
            a.impact=kind>=1 && kind<=3 ? .9f : kind>=4 && kind<=7 ? 1.f : 0.f;
            a.impactDecay=kind<=2 ? .7f : .8f;
        }
    }
    const float absorbed = std::min(inv.armour,amount);
    inv.armour -= absorbed;
    float remaining = amount-absorbed;
    if (remaining<=0) {
        ++a.absorbedHits;
        return true;
    }
    if (hit.source<count && (rules.flags&4)) remaining = inv.health;
    if (victim==objective.escort) remaining *= 0.1f;
    inv.health = std::max(0.f,inv.health-remaining);
    if (!inv.health) fall(victim,hit);
    return true;
}

void Roster::equipStart(unsigned slot)
{
    auto &inv = equipment(slot);
    const auto &map = session.game().map();
    unsigned choice = actors[slot].settings.startingChoice;
    if (!choice && slot<local) choice = map.startingChoice();
    if (!choice) return;
    const auto &gear = map.equipment(choice);
    inv.selected = choice;
    inv.owned[choice] = true;
    inv.reserve[gear.group] = map.limit(gear.group);
}

bool Roster::respawn(unsigned slot)
{
    auto &game = session.game();
    auto &a = actors[slot];
    const auto &map = game.map();
    int occupied[BodyPool::capacity];
    unsigned used = 0;
    for (unsigned i=0; i<count; ++i) {
        if (!actors[i].active) continue;
        const int waypoint = session.waypoint(i);
        occupied[used++] = waypoint<0 ? map.nearest(actors[i].feet) : waypoint;
    }
    const bool player = slot<local;
    const int spot = map.choose({slot,a.settings.team,!player,a.settings.startReference},
                                occupied,used,session.sequence());
    PlayerStart start{};
    if (!map.playerStart(game.environment(),spot,1.8f,0.1f,start)) return false;
    auto &inv = equipment(slot);
    const unsigned captures = inv.captures;
    inv = {};
    inv.captures = captures;
    if (player) inv.autoSwitch=session.profile(slot).autoSwitch;
    equipStart(slot);
    a.feet = start.view.feet;
    a.room = uint16_t(start.view.room);
    a.yaw = start.view.yaw;
    a.speed = a.vertical = a.protectionSeconds = 0;
    a.nextWaypoint = -1;
    a.stationaryTicks = a.deathClip = 0;
    a.lastSource = ~0u;
    a.falling = a.respawnPending = false;
    for (auto &dot:a.alignment) dot=0;
    if (player) for (unsigned j=0;j<count;++j) actors[j].alignment[slot]=0;
    a.impact=0;
    a.action = {};
    a.pose = {};
    a.pose.current = {bank.get(a.clipOffset+3),0,a.scale};
    a.pose.consumeTravel = true;
    a.detached=false;
    a.active = true;
    ++a.respawns;
    if (player) {
        game.local().views[slot] = start.view;
        session.resetMovement(slot);
    } else if (!session.spawnBody(slot,a.feet)) return false;
    return true;
}

bool Roster::advanceLives()
{
    bool changed = false;
    for (unsigned i=0; i<count; ++i) {
        auto &a = actors[i];
        if (a.active || !a.deathClip) continue;
        auto &layer = a.pose.current;
        layer.advance(float(time.elapsed)/60,a.deathClip==599 ? 2.f : 1.f,false);
        const bool finished = layer.seconds>=layer.clip->duration();
        if (a.wave>=0 && finished) {
            // Release the slot only once its last pose has played through.
            --waves[a.wave].alive;
            for (unsigned j=0;j<flying;++j)
                if (flights[j].source==i) flights[j].source=~0u;
            a.wave=-1;
            a.deathClip=0;
            continue;
        }
        if (rules.mode==7 || i==objective.escort || objective.outcome!=ObjectiveState::Playing)
            continue;
        if (i<local) {
            if (rules.mode==6 && !session.game().defenseCount()) continue;
            if (!a.respawnPending) {
                a.respawnPending = (session.input(i).pressed&a.settings.respawnButton)!=0;
                continue;
            }
        } else {
            if (!finished) continue;
            if (rules.mode==6) {
                a.deathClip=0;
                for (unsigned j=0;j<flying;++j)
                    if (flights[j].source==i) flights[j].source=~0u;
                continue;
            }
        }
        if (!respawn(i)) return false;
        changed = true;
    }
    if (changed) session.trackBodies();
    return true;
}
}
