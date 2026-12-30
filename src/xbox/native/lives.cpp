#include "roster.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tsx {
static_assert(undeadAttackClass(40,7,1,1) && undeadAttackClass(64,3,0x123,1) &&
              undeadAttackClass(42,6,0,8) && !undeadAttackClass(42,6,0,9) &&
              !undeadAttackClass(45,3,0x20023,1) && !undeadAttackClass(69,7,1,1));

// propDamage applies Story scaling before the contact multiplier and cap.
// A missing attacker gets neither the NPC proximity bonus nor player power.
static constexpr float storyDamage(float amount,unsigned difficulty,bool player,
                                   bool playerSource,float health,float npcDistance2,float part)
{
    constexpr float incoming[]={.4f,.6f,.9f}, minimum[]={.04f,.06f,.08f};
    constexpr float outgoing[]={5.f,3.f,1.75f}, cap[]={.1f,.2f,.4f};
    if (difficulty>=3) return amount*part;
    if (!player) return amount*(playerSource ? outgoing[difficulty] : 1.f)*part;
    const float scale=incoming[difficulty];
    const float proximity=npcDistance2<100 ? 1+2*(100-npcDistance2)/(scale*100) : 1;
    amount*=scale*std::max(health/5,minimum[difficulty])*proximity;
    return std::min(amount*part,cap[difficulty]);
}
static_assert(storyDamage(1,0,true,false,1,100,1)>.079f &&
              storyDamage(1,0,true,false,1,100,1)<.081f &&
              storyDamage(1,0,true,false,.1f,100,1)==.4f*.04f &&
              storyDamage(1,0,true,false,1,0,1)==.1f &&
              storyDamage(1,1,true,true,1,100,5)==.2f &&
              storyDamage(1,2,true,false,1,0,5)==.4f &&
              storyDamage(1,0,false,true,1,100,1)==5 &&
              storyDamage(1,2,false,false,1,100,1)==1);

// USA propDamage 0x272010..0x2721f4. Tommy Gun primary power is
// 0.2 (record 19). At five units the proximity term adds 6% of
// maximum health to a full-health torso hit on every difficulty.
static_assert(storyDamage(.2f,0,true,false,1,25,1)>.075999f &&
              storyDamage(.2f,0,true,false,1,25,1)<.076001f &&
              storyDamage(.2f,1,true,false,1,25,1)>.083999f &&
              storyDamage(.2f,1,true,false,1,25,1)<.084001f &&
              storyDamage(.2f,2,true,false,1,25,1)>.095999f &&
              storyDamage(.2f,2,true,false,1,25,1)<.096001f);

// propDamage keeps the unmodified input for impact feedback even when
// difficulty, handicap or armour changes the health loss.
struct ImpactResponse { float strength, decay; };
static constexpr ImpactResponse impactResponse(int kind,float incoming)
{
    if (kind==-1) return {std::min(1.f,4*incoming),.7f};
    if (kind>=8 && kind<=18) return {5*incoming,.95f};
    if (kind>=1 && kind<=3) return {.9f,kind==3 ? .8f : .7f};
    if (kind>=4 && kind<=7) return {1,.8f};
    return {};
}
static_assert(impactResponse(-1,.125f).strength==.5f && impactResponse(-1,1).strength==1 &&
              impactResponse(8,.25f).strength==1.25f && impactResponse(18,1).decay==.95f &&
              impactResponse(19,1).strength==0 && impactResponse(3,0).decay==.8f);

static constexpr bool easyUndead(unsigned mode,unsigned difficulty,bool localPlayer,unsigned id)
{
    return mode==7 && !difficulty && !localPlayer && undeadClass(id);
}
static_assert(easyUndead(7,0,false,40) && easyUndead(7,0,false,64) &&
              !easyUndead(7,1,false,40) && !easyUndead(7,0,true,40) &&
              !easyUndead(6,0,false,40) && !easyUndead(7,0,false,45));

