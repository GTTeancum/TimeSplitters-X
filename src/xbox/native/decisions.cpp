#include "roster.h"
#include <cmath>
#include <cfloat>

namespace tsx {
namespace {
float distanceSquared(Point a, Point b)
{
    const float x=a.x-b.x, y=a.y-b.y, z=a.z-b.z;
    return x*x+y*y+z*z;
}
bool useful(const Inventory &inv, unsigned category)
{
    if (category==4) return inv.health<1;
    if (category==8) return inv.armour<1;
    if (category==2) return !inv.selected;
    return true;
}
}

Destination Roster::choose(unsigned slot, Destination rejected)
{
    auto &game = session.game();
    const auto &a = actors[slot];
    const auto &inv = equipment(slot);
    const unsigned team = a.settings.team;
    const bool teams = rules.flags&1;
    auto avoid = [&](Destination::Kind kind, unsigned index) {
        return rejected.kind==kind && rejected.index==index;
    };
    auto eligible = [&](unsigned i) {
        return i!=slot && actors[i].active && (!teams || actors[i].settings.team!=team) &&
               !avoid(Destination::Actor,i);
    };
    auto itemDistance = [&](unsigned i) {
        const auto &p = game.item(i);
        Point pos = game.itemPosition(i);
        pos.y += p.height;
        return distanceSquared(a.feet,pos);
    };
    auto roll = [&]() { return float(session.sequence().next())*0x1p-32f; };
    Destination result{};
    float best = FLT_MAX;
    const auto &targets=game.itemIndex();

    if (rules.mode==1) {
        for (unsigned i:targets.bagItems())
            if (game.available(i) && !avoid(Destination::Item,i))
                return {Destination::Item,i};
        unsigned carrier = count;
        for (unsigned i=0; i<count; ++i)
            if (actors[i].active && equipment(i).bag<game.itemCount()) carrier = i;
        if (carrier<count) {
            if (eligible(carrier)) return {Destination::Actor,carrier};
            // Intercept the nearest pursuer of a friendly carrier.
            for (unsigned i=0; i<count; ++i) {
                const auto &goal = actors[i].goal;
                if (!eligible(i) || goal.kind!=Destination::Actor || goal.index!=carrier) continue;
                const float d = distanceSquared(actors[carrier].feet,actors[i].feet);
                if (d<best) { best=d; result={Destination::Actor,i}; }
            }
            if (result.kind!=Destination::Hold) return result;
            if (teams && actors[carrier].settings.team==team && carrier!=slot &&
                !avoid(Destination::Actor,carrier))
                return {Destination::Actor,carrier};
            best = FLT_MAX;
        }
    }
    if (rules.mode==2 || rules.mode==5) {
        if (inv.bag<game.itemCount()) {
            for (unsigned i:targets.deliveryPoints()) {
                const auto &p = game.item(i);
                if (p.group==team && game.available(i) && !avoid(Destination::Item,i))
                    result = {Destination::Item,i};
            }
            return result;
        }
        for (unsigned i:targets.bagItems()) {
            const auto &p = game.item(i);
            if (!game.available(i) || (p.group==team && !game.canSecure(i,team)) ||
                avoid(Destination::Item,i))
                continue;
            const float d = itemDistance(i);
            if (d<best) { best=d; result={Destination::Item,i}; }
        }
        if (roll()<=0.5f && result.kind!=Destination::Hold) return result;
        for (unsigned i=0; i<count; ++i) {
            const unsigned bag = equipment(i).bag;
            if (!eligible(i) || bag>=game.itemCount() || game.item(bag).group!=team) continue;
            if (roll()<=0.5f) return {Destination::Actor,i};
            break;
        }
    }

    // Each of the five equipment slots has its own map waypoint.
    if (!inv.selected) {
        unsigned candidates[5], n = 0;
        const int here = session.waypoint(slot);
        for (unsigned group=0;group<5;++group) {
            for (unsigned i:targets.equipmentSlot(group)) {
                const auto &p = game.item(i);
                if (!game.available(i) ||
                    int(p.location->waypoint)==here || avoid(Destination::Item,i)) continue;
                candidates[n++] = i;
                break;
            }
        }
        if (n) return {Destination::Item,candidates[n==1 ? 0 : session.sequence().next()%n]};
    }
    const float effective = inv.health*(1+inv.armour);
    if (effective<=0.9f && roll()>=a.recoveryThreshold) {
        float benefit = 0;
        for (unsigned i:targets.supplies()) {
            const unsigned category = game.item(i).category;
            if (!useful(inv,category) || !game.available(i) || avoid(Destination::Item,i))
                continue;
            const bool prefer = category==4 ? inv.health<=0.6f : inv.health>=0.6f;
            const float score = (prefer ? 2.f : 1.f)/std::sqrt(itemDistance(i)+1e-12f);
            if (score>benefit) { benefit=score; result={Destination::Item,i}; }
        }
        if ((1-effective)*benefit>0.01f) return result;
    }
    result = {};
    best = FLT_MAX;
    // The original selection minimizes kills divided by distance, with
    // a zero kill count treated as one. Keep slot order for equal scores.
    for (unsigned i=0; i<count; ++i) {
        if (!eligible(i) || (i<local && actors[i].protectionTicks>4*60)) continue;
        const float d = distanceSquared(a.feet,actors[i].feet);
        if (d==0) continue;
        const int kills = rules.mode==3 ? actors[i].score : int(actors[i].kills);
        const float score = float(kills ? kills : 1)/std::sqrt(d);
        if (score<best) { best=score; result={Destination::Actor,i}; }
    }
    return result;
}

void Roster::decide(unsigned slot)
{
    auto &a = actors[slot];
    if (!a.active || !a.settings.autonomous || rules.mode<1 || rules.mode>7) return;
    if (rules.mode==7) { storyDecision(slot); return; }
    if (rules.mode==4) { escortDecision(slot); return; }
    if (rules.mode==6) { lastStandDecision(slot); return; }
    auto &game = session.game();
    const auto &goal = a.goal;
    const bool delivery = (rules.mode==2 || rules.mode==5) && equipment(slot).bag<game.itemCount();
    const bool failed = a.nextWaypoint==-2;
    if (!failed && goal.kind==Destination::Item && game.available(goal.index)) {
        const auto &p = game.item(goal.index);
        // A return moves the same visible item back to base. Stop chasing
        // the previous waypoint as soon as any teammate secures it.
        const bool friendly=rules.mode==2 && p.category==1 && p.group==a.settings.team;
        if ((!friendly || game.canSecure(goal.index,a.settings.team)) &&
            delivery==(p.category==16) && useful(equipment(slot),p.category)) return;
    }
    if (!failed && !delivery && goal.kind==Destination::Actor && goal.index<count &&
        actors[goal.index].active) {
        if (rules.mode!=1 || equipment(goal.index).bag<game.itemCount() ||
            equipment(slot).bag<game.itemCount()) return;
        const auto &other = actors[goal.index].goal;
        if (other.kind==Destination::Actor && other.index<count &&
            equipment(other.index).bag<game.itemCount()) return;
    }
    if (goal.kind==Destination::Position || goal.kind==Destination::Waypoint) return;
    if (failed) ++a.routeFailures;
    a.goal = choose(slot,failed ? goal : Destination{});
    ++a.choices;
    a.nextWaypoint = -1;
}
}
