#include "roster.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cfloat>
#include <new>

namespace tsx {
bool loadStoryCast(MatchSetup &setup,Participant *members,unsigned &count)
{
    const unsigned level=setup.number,difficulty=setup.rules.difficulty;
    for (auto &word:setup.inactiveSpeeds) word=0;
    static_assert(sizeof(StoryPost)==28);
    if (!members || !count || count>2 || difficulty>2) return false;
    char path[48];
    std::snprintf(path,sizeof path,"D:\\levels\\s%u.xen",level);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
    struct Header { char magic[4]; uint16_t level, size; } h;
    if (!f || std::fread(&h,sizeof h,1,f.get())!=1 || std::memcmp(h.magic,"XEN1",4) ||
        h.level!=level || !h.size || h.size>108-count) return false;
    for (unsigned i=0;i<h.size;++i) {
        StoryPost post;
        if (std::fread(&post,sizeof post,1,f.get())!=1 || post.ordinal!=i ||
            post.character>=80 || post.choice>32 || post.role>StoryPost::Pillar ||
            post.length>8 || (post.role==StoryPost::Patrol)!=(post.length!=0) ||
            post.difficulties>7 || post.awake>1) return false;
        if (!(post.difficulties&(1u<<difficulty))) {
            if (spawnClass(post.character,7,setup.rules.flags,level,true)<2)
                setup.inactiveSpeeds[i/32]|=1u<<(i%32);
            continue;
        }
        auto &p=members[count++];
        p={};
        p.post=post;
        p.team=2;
        p.character=post.character;
        p.startReference=post.start;
        p.startingChoice=post.choice;
        p.skill=difficulty+1;
    }
    return true;
}

bool Roster::loadWaves(unsigned level,unsigned difficulty)
{
    static_assert(sizeof(StoryWave::Record)==20);
    if (difficulty>2) return false;
    char path[48];
    std::snprintf(path,sizeof path,"D:\\levels\\s%u.xrw",level);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
    struct Header { char magic[4]; uint16_t level, size; } h;
    if (!f || std::fread(&h,sizeof h,1,f.get())!=1 || std::memcmp(h.magic,"XRW1",4) ||
        h.level!=level || h.size>128) return false;
    waves.reset(new(std::nothrow) StoryWave[h.size]{});
    if (!waves && h.size) return false;
    for (unsigned i=0;i<h.size;++i) {
        StoryWave::Record d;
        if (std::fread(&d,sizeof d,1,f.get())!=1 || d.character>=80 || d.choice>32 ||
            !d.difficulties || d.difficulties>7 || d.role>StoryPost::Pillar ||
            !d.total || !d.simultaneous || d.simultaneous>10 || !(d.delay>=0 && d.delay<3600) ||
            d.flags>7 || ((d.flags&2) && d.trigger==65535) ||
            (d.start==65535 && (!d.farDistance || d.nearDistance>d.farDistance))) return false;
        if (d.difficulties&(1u<<difficulty)) waves[waveCount++].data=d;
    }
    return true;
}

int Roster::waveStart(const StoryWave::Record &d)
{
    if (d.start!=65535) return d.start;
    // Relative placements search alternating offsets around a local player's
    // current waypoint, keeping the authored distance band and view cone.
    const unsigned player=local==2 && session.sequence().next()<=0x80000000u ? 1 : 0;
    const int center=session.waypoint(player);
    if (center<0) return -1;
    const auto &game=session.game();
    const auto &view=game.local().views[player];
    const auto facing=view.direction();
    const auto &map=game.map();
    const int size=int(map.waypointCount());
    for (int step=0;step<size/2;++step) {
        int index=center+((step&1) ? step : -step);
        if (index<0) index+=size;
        if (index>=size) index-=size;
        const auto &p=map.waypoint(index).position;
        float x=p.x-view.eye.x, y=p.y-view.eye.y, z=p.z-view.eye.z;
        float dist=x*x+y*y+z*z;
        if (dist<d.nearDistance*d.nearDistance || dist>d.farDistance*d.farDistance) continue;
        if (x*facing.x+y*facing.y+z*facing.z<0.96f*std::sqrt(dist)) continue;
        return index;
    }
    return -1;
}

bool Roster::advanceWaves()
{
    auto &game=session.game();
    const auto &map=game.map();
    unsigned occupied=0;
    for (unsigned i=fixedCount;i<count;++i) occupied+=actors[i].wave>=0;
    bool changed=false;
    for (unsigned i=0;i<waveCount;++i) {
        auto &w=waves[i];
        const auto &d=w.data;
        if (w.spawned>=d.total) continue;
        if (!w.activated) {
            for (unsigned j=0;j<local;++j) {
                if ((d.flags&4) && equipment(j).bag==~0u) continue;
                if ((d.flags&2) && session.waypoint(j)!=d.trigger) continue;
                w.activated=true;
                break;
            }
        }
        if (!w.activated || occupied>=10 || w.alive>=d.simultaneous) continue;
        if (w.spawned && (w.remaining-=time.elapsed/60.f)>0) continue;
        const int spot=waveStart(d);
        w.remaining=d.delay;
        if (spot<0) { ++missedSpawns; continue; }
        PlayerStart start{};
        if (!map.playerStart(game.environment(),spot,1.8f,0.1f,start)) return false;
        unsigned slot=fixedCount;
        while (slot<count && actors[slot].wave>=0) ++slot;
        if (slot==count) ++count;
        auto &a=actors[slot];
        a=Character{};
        a.wave=int(i);
        a.model=w.model;
        a.headModel=w.headModel;
        a.clipOffset=w.clipOffset;
        a.scale=w.scale;
        auto &settings=a.settings;
        settings.character=d.character;
        settings.post.character=uint8_t(w.original);
        settings.team=2;
        settings.skill=rules.difficulty+1;
        settings.startingChoice=d.choice;
        settings.post.role=d.role;
        settings.post.trigger=d.watch;
        settings.post.options=d.options;
        settings.post.awake=d.flags&1;
        // enemyCreateNPC calls chrNew. The wave spawn then assigns the
        // live movement limits and difficulty roll, just like a fixed post.
        setSpawnSpeeds(slot);
        setSpawnSpeeds(slot);
        rollBotSkill(slot);
        a.startPost();
        equipStart(slot);
        a.feet=start.view.feet;
        a.room=uint16_t(start.view.room);
        a.yaw=start.view.yaw;
        a.pose.current={bank.get(a.initialMotion(rules,true)),0,a.scale};
        a.pose.consumeTravel=true;
        if (!session.spawnBody(slot,a.feet)) return false;
        appear(slot);
        collectors[slot]={a.feet,&a.inventory,true,false,2};
        ++w.spawned;
        ++w.alive;
        ++occupied;
        changed=true;
    }
    if (occupied>wavePeak) wavePeak=occupied;
    if (game.mansionEncounter(occupied)) session.effect(43);
    if (changed) session.trackBodies();
    return true;
}

// enemyGunUpdate reads the third field in the weapon attack record.
static constexpr unsigned coverBurst(int weapon)
{
    constexpr uint8_t shots[]{2,6,6,1,6,6,15,6,1,3,15,1,1,1,1,1,1,1,1,6,2,10,1,2,2,1};
    return unsigned(weapon)<sizeof shots ? shots[weapon] : 0;
}
static_assert(coverBurst(-1)==0 && coverBurst(24)==2 && coverBurst(5)==6 &&
              coverBurst(21)==10 && coverBurst(26)==0);

bool Roster::storyEntrance(unsigned slot)
{
    using Phase=Character::Entrance;
    auto &a=actors[slot];
    const auto role=a.settings.post.role;
    const bool wall=role==StoryPost::WallRight || role==StoryPost::WallLeft;
    const unsigned outward=role==StoryPost::WallRight ? 457 : 455;
    auto inFront=[&]() {
        if (a.storyTarget>=local) return false;
        const auto &p=actors[a.storyTarget].feet;
        const float yaw=a.postYaw*0.01745329252f;
        return (p.x-a.postFeet.x)*std::sin(yaw)+(p.z-a.postFeet.z)*std::cos(yaw)>0;
    };
    auto beginClip=[&](unsigned id) {
        a.activeClip=uint16_t(id);
        a.incomingClip=0;
        a.pose.current={bank.get(id),0,a.scale};
        a.pose.incoming={};
        a.pose.blend=0;
        a.pose.consumeTravel=true;
    };
    auto &layer=a.pose.current;
    if (a.entrance==Phase::Waiting) {
        if (a.storyTarget>=local) {
            if (wall) beginClip(outward);
            else if (role==StoryPost::Pillar) beginClip(476);
            else return walk(slot,a.feet,false);
            return true;
        }
        const auto &gear=session.game().map().equipment(a.inventory.selected);
        const unsigned variant=(gear.actions[0].poseFlags&2) ? 1 : 0;
        if (wall) {
            if (inFront()) {
                a.entrance=Phase::Mobile;
                return true;
            }
            const auto &target=actors[a.storyTarget].feet;
            a.yaw=std::atan2(target.x-a.postFeet.x,target.z-a.postFeet.z)*57.29577951f;
            beginClip(outward);
        }
        else if (role==StoryPost::Pillar) {
            beginClip(475);
            ++transformations;
        } else if (role==StoryPost::Right) beginClip(447+variant);
        else beginClip((a.clipOffset ? 611 : 608)+variant);
        ++entrances;
        a.entrance=Phase::Moving;
    }
    const float dt=time.elapsed/60.f;
    if (a.entrance==Phase::Exposed) {
        if (a.storyTarget<local && a.action.target==a.storyTarget && a.coverShots) return true;
        a.coverShots=0;
        beginClip(outward+1);
        auto random=[&]() { return session.sequence().next()*0x1p-32f; };
        const float base=random()>0.25f ? 1.f : 2.f;
        a.coverDelay=base*(1.f+random());
        a.entrance=Phase::Returning;
        a.goal={};
    }
    if (a.entrance==Phase::Returning) a.coverDelay-=dt;
    if (!layer.clip) return false;
    const float previous=layer.seconds;
    const auto delta=layer.travel(dt,1,false);
    if (!applyTravel(slot,delta)) return false;
    if (wall && a.entrance==Phase::Moving && a.storyTarget<local &&
        layer.seconds>0.86f*layer.clip->duration()) {
        // Preserve the outward clip's firing window across multi-tick updates.
        if (!a.coverShots && previous<=.86f*layer.clip->duration()) {
            a.coverShots=coverBurst(session.game().map().equipment(equipment(slot).selected).primary);
            if (a.coverShots) ++wallBursts;
        }
        if (a.coverShots) a.goal={Destination::Actor,a.storyTarget};
    }
    if (layer.seconds<layer.clip->duration()) return true;
    if (a.entrance==Phase::Returning) {
        if (a.coverDelay>0) return true;
        ++returnsToCover;
        session.effect(138);
        a.yaw=a.postYaw;
        a.entrance=Phase::Waiting;
        beginClip(outward);
        return true;
    }
    if (wall && a.storyTarget<local && !inFront()) {
        const auto &p=actors[a.storyTarget].feet;
        const float x=p.x-a.feet.x,y=p.y-a.feet.y,z=p.z-a.feet.z;
        if (session.sequence().next()*0x1p-32f<0.8f || x*x+y*y+z*z>36) {
            a.entrance=Phase::Exposed;
            if (a.coverShots) a.goal={Destination::Actor,a.storyTarget};
            return true;
        }
    }
    a.coverShots=0;
    a.entrance=Phase::Mobile;
    return true;
}

namespace {
constexpr bool listens(bool awake,StoryPost::Role role,unsigned options)
{
    return !(options&2) && (!awake || role==StoryPost::Patrol);
}
constexpr bool nearby(Point delta)
{
    return delta.x*delta.x+delta.y*delta.y+delta.z*delta.z<36.f;
}
static_assert(listens(false,StoryPost::Sentry,0) && listens(true,StoryPost::Patrol,0) &&
              !listens(true,StoryPost::Pursue,0) && !listens(false,StoryPost::Patrol,2));
static_assert(nearby({3,4,0}) && !nearby({0,6,0}));
}

namespace {
constexpr bool callOnAttack(bool attacking,unsigned quietTicks)
{
    return !attacking && quietTicks>5*60;
}
static_assert(!callOnAttack(false,300) && callOnAttack(false,301) && !callOnAttack(true,301));

struct StoryChoice {
    unsigned index=~0u;
    float distance=FLT_MAX;
    bool carrier=false;