bool Roster::damage(unsigned victim, const Hit &hit)
{
    if (victim>=count || !(hit.amount>0) ||
        !std::isfinite(hit.amount) || objective.outcome!=ObjectiveState::Playing) return false;
    auto &a = actors[victim];
    if (!a.active) {
        // propDamage records contact and hit region before the zero-health
        // return. Stat 12 additionally requires a weapon and excludes class 1.
        if (a.deathClip && hit.hasContact && !hit.blast && hit.animationClass>1 &&
            hit.source<count && hit.source!=victim) {
            const auto id=rules.mode==7 ? a.settings.post.character : a.settings.character;
            const bool undead=victim>=local &&
                undeadAttackClass(id,rules.mode,rules.flags,session.game().map().number());
            actors[hit.source].stats.shotContact(hit.part,!undead && equipment(hit.source).selected);
        }
        return false;
    }
    if (hit.hasContact && hit.animationClass>0)
        recordNoise(hit.source,unsigned(hit.animationClass),hit.contact);
    const bool friendly=hit.source<count && hit.source!=victim && (rules.flags&1) &&
                        actors[hit.source].settings.team==a.settings.team;
    // propDamage adds stat 25 even when team damage is suppressed.
    if (friendly && !a.protectionTicks) ++actors[hit.source].stats.friendlyHits;
    if (friendly && !(rules.flags&8)) {
        ++a.blockedHits;
        return false;
    }
    // propDamage returns before detachment, impact, armour and health.
    if (a.protectionTicks) {
        ++a.protectedHits;
        session.effectAt(217,a.feet);
        return false;
    }
    if (hit.animationClass<8) {
        a.pose.reactionTicks=MotionPose::reactionLength;
        ++actions.reactions;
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
            stats.shotContact(hit.part,false);
        }
    }
    // propDamage requires a player attacker and a non-player victim.
    if (hit.part==2 && !hit.blast && hit.source<local && victim>=local &&
        !a.detached && a.headModel!=~0u) {
        detach(victim,hit.direction);
        if (a.detached) {
            // propDamage records stat 23 on successful separation, even
            // when the victim survives. Stat 24 is the unarmed subset.
            auto &p=playerStats[hit.source];
            ++p.heads;
            if (!equipment(hit.source).selected) ++p.punchedOff;
            const auto id=rules.mode==7 ? a.settings.post.character : a.settings.character;
            if (undeadAttackClass(id,rules.mode,rules.flags,session.game().map().number())) {
                a.lastSource=hit.source;
                inv.health=0;
                session.damageSound(a.settings.character,true,hit.animationClass,a.feet);
                fall(victim,hit);
                return true;
            }
        }
    }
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
    const float part=hit.part==2 ? 5.f : hit.part>=3 ? .4f : 1.f;
    if (rules.mode==7) {
        float distance2=100;
        if (victim<local && hit.source>=local && hit.source<count) {
            const auto &p=actors[hit.source].feet;
            const float x=p.x-a.feet.x,y=p.y-a.feet.y,z=p.z-a.feet.z;
            distance2=x*x+y*y+z*z;
        }
        const float raw=amount*part;
        amount=storyDamage(amount,rules.difficulty,victim<local,hit.source<local,inv.health,distance2,part);
        if (victim<local) {
            ++actions.storyHits;
            actions.storyRaw+=raw;
            actions.storyScaled+=amount;
        }
    } else amount*=part;
    // propDamage uses the impact type before armour subtraction.
    if (victim<local) {
        const auto response=impactResponse(hit.animationClass,hit.amount);
        a.impact=response.strength;
        a.impactDecay=response.decay;
        if (response.strength!=impactResponse(hit.animationClass,amount).strength)
            ++actions.rawImpactChanges;
    }
    const float absorbed = std::min(inv.armour,amount);
    inv.armour -= absorbed;
    float remaining = amount-absorbed;
    const Point soundAt=hit.hasContact ? hit.contact : a.feet;
    // The class-1 Easy check follows the armour and health subtraction
    // even if armour consumed the entire hit. Use the original Story ID.
    const bool lethal=easyUndead(rules.mode,rules.difficulty,victim<local,a.settings.post.character);
    if (remaining<=0 && !lethal) {
        session.damageSound(a.settings.character,false,hit.animationClass,soundAt);
        ++a.absorbedHits;
        return true;
    }
    if (hit.source<count && (rules.flags&4)) remaining = inv.health;
    if (victim==objective.escort) remaining *= 0.1f;
    if (victim<local)
        a.painTicks=std::min(600u,a.painTicks+unsigned(600*std::min(remaining,1.f)));
    if (lethal && inv.health>remaining) ++actions.easyUndeadFinishes;
    inv.health = lethal ? 0.f : std::max(0.f,inv.health-remaining);
    session.damageSound(a.settings.character,!inv.health,hit.animationClass,soundAt);
    if (!inv.health) fall(victim,hit);
    else if (rules.mode==7 && victim>=local && hit.source<local &&
             a.settings.team!=actors[hit.source].settings.team) {
        const auto &post=a.settings.post;
        if ((a.alerted || post.awake) && post.ordinaryGuard() &&
            (post.role==StoryPost::Pursue || post.role==StoryPost::Patrol)) {
            a.dormant=a.returningToDuty=false;
            a.alerted=true;
            const unsigned target=storySuggestion(victim,hit.source);
            if (a.storyTarget!=target) ++a.choices;
            a.storyTarget=target;
            informOthers(victim);
        }
    }
    return true;
}

