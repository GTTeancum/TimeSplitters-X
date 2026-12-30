#include "match.h"
#include <algorithm>

namespace tsx {
namespace {
void credit(const Level &level, Inventory &inv, unsigned group, unsigned amount)
{
    const unsigned limit = level.limit(group);
    const unsigned space = limit-std::min(limit,inv.rounds(group));
    unsigned &reserve = inv.reserve[group];
    reserve = std::min(reserve,space);
    reserve += std::min(amount,space-reserve);
}

// gunPickedUpAmmo scans combination IDs, not the manual cycling order.
// Both Always and Best compare ranks here. All paired choices in the
// catalog use the same group for both hands, so the right magazine is
// the last match checked by the original routine.
template<class Catalog>
constexpr unsigned ammoChoice(const Catalog &level,const Inventory &inv,unsigned group,
                              unsigned previous,bool local)
{
    unsigned selected=inv.selected;
    if (!local || previous || (inv.autoSwitch!=0 && inv.autoSwitch!=2) ||
        selected>32 || group>=15 || inv.loaded[group]) return selected;
    for (unsigned id=1;id<=32;++id) {
        if (!inv.owned[id]) continue;
        const auto &candidate=level.equipment(id);
        if (candidate.group==group && candidate.rank<=level.equipment(selected).rank)
            selected=id;
    }
    return selected;
}

static_assert([] {
    struct Catalog {
        struct Rule { unsigned group,rank; };
        constexpr Rule equipment(unsigned id) const {
            return id==0 ? Rule{0,99} : id==1 ? Rule{1,90} :
                   id==2 ? Rule{1,80} : id==3 ? Rule{2,50} :
                   id==4 ? Rule{1,80} : Rule{1,5};
        }
    } catalog;
    Inventory inv{};
    inv.owned[1]=inv.owned[2]=inv.owned[3]=true;
    inv.reserve[1]=10;
    if (ammoChoice(catalog,inv,1,0,true)!=2 || ammoChoice(catalog,inv,1,1,true) ||
        ammoChoice(catalog,inv,1,0,false)) return false;
    inv.autoSwitch=1;
    if (ammoChoice(catalog,inv,1,0,true)) return false;
    inv.autoSwitch=2;
    inv.loaded[1]=1;
    if (ammoChoice(catalog,inv,1,0,true)) return false;
    inv.loaded[1]=0;
    inv.leftGroup=1;
    inv.leftRounds=3;
    inv.leftAvailable=false;
    inv.owned[4]=true;
    if (ammoChoice(catalog,inv,1,0,true)!=4) return false;
    inv.selected=3;
    inv.autoSwitch=0;
    return ammoChoice(catalog,inv,1,0,true)==3;
}());

unsigned itemSound(unsigned selected)
{
    if ((selected>=7 && selected<=10) || selected==17) return 134;
    if (selected>=18 && selected<=20) return 183;
    return selected==32 ? 135 : 133;
}

unsigned objectiveSound(unsigned level)
{
    switch (level) {
    case 23: return 223;
    case 21: return 224;
    case 14: return 225;
    case 2: return 226;
    case 5: return 227;
    case 9: return 228;
    case 8: return 229;
    case 24: return 230;
    case 27: return 231;
    default: return 0;
    }
}

bool take(const Level &level, const Pickup &p, Inventory &inv, bool local, ItemEvent &event)
{
    switch (p.category) {
    case 4:
        if (inv.health>=1) return false;
        inv.health = std::min(1.f,inv.health+p.location->restore);
        event.sound = 184;
        break;
    case 8:
        if (inv.armour>=1) return false;
        inv.armour = std::min(1.f,inv.armour+p.location->restore);
        event.sound = 185;
        break;
    case 2: {
        if (!p.value || p.value>32 || inv.selected>32 || p.group>=15) return false;
        credit(level,inv,p.group,p.amount);
        event.first = !inv.owned[p.value];
        inv.owned[p.value] = true;
        const auto &next = level.equipment(p.value);
        const auto &current = level.equipment(inv.selected);
        const bool preferred = next.rank<=current.rank;
        const bool allowed = inv.autoSwitch==0 || (inv.autoSwitch==2 && preferred);
        const bool usable = inv.reserve[p.group] || inv.rounds(p.group) || inv.keepEmpty;
        if (local ? allowed && usable && (inv.leftAvailable || next.primary!=current.primary)
                  : preferred) inv.selected = p.value;
        event.sound = itemSound(inv.selected);
        break;
    }
    case 32: {
        if (p.group>=15) return false;
        const unsigned previous=inv.reserve[p.group];
        credit(level,inv,p.group,p.value);
        const unsigned choice=ammoChoice(level,inv,p.group,previous,local);
        if (choice!=inv.selected) {
            inv.selected=choice;
            event.variant=choice;
        }
        event.sound = 183;
        break;
    }
    default:
        return false;
    }
    if (!local) event.sound = 0;
    return true;
}
}

unsigned Match::objectiveCue() const
{
    return story ? objectiveSound(number) : 232;
}

void Match::moveBag(unsigned i, const Point *drop, const PickupLocation *pad)
{
    if (placementFailed) return;
    const unsigned index = propCount-pickupCount+i;
    const unsigned count=items[index].roomCount;
    uint16_t previous[Placement::roomLimit];
    std::copy_n(items[index].rooms,count,previous);
    // A failed drop returns to the authored location. Publish just the
    // final placement so the old room links survive the intermediate try.
    if (!place(index,drop,pad) && (!drop || !place(index))) {
        placementFailed=true;
        return;
    }
    placementFailed=!world.relocatePickup(index,previous,count);
}

void Match::dropBag(Inventory &inv, Point feet)
{
    if (inv.bag>=pickupCount || pickups[inv.bag].category!=1) return;
    moveBag(inv.bag,&feet);
    inv.bag = ~0u;
    inv.leftAvailable = true;
}

void Match::spawnBag(Random &rng, ItemNotify notify, void *context)
{
    // pickupPropTick keeps the active bit set while a bag is carried.
    // Only a delivery releases the slot and resumes the spawn timer.
    if (!padCount) return;
    unsigned id=~0u;
    for (unsigned i=0;i<bagCount;++i) {
        const unsigned candidate=bagItems[i];
        if (!available(candidate) && !states[candidate].carried) {
            id=candidate;
            break;
        }
    }
    if (id==~0u) return;
    if (bagDelay) { --bagDelay; return; }
    bagDelay=180;
    const unsigned start=rng.next()%padCount;
    for (unsigned j=0;j<padCount;++j) {
        const auto *pad=bagPads[(start+j)%padCount];
        bool occupied = false;
        for (unsigned i=0; i<bagCount; ++i) {
            const unsigned other = bagItems[i];
            if (available(other) && itemWaypoint(other)==pad->waypoint)
                occupied = true;
        }
        if (occupied) continue;
        moveBag(id,nullptr,pad);
        if (placementFailed) return;
        Point pos = itemPosition(id);
        pos.y += pickups[id].height;
        notify({ItemEvent::Returned,id,~0u,200,~0u,pos,false},context);
        return;
    }
    bagDelay=0; // All pads occupied. Retry next update.
}

// Actors are ordered by slot, local players first. The first successful
// collection wins even when multiple players reach the same item in one tick.
bool Match::tickItems(float gameTicks, uint32_t levelTicks, const Collector *actors,
                      unsigned count, Random &rng, ItemNotify notify, void *context)
{
    if (!players.count || !actors || count<players.count || count>BodyPool::capacity || !notify)
        return false;
    if (!(gameTicks>0)) return gameTicks==0;
    for (unsigned a=players.count; a<count; ++a)
        if (actors[a].active && !actors[a].inventory) return false;
    const unsigned first = propCount-pickupCount;
    if (mode==5) {
        spawnBag(rng,notify,context);
        if (placementFailed) return false;
    }
    if (inFlight) advanceDrops(unsigned(gameTicks),notify,context);
    pickupIndex.beginTick();
    // Drain all expired timers before resolving any touches. Emit in item
    // order to preserve sound and the shared random stream on tied returns.
    for (;;) {
        const unsigned i=pickupIndex.nextReturn();
        if (i>=pickupCount || levelTicks-states[i].takenAt<900u) break;
        pickupIndex.due();
    }
    for (unsigned i=pickupIndex.nextItem();i<pickupCount;i=pickupIndex.nextItem()) {
        auto &placement = items[first+i];
        placement.object.playerMask = 15;
        const Pickup &p = pickups[i];
        Point pos = level.waypoint(p.location->waypoint).position;
        pos.y += p.height+(p.category==8 ? 0.5f : 0.f);
        unsigned views = 0;
        for (unsigned r=0; r<placement.roomCount; ++r)
            views |= world.graph().viewMask(placement.rooms[r]);
        // Offscreen respawns consume no effect random numbers.
        notify({ItemEvent::Returned,i,~0u,0,views ? rng.next()&3u : ~0u,pos,false},context);
    }
    advanceItems(gameTicks,levelTicks);
    const unsigned eligible=(story || mode==6) ? players.count : count;
    for (unsigned a=0;a<eligible;++a) {
        const auto &actor=actors[a];
        if (!actor.active || actor.excluded) continue;
        pickupIndex.gather(a,a<players.count ? players.views[a].feet : actor.feet);
    }
    for (unsigned i=pickupIndex.nextItem();i<pickupCount;i=pickupIndex.nextItem()) {
        if (!available(i)) continue;
        const Pickup &p = pickups[i];
        const auto &state = states[i];
        const Point anchor = itemPosition(i);
        for (unsigned a=pickupIndex.nextActor(i);a<count;a=pickupIndex.nextActor(i)) {
            const auto &actor = actors[a];
            const bool local = a<players.count;
            const Point feet = local ? players.views[a].feet : actor.feet;
            const float y = feet.y-(local || actor.useFeetHeight ? 0.f : 0.35f);
            if (y<state.low || y>state.high) continue;
            const float x = feet.x-anchor.x, z = feet.z-anchor.z;
            if (x*x+z*z>=1.f) continue;
            ItemEvent event{ItemEvent::Taken,i,a,0,0,feet,false};
            auto &inv = local ? inventory[a] : *actor.inventory;
            if (p.category==1) {
                // Returning a loose friendly bag is a touch, independent
                // of whether the player can carry another bag.
                if (canSecure(i,actor.team)) {
                    moveBag(i);
                    if (placementFailed) return false;
                    event.kind = ItemEvent::BagSecured;
                    event.sound = 232;
                    event.position = anchor;
                    notify(event,context);
                    break;
                }
                if (actor.blockBag || inv.bag!=~0u || (mode!=1 && actor.team==p.group)) continue;
                inv.bag = i;
                states[i].carried = true;
                inv.leftAvailable = false;
                items[first+i].object.playerMask = 0;
                event.kind = ItemEvent::BagTaken;
                event.first = !state.dropped;
                event.sound = objectiveCue();
                notify(event,context);
                break;
            }
            if (p.category==16) {
                if (mode==1 || inv.bag>=pickupCount || actor.team!=p.group) continue;
                const unsigned bag = inv.bag;
                if (pickups[bag].category!=1) return false;
                if (pickups[bag].group!=actor.team) ++inv.captures;
                inv.bag = ~0u;
                inv.leftAvailable = true;
                states[bag].carried = false;
                if (!story && mode!=5) moveBag(bag);
                event.kind = ItemEvent::BagDelivered;
                event.variant = bag;
                event.sound = 233;
                notify(event,context);
                if (story) return true;
                continue;
            }
            if (!take(level,p,inv,local,event)) continue;
            items[first+i].object.playerMask = 0;
            if (i>=authoredItems) ++gunsCollected;
            states[i].takenAt = levelTicks;
            if (!story && !pickupIndex.schedule(i)) return false;
            notify(event,context);
            break;
        }
    }
    return true;
}
}
