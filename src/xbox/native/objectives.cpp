#include "roster.h"
#include <cfloat>
#include <cstdio>

namespace tsx {
void Roster::updateObjectives()
{
    auto &o = objective;
    if (o.outcome!=ObjectiveState::Playing) return;
    auto &game = session.game();
    const auto &map = game.map();
    if (rules.mode==4) {
        if (!actors[o.escort].active || equipment(o.escort).health<=0) {
            o.outcome = ObjectiveState::EscortLost;
            return;
        }
        // A route can name the same waypoint twice. Consume one entry per tick.
        if (session.waypoint(o.escort)==int(map.escortPoint(o.routeIndex))) {
            if (++o.routeIndex==map.escortCount()) {
                o.outcome = ObjectiveState::EscortArrived;
                return;
            }
        }
    } else if (rules.mode==6) {
        while (o.base<game.defenseCount() && game.defenseDamage(o.base)>=1) ++o.base;
        if (game.defenseCount() && o.base==game.defenseCount()) {
            o.outcome = ObjectiveState::BasesLost;
            return;
        }
        const auto &zone = map.zone();
        for (unsigned i=0; i<local; ++i) {
            auto &a = actors[i];
            bool timedOut=false;
            auto &until = o.outsideUntil[i];
            if (a.active && equipment(i).health>0 && zone.radius>0) {
                const float x = a.feet.x-zone.x, z = a.feet.z-zone.z;
                if (x*x+z*z<=zone.radius*zone.radius) {
                    if (until) notify(i,"");
                    until = 0;
                } else {
                    const bool leaving = !until;
                    if (leaving) until = time.level+unsigned(zone.graceSeconds*60);
                    if (time.level>=until) {
                        timedOut=true;
                        equipment(i).health = 0;
                    } else {
                        const unsigned remaining = until-time.level;
                        // A long frame may straddle a countdown second.
                        if (leaving || (remaining+59)/60!=(remaining+time.elapsed+59)/60) {
                            char message[48];
                            std::snprintf(message,sizeof message,"You have %u seconds to return!",(remaining+59)/60);
                            notify(i,message);
                            session.countdownCue();
                        }
                    }
                }
            }
            if (a.active && equipment(i).health<=0) recordLoss(i,~0u);
            if (!a.active) {
                if (timedOut) notify(i,"Too late!",false);
                until = 0;
                o.eliminated |= 1u<<i;
                session.removeBody(i);
            } else o.eliminated &= ~(1u<<i);
        }
        session.freezePlayers(o.eliminated);
        if (!game.defenseCount() && o.eliminated==(1u<<local)-1)
            o.outcome = ObjectiveState::PlayersLost;
    }
}

void Roster::escortDecision(unsigned slot)
{
    auto &a = actors[slot];
    const auto &o = objective;
    if (o.outcome!=ObjectiveState::Playing) { a.goal = {}; return; }
    if (slot==o.escort) {
        const unsigned point = session.game().map().escortPoint(o.routeIndex);
        if (a.goal.kind!=Destination::Waypoint || a.goal.index!=point) ++a.choices;
        a.goal = {Destination::Waypoint,point,{},false};
        return;
    }
    const bool guard = a.settings.team==1;
    if (a.goal.kind==Destination::Actor && a.goal.index<count && actors[a.goal.index].active &&
        a.nextWaypoint!=-2 && (!guard || a.goal.index!=o.escort)) return;
    unsigned target = o.escort;
    if (guard) {
        float best = FLT_MAX;
        for (unsigned i=0; i<count; ++i) {
            const auto &other = actors[i];
            if (!other.active || other.settings.team!=2) continue;
            const float x = a.feet.x-other.feet.x, y = a.feet.y-other.feet.y;
            const float z = a.feet.z-other.feet.z;
            const float d = x*x+y*y+z*z;
            if (d<best) { best=d; target=i; }
        }
    }
    if (a.goal.kind!=Destination::Actor || a.goal.index!=target) ++a.choices;
    a.goal = {Destination::Actor,target};
}

void Roster::lastStandDecision(unsigned slot)
{
    auto &a = actors[slot];
    const auto &o = objective;
    if (o.outcome!=ObjectiveState::Playing) { a.goal = {}; return; }
    if (a.settings.post.role==StoryPost::Sentry) updateSentry(a);
    if (o.base<session.game().defenseCount()) {
        auto &game=session.game();
        if (a.defenseTarget>=game.defenseCount() || game.defenseDamage(a.defenseTarget)>=1)
            a.defenseTarget=o.base;
        if (a.goal.kind!=Destination::Base || a.goal.index!=a.defenseTarget) ++a.choices;
        a.goal = {Destination::Base,a.defenseTarget};
        return;
    }
    if (a.goal.kind==Destination::Actor && a.goal.index<local &&
        actors[a.goal.index].active && a.nextWaypoint!=-2) return;
    unsigned candidates[4], n = 0;
    for (unsigned i=0; i<local; ++i) if (actors[i].active) candidates[n++] = i;
    if (!n) { a.goal = {}; return; }
    a.goal = {Destination::Actor,candidates[session.sequence().next()%n]};
    ++a.choices;
}
}