void Roster::equipStart(unsigned slot)
{
    if (slot<local) noise[slot]={};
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

void Roster::beginDeathView(unsigned slot,unsigned source)
{
    auto &d=deathViews[slot];
    d={};
    auto &view=session.game().local().views[slot];
    d.direction=view.direction();
    const auto &motion=session.motion(slot);
    if (motion.aiming) {
        ++actions.sightDeaths;
        actions.lastSightDeath=time.level;
    }
    d.eyeHeight=motion.eyeHeight;
    d.offset=motion.eyeOffset;
    d.stepOffset=motion.stepOffset;
    view.yaw+=view.yawOffset;
    view.pitch+=view.pitchOffset;
    view.yawOffset=view.pitchOffset=0;
    view.targetFov=60;
    notify(slot,"",false);
    notify(slot,"");
    if (source>=count) return;
    d.target=source;
    if (source==slot) return;
    char message[42];
    std::snprintf(message,sizeof message,"Killed by %.30s",actorName(source));
    notify(slot,message,false);
    ++deathNotices;
}

static constexpr float nextDeathInset(float inset,float offset)
{
    return std::min(inset+(1.8f-inset)/35.f,.8f+offset);
}
static_assert(nextDeathInset(.1f,0)>.148f && nextDeathInset(.1f,0)<.149f &&
              nextDeathInset(.8f,0)==.8f && nextDeathInset(.8f,-.25f)==.55f);

void Roster::advanceDeathView(unsigned slot)
{
    auto &d=deathViews[slot];
    auto &view=session.game().local().views[slot];
    view.advanceZoom(1);
    // playerTick clears crouch in state 4 and eases the eye toward the
    // previous inset. playerDeathView advances the inset for the next tick.
    d.eyeHeight=Movement::approachEye(d.eyeHeight,1.8f-d.inset,1);
    d.inset=nextDeathInset(d.inset,d.offset);
    d.stepOffset=Movement::advanceStep(d.stepOffset,d.eyeHeight+d.offset);
    view.eye={view.feet.x,view.feet.y+d.eyeHeight+d.offset+d.stepOffset,view.feet.z};
    if (d.eyeHeight+d.offset+d.stepOffset<=1.01f) ++deathLowTicks;
    if (d.target>=count) return;
    auto direction=[&](unsigned id,Point &unit,Point &target) {
        if (id>=count || !actors[id].active || id==slot) return false;
        target=actors[id].feet;
        target.y+=1.5f;
        const auto eye=view.eye;
        Point delta{target.x-eye.x,target.y-eye.y,target.z-eye.z};
        const float size=delta.x*delta.x+delta.y*delta.y+delta.z*delta.z;
        if (!(size>.000001f)) return false;
        const float scale=1/std::sqrt(size);
        unit={delta.x*scale,delta.y*scale,delta.z*scale};
        return true;
    };
    auto blocked=[&](Point target) {
        return session.game().environment().collision().blocked(view.eye,target,120);
    };
    Point aim{},target{};
    const bool valid=direction(d.target,aim,target);
    // playerDeathView checks the current sight line after 24 ticks.
    // When lost, spread candidate tests across eight simulation ticks.
    if (!d.searching && ++d.lane>24) {
        d.lane=0;
        if (!valid || blocked(target)) {
            d.searching=true;
            d.candidate=~0u;
            d.best=-2;
            ++deathSearches;
        }
    }
    if (d.searching) {
        for (unsigned i=d.lane;i<count;i+=8) {
            Point unit{},point{};
            if (!direction(i,unit,point)) continue;
            const float score=unit.x*d.direction.x+unit.y*d.direction.y+unit.z*d.direction.z;
            if (score>d.best && !blocked(point)) {
                d.best=score;
                d.candidate=i;
            }
        }
        if (++d.lane==8) {
            d.lane=0;
            d.searching=false;
            if (d.candidate<count) d.target=d.candidate;
        }
    }
    if (!valid) return;
    auto &v=d.direction;
    const Point delta{aim.x-v.x,aim.y-v.y,aim.z-v.z};
    const float largest=std::max(std::abs(delta.x),std::max(std::abs(delta.y),std::abs(delta.z)));
    const float gain=largest*.058333333f>.1f ? .1f/largest : .058333333f;
    Point next{v.x+gain*delta.x,v.y+gain*delta.y,v.z+gain*delta.z};
    const float horizontal=std::sqrt(next.x*next.x+next.z*next.z);
    const float length=std::sqrt(horizontal*horizontal+next.y*next.y);
    if (!(length>.000001f)) return;
    v={next.x/length,next.y/length,next.z/length};
    constexpr float degrees=57.29577951f;
    if (horizontal>.000001f) view.yaw=std::atan2(v.x,v.z)*degrees;
    view.pitch=std::clamp(std::atan2(v.y,horizontal/length)*degrees,-89.f,89.f);
    ++deathTracks;
}

namespace {
constexpr unsigned fadeLength(unsigned players,unsigned rooms)
{
    return players>=3 || rooms>1 ? 60 : 300;
}

constexpr unsigned bodyAlpha(unsigned left,unsigned duration)
{
    return (127*left+duration/2)/duration;
}
static_assert(fadeLength(2,1)==300 && fadeLength(3,1)==60 && fadeLength(1,2)==60);
static_assert(bodyAlpha(300,300)==127 && bodyAlpha(30,60)==64 && !bodyAlpha(0,60));
}

namespace {
static_assert(storyAppearance(40) && storyAppearance(72) && !storyAppearance(1) &&
              !storyAppearance(45) && !storyAppearance(73));

constexpr unsigned spawnStyle(unsigned choice,float clearance,bool outdoors)
{
    if (choice>=3 && outdoors) return clearance>=1 ? 1 : 2;
    if (choice>=2 && clearance>=2.25f) return 4;
    if (choice>=1 && clearance>=1) return 3;
    return 0;
}
constexpr unsigned spawnDuration(unsigned type)
{
    return type==0 ? 30 : type<3 ? 90 : 36;
}
constexpr unsigned spawnDelay(unsigned type,unsigned mode)
{
    return (type==1 || type==2 ? 90u : 12u)/(mode>=6 ? 2 : 1);
}
constexpr unsigned spawnAlpha(unsigned type,unsigned elapsed,unsigned duration)
{
    if (elapsed>=duration) return 127;
    if (type==1 || type==2)
        return (127*elapsed*elapsed+duration*duration/2)/(duration*duration);
    return 30+(97*elapsed+duration/2)/duration;
}
static_assert(spawnStyle(4,.99f,true)==2 && spawnStyle(3,1,true)==1 &&
              spawnStyle(3,2.25f,false)==4 && spawnStyle(2,1,false)==3 &&
              spawnStyle(1,.99f,false)==0);
static_assert(spawnAlpha(1,45,90)==32 && spawnAlpha(0,0,30)==30 &&
              spawnAlpha(4,36,36)==127 && spawnDelay(2,6)==45 && spawnDelay(0,3)==12);
}

namespace {
unsigned spawnRooms(const Rooms &rooms,Point p)
{
    unsigned overlaps=0;
    for (unsigned j=1;j<=rooms.size() && overlaps<2;++j) {
        const auto &r=rooms.get(j);
        if (p.x+.85f>=r.lower.x && p.x-.85f<=r.upper.x &&
            p.y+.85f>=r.lower.y && p.y<=r.upper.y &&
            p.z+.85f>=r.lower.z && p.z-.85f<=r.upper.z) ++overlaps;
    }
    return overlaps;
}
constexpr unsigned pickupSlotTicks=241; // spawnfxTick frees type 6 after four seconds.
constexpr unsigned pickupFade(unsigned players,unsigned rooms)
{
    return players>=3 && rooms<2 ? 24 : 120;
}
constexpr unsigned pickupAlpha(unsigned age,unsigned duration)
{
    const unsigned cube=duration*duration*duration;
    return age>=duration ? 127 : (127*age*age*age+cube/2)/cube;
}
static_assert(pickupFade(2,1)==120 && pickupFade(4,1)==24 && pickupFade(3,2)==120);
static_assert(!pickupAlpha(0,24) && pickupAlpha(12,24)==16 &&
              pickupAlpha(60,120)==16 && pickupAlpha(120,120)==127);
}

void Roster::pickupArrival(const ItemEvent &event)
{
    unsigned i=0;
    while (i<corpseLimit && corpses[i].remaining) ++i;
    if (i==corpseLimit) { ++spawnFull; return; }
    auto &game=session.game();
    const auto &rooms=game.environment().graph();
    const auto &p=event.position;
    const unsigned overlaps=local>=3 ? spawnRooms(rooms,p) : 0;
    auto &fx=corpses[i];
    fx.style=6;
    fx.arrival=event.item;
    fx.remaining=pickupSlotTicks;
    fx.duration=pickupFade(local,overlaps);
    game.pickupOpacity(event.item,0);
    session.effectAt(214,p);
    effects.pickupCloud(p,event.variant,session.sequence());
}

void Roster::appear(unsigned slot)
{
    auto &a=actors[slot];
    auto &world=session.game().environment();
    const bool player=slot<local;
    if (!player && !world.graph().viewMask(a.room)) return;
    unsigned type;
    if (rules.mode==7) {
        if (player) return;
        const unsigned level=session.game().map().number();
        if (level==9 || level==27) type=1;
        else if (storyAppearance(a.settings.post.character))
            type=world.collision().spawnClearance(a.feet,a.room)>=1 ? 3 : 0;
        else return;
    } else {
        const unsigned roll=session.sequence().next()%(player ? 3 : 5);
        const unsigned choice=local>=3 ? 0 : roll;
        const auto p=a.feet;
        const bool outdoor=choice>=3 && !world.collision().blocked(p,{p.x,p.y+1000,p.z},0xff9);
        type=spawnStyle(choice,choice ? world.collision().spawnClearance(p,a.room) : 0,outdoor);
    }
    unsigned i=0;
    while (i<corpseLimit && corpses[i].remaining) ++i;
    if (i==corpseLimit) { ++spawnFull; return; }
    auto &fx=corpses[i];
    fx.arrival=slot;
    fx.style=type;
    fx.remaining=fx.duration=spawnDuration(type);
    a.palette.opacity=float(spawnAlpha(type,0,fx.duration))/127.f;
    a.spawnWait=player ? 0 : spawnDelay(type,rules.mode);
    ++arrivals[type];
    session.effectAt(213,a.feet);
    emitSpawn(slot,type);
}

void Roster::emitSpawn(unsigned slot,unsigned type)
{
    const auto &a=actors[slot];
    auto &random=session.sequence();
    unsigned color=2;
    if (rules.mode!=7) {
        color=random.next()&3;
        constexpr unsigned colors[]={0,0,2,1,3};
        const unsigned team=a.settings.team;
        if ((rules.flags&1) && team && team<=4) color=colors[team];
    }
    auto add=[&](unsigned id,unsigned delay,unsigned duration,float height,unsigned initialAngle=0) {
        if (meshCount==spawnLimit) { ++meshDrops; return; }
        Point p=a.feet;
        p.y+=height;
        spawnMeshes[meshCount++]={p,a.room,uint16_t(id),-int(delay),duration,initialAngle,
                                  id==294 ? unsigned(random.next()%3) : 0u,delay};
    };
    switch (type) {
    case 0:
        add(304+color,0,90,1.2f);
        effects.ringClouds(a.feet,color,random);
        break;
    case 1: case 2:
        for (unsigned i=1;i<=3;++i) {
            add(294,18*i,102,0);
            // Only the first variant creates manual groups. The delay applies
            // to the column mesh, while the particle clock starts immediately.
            if (type==1) effects.planetCloud(a.feet,i==2,random);
        }
        break;
    case 3:
        for (unsigned i=0;i<4;++i) add(296+color,0,102,1.f,90*i);
        effects.sphereCloud(a.feet,color,random);
        break;
    case 4:
        for (unsigned i=0;i<3;++i) add(300+color,21*i,90,0);
        add(296+color,12,90,1.f);
        break;
    }
}

void Roster::advanceSpawns()
{
    unsigned live=0;
    for (unsigned i=0;i<meshCount;++i) {
        auto &piece=spawnMeshes[i];
        piece.age+=int(time.elapsed);
        if (piece.age<int(piece.duration)) spawnMeshes[live++]=piece;
    }
    meshCount=live;
    for (unsigned i=0;i<corpseLimit;++i) {
        auto &fx=corpses[i];
        if (!fx.remaining) continue;
        fx.remaining-=std::min(fx.remaining,unsigned(time.elapsed));
        if (fx.arrival==~0u) continue;
        if (fx.style==6) {
            const unsigned age=pickupSlotTicks-fx.remaining;
            if (age<fx.duration+time.elapsed)
                session.game().pickupOpacity(fx.arrival,pickupAlpha(age,fx.duration)/127.f);
            continue;
        }
        auto &a=actors[fx.arrival];
        a.spawnWait-=std::min(a.spawnWait,unsigned(time.elapsed));
        if (!a.active) { fx.remaining=0; a.spawnWait=0; }
        a.palette.opacity=float(spawnAlpha(fx.style,fx.duration-fx.remaining,fx.duration))/127.f;
        if (!fx.remaining) fx.arrival=~0u;
    }
    if (openingSpawns) {
        openingSpawns=false;
        for (unsigned i=0;i<local;++i) appear(i);
    }
}

bool Roster::leaveBody(unsigned slot)
{
    const auto &a=actors[slot];
    const auto &rooms=session.game().environment().graph();
    const bool release=slot>=local && rules.mode==7 && a.droppedAmmo;
    const bool visible=slot<local || rooms.viewMask(a.room);
    if (!visible && !release) return true;
    unsigned i=0;
    while (i<corpseLimit && corpses[i].remaining) ++i;
    if (i==corpseLimit && !release) { ++bodiesSkipped; return true; }
    // Use the final hand position even if the corpse is culled or the
    // corpse pool is full. A visible body shares this evaluation.
    Joint scratch[32];
    auto *joints=visible && i<corpseLimit ? corpses[i].joints : scratch;
    orient(slot);
    auto pose=a.pose;
    const auto *mesh=session.game().environment().model(a.model);
    if (!mesh || mesh->jointCount>32 || !pose.evaluate(*mesh,joints,mesh->jointCount)) return false;
    if (release) {
        if (*mesh->rigCount()<=10) return false;
        const auto &hand=joints[mesh->rig()[10].output].world.rows[3];
        if (!session.game().dropGun(equipment(slot).selected,a.droppedAmmo,
            {hand.x,hand.y,hand.z},a.feet,a.yaw,session.waypoint(slot))) return false;
    }
    if (!visible) return true;
    if (i==corpseLimit) { ++bodiesSkipped; return true; }
    auto &body=corpses[i];
    body.arrival=~0u;
    body.pose=pose;
    body.room=a.room;
    body.model=a.model;
    body.appearance=uint16_t((rules.cheats&0x2007)|(a.detached ? 0x2000 : 0));
    body.lighting=a.lighting;
    body.lighting.spawnColor={};
    const auto p=a.feet;
    const unsigned overlaps=local<3 ? spawnRooms(rooms,p) : 0;
    body.remaining=body.duration=fadeLength(local,overlaps);
    ++bodiesCreated;
    shortFades+=body.duration==60;
    return true;
}

void Roster::placeBodies(unsigned &placements)
{
    auto &world=session.game().environment();
    for (unsigned i=0;i<corpseLimit;++i) {
        auto &body=corpses[i];
        if (!body.remaining || body.arrival!=~0u) continue;
        const unsigned alpha=bodyAlpha(body.remaining,body.duration);
        if (!alpha) continue;
        body.palette.opacity=float(alpha)/127.f;
        const auto *mesh=world.model(body.model);
        Instance instance{mesh,{},nullptr,nullptr,{},mesh->jointCount,15,&body.pose};
        instance.sampled=body.joints;
        instance.appearance=body.appearance;
        instance.actor=&body.palette;
        instance.actorClips=body.clips;
        objects[placements++]={instance,body.model,&body.room,1,&body.lighting};
    }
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
    setSpawnSpeeds(slot);
    equipStart(slot);
    if (!player) rollBotSkill(slot);
    a.feet = start.view.feet;
    a.room = uint16_t(start.view.room);
    a.yaw = start.view.yaw;
    a.speed = a.vertical = 0;
    a.protectionTicks = a.spawnTicks(rules.mode);
    a.nextWaypoint = -1;
    a.stationaryTicks = a.deathClip = 0;
    a.lastSource = ~0u;
    a.falling = a.respawnPending = false;
    for (auto &dot:a.alignment) dot=0;
    a.seenBy=0;
    a.palette.visibleViews=15;
    a.stance=0;
    a.incomingId=0;
    if (player) for (unsigned j=0;j<count;++j) {
        actors[j].alignment[slot]=0;
        actors[j].seenBy&=~(1u<<slot);
    }
    a.painTicks=0;
    a.impact=0;
    a.action = {};
    a.pose = {};
    a.pose.current = {bank.get(a.initialMotion(rules,!player)),0,a.scale};
    a.pose.consumeTravel = true;
    a.detached=false;
    a.active = true;
    ++a.respawns;
    if (player) {
        ++actions.localRespawns;
        deathViews[slot]={};
        notify(slot,"",false);
        foreground.phase[slot]=0;
        foreground.fuse[slot]={};
        for (auto &pose:foreground.recoil[slot]) pose={};
        game.local().views[slot] = start.view;
        session.resetMovement(slot);
    } else if (!session.spawnBody(slot,a.feet)) return false;
    appear(slot);
    return true;
}

bool Roster::advanceLives()
{
    bool changed = false;
    for (unsigned i=0; i<count; ++i) {
        auto &a = actors[i];
        if (a.active || !a.deathClip) continue;
        auto &layer = a.pose.current;
        // Copy the pose at the Activate edge before another animation step.
        if (i>=local || !a.respawnPending)
            layer.advance(float(time.elapsed)/60,a.deathClip==599 ? 2.f : 1.f,false);
        const bool finished = layer.seconds>=layer.clip->duration();
        if (i>=local && finished && rules.mode==7) {
            if (!leaveBody(i)) return false;
            // Fixed guards stay dead. Only wave members release a spawn slot.
            if (a.wave>=0) {
                --waves[a.wave].alive;
                for (unsigned j=0;j<flying;++j)
                    if (flights[j].source==i) flights[j].source=~0u;
                a.wave=-1;
            }
            a.deathClip=0;
            continue;
        }
        if (i<local) advanceDeathView(i);
        if (rules.mode==7 || i==objective.escort || objective.outcome!=ObjectiveState::Playing)
            continue;
        if (i<local) {
            if (rules.mode==6 && !session.game().defenseCount()) continue;
            if (!a.respawnPending) {
                // playerTick reads the live Use binding at player offset 0x24.
                a.respawnPending = (session.input(i).pressed&session.profile(i).interact)!=0;
                if (a.respawnPending) ++respawnRequests;
                continue;
            }
        } else {
            if (!finished) continue;
            if (!leaveBody(i)) return false;
            if (rules.mode==6) {
                a.deathClip=0;
                for (unsigned j=0;j<flying;++j)
                    if (flights[j].source==i) flights[j].source=~0u;
                continue;
            }
        }
        if (i<local && !leaveBody(i)) return false;
        if (!respawn(i)) return false;
        changed = true;
    }
    if (changed) session.trackBodies();
    return true;
}
}