    constexpr void consider(unsigned player,Point from,Point to,bool active,bool carrying) {
        if (!active || carrier) return;
        const float x=to.x-from.x,y=to.y-from.y,z=to.z-from.z;
        const float square=x*x+y*y+z*z;
        if (carrying || square<distance) {
            index=player;
            distance=square;
            carrier=carrying;
        }
    }
};
constexpr bool checkStoryChoice()
{
    StoryChoice c;
    c.consider(0,{},{0,0,1},false,true);
    if (c.index!=~0u) return false;
    c.consider(0,{},{0,5,0},true,false);
    c.consider(1,{},{3,0,4},true,false);
    if (c.index!=0) return false;
    c.consider(1,{},{0,0,3},true,false);
    if (c.index!=1) return false;
    c.consider(0,{},{0,0,9},true,true);
    c.consider(1,{},{0,0,1},true,true);
    return c.index==0 && c.carrier;
}
static_assert(checkStoryChoice());
}

// suggestTarget resolves only a first-player proposal on hit or reselection.
// A warning passes the caller's chosen player through unchanged.
unsigned Roster::storySuggestion(unsigned slot,unsigned proposed)
{
    if (proposed || local<2) return proposed;
    StoryChoice choice;
    for (unsigned i=0;i<local;++i)
        choice.consider(i,actors[slot].feet,actors[i].feet,actors[i].active,equipment(i).bag!=~0u);
    if (choice.index>=local) return proposed;
    if (choice.carrier) ++carrierPicks;
    else ++nearestPicks;
    if (choice.index!=proposed) ++retargets;
    return choice.index;
}

void Roster::informOthers(unsigned slot)
{
    const auto &source=actors[slot];
    const auto &rooms=session.game().environment().graph();
    Point eye=source.feet;
    eye.y+=1.6f;
    ++warnings;
    for (unsigned i=local;i<count;++i) {
        auto &other=actors[i];
        const auto &post=other.settings.post;
        const bool onRoute=post.role==StoryPost::Patrol && other.storyTarget>=local;
        if (i==slot || !other.active || (other.alerted && !onRoute) ||
            !listens(post.awake,post.role,post.options)) continue;
        const Point delta{other.feet.x-source.feet.x,other.feet.y-source.feet.y,
                          other.feet.z-source.feet.z};
        if (nearby(delta)) ++heardNear;
        else if (rooms.follow(source.room,eye,delta)==other.room) ++heardRoom;
        else continue;
        // A warning can arrive before this guard's first decision.
        if (other.entrance==Character::Entrance::Waiting) {
            other.postFeet=other.feet;
            other.postYaw=other.yaw;
        }
        other.dormant=other.returningToDuty=false;
        other.storyTarget=source.storyTarget;
        other.alerted=true;
        ++other.choices;
        const auto &caller=source.settings.post;
        session.guardCall(source.settings.character,caller.ordinaryGuard(),source.feet);
    }
}

namespace {
constexpr float hearingSquare(unsigned kind)
{
    return !kind || kind>16 ? 0.f : kind<=6 ? 9.f : 36.f;
}
constexpr float sightCosine(unsigned character)
{
    return character>=69 && character<=72 ? .25f :
           character>=79 || storyAppearance(character) ? 0.f : .5f;
}
constexpr bool inCone(float forward,float square,float cosine)
{
    return forward>0 && forward*forward>square*cosine*cosine;
}
static_assert(hearingSquare(0)==0 && hearingSquare(6)==9 && hearingSquare(7)==36 &&
              hearingSquare(16)==36 && hearingSquare(17)==0);
static_assert(!inCone(1,4,sightCosine(1)) && inCone(1,4,sightCosine(69)) &&
              !inCone(-1,1,sightCosine(40)) && inCone(.1f,1,sightCosine(79)));
}

void Roster::recordNoise(unsigned source,unsigned kind,Point point)
{
    if (rules.mode!=7 || source>=local) return;
    auto &n=noise[source];
    n.point=point;
    n.kind=kind;
}

// enemyFiredAt tests the target's recent right-hand trigger and horizontal
// facing against the full three-dimensional separation.
static constexpr bool incomingFire(bool armed,unsigned age,float square,float forward)
{
    return armed && age<10 && square>25 && forward>0 && forward*forward>.996f*.996f*square;
}
static_assert(incomingFire(true,9,36,6) && !incomingFire(true,10,36,6) &&
              !incomingFire(true,0,25,5) && !incomingFire(true,0,36,-6) &&
              !incomingFire(true,0,36,5.9f) && !incomingFire(false,0,36,6));

static constexpr bool crateWindow(unsigned clip,float seconds)
{
    return clip==477 ? seconds>.7f && seconds<2.6f :
           clip==478 && seconds>.5f && seconds<1.5f;
}
static_assert(!crateWindow(477,.7f) && crateWindow(477,2.f) && !crateWindow(477,2.6f) &&
              !crateWindow(478,.5f) && crateWindow(478,.6f) && !crateWindow(478,1.5f));

// aiTickBefore reserves every fourth update for dormant characters.
// Only the selected tracking guard may act on a failed sight check.
// This consumes the normal story sight query, at most once per update.
void Roster::selectStoryObservers()
{
    coopObserver=sleeperObserver=~0u;
    coopPhase=(coopPhase+1)%4;
    if (coopPhase==1) {
        for (unsigned i=local;i<count;++i) {
            if (sleeperCursor<local || sleeperCursor>=count) sleeperCursor=local;
            const auto slot=sleeperCursor++;
            const auto &a=actors[slot];
            if (!a.active || a.spawnWait || !a.dormant) continue;
            sleeperObserver=slot;
            break;
        }
        return;
    }
    if (local!=2) return;
    for (unsigned i=local;i<count;++i) {
        if (coopCursor<local || coopCursor>=count) coopCursor=local;
        const auto slot=coopCursor++;
        const auto &a=actors[slot];
        if (!a.active || a.spawnWait || a.storyTarget>=local || !actors[a.storyTarget].active) continue;
        coopObserver=slot;
        return;
    }
}

static constexpr bool fixedGuard(StoryPost::Role role)
{
    return role==StoryPost::Crouch || role==StoryPost::Window || role==StoryPost::Sentry;
}
static_assert(fixedGuard(StoryPost::Sentry) && fixedGuard(StoryPost::Window) &&
              fixedGuard(StoryPost::Crouch) && !fixedGuard(StoryPost::WallLeft) &&
              !fixedGuard(StoryPost::Patrol) && !fixedGuard(StoryPost::Pursue));

static constexpr unsigned coopTarget(unsigned current,bool visible,bool partnerActive)
{
    return current<2 && !visible && partnerActive ? 1u-current : current;
}
static_assert(coopTarget(0,false,true)==1 && coopTarget(1,false,true)==0 &&
              coopTarget(1,true,true)==1 && coopTarget(0,false,false)==0 &&
              coopTarget(~0u,false,true)==~0u);

void Roster::updateSentry(Character &a)
{
    using Phase=Character::Cover;
    auto roll=[&]() { return float(session.sequence().next())*0x1p-32f; };
    // enemySnipe1 leaves one request pending until the right hand consumes it.
    a.coverDelay-=time.elapsed/60.f;
    if (a.cover==Phase::Idle || (a.cover==Phase::Firing && !a.coverShots)) {
        a.coverDelay=(a.cover==Phase::Idle ? .5f : 1.f)+2*roll();
        a.cover=Phase::Ready;
        a.coverShots=0;
    } else if (a.cover==Phase::Ready && a.coverDelay<0) {
        a.cover=Phase::Firing;
        a.coverDelay=0;
        a.coverShots=1;
        ++sentryRequests;
    }
}

void Roster::updateCover(unsigned slot,bool visible)
{
    if (actors[slot].settings.post.role==StoryPost::Sentry)
        return updateSentry(actors[slot]);
    using Phase=Character::Cover;
    auto &a=actors[slot];
    const bool window=a.settings.post.role==StoryPost::Window;
    const auto &player=actors[a.storyTarget];
    const float x=a.feet.x-player.feet.x,y=a.feet.y-player.feet.y,z=a.feet.z-player.feet.z;
    const float square=x*x+y*y+z*z;
    auto roll=[&]() { return float(session.sequence().next())*0x1p-32f; };
    auto firedAt=[&]() {
        const float yaw=player.yaw*.01745329252f;
        return incomingFire(player.action.selected!=0,player.action.age[0],square,
                            x*std::sin(yaw)+z*std::cos(yaw));
    };
    auto enter=[&](Phase phase,float delay) {
        a.cover=phase;
        a.coverDelay=delay;
        a.coverShots=0;
    };
    if (!window && square<20) {
        enter(Phase::Pursue,0);
        return;
    }
    a.holdPost=true;
    if (!time.elapsed) return;
    a.coverDelay-=time.elapsed/60.f;
    if (a.cover==Phase::Idle) {
        enter(window ? Phase::Ready : Phase::Down,.5f+2*roll());
        return;
    }
    if (a.cover==Phase::Throw) {
        const auto &layer=a.pose.current;
        if (layer.clip==bank.get(a.postClip) && layer.seconds>=layer.clip->duration())
            enter(Phase::Down,3+3*roll());
        return;
    }
    const bool allowCrate=!window && !(a.settings.post.options&8);
    auto startCrate=[&]() {
        enter(Phase::Crate,0);
        a.postClip=stanceFlags[equipment(slot).selected]&2 ? 478 : 477;
        ++crateStarts;
    };
    if (allowCrate && (a.cover==Phase::Crate || (square<65 && a.movementId))) {
        if (a.cover!=Phase::Crate) {
            startCrate();
            return;
        }
        const auto *clip=bank.get(a.postClip);
        if (a.pose.current.clip!=clip) return;
        const float t=a.pose.current.seconds;
        if (t>=clip->duration()) enter(Phase::Ready,.2f+.01f*roll());
        else if (!a.coverShots && crateWindow(a.postClip,t)) {
            a.coverShots=coverBurst(session.game().map().equipment(equipment(slot).selected).primary);
            if (a.coverShots) ++crateBursts;
        }
        return;
    }
    const bool duck=window && a.cover!=Phase::Down && roll()<.05f && firedAt();
    if (duck) {
        ++ducks;
        enter(Phase::Down,1+2*roll());
        return;
    }
    if (a.cover==Phase::Down) {
        if (a.coverDelay<0 && (window || !firedAt()))
            enter(Phase::Ready,.2f+(window ? .5f : .01f)*roll());
        return;
    }
    if (a.cover==Phase::Ready) {
        if (a.coverDelay>=0) return;
        // enemyAmbushCrouch checks the throw before the direct sight gate.
        if (!window && !(a.settings.post.options&4) && square>100 && roll()<.2f) {
            enter(Phase::Throw,0);
            a.postClip=459;
            a.grenadeReleased=false;
            ++grenadeStarts;
            return;
        }
        if (!visible) return;
        const auto shots=coverBurst(session.game().map().equipment(equipment(slot).selected).primary);
        if (!shots) return;
        enter(Phase::Firing,window ? 0.f : .2f+.01f*roll());
        a.coverShots=shots;
        if (window) ++windowBursts;
        else ++crouchBursts;
        return;
    }
    if (a.coverShots && visible) return;
    if (a.coverDelay>=0) return;
    if (window) {
        const bool lower=roll()<.1f;
        enter(lower ? Phase::Down : Phase::Ready,1+2*roll());
    } else {
        const double choice=roll();
        if (choice<.3) enter(Phase::Ready,.1f);
        else if (choice<.7 && allowCrate) startCrate();
        else enter(Phase::Down,.5f+2*roll());
    }
}

// enemySleep accepts any camera. aiTickBefore also tests a single
// dormant character against the first player's head every fourth tick.
bool Roster::wakePost(unsigned slot)
{
    auto &a=actors[slot];
    if (a.palette.visibleViews) ++wakeViews;
    else {
        if (slot!=sleeperObserver || !actors[0].active) return false;
        auto eye=a.feet;
        eye.y+=1.6f;
        auto &game=session.game();
        auto target=game.local().views[0].eye;
        target.y-=.2f;
        ++sleepChecks;
        if (game.environment().collision().blocked(eye,target,0x70)) return false;
        ++wakeRays;
    }
    a.dormant=false;
    a.dutyTicks=0;
    // enemyFromSleepToAwake resumes crouch cover directly. Its Ready
    // phase still checks sight before ordinary fire. Wall entrances keep
    // their separate waypoint/proximity trigger.
    if (a.settings.post.role==StoryPost::Crouch) {
        const unsigned seat=storySuggestion(slot,0);
        if (seat<local && actors[seat].active) {
            a.storyTarget=seat;
            a.alerted=true;
            a.returningToDuty=false;
            ++a.choices;
        }
    }
    return true;
}

// lvGetOverseerState and lvGetOverseerBackSleepTime. The clock measures
// time in the active state, not consecutive ticks outside the camera.
static constexpr unsigned sleepAfter(unsigned level)
{
    return level==2 ? 90 : level==23 ? 360 : 0;
}
static constexpr bool canSleep(unsigned level,unsigned ticks,StoryPost::Role role,
                               bool onCamera,bool seesTarget)
{
    const auto limit=sleepAfter(level);
    return limit && ticks>limit && !onCamera && !seesTarget &&
           role!=StoryPost::Sentry && role!=StoryPost::Pillar;
}
static_assert(!canSleep(2,90,StoryPost::Pursue,false,false) &&
              canSleep(2,91,StoryPost::Pursue,false,false) &&
              !canSleep(23,360,StoryPost::Window,false,false) &&
              canSleep(23,361,StoryPost::Window,false,false) &&
              !canSleep(2,91,StoryPost::Sentry,false,false) &&
              !canSleep(2,91,StoryPost::Crouch,true,false) &&
              !canSleep(23,361,StoryPost::Patrol,false,true) &&
              !canSleep(24,1000,StoryPost::Pursue,false,false));

void Roster::storyDecision(unsigned slot)
{
    using Phase=Character::Entrance;
    auto &a=actors[slot];
    const auto &post=a.settings.post;
    auto &game=session.game();
    a.quietTicks+=time.elapsed;
    const bool ambush=post.role==StoryPost::Left || post.role==StoryPost::Right ||
                      post.role==StoryPost::WallLeft || post.role==StoryPost::WallRight;
    if (a.entrance==Phase::Waiting && !a.alerted) {
        a.postFeet=a.feet;
        a.postYaw=a.yaw;
    }
    if (!ambush && post.role!=StoryPost::Pillar) a.entrance=Phase::Mobile;
    if (a.dormant && !wakePost(slot)) {
        a.goal={};
        return;
    }
    if (a.alerted || post.awake) a.dutyTicks+=time.elapsed;
    if (a.storyTarget<local && !actors[a.storyTarget].active) {
        const unsigned next=storySuggestion(slot,0);
        a.storyTarget=next<local && actors[next].active ? next : ~0u;
        if (a.storyTarget<local) ++a.choices;
    }
    if (a.entrance!=Phase::Mobile && a.entrance!=Phase::Waiting) {
        if (a.entrance==Phase::Exposed && a.storyTarget<local)
            a.goal={Destination::Actor,a.storyTarget};
        else a.goal={};
        return;
    }
    Point eye=a.feet;
    eye.y+=1.5f;
    unsigned selected=~0u;
    float nearest=FLT_MAX;
    const bool tracking=a.storyTarget<local;
    const bool guard=fixedGuard(post.role);
    const bool checkPartner=local==2 && tracking && slot==coopObserver && guard &&
                            a.cover!=Character::Cover::Pursue;
    const bool alerted=a.hits || tracking;
    bool byTrigger=false;
    const bool sensing=!tracking && !a.alerted && (!post.awake || a.returningToDuty) && !ambush &&
                        post.role!=StoryPost::Pillar;
    const float yaw=a.yaw*0.01745329252f;
    const float facingX=sensing ? std::sin(yaw) : 0.f;
    const float facingZ=sensing ? std::cos(yaw) : 0.f;
    unsigned closePlayer=~0u;
    float closest=4.f;
    for (unsigned i=0;i<local;++i) {
        if (!actors[i].active || (tracking && i!=a.storyTarget)) continue;
        const Point player=game.local().views[i].eye;
        const float x=player.x-eye.x,y=player.y-eye.y,z=player.z-eye.z;
        const float square=x*x+y*y+z*z;
        if (post.role==StoryPost::Pillar && a.entrance==Phase::Waiting) {
            if (square<=100.f) { selected=i; break; }
            continue;
        }
        const bool triggered=post.trigger!=65535 && session.waypoint(i)==post.trigger;
        if (!alerted && ambush && !triggered && square>=16.f) continue;
        if (sensing && !triggered) {
            const auto &feet=actors[i].feet;
            const float dx=feet.x-a.feet.x,dy=feet.y-a.feet.y,dz=feet.z-a.feet.z;
            const float distance=dx*dx+dy*dy+dz*dz;
            if (distance<closest) { closest=distance; closePlayer=i; }
            if (!a.returningToDuty &&
                !inCone(dx*facingX+dz*facingZ,distance,sightCosine(post.character))) continue;
        }
        if (square>=nearest) continue;
        if ((checkPartner || !triggered) && !(ambush && square<16.f) &&
            game.environment().collision().blocked(eye,player,56)) continue;
        nearest=square;
        selected=i;
        byTrigger=triggered;
    }
    if (tracking && a.entrance==Phase::Mobile && !a.scriptedPose() &&
        canSleep(game.map().number(),a.dutyTicks,post.role,a.palette.visibleViews!=0,selected<local)) {
        a.dormant=a.returningToDuty=true;
        a.alerted=a.attacking=false;
        a.dutyTicks=a.coverShots=0;
        a.storyTarget=a.action.target=~0u;
        a.cover=Character::Cover::Idle;
        a.goal={};
        a.holdPost=true;
        ++sleepReturns;
        return;
    }
    // checkCoopTarget changes the tracked player once per failed check,
    // even if both are hidden. Do not credit sight of the new player.
    if (checkPartner) {
        ++coopChecks;
        const auto next=coopTarget(a.storyTarget,selected<local,actors[1u-a.storyTarget].active);
        if (next!=a.storyTarget) {
            a.storyTarget=next;
            ++a.choices;
            ++coopSwitches;
        }
    }
    // awareOfTarget checks sight, then projectile noise, then proximity.
    if (sensing && selected<local && !byTrigger) ++sawPlayer;
    if (sensing && selected>=local && !(post.options&1)) {
        for (unsigned i=0;i<local;++i) {
            const auto &n=noise[i];
            if (!actors[i].active || !n.kind || time.level-n.fired>36) continue;
            const float dx=n.point.x-a.feet.x,dy=n.point.y-a.feet.y,dz=n.point.z-a.feet.z;
            if (dx*dx+dy*dy+dz*dz>=hearingSquare(n.kind)) continue;
            ++heardShot;
            selected=i;
            break;
        }
    }
    if (sensing && selected>=local && closePlayer<local) {
        ++sensedClose;
        selected=closePlayer;
    }
    if (selected<local) {
        if (a.storyTarget!=selected) ++a.choices;
        a.storyTarget=selected;
        a.returningToDuty=false;
        if (!a.alerted) {
            a.triggered=byTrigger;
            a.alerted=true;
            if (!post.awake) informOthers(slot);
        }
    }
    a.holdPost=false;
    if (a.entrance!=Phase::Mobile) {
        a.goal={};
        return;
    }
    if (guard && a.storyTarget>=local) {
        a.cover=Character::Cover::Idle;
        a.coverShots=0;
    }
    if (guard && a.storyTarget<local && a.cover!=Character::Cover::Pursue)
        updateCover(slot,selected==a.storyTarget);
    const bool attacking=a.storyTarget<local &&
        (post.role==StoryPost::Pursue || post.role==StoryPost::Patrol || a.cover==Character::Cover::Pursue);
    if (attacking && callOnAttack(a.attacking,a.quietTicks)) {
        session.guardCall(a.settings.character,post.ordinaryGuard(),a.feet);
        ++attackCalls;
    }
    a.attacking=attacking;
    if (a.storyTarget<local) {
        a.holdPost=a.guarding() || nearest<4.f;
        a.goal={Destination::Actor,a.storyTarget};
        return;
    }
    if (post.length) {
        a.patrolled=true;
        if (session.waypoint(slot)==post.route[a.patrolStep])
            a.patrolStep=(a.patrolStep+1)%post.length;
        a.goal={Destination::Waypoint,post.route[a.patrolStep],{},false};
    } else a.goal={};
}
}
