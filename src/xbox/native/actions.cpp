#include "roster.h"
#include <algorithm>
#include <cmath>

namespace tsx {
namespace {
// gunReloadCore transfers only the missing rounds from the shared
// reserve. The right magazine gets first claim on a simultaneous refill.
constexpr bool loadMagazine(unsigned &rounds,unsigned &reserve,unsigned capacity)
{
    if (rounds>=capacity || !reserve) return false;
    const unsigned transfer=std::min(capacity-rounds,reserve);
    rounds+=transfer;
    reserve-=transfer;
    return true;
}
static_assert([] {
    unsigned right=3,left=2,reserve=12;
    if (!loadMagazine(right,reserve,10) || right!=10 || reserve!=5) return false;
    if (loadMagazine(right,reserve,10) || reserve!=5) return false;
    if (!loadMagazine(left,reserve,10) || left!=7 || reserve) return false;
    return !loadMagazine(left,reserve,10) && right+left+reserve==17;
}());

// gunTick visits the right hand before advancing the left cooldown.
// Resolve both chances in that order. Once a shot is accepted, the other
// hand sees its cooldown reset and cannot fire on the same tick.
constexpr unsigned pairedTrigger(unsigned rightAge,unsigned leftBefore,unsigned leftAge,
                                 bool rightReady,bool leftReady,bool rightLoaded,bool leftLoaded,
                                 unsigned interval,unsigned gap)
{
    const bool left=leftReady && leftLoaded;
    if (rightReady && (!left || (rightLoaded && rightAge>=leftBefore)) &&
        rightAge>=interval && leftBefore>=gap) return 0;
    if (left && (!rightReady || !rightLoaded || leftAge>rightAge) &&
        leftAge>=interval && rightAge>=gap) return 1;
    return 2;
}
static_assert([] {
    // The left hand can see the new right age. The right hand cannot
    // borrow the left hand's upcoming tick, including on a dry press.
    for (unsigned gap=1;gap<=20;++gap) {
        if (pairedTrigger(80,gap-1,gap,true,true,true,true,20,gap)!=2 ||
            pairedTrigger(80,gap,gap+1,true,true,true,true,20,gap)!=0 ||
            pairedTrigger(gap,gap+79,gap+80,true,true,true,true,20,gap)!=1 ||
            pairedTrigger(80,gap-1,gap,true,true,false,false,20,gap)!=2) return false;
    }
    // Walk a continuous primary burst through both hand updates for
    // the full range of paired press and repeat intervals.
    for (unsigned interval=2;interval<=40;++interval) {
        const unsigned gap=interval/2;
        unsigned ages[2]={80,80};
        for (unsigned tick=0;tick<=2*gap+1;++tick) {
            const unsigned before=ages[1];
            ++ages[0];
            ++ages[1];
            const unsigned hand=pairedTrigger(ages[0],before,ages[1],true,true,true,true,interval,gap);
            const unsigned expected=tick==0 || tick==2*gap+1 ? 0 : tick==gap ? 1 : 2;
            if (hand!=expected) return false;
            if (hand<2) ages[hand]=0;
        }
    }
    return pairedTrigger(20,20,21,true,true,true,true,20,10)==0 &&
           pairedTrigger(19,19,20,true,true,true,true,20,10)==1 &&
           pairedTrigger(30,24,25,true,true,false,true,20,10)==1 &&
           pairedTrigger(30,24,25,true,false,false,false,20,10)==0 &&
           pairedTrigger(30,24,25,false,true,true,false,20,10)==2;
}());

// A reserve-fed weapon with some, but insufficient, rounds clicks
// without moving the slide. gunPlayerFire also cancels the pending
// cycle even when the click sound is still on cooldown.
constexpr bool reserveClick(unsigned &age,bool &needsCycle)
{
    needsCycle=false;
    if (age<6) return false;
    age=0;
    return true;
}
static_assert([] {
    bool cycle=true;
    unsigned age=5;
    if (reserveClick(age,cycle) || cycle || age!=5) return false;
    ++age;
    cycle=true;
    return reserveClick(age,cycle) && !cycle && !age && !reserveClick(age,cycle);
}());

// gunPlayerFire only requests a magazine refill on a new trigger
// press. A repeat attempt with the same empty magazine is a dry shot.
constexpr bool pressRefill(bool pressed,unsigned age,unsigned minimum,
                           unsigned loaded,unsigned reserve,unsigned cost)
{
    return pressed && age>=minimum && loaded<cost && reserve>=cost;
}
static_assert([] {
    HandRecoil hand{};
    hand.advanceShot();
    if (hand.shotAge!=-1 || hand.guarded(15)) return false;
    hand.shotAge=0;
    for (unsigned age=0;age<=21;++age) {
        if (hand.guarded(20)!=(age<=20)) return false;
        hand.advanceShot();
    }
    return !pressRefill(false,60,8,0,30,1) && !pressRefill(true,7,8,0,30,1) &&
           pressRefill(true,8,8,0,30,1) && !pressRefill(true,30,30,9,9,10) &&
           pressRefill(true,30,30,9,10,10) && !pressRefill(true,30,30,10,10,10);
}());

static_assert([] {
    for (int id=0;id<=25;++id) {
        ReloadMotion motion{};
        if (motion.resetsMechanism(id)) return false;
        motion.duration=id==24 ? 1380 : id==8 ? 800 : 840;
        for (;motion.elapsed<motion.duration;motion.elapsed+=20) {
            const unsigned tick=motion.elapsed/20+1;
            const bool reset=id==24 ? tick==6 || tick==16 : tick==(id==8 ? 20u : 21u);
            if (motion.resetsMechanism(id)!=reset) return false;
        }
        HandRecoil hands[2]{};
        for (auto &r:hands) {
            r.lever[0]=r.lever[1]=90;
            r.shotAge=34;
            r.spent=5;
            r.pumpPending=true;
            r.pitch=-3;
            r.spinSpeed=7;
        }
        hands[1].resetReload(id,3);
        const auto &r=hands[1];
        if (r.lever[0] || r.lever[1] || r.shotAge!=-1 || r.guarded(60) ||
            r.spent || r.pumpPending || r.pitch!=-3 || hands[0].spent!=5 ||
            hands[0].lever[0]!=90 || hands[0].shotAge!=34) return false;
        if (id==11 || id==13) {
            if (r.spinSpeed || r.drum!=(4|512|256)) return false;
        } else if (r.spinSpeed!=7 || r.drum) return false;
    }
    return true;
}());

// Sample the shot, first travel and return independently for each axis.
static_assert([] {
    ActionRule rule{};
    rule.driftDecay=1;
    for (unsigned i=0;i<=4;++i) {
        HandRecoil hand{};
        RecoilPose pose{};
        const float x=.25f*i;
        hand.startDrift(.5f,{x,1.f-x,.5f});
        pose.sample(hand,rule);
        if (pose.drift.x || pose.drift.y || pose.drift.z) return false;
        hand.recover(rule);
        pose.sample(hand,rule);
        if (pose.drift.x!=(x-.5f)*.9f || pose.drift.y!=-pose.drift.x ||
            pose.drift.z!=.175f*.9f) return false;
        hand.startDrift(0,{x,x,x});
        hand.recover(rule);
        pose.sample(hand,rule);
        if (pose.drift.x || pose.drift.y || pose.drift.z) return false;
    }
    return true;
}());

// A delayed shot changes translation immediately. Its lift is first
// read on the following tick. Recovery cannot mutate a sampled pose.
static_assert([] {
    ActionRule rule{};
    rule.recovery=1;
    rule.vibration=.25f;
    HandRecoil hand{};
    RecoilPose pose{};
    pose.sample(hand,rule);
    hand.kick=.25f;
    hand.pitch=-20;
    hand.vibration=hand.motor=1;
    if (pose.kick || pose.pitch || pose.shake || pose.motor) return false;
    pose.translation(hand,rule);
    hand.recover(rule);
    if (pose.pitch || pose.kick!=.25f || pose.shake!=.25f || pose.motor!=1) return false;
    pose.sample(hand,rule);
    hand.recover(rule);
    return pose.pitch==-18 && pose.kick==.225f && !pose.shake && !pose.motor;
}());

// An ordinary shot changes the next pose. A delayed discharge precedes
// the mechanism update. Neither hand can change the other's stored pose.
static_assert([] {
    HandRecoil hand[2]{};
    RecoilPose pose[2]{};
    pose[0].mechanism(hand[0]);
    hand[0].slide=-.25f;
    hand[0].lever[1]=15;
    hand[1].slide=-.125f;
    hand[1].spin=90;
    hand[1].slide*=.5f;
    pose[1].mechanism(hand[1]);
    if (pose[0].slide || pose[0].lever[1] || pose[1].slide!=-.0625f) return false;
    hand[0].slide*=.75f;
    pose[0].mechanism(hand[0]);
    hand[0]=hand[1]={};
    if (pose[0].slide!=-.1875f || pose[0].lever[1]!=15 || pose[1].spin!=90) return false;
    pose[0].mechanism(hand[0]);
    return !pose[0].slide && !pose[0].lever[1] && pose[1].slide==-.0625f;
}());

// Check the actual single-precision simulation clock including the
// transition tick. No input can release TNT before ignition finishes.
static_assert([] {
    for (unsigned release=0;release<=128;++release) {
        TntFuse f{TntFuse::Strike};
        ReloadMotion pose{};
        for (unsigned t=1;t<=127;++t) {
            const auto event=f.advance(pose,t<release,t==release,true);
            if (t==12) { if (event!=TntFuse::Scratch) return false; }
            else if (t==24) { if (event!=TntFuse::Ignite) return false; }
            else if (t==127 || (t>24 && t>=release)) {
                if (event!=(t==127 ? TntFuse::Expire : TntFuse::Throw)) return false;
                break;
            } else if (event!=TntFuse::None) return false;
        }
        if (f.phase!=TntFuse::Stow) return false;
        for (unsigned t=1;t<=45;++t) {
            f.advance(pose,false,false,true);
            if (f.phase!=(t<24 ? TntFuse::Stow : t<45 ? TntFuse::Raise : TntFuse::Idle)) return false;
        }
    }
    return true;
}());

// playerFireShots (0x28ef84). TNT has its own states 18 and 19.
constexpr bool throwRecovery(int weapon)
{
    return (weapon>=14 && weapon<=17) || weapon==25;
}
static_assert([] {
    WeaponChange change{WeaponChange::Stow};
    for (unsigned t=1;t<=24;++t)
        if (change.stowed()!=(t==24) || change.depth!=1) return false;
    return throwRecovery(14) && throwRecovery(15) && throwRecovery(16) &&
           throwRecovery(17) && throwRecovery(25) && !throwRecovery(18) && !throwRecovery(13);
}());

constexpr float radians = 0.01745329252f;
// gunUpdate chooses a new independent swing at the upward half crossing.
static constexpr bool risingHalf(float previous,float current)
{
    return previous<.5f && current>=.5f;
}
static_assert([] {
    RecoilPose p{};
    p.amplitude=4;
    p.sway(1,0);
    if (p.roll!=0) return false;
    p.sway(1,1);
    if (p.roll!=-4) return false;
    p.sway(.5f,1);
    return p.roll==-2 && risingHalf(.49f,.5f) && !risingHalf(.5f,.6f) &&
           !risingHalf(.6f,.4f);
}());
constexpr Point minus(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
constexpr Point add(Point a, Point v, float t) { return {a.x+t*v.x,a.y+t*v.y,a.z+t*v.z}; }
constexpr float length2(Point a) { return a.x*a.x+a.y*a.y+a.z*a.z; }
float unit(Random &rng) { return float(rng.next())*0x1p-32f; }

constexpr unsigned fullVolley(unsigned kind)
{
    return kind==4 ? 6 : kind==9 ? 3 : 1;
}
constexpr unsigned volleyCount(bool player,bool splitter,unsigned kind)
{
    if (player) return fullVolley(kind);
    return !splitter && kind==4 ? 3 : 1;
}
constexpr float aimError(bool story,StoryPost::Role role,float recovery)
{
    const float error=.02f*(recovery+.25f);
    return story && (role==StoryPost::Sentry || role==StoryPost::Window) ? error*.25f : error;
}
// gunChrFire reuses the preceding pellet velocity. The lateral adjustment
// to Z reads the already scaled X component, even on the first pellet.
constexpr Point botPellet(Point v,float inverse,float speed,float lateral,float vertical)
{
    const float z=v.z*inverse;
    const float x=(v.x*inverse+lateral*z)*speed;
    return {x,(v.y*inverse+vertical)*speed,(z-lateral*(x*inverse))*speed};
}
static_assert(volleyCount(true,false,4)==6 && volleyCount(false,false,4)==3 &&
              volleyCount(true,false,9)==3 && volleyCount(false,false,9)==1 &&
              volleyCount(false,true,4)==1);
static_assert(aimError(true,StoryPost::Window,0)==.00125f &&
              aimError(true,StoryPost::Patrol,0)==.005f &&
              aimError(true,StoryPost::Sentry,.4f)*4==aimError(true,StoryPost::Pursue,.4f) &&
              aimError(true,StoryPost::Patrol,.6f)>aimError(true,StoryPost::Patrol,.2f) &&
              aimError(false,StoryPost::Pursue,0)==.005f);
static_assert([] {
    const auto v=botPellet({0,0,1},1,2,.25f,-.125f);
    const auto w=botPellet({0,0,2},.5f,2,.25f,0);
    return v.x==.5f && v.y==-.25f && v.z==1.75f && w.z==1.875f;
}());

// Intersect a finite vertical cylinder with the segment of this simulation update.
float contact(Point p, Point d, Point feet, float height, float radius2)
{
    const auto v = minus(p,feet);
    float lo = 0, hi = 1;
    if (d.y) {
        const float a = -v.y/d.y, b = (height-v.y)/d.y;
        lo = std::max(lo,std::min(a,b));
        hi = std::min(hi,std::max(a,b));
    } else if (v.y<0 || v.y>height) return 2;
    const float a = d.x*d.x+d.z*d.z;
    const float b = v.x*d.x+v.z*d.z;
    const float c = v.x*v.x+v.z*v.z-radius2;
    if (a>0) {
        const float disc = b*b-a*c;
        if (disc<0) return 2;
        const float step = std::sqrt(disc);
        lo = std::max(lo,(-b-step)/a);
        hi = std::min(hi,(-b+step)/a);
    } else if (c>0) return 2;
    return lo<=hi ? lo : 2;
}
}

// Use the same posed triangles, active objectives and tie order for
// sight acquisition and flight. Only flight is allowed to apply damage.
Roster::ShotContact Roster::shotContact(unsigned source,Point origin,Point d,unsigned mount)
{
    float nearest = 2;
    unsigned target = ~0u;
    unsigned region = 0;
    auto &game = session.game();
    auto nearby=contactCandidates(origin,add(origin,d,1),contactRadius);
    for (unsigned w=0;w<BodyPool::words;++w) nearby.bits[w]|=fallingTargets.bits[w];
    for (unsigned i=nearby.next();i<count;i=nearby.next()) {
        ++actions.bodyCandidates;
        if (i==source || (!actors[i].active && !actors[i].deathClip)) continue;
        const auto &a = actors[i];
        const auto &b = a.contactMesh->bounds();
        const auto feet = a.feet;
        // A falling torso can extend horizontally by the standing height.
        const float r = std::max(a.active ? 1.f : 2.5f,(feet.x+a.contactWidth)-feet.x);
        const float y = std::min(feet.y-0.5f,feet.y+b.minY);
        const float h = std::max(feet.y+2.5f,feet.y+b.maxY)-y;
        const float entry = contact(origin,d,{feet.x,y,feet.z},h,r*r);
        if (entry>=nearest) continue;
        unsigned part = 0;
        const float t = traceActor(i,origin,d,part);
        if (t<nearest) { nearest=t; target=i; region=part; }
    }
    for (unsigned i=0; i<game.damageTargets(); ++i) {
        if (i==mount || game.targetBroken(i)) continue;
        const float t = game.defenseContact(i,origin,d);
        if (t<nearest) { nearest=t; target=count+i; }
    }
    return {nearest,target,region};
}

// playerTick tests the manual sight from the eye. playerFireShots then
// aims from each barrel at the contact before applying pellet scatter.
bool Roster::manualTarget(unsigned slot,Point ray,Point &target)
{
    auto &game=session.game();
    const auto eye=game.local().views[slot].eye;
    const auto farPoint=add(eye,ray,sightReach);
    SegmentHit surface{};
    const bool wall=game.environment().collision().blocked(eye,farPoint,114,&surface);
    const Point path=add({},ray,sightReach*surface.fraction);
    const auto hit=shotContact(slot,eye,path);
    ++actions.sightRays;
    if (hit.fraction<=1) {
        if (hit.target<count) ++actions.sightActors;
        else ++actions.sightBases;
        target=add(eye,path,hit.fraction);
    } else if (wall) {
        ++actions.sightSurfaces;
        target=add(eye,path,1);
    } else {
        ++actions.sightMisses;
        return false;
    }
    if (sightReach>Lens{}.farPlane && sightReach*surface.fraction*std::min(hit.fraction,1.f)>Lens{}.farPlane)
        ++actions.sightBeyondCamera;
    return true;
}

static constexpr Point sightRay(Point forward,Point side,Point up,PlayerView::SightPlane plane,
                                float x,float y)
{
    return add(add(forward,side,-x*plane.x),up,-y*plane.y);
}
static_assert([] {
    const auto ray=sightRay({0,0,1},{1,0,0},{0,1,0},{.5f,.25f},.5f,-1);
    const auto target=add({0,1,0},ray,2);
    for (float x:{-.25f,.25f}) {
        const Point muzzle{x,.75f,.5f};
        const auto corrected=minus(target,muzzle);
        if (length2(minus(add(muzzle,corrected,1),target))!=0 ||
            length2(minus(add(muzzle,ray,1.5f),target))==0) return false;
    }
    return target.x==-.5f && target.y==1.5f && target.z==2;
}());

bool Roster::carriedMuzzle(unsigned slot,unsigned hand,Point &origin,Point &forward)
{
    const auto &actor=actors[slot];
    const auto choice=slot<local ? actor.action.weapon(hand) : actor.action.selected;
    const auto *joints=contactPose(slot);
    if (!joints) return false;
    const auto joint=actor.contactMesh->rig()[hand ? 6 : 10].output;
    Matrix carried{};
    carriedTransform(carried,joints[joint].world,hand!=0,false);
    const auto &r=carried.rows;
    const auto p=carriedBarrel[choice];
    origin={r[3].x+p.x*r[0].x+p.y*r[1].x+p.z*r[2].x,
            r[3].y+p.x*r[0].y+p.y*r[1].y+p.z*r[2].y,
            r[3].z+p.x*r[0].z+p.y*r[1].z+p.z*r[2].z};
    forward={r[2].x,r[2].y,r[2].z};
    return true;
}

constexpr bool aimLow(int weapon,Point feet,Point target)
{
    const float x=target.x-feet.x,z=target.z-feet.z;
    return (weapon==8 || weapon==11 || weapon==13 || (weapon>=14 && weapon<=18) ||
            weapon==25) && target.y<feet.y-.1f && x*x+z*z>25;
}

// The planted and crate poses retain the gun's horizontal direction.
// gunChrFire applies no second normalization to the first pellet.
constexpr bool plantedFire(unsigned clip)
{
    return clip==449 || clip==477 || clip==478;
}
constexpr Point plantedRay(unsigned clip,Point barrel,Point aim)
{
    const float y=clip!=449 && aim.y<-.05f ? -.05f : aim.y;
    return {barrel.x,y,barrel.z};
}
static_assert(plantedFire(449) && plantedFire(477) && plantedFire(478) &&
              !plantedFire(448) && !plantedFire(479));
static_assert([] {
    constexpr Point axis{.6f,0,.8f},down{0,-.4f,1},up{0,.2f,1};
    const auto shot=plantedRay(477,axis,down);
    return shot.x==axis.x && shot.z==axis.z && shot.y==-.05f &&
           plantedRay(478,axis,up).y==up.y && plantedRay(449,axis,down).y==down.y;
}());

constexpr bool barrelAligned(Point barrel,Point direction,float dx)
{
    // gunChrFire 28fc9c uses the same X delta in all three terms.
    // Preserve the original close-range exception, including its axis.
    const float square=dx*dx;
    return barrel.x*direction.x+barrel.y*direction.y+barrel.z*direction.z>.98f ||
           square+square+square<6.25f;
}
static_assert(aimLow(8,{0,1,0},{0,0,6}) && !aimLow(8,{0,1,0},{0,0,5}) &&
              !aimLow(4,{0,1,0},{0,0,6}) && !aimLow(25,{0,0,0},{0,0,6}));
static_assert(barrelAligned({0,0,1},{0,0,1},3) &&
              !barrelAligned({0,0,1},{0,0,.98f},3) &&
              barrelAligned({0,0,1},{1,0,0},1));

void Roster::prepareSights()
{
    const auto &views=session.game().local().views;
    for (unsigned slot=0;slot<local;++slot) {
        const auto &m=session.motion(slot);
        if (!actors[slot].active || actors[slot].spawnWait || !m.aiming) continue;
        const auto &view=views[slot];
        const auto forward=view.direction();
        const float yaw=(view.yaw+view.yawOffset)*radians;
        const Point side{std::cos(yaw),0,-std::sin(yaw)};
        const Point up{side.z*forward.y,side.x*forward.z-side.z*forward.x,-side.x*forward.y};
        auto &s=sights[slot];
        s.ray=sightRay(forward,side,up,view.sightPlane(GameWindow::player(slot,local)),m.reticleX,m.reticleY);
        s.hit=manualTarget(slot,s.ray,s.target);
        ++actions.sightTicks[slot];
    }
}

void Roster::emit(unsigned slot,unsigned hand,Point origin, Point direction, const ActionRule &rule,bool alternate,bool converged,unsigned blockedHand)
{
    actors[slot].quietTicks=0;
    if (rules.mode==7 && slot<local) noise[slot]={{},time.level,0};
    const auto *view=slot<local ? &session.game().local().views[slot] : nullptr;
    auto &shooter=actors[slot];
    const auto &settings=shooter.settings;
    const bool story=rules.mode==7;
    const bool splitter=!view && shooter.splitter(rules);
    const unsigned n=volleyCount(view!=nullptr,splitter,rule.kind);
    shooter.stats.fired+=n;
    if (!view) ++actions.npcVolleys;
    const float spread=view ? rule.scatter*(shooter.action.aiming && n==1 ? .1f : 1.f) :
                       rule.scatter+aimError(story,settings.post.role,shooter.recoveryThreshold);
    const float yaw = (view ? view->yaw+view->yawOffset : actors[slot].yaw)*radians;
    const Point side{std::cos(yaw),0,-std::sin(yaw)};
    const auto forward=converged ? view->direction() : direction;
    const Point up{side.z*forward.y,side.x*forward.z-side.z*forward.x,
                   -side.x*forward.y};
    if (view && !converged) {
        // Hip fire and a sight over empty space keep the unnormalized ray.
        const auto &m=session.motion(slot);
        if (!m.aiming) {
            direction=sightRay(direction,side,up,view->sightPlane(GameWindow::player(slot,local)),m.reticleX,m.reticleY);
        } else {
            ++actions.manualSightShots;
            ++actions.sightHands[slot];
            if (hand) ++actions.sightLeftShots;
            else ++actions.sightRightShots;
            const auto &s=sights[slot];
            direction=s.ray;
            if (s.hit) {
                const Point delta=minus(s.target,origin);
                const float square=length2(delta);
                if (square>0) direction=add({},delta,1/std::sqrt(square));
            }
        }
    }
    // NPC collision and tracers already share the posed muzzle.
    // A local player also has a camera-space gun for their own view.
    Point observerOffset{};
    if (view && local>1 && rule.kind>=2 && rule.kind<=7) {
        Point muzzle{},axis{};
        if (carriedMuzzle(slot,hand,muzzle,axis)) observerOffset=minus(muzzle,origin);
    }
    const bool tnt=view && ActionRule::timedThrow(rule.kind);
    // Primary releases inside the hand update, before the common age
    // increment. Alternate fires immediately with the age reset to zero.
    const float fuseAge=tnt ? (actors[slot].action.age[0]+unsigned(!alternate))/60.f-.4f : 0.f;
    const bool expired=tnt && fuseAge>=(alternate ? 1.f : 1.7f);
    auto &rng = session.sequence();
    for (unsigned i=0; i<n; ++i) {
        if (flying==flightLimit) { actions.exhausted += n-i; break; }
        Point velocity;
        if (view) {
            Point v=add(direction,side,spread*(2*unit(rng)-1));
            v=add(v,up,spread*(2*unit(rng)-1));
            velocity=add({},v,rule.speed);
        } else if (splitter) {
            // Class 2 adds independent jitter to a unit vector.
            velocity={direction.x+.02f*unit(rng)-.01f,direction.y+.02f*unit(rng)-.01f,
                      direction.z+.02f*unit(rng)-.01f};
            ++actions.splitterShots;
        } else {
            const float lateral=spread*(2*unit(rng)-1);
            const float vertical=spread*(2*unit(rng)-1);
            const float inverse=i ? 1.f/std::sqrt(length2(direction)) : 1.f;
            velocity=botPellet(direction,inverse,rule.speed,lateral,vertical);
            direction=velocity;
            if (rule.kind==4) ++actions.npcPellets;
        }
        if (!view) ++actions.npcProjectiles;
        auto &flight=flights[flying++];
        flight = {origin,velocity,slot,rule.kind,0,rule.power};
        flight.ricochet=rule.ricochet;
        flight.blockedHand=uint8_t(blockedHand);
        flight.observerOffset=observerOffset;
        if (tnt) {
            flight.elapsedSeconds=fuseAge;
            if (expired) flight.velocity={};
        }
        if (ActionRule::movingModel(rule.kind)) {
            const auto &a=actors[slot];
            flight.room=uint16_t(session.game().environment().graph().follow(a.room,a.feet,minus(origin,a.feet)));
            if (rule.kind<10) {
                flight.axis={0,1,0};
                flight.angle=a.yaw+180.f;
            } else if (ActionRule::attached(rule.kind)) {
                flight.rotation.y=a.yaw;
                if (rule.kind==14) {
                    // The controller retains only the newest twenty per owner.
                    unsigned owned=0;
                    for (unsigned i=flying-1;i>0;--i) {
                        auto &old=flights[i-1];
                        if (old.kind==14 && old.source==slot && old.attachment.linked && ++owned==20) {
                            old.attachment.linked=false;
                            break;
                        }
                    }
                }
            } else if (ActionRule::thrown(rule.kind)) {
                flight.angularVelocity={(unit(rng)-.5f)*70,0,(unit(rng)-.5f)*70};
                if (rule.kind==19) flight.velocity.y+=alternate ? .2f : .05f;
                else ++actions.timedThrows;
                ++actions.throws;
            } else {
                flight.axis={0,0,1};
                flight.spin=35.f;
            }
        }
        ++actions.emitted;
    }
    actions.peak = std::max(actions.peak,flying);
    if (expired) return;
    if (slot<local) session.effect(rule.sound(rules));
    else session.effectAt(rule.sound(rules),shooter.feet);
}

bool ReloadMotion::advance(int weapon)
{
    elapsed+=20;
    if (elapsed>=duration) { *this={}; return false; }
    if (weapon!=24) {
        // gunUpdate states 7 and 8. Each half takes .35 s (.32 s for
        // the launcher, rounded up separately on transition).
        const unsigned half=duration/2;
        const float t=float(elapsed%half)/(weapon==8 ? 384.f : 420.f);
        const float depth=elapsed<half ? t : 1-t;
        drop=.2f*depth;
        pitch=60*depth;
        return true;
    }
    // Break, tip, eject, insert, lift and close. State 14 clears its
    // timer before state 12, so the small overshoot is discarded there.
    unsigned clock=elapsed;
    drop=pitch=roll=0;
    if (clock<117) {
        pitch=-20*(clock/117.f);
    } else if (clock<312) {
        const float t=(clock-117)/195.f;
        pitch=-20-70*t;
        roll=35*t;
    } else if (clock<936) {
        const float t=(clock-312)/624.f;
        pitch=-90+140*t*t;
        roll=35*(1-t);
        drop=.15f*t*t*t;
    } else if (clock<1180) {
        pitch=50;
        drop=.15f;
    } else if (clock<1260) {
        const float t=(clock-1180)/78.f;
        pitch=50-70*t;
        drop=.15f*(1-t);
    } else {
        pitch=-20*(1-(clock-1260)/117.f);
    }
    return true;
}

// playerAutoAimTick probes slightly higher than playerTick and gunChrFire
// aim. The shooter's own posed head remains unshifted.
bool Roster::aimPoint(unsigned slot,Point &point,AimAnchor anchor)
{
    static_assert([] {
        constexpr Point p{3,1.75f,-4};
        const auto eye=aimAnchor(p,AimAnchor::Shooter);
        const auto check=aimAnchor(p,AimAnchor::Visibility);
        const auto shot=aimAnchor(p,AimAnchor::Target);
        return eye.y==p.y && check.y==1.6f && shot.y==1.55f &&
               check.y>1.57f && shot.y<1.57f &&
               check.x==p.x && check.z==p.z && shot.x==p.x && shot.z==p.z;
    }());
    const auto *mesh=actors[slot].contactMesh;
    // Channel 11 is the head in the character hit-region hierarchy.
    if (!mesh || *mesh->rigCount()<=11 || mesh->rig()[11].channel!=11) return false;
    const auto *pose=contactPose(slot);
    if (!pose) return false;
    const auto &head=pose[mesh->rig()[11].output].world.rows[3];
    point=aimAnchor({head.x,head.y,head.z},anchor);
    return true;
}

void Roster::checkAimVisibility()
{
    // playerAutoAimTick rotates through all player/character pairs, stopping
    // after one background query every fourth tick across the entire match.
    if (time.level%4 || count<2) return;
    const unsigned pairs=local*count;
    const auto &views=session.game().local().views;
    for (unsigned n=0;n<pairs;++n) {
        aimPair=(aimPair+1)%pairs;
        const unsigned slot=aimPair/count, other=aimPair%count;
        auto &target=actors[other];
        auto &score=target.alignment[slot];
        score=0;
        target.seenBy&=~(1u<<slot);
        // playerTick consumes the clear-sight flag independently of aim
        // assistance. Reuse the existing rotating query for local opponents.
        if (other==slot || !actors[slot].active || !target.active) continue;
        if (((rules.flags&1) || rules.mode==7 || rules.mode==6) &&
            target.settings.team==actors[slot].settings.team) continue;
        Point point{};
        if (!aimPoint(other,point,AimAnchor::Visibility)) continue;
        const auto &view=views[slot];
        const auto d=minus(point,view.eye);
        const auto f=view.direction();
        const float size=length2(d);
        if (!(size>0)) continue;
        const float dot=(d.x*f.x+d.y*f.y+d.z*f.z)/std::sqrt(size);
        if (!(dot>.5f)) continue;
        ++actions.aimChecks;
        if (session.game().environment().collision().blocked(view.eye,point,120))
            ++actions.aimBlocks;
        else {
            target.seenBy|=1u<<slot;
            score=dot;
        }
        break;
    }
}

bool Roster::assist(unsigned slot,Point direction,Point &target)
{
    const auto &view=session.game().local().views[slot];
    float best=.98f;
    Point selected{},head{};
    bool sampledHead=false;
    for (unsigned i=0;i<count;++i) {
        auto &score=actors[i].alignment[slot];
        if (!(score>best) || !actors[i].active) continue;
        Point point{};
        if (!aimPoint(i,point,AimAnchor::Target)) continue;
        if (!sampledHead) {
            if (!aimPoint(slot,head,AimAnchor::Shooter)) return false;
            sampledHead=true;
        }
        const auto delta=minus(point,head);
        const float size=length2(delta);
        if (!(size>0)) continue;
        const auto unitRay=add({},delta,1/std::sqrt(size));
        score=unitRay.x*direction.x+unitRay.y*direction.y+unitRay.z*direction.z;
        ++actions.aimCandidates;
        if (score>best) {
            best=score;
            selected=point;
        } else ++actions.aimRejected;
    }
    if (!(best>.98f)) return false;
    // Project the target onto the sight plane for gun motion. The actual
    // shot uses the unsmoothed ray and still goes through spread and collision.
    const auto sight=minus(selected,head);
    // Each hand will resolve its own ray from the current muzzle at release.
    target=selected;
    const float yaw=(view.yaw+view.yawOffset)*radians;
    const float tilt=(view.pitch+view.pitchOffset)*radians;
    const float sy=std::sin(yaw),cy=std::cos(yaw);
    const float right=sight.z*sy-sight.x*cy;
    const float up=sight.y*std::cos(tilt)-(sight.x*sy+sight.z*cy)*std::sin(tilt);
    const auto plane=view.sightPlane(GameWindow::player(slot,local));
    const float depth=std::sqrt(length2(sight))*best;
    session.assistSight(slot,right/(depth*plane.x),-up/(depth*plane.y));
    ++actions.aimTicks;
    return true;
}

// gunDetonateRemoteMines clears the owner's links immediately. Leave
// explosion and removal to advanceAttachment so each flight publishes
// at most one burst, including when damage is already being processed.
static constexpr unsigned triggerRemote(Flight *flights,unsigned count,unsigned owner)
{
    unsigned selected=0;
    for (unsigned i=0;i<count;++i) {
        auto &f=flights[i];
        if (f.kind!=14 || f.source!=owner || !f.attachment.linked) continue;
        f.attachment.linked=false;
        f.attachment.triggered=true;
        ++selected;
    }
    return selected;
}

static constexpr bool detonateInput(bool pressed,bool held,unsigned age,const ActionRule &rule)
{
    return (pressed || held) && age>=(pressed ? rule.pressTicks : rule.repeatTicks);
}

static_assert([] {
    Flight mines[6]{};
    for (auto &f:mines) { f.source=1; f.kind=14; }
    mines[1].source=0;
    mines[2].kind=15;
    mines[3].attachment.linked=false;
    mines[4].settled=true;
    mines[5].kind=16;
    if (triggerRemote(mines,6,1)!=2 || triggerRemote(mines,6,1)) return false;
    for (unsigned i=0;i<6;++i)
        if (mines[i].attachment.triggered!=(i==0 || i==4)) return false;
    if (triggerRemote(mines,6,0)!=1) return false;
    ActionRule rule{};
    rule.pressTicks=rule.repeatTicks=10;
    return !detonateInput(true,true,9,rule) && detonateInput(false,true,10,rule) &&
           !detonateInput(false,false,10,rule) && detonateInput(true,true,10,rule);
}());

unsigned Roster::detonateRemote(unsigned slot)
{
    const unsigned selected=triggerRemote(flights.get(),flying,slot);
    if (selected) session.effect(195);
    return selected;
}

bool Roster::remoteReady(unsigned slot) const
{
    for (unsigned i=0;i<flying;++i)
        if (flights[i].source==slot && flights[i].kind==14 && flights[i].attachment.linked)
            return true;
    return false;
}

// The original order starts with bare hands. Challenge zero removes
// that slot from both directions while group 3 has reserve ammunition.
static constexpr unsigned stepWeapon(unsigned pos,bool forward,unsigned first)
{
    return forward ? (pos==32 ? first : pos+1) : (pos<=first ? 32 : pos-1);
}
static_assert([] {
    for (unsigned first=0;first<=1;++first) for (bool forward:{false,true}) {
        unsigned pos=first;
        for (unsigned i=1;i<=33-first;++i) {
            const unsigned next=stepWeapon(pos,forward,first);
            if (next<first || next>32 || stepWeapon(next,!forward,first)!=pos ||
                (next==first)!=(i==33-first)) return false;
            pos=next;
        }
    }
    return true;
}());

bool Roster::canSelect(unsigned slot,unsigned choice)
{
    if (!choice) return true;
    const auto &inv=equipment(slot);
    if (!inv.owned[choice]) return false;
    const auto &map=session.game().map();
    const auto &item=map.equipment(choice);
    // 0x294c30 compares right-hand IDs when the left hand is occupied.
    // Right-hand suppression is applied separately when drawing the gun.
    if (!inv.leftAvailable && item.primary==map.equipment(inv.selected).primary) return false;
    return inv.rounds(item.group) || inv.reserve[item.group] ||
           (choice==19 && remoteReady(slot));
}

void Roster::cycleWeapon(unsigned slot,bool forward)
{
    ++actions.cycleInputs;
    ++playerStats[slot].cyclePresses;
    auto &inv=equipment(slot);
    const auto &map=session.game().map();
    const unsigned first=(rules.flags&32) && !rules.challenge && inv.reserve[3];
    unsigned start=0;
    while (start<33 && map.weaponAt(start)!=inv.selected) ++start;
    if (start==33) return;
    unsigned pos=start;
    for (unsigned i=first;i<33;++i) {
        pos=stepWeapon(pos,forward,first);
        if (pos==start) break;
        const unsigned candidate=map.weaponAt(pos);
        if (!canSelect(slot,candidate)) continue;
        inv.selected=candidate;
        if (inv.bag!=~0u) ++actions.bagChoices;
        if (!rules.gunAllowed(inv.bag)) ++actions.restrictedChoices;
        break;
    }
}

unsigned Roster::nextLoaded(unsigned slot)
{
    const auto &inv=equipment(slot);
    const auto &map=session.game().map();
    unsigned best = 0;
    for (unsigned i=1; i<=32; ++i) {
        if (i==inv.selected || map.equipment(i).rank>=map.equipment(best).rank) continue;
        if (canSelect(slot,i)) best=i;
    }
    return best;
}

static_assert(WeaponChange{WeaponChange::Lower}.sight(6)==6 &&
              WeaponChange{WeaponChange::Draw}.sight(17)==0 &&
              WeaponChange{WeaponChange::Raise,20}.sight(17)==0 &&
              WeaponChange{}.sight(17)==17 && WeaponChange{}.sight(0)==0);

// gunTick updates the right gun first. A hand can be reloading the old
// weapon while its partner exchanges magazines and raises the next gun.
bool Roster::changeWeapon(unsigned slot,unsigned side,unsigned target)
{
    auto &state=actors[slot].action;
    auto &inv=equipment(slot);
    const auto &map=session.game().map();
    auto &current=side ? state.leftChoice : state.selected;
    auto &change=state.change[side];
    auto &motion=state.reload[side];
    const int weapon=map.equipment(current).primary;
    if (motion.duration) {
        if (weapon==24 && motion.elapsed==300) releaseShells(slot,side);
        if (motion.resetsMechanism(weapon)) {
            auto &r=state.recoil[side];
            if (weapon==23)
                for (unsigned n=0;n<r.spent;++n) ejectCase(slot,side,true);
            ++actions.mechanismResets[side];
            actions.leverReturns+=r.lever[0]!=0 || r.lever[1]!=0;
            r.resetReload(weapon,side ? inv.leftRounds : inv.loaded[map.equipment(current).group]);
        }
        if (!motion.advance(weapon)) ++actions.completedReloads;
        else if (weapon==24 && motion.elapsed==1180) foreground.inserted+=2;
        else if (weapon==24 && motion.elapsed==1320) session.effect(197);
        return true;
    }
    switch (change.phase) {
    case WeaponChange::Ready:
        if (weapon==map.equipment(target).primary) {
            current=target;
            return !current;
        }
        state.muzzle.hide(side);
        if (current) {
            if (!target && inv.bag!=~0u) ++actions.bagLower;
            change={WeaponChange::Lower};
            return true;
        }
        [[fallthrough]];
    case WeaponChange::Exchange:
        if (current) {
            if (side) inv.holsterLeft();
            else {
                const unsigned group=map.equipment(current).group;
                inv.reserve[group]+=inv.loaded[group];
                inv.loaded[group]=0;
            }
        }
        current=target;
        if (!side) state.needsCycle=false;
        state.recoil[side]={};
        foreground.recoil[slot][side]={};
        state.age[side]=1000;
        change={};
        if (current) {
            const auto &next=map.equipment(current);
            const unsigned group=next.group;
            if (side) inv.leftGroup=group;
            if (next.capacity>0) {
                auto &rounds=side ? inv.leftRounds : inv.loaded[group];
                loadMagazine(rounds,inv.reserve[group],unsigned(next.capacity));
                if (next.primary==11) state.recoil[side].fillDrum(rounds);
            }
            change={WeaponChange::Draw,0,1};
        }
        break;
    case WeaponChange::Stow:
        // gunUpdate state 5 holds the thrown hand below the camera.
        if (change.stowed()) {
            if (inv.reserve[map.equipment(current).group] || (current==19 && remoteReady(slot))) {
                change={WeaponChange::Raise,0,1};
                ++actions.redraws;
            } else {
                if (inv.selected==current) inv.selected=nextLoaded(slot);
                change={WeaponChange::Exchange,0,1};
            }
        }
        break;
    case WeaponChange::Draw:
        change.phase=WeaponChange::Raise;
        break;
    case WeaponChange::Lower:
        change.depth=change.tick/21.f;
        if (++change.tick==21) {
            change.phase=WeaponChange::Exchange;
            ++actions.lowered;
        }
        break;
    case WeaponChange::Raise:
        change.depth=1-change.tick/21.f;
        if (++change.tick==21) {
            change={};
            ++actions.raised;
            if (weapon!=18) session.effect(weapon==25 ? 135 : 137);
        }
        break;
    }
    return true;
}

// gameRestart totals the opponent skills. spawn stores an attenuation
// per bot, based on its zero-based position in the opponent roster.
static constexpr float hiddenDamage(float power,unsigned skill,float strength,unsigned index,unsigned bots)
{
    constexpr float factors[]{.25f,.75f,1.05f,1.75f,2.25f};
    const float attenuation=(1-strength)*.45f+.05f+float(index)/bots*(strength*.8f+.1f);
    return power*factors[skill]*(1-attenuation);
}
static_assert(hiddenDamage(1,0,0,0,1)==.125f &&
              hiddenDamage(1,4,1,0,10)>2.13f &&
              hiddenDamage(1,4,1,9,10)<.32f &&
              hiddenDamage(1,2,.5f,0,4)>hiddenDamage(1,2,.5f,3,4));

// animMake sets the firing bits for both movement banks after loading
// the raw keys. Each stance has eleven clips including two transitions.
static constexpr unsigned movementFireMask(unsigned id)
{
    if (id<3 || id>=443) return 0;
    const unsigned index=(id-3)%110,stance=index/11;
    if (stance==5 || stance==6) return index%11<9 ? 3 : 1;
    return stance==2 || stance==4 || stance==8 || stance==9 ? 1 : 0;
}
// animMake replaces the raw properties for scripted poses. Only the
// right hand is enabled by any of these overrides (bit 6).
static constexpr unsigned poseFireMask(unsigned id)
{
    if (id<443) return movementFireMask(id);
    switch (id) {
    case 446: case 447: case 448: case 449: case 455: case 457:
    case 462: case 463: case 464: case 473: case 474: case 477: case 478:
    case 484: case 485: case 486: case 487: case 493: case 495:
    case 499: case 500: case 501: case 511: case 512:
    case 513: case 514: case 515: case 516: case 517: case 518: case 519:
    case 524: case 525: case 526: case 527: case 528: case 529:
    case 568: case 572: case 589: case 593:
    case 609: case 610: case 612: case 613: return 1;
    default: return 0;
    }
}
static_assert(poseFireMask(455) && !poseFireMask(456) && poseFireMask(457) &&
              !poseFireMask(458) && !poseFireMask(459) && poseFireMask(477) &&
              poseFireMask(478) && poseFireMask(519) && !poseFireMask(520) && !poseFireMask(608) && poseFireMask(609));
// enemyGunUpdate tests horizontal target bearing before either hand.
// Compare the lateral component with forward * tan(limit) so elevation
// and animated target offsets cannot widen the permitted angle.
static constexpr bool fireBearing(unsigned clip,float forward,float side)
{
    const float limit=(clip==477 || clip==478) ? forward : forward*.1763269807f;
    return side>-limit && side<limit;
}
static_assert(fireBearing(25,1,.176f) && !fireBearing(25,1,-.177f) &&
              !fireBearing(449,1,.5f) && fireBearing(477,1,-.999f) &&
              fireBearing(478,1,.999f) && !fireBearing(478,1,1) &&
              !fireBearing(477,-1,0) && !fireBearing(25,0,0));
static constexpr unsigned readyHands(unsigned mask,unsigned hands,unsigned interval,
                                     unsigned right,unsigned left)
{
    return mask & ((right>=interval ? 1u : 0u) |
                   (hands==2 && left>=interval ? 2u : 0u));
}
static_assert(movementFireMask(3)==0 && movementFireMask(25)==1 &&
              movementFireMask(58)==3 && movementFireMask(67)==1 &&
              movementFireMask(69+330)==3 && movementFireMask(80)==0);
static_assert(readyHands(3,2,10,10,10)==3 && readyHands(3,2,10,9,10)==2 &&
              readyHands(1,2,10,9,10)==0 && readyHands(3,1,10,10,10)==1);

// aiTickBefore checks the existing clock on failed visibility. enemyTick
// then adds the current update duration even if the target is obscured.
static constexpr unsigned advanceReaction(unsigned ticks,unsigned elapsed,bool visible)
{
    return (!visible && ticks>60 ? 0u : ticks)+elapsed;
}
static_assert(advanceReaction(60,1,false)==61 && advanceReaction(61,1,false)==1 &&
              advanceReaction(59,5,false)==64 && advanceReaction(64,1,true)==65);

// attack samples enemyReactTime again even with a pending request.
// enemyAttackObject uses a fixed threshold and consumes no random draw.
static constexpr bool objectRequest(unsigned ticks,bool undead)
{
    return ticks>(undead ? 120u : 60u);
}
static_assert(!objectRequest(60,false) && objectRequest(61,false) &&
              !objectRequest(120,true) && objectRequest(121,true));
static constexpr float reactionSeconds(bool story,unsigned difficulty,unsigned skill,float roll)
{
    if (story) {
        constexpr float delay[]{.5f,.2f,.1f};
        const auto t=delay[std::min(difficulty,2u)];
        return t+t*roll;
    }
    constexpr float base[]{1.75f,.35f,.1f,.05f,.005f};
    constexpr float range[]{1,.6f,.4f,.2f,.03f};
    const auto rank=std::min(skill,4u);
    return base[rank]+range[rank]*roll;
}
static_assert(reactionSeconds(true,0,1,0)==.5f && reactionSeconds(true,0,1,1)==1 &&
              reactionSeconds(true,1,2,1)==.4f && reactionSeconds(true,2,3,0)==.1f &&
              reactionSeconds(false,0,0,1)==2.75f && reactionSeconds(false,0,4,0)==.005f);

// enemyGunUpdate owns character fire timing. Player magazine transfers,
// trigger repeats and empty-weapon auto-selection belong to gunPlayerFire.
// setTimeSplitterAnimation tests the authored clip time on every tick.
// The open interval can contain multiple releases at double playback speed.
constexpr bool splitterRelease(float seconds)
{
    return seconds>1.25f && seconds<1.325f;
}
static_assert(!splitterRelease(1.25f) && splitterRelease(1.27f) &&
              splitterRelease(1.3f) && !splitterRelease(1.325f));

void Roster::enemyFire(unsigned slot,const EquipmentRule &gear,unsigned hands)
{
    auto &game=session.game();
    auto &a=actors[slot];
    auto &state=a.action;
    if (!a.settings.autonomous) return;
    const auto &goal = a.goal;
    const bool splitter=a.splitter(rules);
    if (splitter && (state.splitter.clip!=SplitterMotion::Shoot || a.pose.incoming.clip ||
        a.pose.current.clip!=bank.get(SplitterMotion::Shoot) || !splitterRelease(a.pose.current.seconds))) return;
    const auto &rule=splitter ? splitterPulse : gear.actions[0];
    bool hidden=false;
    Point p{},dir{};
    unsigned target = ~0u;
    Point aim{};
    if (goal.kind==Destination::Actor && goal.index<count && actors[goal.index].active &&
        (!(rules.flags&1) || actors[goal.index].settings.team!=a.settings.team)) {
        target = goal.index;
        const auto feet=actors[target].feet;
        hidden=target>=local && !actors[target].palette.visibleViews;
        if (hidden) {
            aim=feet;
            aim.y+=1.4f;
        } else if (!splitter && aimLow(gear.primary,a.feet,feet)) {
            aim=feet;
            aim.y+=.4f;
            ++actions.lowTargets;
        } else {
            if (!aimPoint(target,aim,AimAnchor::Target)) return;
            ++actions.posedTargets;
        }
    } else if (goal.kind==Destination::Base && goal.index<game.defenseCount()) {
        // Last Stand adds actors while an attack is in progress. Keep
        // object identities independent of the live roster high water mark.
        target = ~1u-goal.index;
        aim = game.defensePosition(goal.index);
    } else { state.target=~0u; return; }
    p = a.feet;
    p.y += 1.5f;
    const auto delta = minus(aim,p);
    const float square = length2(delta);
    // Class 2 supplies a unit velocity directly to gunFire. Match emit's
    // travel over the projectile lifetime instead of using inventory speed.
    const float speed=splitter ? 1.f : rule.speed;
    if (square<=0 || square>speed*speed*14400.f) { state.target=~0u; return; }
    dir = add({},delta,1.f/std::sqrt(square));
    const float yaw = a.yaw*radians;
    const float facingX=std::sin(yaw),facingZ=std::cos(yaw);
    const bool wall=rules.mode==7 && (a.entrance==Character::Entrance::Moving ||
                    a.entrance==Character::Entrance::Exposed) &&
                    (a.settings.post.role==StoryPost::WallRight || a.settings.post.role==StoryPost::WallLeft);
    const bool ordinary=!splitter && !wall && !a.guarding();
    const unsigned elapsed=ordinary ? session.updateSpan() : time.elapsed;
    if (!elapsed) return;
    const bool visible=dir.x*facingX+dir.z*facingZ>0 &&
                       !game.environment().collision().blocked(p,aim,56);
    if (!visible && !ordinary) { state.target=~0u; return; }
    if (state.target!=target) {
        state.reactionTicks=0;
        state.fireRequested=false;
        state.target=target;
    }
    if (ordinary) {
        if (!visible) {
            ++actions.obscuredUpdates;
            if (state.reactionTicks>60) ++actions.obscuredResets;
        }
        state.reactionTicks=advanceReaction(state.reactionTicks,elapsed,visible);
        if (!visible) return;
    }
    const auto character=rules.mode==7 ? a.settings.post.character : a.settings.character;
    const bool undead=undeadAttackClass(character,rules.mode,rules.flags,game.map().number());
    if (a.guarding()) {
        if (!a.coverShots || (a.cover!=Character::Cover::Firing &&
                              a.cover!=Character::Cover::Crate)) return;
    } else if (wall) {
        if (!a.coverShots) return;
    } else if (!splitter) {
        if (goal.kind==Destination::Base) {
            if (objectRequest(state.reactionTicks,undead)) state.fireRequested=true;
            else ++actions.objectWaits;
        } else {
            ++actions.reactionSamples;
            const float delay=reactionSeconds(rules.mode==7,rules.difficulty,a.settings.skill,unit(session.sequence()));
            if (state.reactionTicks/60.f>delay) state.fireRequested=true;
        }
        if (!state.fireRequested) return;
    }
    // Class 2 exits enemyGunUpdate before the ordinary hand timers.
    if (splitter) {
        // gunChrFire uses the right hand itself, without a weapon offset.
        const auto *joints=contactPose(slot);
        if (!joints || *a.contactMesh->rigCount()<=10) return;
        const auto &hand=joints[a.contactMesh->rig()[10].output].world.rows[3];
        const Point origin{hand.x,hand.y,hand.z};
        const Point ray=minus(aim,origin);
        const float range=length2(ray);
        if (!(range>0)) return;
        ++actions.splitterReleases;
        emit(slot,0,origin,add({},ray,1.f/std::sqrt(range)),rule,false,false);
        return;
    }
    const bool bothHidden=rules.mode!=7 && hidden && !a.palette.visibleViews;
    const unsigned mask=bothHidden ? 1 : poseFireMask(a.activeClip);
    if (!mask) {
        ++actions.poseWait;
        if (a.activeClip>=443) ++actions.specialPoseWait;
        return;
    }
    if (!bothHidden) {
        // Keep pending requests and both hand timers intact while turning
        // or blending. Neither wait consumes a cover attempt.
        if (a.pose.incoming.clip) {
            ++actions.blendWait;
            return;
        }
        const auto bearing=minus(target<count ? actors[target].feet : aim,a.feet);
        if (!fireBearing(a.activeClip,bearing.x*facingX+bearing.z*facingZ,
                         bearing.x*facingZ-bearing.z*facingX)) {
            ++actions.bearingWait;
            return;
        }
    }
    const unsigned ready=readyHands(mask,hands,rule.pressTicks,state.age[0],state.age[1]);
    if (!ready) return;
    if (!rule.supported()) { ++actions.specialRequests; return; }
    // Start each ray at the same sight origin, even if the other hand
    // already fired or failed its muzzle clearance check.
    auto release=[&](unsigned hand,Point p,Point dir) {
        state.age[hand]=0;
        // enemyGunUpdate draws for every attempt. Only the unseen target
        // branch of gunChrFire uses that choice to select its damage record.
        const bool alternate=unit(session.sequence())<=.1f;
        if (hidden) {
            // gunChrFire handles unseen character targets directly. There is
            // no muzzle effect, shot sound, flight, or body region selection.
            if (rules.mode==7) { ++actions.hiddenStorySkips; return; }
            const auto &mode=gear.actions[alternate];
            const unsigned shots=fullVolley(mode.kind);
            const auto skill=std::min(a.settings.skill,4u);
            const float strength=botSkillTotal/40.f;
            const float amount=hiddenDamage(mode.power,skill,strength,slot-local,count-local);
            ++actions.hiddenVolleys;
            a.quietTicks=0;
            for (unsigned i=0;i<shots;++i) {
                ++actions.hiddenContacts;
                if (damage(target,{slot,amount,-1,0,false,false,dir,aim,true}))
                    ++actions.hiddenAccepted;
            }
            state.age[hand]=unsigned(strength*8*unit(session.sequence()));
            return;
        }
        const auto destination=target<count ? actors[target].feet : aim;
        const bool posed=a.palette.visibleViews && length2(carriedBarrel[state.selected])>0;
        Point muzzle{},axis{};
        if (posed) {
            if (!carriedMuzzle(slot,hand,muzzle,axis) ||
                game.environment().collision().blocked(p,muzzle,56)) return;
        } else {
            // enemySetRoom supplies a chest origin when no rendered weapon
            // pose is available. The reference axis joins the two bases.
            muzzle=a.feet;
            muzzle.y+=1.6f;
            if (!game.environment().roomAt(muzzle,1.8f,0xffff)) return;
            axis=minus(destination,a.feet);
        }
        const auto ray=minus(aim,muzzle);
        const float axis2=length2(axis),distance2=length2(ray);
        if (!(axis2>0 && distance2>0)) return;
        axis=add({},axis,1.f/std::sqrt(axis2));
        const auto shot=add({},ray,1.f/std::sqrt(distance2));
        if (plantedFire(a.activeClip)) {
            dir=plantedRay(a.activeClip,axis,shot);
            ++actions.plantedShots;
        } else {
            if (!barrelAligned(axis,shot,a.feet.x-destination.x)) {
                ++actions.alignmentWait;
                return;
            }
            dir=shot;
        }
        p=muzzle;
        if (posed) ++actions.muzzleShots;
        else ++actions.chestShots;
        // gunChrFire passes source 2 to gunFire. The reaction clock
        // restarts once per volley, including a left-hand release.
        // Failed clearance and hidden direct damage never reach gunFire.
        if (state.reactionTicks) ++actions.reactionResets;
        state.reactionTicks=0;
        state.muzzle.fire(time.level,hand,rule.kind);
        emit(slot,hand,p,dir,rule,false,false);
    };
    if (ready&1) {
        if (wall) { --a.coverShots; ++wallAttempts; }
        if (a.guarding()) { --a.coverShots; ++coverAttempts; }
        release(0,p,dir);
        // The offscreen shortcut exits before the right-hand request
        // decrement. Cover and wall scripts maintain their own counts.
        if (!bothHidden && !wall && !a.guarding()) state.fireRequested=false;
        if (!bothHidden && undead) {
            ++actions.undeadStops;
            return;
        }
    }
    if ((ready&2) && (target>=count || actors[target].active)) {
        ++actions.leftAttempts;
        if (ready&1) ++actions.pairedAttempts;
        release(1,p,dir);
    }
}

// npcThrowGrenade uses a 45-degree arc scaled by range from the left
// hand to the target's feet. The original has no gunshot or muzzle pulse.
static constexpr float grenadeSpeed(float distance)
{
    return .2f+(distance-6.5f)/62.f;
}
static_assert(grenadeSpeed(6.5f)==.2f && grenadeSpeed(37.5f)==.7f);

void Roster::releaseGrenade(unsigned slot)
{
    auto &a=actors[slot];
    const auto &layer=a.pose.current;
    if (a.grenadeReleased || layer.clip!=bank.get(459) || layer.seconds<=3.2f) return;
    a.grenadeReleased=true;
    if (!a.palette.visibleViews) { ++grenadeHidden; return; }
    if (a.storyTarget>=local || !actors[a.storyTarget].active) return;
    if (flying==flightLimit) { ++actions.exhausted; return; }
    const auto *joints=contactPose(slot);
    if (!joints) return;
    const auto &hand=joints[a.contactMesh->rig()[6].output].world.rows[3];
    const Point origin{hand.x,hand.y,hand.z};
    const float distance=std::sqrt(length2(minus(actors[a.storyTarget].feet,origin)));
    const float speed=grenadeSpeed(distance)*.70710678118f;
    const float yaw=a.yaw*radians;
    const Point velocity{speed*std::sin(yaw),speed,speed*std::cos(yaw)};
    auto &f=flights[flying++];
    f={origin,velocity,slot,13,0,1.f};
    f.room=uint16_t(session.game().environment().graph().follow(a.room,a.feet,minus(origin,a.feet)));
    f.axis={0,0,1};
    f.spin=35;
    ++grenadeReleases;
    ++actions.emitted;
    ++actions.npcProjectiles;
    actions.peak=std::max(actions.peak,flying);
}

void Roster::act(unsigned slot)
{
    auto &a = actors[slot];
    if (a.zombie.clip) {
        if (a.zombie.clip>=526 && !a.zombie.connected) swipeZombie(slot);
        return;
    }
    auto &state = a.action;
    auto &inv = equipment(slot);
    auto &game = session.game();
    const auto &map = game.map();
    const bool player = slot<local;
    // gunUpdate changes the requested hand, leaving its current action
    // and timers intact until the gun can enter the lowering state.
    const bool allowed=rules.gunAllowed(inv.bag);
    if (!player && !allowed) return;
    bool assisted=false;
    bool pressed = false, held = false, alternate = false, reload = false;
    Point dir{}, targetPoint{};
    if (player) {
        const auto &buttons = session.profile(slot);
        const auto &pad = session.input(slot);
        // gunTick processes both edges in order, even with a bag.
        if (pad.pressed&buttons.next) cycleWeapon(slot,true);
        if (pad.pressed&buttons.previous) cycleWeapon(slot,false);
        // gunUpdate tests primary press and repeat before secondary.
        alternate = !(pad.held&buttons.primary) && (pad.held&buttons.secondary);
        const auto button = alternate ? buttons.secondary : buttons.primary;
        held = (pad.held&button)!=0;
        pressed = (pad.pressed&button)!=0;
        reload = (pad.pressed&buttons.reload)!=0;
        const auto &view = game.local().views[slot];
        const auto &m = session.motion(slot);
        state.aiming = m.aiming;
        dir = view.direction();
        const unsigned sightChoice=(state.recoil[0].pending || foreground.fuse[slot].phase!=TntFuse::Idle) ? state.selected :
                                   state.recoil[1].pending ? state.leftChoice : allowed ? inv.selected : 0;
        if (!state.aiming && buttons.autoAim && sightChoice!=6 && sightChoice!=17 && sightChoice)
            assisted=assist(slot,dir,targetPoint);
    }
    if (inv.selected>32) return;
    const auto &gear=map.equipment(inv.selected);
    const unsigned hands=inv.leftAvailable ? gear.hands : 1;
    bool busy[2]{};
    if (player) {
        for (unsigned side=0;side<2;++side) {
            auto &r=state.recoil[side];
            auto &pose=foreground.recoil[slot][side];
            const auto &mode=map.equipment(state.weapon(side)).actions[r.alternate];
            // An ordinary trigger is accepted after this tick's pose. Its
            // full impulse must survive until the next simulation tick.
            r.advanceShot();
            pose.sample(r,mode);
            if (state.weapon(side)) {
                if (foreground.rising) {
                    pose.amplitude=5.f*unit(session.sequence());
                    ++foreground.swings[side];
                }
                pose.sway(foreground.wave,side);
            }
            auto &fuse=foreground.fuse[slot];
            if (!side && fuse.phase!=TntFuse::Idle) {
                busy[side]=true;
                const auto &weapon=map.viewModel(state.selected);
                const auto &item=map.equipment(state.selected);
                const unsigned triggers=session.profile(slot).primary|session.profile(slot).secondary;
                const auto &pad=session.input(slot);
                const auto phase=fuse.phase;
                const float progress=phase==TntFuse::Burning ? fuse.seconds/1.7f : 0;
                const auto event=fuse.advance(state.reload[side],pad.held&triggers,
                                              pad.released&triggers,inv.reserve[item.group]!=0);
                if (phase==TntFuse::Stow && fuse.phase==TntFuse::Idle) {
                    // The last stick is already down. Exchange directly,
                    // without drawing an empty hand and lowering it again.
                    if (inv.selected==state.selected) inv.selected=nextLoaded(slot);
                    state.change[side]={WeaponChange::Exchange};
                }
                if ((phase==TntFuse::Lift || phase==TntFuse::Burning) && time.level%3) {
                    const auto tip=weapon.pivots[0].origin,base=weapon.pivots[1].origin;
                    effects.gunSparks(slot,handPoint(slot,side,add(tip,minus(base,tip),progress)),{});
                }
                if (event==TntFuse::Scratch) session.effect(186);
                if (event==TntFuse::Ignite) session.effect(178);
                if ((phase==TntFuse::Burning || event==TntFuse::Ignite) && !(time.level&3)) pose.motor=1;
                if (event==TntFuse::Throw || event==TntFuse::Expire) {
                    if (event==TntFuse::Throw) ++foreground.released;
                    else ++foreground.expired;
                    discharge(slot,side,dir,assisted ? &targetPoint : nullptr);
                }
                continue;
            }
            if (!side && map.equipment(state.selected).primary==18) state.reload[side]={};
            if (!r.pending) {
                const unsigned requested=allowed && (!side || hands==2) ? inv.selected : 0;
                busy[side]=changeWeapon(slot,side,requested);
                continue;
            }
            // Hold the firing weapon through the release tick even if
            // selection changed. The other hand still advances normally.
            busy[side]=true;
            const unsigned wait=map.viewModel(state.weapon(side)).windup;
            if (r.shotAge<int(wait)) continue;
            const unsigned age=unsigned(r.shotAge);
            r.pending=false;
            ++actions.windupShots[side];
            if (age>wait) ++actions.lateShots;
            discharge(slot,side,dir,assisted ? &targetPoint : nullptr);
            pose.translation(r,mode);
        }
        inv.drawn=state.change[0].sight(state.selected);
        if (state.selected && state.leftChoice && state.selected!=state.leftChoice) ++actions.mixedTicks;
        if ((state.reload[0].duration && state.change[1].busy()) ||
            (state.reload[1].duration && state.change[0].busy())) ++actions.staggeredTicks;
    } else if (state.selected!=inv.selected) {
        state.selected = inv.selected;
        state.hand = 0;
        for (auto &motion:state.reload) motion={};
        state.needsCycle=false;
        for (auto &hand:state.recoil) hand={};
        state.muzzle={};
        state.age[0] = state.age[1] = 65535;
    }
    if (gear.primary>=0) a.pose.strike={};
    // gunUpdateParts decays each hand using the mode that fired it, even
    // if the player releases or changes triggers during recovery.
    if (player) for (unsigned side=0;side<2;++side) {
        const auto id=state.weapon(side);
        if (!id) continue;
        const auto &gear=map.equipment(id);
        const auto &view=map.viewModel(id);
        auto &hand=state.recoil[side];
        const auto &mode=gear.actions[hand.alternate];
        if ((!held && !pressed) || reload) hand.dry=false;
        for (unsigned tick=0;tick<time.elapsed;++tick) {
            if (gear.primary==20) {
                // The pump travels out and back on authored shot ages.
                const int age=hand.shotAge;
                if (age>=25 && age<33) hand.slide+=view.travel;
                if (age>33 && hand.pumpPending) {
                    ejectCase(slot,side);
                    hand.pumpPending=false;
                }
                if (age>37 && age<50) hand.slide-=view.travel;
            } else {
                if (!hand.dry) hand.slide*=view.decay;
            }
            if (view.pivots[0].part) {
                hand.spin+=hand.spinSpeed;
                if (hand.spin>=360) hand.spin-=360;
                if (gear.primary==23 && hand.shotAge>=9) hand.spin=0;
                hand.spinSpeed*=view.spin[hand.alternate].decay*.9f;
            }
            // gunUpdateParts advances the second lever in the same tick
            // that the first reaches its stop. Each has its own return rate.
            if (view.lever[0].speed) for (unsigned i=0;i<2;++i) {
                const auto &l=view.lever[i];
                auto &angle=hand.lever[i];
                if (hand.stage==i+1) {
                    angle+=l.speed;
                    if (l.speed<0 ? angle<l.limit : angle>l.limit) {
                        angle=l.limit;
                        hand.stage=!i && view.stages==2 ? 2 : 0;
                    }
                } else if (!hand.dry) angle*=l.decay;
            }
            hand.recover(mode);
        }
        foreground.recoil[slot][side].mechanism(hand);
    }
    const unsigned leftBefore=state.age[1];
    for (auto &age : state.age) age = std::min(65535u,age+time.elapsed);
    if (!allowed) return;
    if (!player && a.splitter(rules)) {
        enemyFire(slot,gear,1);
        return;
    }
    if (gear.primary<0) {
        if (player && !state.armed() && a.pose.strike.clip) swipePlayer(slot);
        return;
    }
    if (!player) {
        if (a.cover==Character::Cover::Throw) releaseGrenade(slot);
        else enemyFire(slot,gear,hands);
        return;
    }
    const unsigned group = gear.group;
    unsigned &loaded = inv.loaded[group], &reserve = inv.reserve[group];
    const auto &view=map.viewModel(inv.selected);
    const unsigned capacity = gear.capacity>0 ? unsigned(gear.capacity) : 0;
    auto magazine=[&](unsigned side) -> unsigned & { return side ? inv.leftRounds : loaded; };
    auto refill=[&](unsigned side) {
        return loadMagazine(magazine(side),reserve,capacity);
    };
    const auto &rule = gear.actions[alternate];
    if (busy[0] && (hands!=2 || busy[1])) {
        if ((held || pressed) && (state.change[0].busy() || state.change[1].busy()))
            ++actions.triggerDuringChange;
        return;
    }
    if (rule.kind==14 && alternate) {
        // The secondary action returns before gunPlayerFire resets
        // the throw clock or charges ammunition. A press made during
        // stow can still detonate on the first eligible held tick.
        if (detonateInput(pressed,held,state.age[0],rule)) {
            const unsigned selected=detonateRemote(slot);
            actions.manual+=selected;
            if (selected && !pressed) ++actions.heldDetonations;
            if (!reserve) {
                inv.selected=nextLoaded(slot);
                ++actions.emptyDetonators;
            }
        }
        return;
    }
    // gunReload checks the last shot age before allowing the transfer.
    // A capacity of -1 draws from reserve directly and cycles after firing.
    const unsigned delay=view.reloadGuard;
    unsigned hand=state.hand%hands;
    auto beginReload=[&](unsigned side,bool cycle) {
        if (!cycle && !refill(side)) return;
        state.recoil[side].dry=false;
        ++actions.reloads;
        if (side) ++actions.leftReloads;
        if (cycle) ++actions.cycles;
        state.needsCycle=false;
        if (gear.primary==24) ++actions.breakActions;
        state.reload[side].duration=gear.primary==24 ? 1380 : gear.primary==8 ? 800 : 840;
        session.effect(gear.primary==8 ? 215 : 138);
    };
    {
        // Manual reload and released triggers are evaluated per hand.
        // A fresh press belongs only to the gun selected below.
        for (unsigned i=0;i<hands;++i) {
            if (busy[i] || (!reload && (held || pressed))) continue;
            const bool cycle=state.needsCycle && reserve;
            const bool fill=capacity && reserve && magazine(i)<capacity && (reload || !magazine(i));
            if (!cycle && !fill) continue;
            busy[i]=true;
            if (state.recoil[i].guarded(delay)) continue;
            if (reload) ++actions.manualRefills;
            else ++actions.idleRefills;
            beginReload(i,cycle);
        }
        if (hands==2) {
            const bool right=!busy[0] && loaded>=rule.cost;
            const bool left=!busy[1] && inv.leftRounds>=rule.cost;
            if (pressed || held) {
                const auto &primary=gear.actions[0];
                const unsigned gap=(pressed ? primary.pressTicks : primary.repeatTicks)/2;
                hand=pairedTrigger(state.age[0],leftBefore,state.age[1],!busy[0],!busy[1],
                                   loaded>=rule.cost,inv.leftRounds>=rule.cost,
                                   pressed ? rule.pressTicks : rule.repeatTicks,gap);
                if (hand==2) {
                    if (right && leftBefore<gap && state.age[1]>=gap) ++actions.pairedWaits;
                    return;
                }
                ++actions.playerAttempts[hand];
            } else {
                if (!right && !left && (busy[0] || busy[1])) return;
                hand=left && (!right || state.age[1]>state.age[0]) ? 1 : 0;
            }
        } else if (busy[0]) return;
    }
    unsigned &stock = capacity ? magazine(hand) : reserve;
    if (stock<rule.cost) {
        if (rule.kind==14 && remoteReady(slot)) return;
        if ((capacity || stock) && (held || pressed || reload)) {
            // A dry trigger keeps the gun in hand. Never apply a shot
            // impulse, spend ammo or show a flash for this contact.
            if ((!held && !pressed) ||
                state.age[hand]<(pressed ? rule.pressTicks : rule.repeatTicks)) return;
            auto &r=state.recoil[hand];
            if (!capacity) {
                r.shotAge=0;
                if (reserveClick(state.age[hand],state.needsCycle)) {
                    session.effect(187);
                    ++foreground.dryClicks;
                    ++actions.reserveClicks;
                }
                return;
            }
            r.shotAge=-1;
            r.pumpPending=false;
            if (pressRefill(pressed,state.age[hand],rule.pressTicks,stock,reserve,rule.cost)) {
                ++actions.pressRefills;
                beginReload(hand,false);
                return;
            }
            if (!pressed && reserve>=rule.cost) ++actions.heldDry;
            r.dry=true;
            if (gear.primary!=8 && gear.primary!=11 && gear.primary!=13)
                r.slide=.4f*view.travel;
            if (gear.primary==9 || gear.primary==23) r.lever[0]=view.lever[0].limit;
            if (state.age[hand]>=6) {
                session.effect(187);
                ++foreground.dryClicks;
                state.age[hand]=0;
            }
            return;
        }
        if (!held && !pressed && state.recoil[hand].guarded(delay)) return;
        if (!inv.keepEmpty) {
            const unsigned best=nextLoaded(slot);
            inv.selected = best;
        }
        return;
    }
    if (!held && !pressed) return;
    if (state.age[hand]<(pressed ? rule.pressTicks : rule.repeatTicks)) return;
    state.age[hand] = 0;
    if (!rule.supported()) { ++actions.specialRequests; return; }
    // gunPlayerFire skips only the debit. An empty gun still needs ammunition.
    if (!(rules.cheats&Rules::InfiniteAmmo) && !(rules.flags&0x80))
        stock -= rule.cost;
    state.hand = (hand+1)%hands;
    // gunPlayerFire starts the mechanism and repeat clock at trigger
    // acceptance. Only playerFireShots releases the projectile and kick.
    auto &r=state.recoil[hand];
    r.dry=false;
    r.shotAge=0;
    r.alternate=alternate;
    r.spinSpeed=view.spin[alternate].speed;
    if (view.stages) r.stage=1;
    if (gear.primary==18) {
        auto &fuse=foreground.fuse[slot];
        if (!alternate) {
            fuse={TntFuse::Strike};
            ++foreground.primed;
            return;
        }
        fuse={TntFuse::Stow,.4f};
        ++foreground.quick;
    }
    if (view.windup) {
        r.pending=true;
        ++actions.windups;
        return;
    }
    discharge(slot,hand,dir,assisted ? &targetPoint : nullptr);
}

void Roster::discharge(unsigned slot,unsigned hand,Point dir,const Point *target)
{
    auto &state=actors[slot].action;
    auto &r=state.recoil[hand];
    const unsigned choice=state.weapon(hand);
    const auto &map=session.game().map();
    const auto &gear=map.equipment(choice);
    const auto &rule=gear.actions[r.alternate];
    Point p=handPoint(slot,hand,map.viewModel(choice).shotOrigin);
    ++foreground.launches[hand];
    if (target) {
        const auto delta=minus(*target,p);
        const float d2=length2(delta);
        if (d2>0) {
            dir=add({},delta,1/std::sqrt(d2));
            ++actions.assistedShots;
        } else target=nullptr;
    }
    // Both original line tests check the path to the barrel first. All
    // pellets from this hand share that contact for this simulation tick.
    auto &game=session.game();
    const auto eye=game.local().views[slot].eye;
    auto &hit=foreground.muzzleHit[slot][hand];
    const bool blocked=game.environment().collision().blocked(eye,p,rule.kind<=7 ? 48 : 112,&hit);
    if (blocked) {
        ++foreground.obstructed;
        p=add(eye,minus(p,eye),hit.fraction);
        hit.fraction=0;
    }
    if (game.environment().glassLeft()) hitGlass(eye,p,rule.power,slot,rule.kind);
    if (hand) ++actions.leftShots;
    if (throwRecovery(gear.primary)) {
        state.change[hand]={WeaponChange::Stow};
        ++actions.stows;
    } else if (gear.capacity==-1) state.needsCycle=true;
    state.muzzle.fire(time.level,hand,rule.kind);
    const auto &view=map.viewModel(choice);
    if (view.flashPart && gear.primary!=4) {
        auto &random=session.sequence();
        r.flashAngle=360.f*unit(random);
        if (gear.primary==1 || gear.primary==19) {
            const unsigned sector=random.next()%6;
            r.flashAngle=60.f*sector+5.f*(unit(random)-.5f);
        }
    }
    // playerFireShots clears the first chamber, then the remaining
    // chambers in descending order. Partial loads use the same order.
    if (gear.primary==11 && r.drum) {
        if (r.drum&4) r.drum&=~4u;
        else for (unsigned bit=1u<<9;bit>=8;bit>>=1)
            if (r.drum&bit) { r.drum&=~bit; break; }
    }
    r.kick=rule.kick;
    r.slide=map.viewModel(choice).travel;
    r.pitch=-200.f*rule.kick*rule.lift;
    r.vibration=1;
    r.motor=rule.motor;
    if (r.drift<.05f) {
        auto &random=session.sequence();
        r.startDrift(rule.drift,{unit(random),unit(random),unit(random)});
    }
    if (gear.primary==22) sparkGun(slot,hand);
    emit(slot,hand,p,dir,rule,r.alternate,target!=nullptr,blocked ? hand+1 : 0);
    if (gear.primary==20) r.pumpPending=true;
    else if (map.cartridge(choice).model[r.alternate]) ejectCase(slot,hand);
}

unsigned Roster::hitGlass(Point from,Point to,float power,unsigned source,unsigned kind,bool crossing,bool *touched)
{
    auto &game=session.game();
    World::GlassBreak events[5];
    const unsigned broken=game.environment().hitGlass(from,to,power,session.sequence(),events,crossing,kind,touched);
    if (source<local) playerStats[source].glass+=broken;
    for (unsigned i=0;i<broken;++i) session.effectAt(events[i].cue,events[i].origin);
    return broken;
}

void Roster::crossGlass(unsigned slot,const SlidePath &path)
{
    // Match the movement query's squared reach. Sliding can turn the path,
    // so use each resolved segment before floor correction and step offsets.
    constexpr float reach=Body::radius-.03f;
    for (unsigned i=0;i<path.count;++i) {
        const auto &segment=path.segments[i];
        auto from=segment.from;
        const auto delta=minus(segment.to,from);
        const float square=length2(delta);
        if (!(square>0)) continue;
        from.y+=Body::height;
        const auto to=add(from,delta,std::sqrt((square+reach*reach)/square));
        const float speed=std::sqrt(square)/float(time.elapsed);
        unsigned broken;
        do {
            broken=hitGlass(from,to,10*speed,slot,0,true);
            for (unsigned j=0;j<broken;++j) damage(slot,{~0u,.1f+speed,-1});
        } while (broken==5);
    }
}

BodyPool::Candidates Roster::contactCandidates(Point from,Point to,float radius)
{
    ++actions.bodyQueries;
    actions.bodySlots+=count;
    // Include grazing contacts when the floating-point endpoint rounds
    // to the far side of a cell boundary. Exact tests still decide hits.
    return session.bodiesNear(from,to,radius+.001f);
}

// Collision normals are unit length and face the incoming shot.
// bulletTick keeps speed and starts the next segment just off the surface.
static constexpr bool reflectShot(Flight &f,Point hit,Point normal,float draw)
{
    const bool line=f.kind<=4;
    if (!(f.ricochet>0) || draw>f.ricochet || (!line && length2(f.velocity)<.5f)) return false;
    const auto v=f.velocity;
    const float projection=v.x*normal.x+v.y*normal.y+v.z*normal.z;
    f.velocity=add(v,normal,-2*projection);
    f.origin=add(hit,normal,.01f);
    f.observerOffset={};
    ++f.rebounds;
    if (line) f.ricochet*=f.ricochet;
    // Both branches converge on the same new-segment timer reset.
    f.age=0;
    return true;
}
static_assert([] {
    Flight f{};
    f.kind=2;
    f.age=7;
    f.ricochet=.5f;
    f.velocity={-3,4,0};
    f.observerOffset={1,2,3};
    if (reflectShot(f,{},{1,0,0},.51f) || !reflectShot(f,{},{1,0,0},.5f)) return false;
    if (f.velocity.x!=3 || length2(f.velocity)!=25 || f.ricochet!=.25f ||
        f.rebounds!=1 || f.age || f.origin.x!=.01f || length2(f.observerOffset)) return false;
    f.kind=5;
    f.age=8;
    f.velocity={0,-.5f,0};
    if (reflectShot(f,{},{0,1,0},0)) return false;
    f.velocity.y=-1;
    return reflectShot(f,{},{0,1,0},.2f) && f.velocity.y==1 && !f.age && f.ricochet==.25f;
}());

bool Roster::advanceFlight(Flight &f)
{
    const auto *block=f.blockedHand ? &foreground.muzzleHit[f.source][f.blockedHand-1] : nullptr;
    f.blockedHand=0;
    if (ActionRule::attached(f.kind)) return advanceAttachment(f,block);
    if (ActionRule::thrown(f.kind)) return advanceThrown(f,block);
    if (f.kind>=8) return advanceBurstFlight(f,block);
    if (block) {
        const auto draw=session.sequence().next();
        if (f.kind<=4) effects.impactSmoke(f.origin,session.sequence());
        const unsigned family=block->roomSurface ?
            session.game().environment().markSurface(f.origin,block->normal,f.kind,session.sequence()) : 0;
        session.surfaceImpact(f.kind,f.origin,family,draw);
        ++actions.stopped;
        return false;
    }
    const unsigned ticks = std::min(time.elapsed,120u-f.age);
    const Point d = add({},f.velocity,float(ticks));
    auto &game=session.game();
    // A player's own shot can return after the initial 50 ms.
    const auto ignore=f.source<local && f.age>3 ? ~0u : f.source;
    const auto hit=shotContact(ignore,f.origin,d,f.rebounds ? ~0u : f.mount);
    const auto nearest=hit.fraction;
    const auto target=hit.target,region=hit.region;
    const Point end = add(f.origin,d,std::min(1.f,nearest));
    auto &world=game.environment();
    SegmentHit wall{};
    const bool checkGlass=world.glassLeft()!=0;
    const bool smoke=f.kind<=4;
    const bool blocked=world.collision().blocked(f.origin,end,114,&wall);
    const Point contactPoint=add(f.origin,minus(end,f.origin),wall.fraction);
    recordNoise(f.source,f.kind,contactPoint);
    if (checkGlass) {
        bool touched=false;
        hitGlass(f.origin,contactPoint,f.power,f.source,f.kind,false,&touched);
        if (touched && f.ricochet>0) {
            f.ricochet=0;
            ++actions.glassStops;
        }
    }
    if (blocked && (wall.fraction<1 || target==~0u)) {
        const auto draw=session.sequence().next();
        if (smoke) effects.impactSmoke(contactPoint,session.sequence());
        const unsigned family=wall.roomSurface ?
            world.markSurface(contactPoint,wall.normal,f.kind,session.sequence()) : 0;
        session.surfaceImpact(f.kind,contactPoint,family,draw);
        f.age+=ticks;
        if (f.age<120 && f.ricochet>0 && reflectShot(f,contactPoint,wall.normal,unit(session.sequence()))) {
            if (smoke) ++actions.reflectedLines;
            else ++actions.reflectedPulses;
            return true;
        }
        ++actions.stopped;
        return false;
    }
    if (target<count) {
        const auto &victim = actors[target];
        const float yaw = victim.yaw*radians;
        const bool rear = d.x*std::sin(yaw)+d.z*std::cos(yaw)>0;
        ++actions.contacts;
        session.actorImpact(contactPoint);
        // Only the conventional projectile branch sets stat 61's flag.
        if (smoke && f.rebounds && f.source<count) ++actors[f.source].stats.ricochetHits;
        damage(target,{f.source,f.power,int(f.kind),region,false,rear,d,contactPoint,true});
        return false;
    }
    if (target!=~0u) {
        session.surfaceImpact(f.kind,contactPoint,0,session.sequence().next());
        hitBase(target-count,f.power,f.source,f.kind);
        return false;
    }
    f.origin = end;
    f.age += ticks;
    if (f.age==120) { ++actions.expired; return false; }
    return true;
}

bool Roster::updateActions()
{
    sampleFailed = false;
    // All hands and event markers use one simulation clock. Drawing
    // additional cameras never advances the random sequence.
    const float phase=float(time.level%360)*radians;
    foreground.wave=Effects::wave(phase);
    foreground.rising=risingHalf(Effects::wave(float((time.level+359)%360)*radians),foreground.wave);
    const float clock=time.level/20.f;
    foreground.shake={Effects::wave(clock*1.1f),Effects::wave(clock),Effects::wave(clock*1.2f)};
    Match::TurretShot shots[9];
    auto &game=session.game();
    const unsigned fired=game.tickTurrets(collectors.get(),local,session.sequence(),shots);
    for (unsigned i=0;i<fired;++i) {
        const auto &shot=shots[i];
        const auto &rule=*shot.rule;
        session.effectAt(rule.sound(rules),game.defensePosition(shot.mount));
        if (flying==flightLimit) { ++actions.exhausted; continue; }
        auto &f=flights[flying++];
        f={shot.origin,shot.direction,~0u,rule.kind,0,rule.power};
        f.mount=shot.mount;
        f.ricochet=rule.ricochet;
        if (ActionRule::movingModel(rule.kind)) {
            const auto room=game.environment().roomAt(shot.origin,.1f,0xffff);
            f.room=room ? uint16_t(room) : shot.room;
            f.axis={0,1,0};
            f.angle=std::atan2(shot.direction.x,shot.direction.z)/radians+180.f;
        }
    }
    tickCases();
    tickHeads();
    // Install every player's swing before any visibility or shot query
    // can sample a target for this simulation tick.
    for (unsigned i=0;i<local;++i) {
        auto &a=actors[i];
        auto &strike=a.pose.strike;
        if (!a.active || a.action.armed() || equipment(i).selected || !rules.gunAllowed(equipment(i).bag)) { strike={}; continue; }
        if (strike.clip) {
            strike.advance(time.elapsed/60.f,1.1f,false);
            if (strike.seconds>=strike.clip->duration()) strike={};
        }
        const auto &pad=session.input(i);
        const auto &buttons=session.profile(i);
        if (pad.pressed&(buttons.previous|buttons.next)) { strike={}; continue; }
        if (!strike.clip && (pad.held&(buttons.primary|buttons.secondary))) {
            strike={bank.get(a.clipOffset ? 503 : 465),0,a.scale};
            if (!strike.clip) return false;
            punches[i]={};
            ++actions.punches;
            // gunUpdate compares the normalized draw to one half and
            // passes the attacking prop position to soundStart.
            session.effectAt(unit(session.sequence())>.5f ? 171 : 172,a.feet);
        }
    }
    const bool awards=rules.mode<=5 && !(rules.flags&32);
    for (unsigned i=0;i<(awards ? count : local);++i) {
        auto &a=actors[i];
        if (!a.active || a.spawnWait) continue;
        const auto &inv=equipment(i);
        const auto &guns=a.action;
        const unsigned choice=i<local ? (guns.selected ? guns.selected : guns.leftChoice) : inv.selected;
        if (!rules.gunAllowed(inv.bag) || choice>32 || (!choice && !a.pose.strike.clip)) continue;
        if (i<local) playerStats[i].held[choice]+=time.elapsed;
        // The shared duration and percentage factors cancel when comparing
        // each entrant's weapon time to the match mean.
        if (awards) a.stats.holdWeapon(session.game().map().equipment(choice).rank,time.elapsed);
    }
    if (awards && local>=2) for (unsigned i=0;i<local;++i)
        playerStats[i].seenTicks+=__builtin_popcount(actors[i].seenBy)*time.elapsed;
    checkAimVisibility();
    prepareSights();
    for (unsigned i=0; i<count; ++i) if (actors[i].active && !actors[i].spawnWait) act(i);
    unsigned out = 0;
    for (unsigned i=0; i<flying; ++i) {
        const bool keep=advanceFlight(flights[i]);
        if (keep && flights[i].kind>=8)
            recordNoise(flights[i].source,flights[i].kind,flights[i].origin);
        if (keep && out!=i) flights[out]=flights[i];
        // A later projectile can kill a bot and scan the full array
        // mid-compaction. Retired or copied mines have no second link.
        if ((!keep || out!=i) && flights[i].kind==14) flights[i].attachment.linked=false;
        if (keep) ++out;
    }
    flying = out;
    advanceBursts();
    if (sampleFailed) return false;
    for (unsigned i=0; i<count; ++i) {
        if (!collectors[i].active || actors[i].active) continue;
        collectors[i].active=false;
    }
    return true;
}
}
