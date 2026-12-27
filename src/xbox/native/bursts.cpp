#include "roster.h"
#include <cmath>

namespace tsx {
namespace {
Point offset(Point p,Point d,float t)
{
    return {p.x+t*d.x,p.y+t*d.y,p.z+t*d.z};
}
float dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }

// planetspawnPropTick converts the alpha wave to an unsigned value.
// The delayed bottom wave is negative before the rise and after the fall.
// Preserve the authored 1.1 peak, which exceeds 127 in the packed byte.
constexpr unsigned columnAlpha(float opacity)
{
    return opacity>0.f ? unsigned(opacity*127.f) : 0;
}
static_assert(!columnAlpha(-1.1f) && !columnAlpha(0.f) &&
              columnAlpha(.5f)==63 && columnAlpha(1.1f)==139);

// The original props turn from creation, including ticks spent at zero
// scale. The four sphere pieces start a quarter turn apart on both axes.
constexpr unsigned spawnAngle(unsigned model,unsigned initial,unsigned ticks)
{
    const unsigned speed=model>=304 ? 6 : model>=300 ? 10 : model>=296 ? 8 : 0;
    return (initial+ticks*speed)%360;
}
static_assert(spawnAngle(294,0,40)==0 && spawnAngle(304,0,60)==0 &&
              spawnAngle(300,0,22)==220 && spawnAngle(296,0,13)==104 &&
              spawnAngle(299,270,12)==6);

// explosionDamage selects the range by projectile kind, independently
// of the sprite style. The default entry also uses the widest range.
constexpr float blastRadius(unsigned kind)
{
    return kind==8 || kind==9 ? 3.f : kind>=10 && kind<=12 ? 4.f : 5.f;
}
static_assert(blastRadius(8)==3 && blastRadius(9)==3 &&
              blastRadius(10)==4 && blastRadius(12)==4 &&
              blastRadius(13)==5 && blastRadius(18)==5 && blastRadius(19)==5);

enum class Chain { Skip, Burst, Release };
constexpr Chain chainAction(unsigned kind,unsigned stage,float distanceSquared)
{
    if (!ActionRule::attached(kind) || distanceSquared>=4.5f*4.5f) return Chain::Skip;
    if (kind==16) return stage<2 ? Chain::Release : Chain::Skip;
    return Chain::Burst;
}
static_assert(chainAction(13,0,0)==Chain::Skip && chainAction(17,0,0)==Chain::Skip &&
              chainAction(14,0,20.25f)==Chain::Skip && chainAction(14,0,20.249f)==Chain::Burst &&
              chainAction(15,0,0)==Chain::Burst && chainAction(16,0,0)==Chain::Release &&
              chainAction(16,1,0)==Chain::Release && chainAction(16,2,0)==Chain::Skip);

Matrix propPose(Point origin,Point rotation)
{
    constexpr float radians=.017453292519943295f;
    const auto [x,y,z]=rotation;
    const float sx=std::sin(x*radians),cx=std::cos(x*radians);
    const float sy=std::sin(y*radians),cy=std::cos(y*radians);
    const float sz=std::sin(z*radians),cz=std::cos(z*radians);
    // Z, then X, then Y. The last component is reserved for model opacity.
    return {{{cz*cy+sz*sx*sy,sz*cx,-cz*sy+sz*sx*cy,0},
             {-sz*cy+cz*sx*sy,cz*cx,sz*sy+cz*sx*cy,0},
             {cx*sy,-sx,cx*cy,0},
             {origin.x,origin.y,origin.z,1}}};
}

Point socket(const Matrix &m,Point p)
{
    const auto *r=m.rows;
    return {r[3].x+p.x*r[0].x+p.y*r[1].x+p.z*r[2].x,
            r[3].y+p.x*r[0].y+p.y*r[1].y+p.z*r[2].y,
            r[3].z+p.x*r[0].z+p.y*r[1].z+p.z*r[2].z};
}
}

void Roster::hitBase(unsigned base,float power,unsigned source,unsigned kind)
{
    auto &game=session.game();
    if (game.targetBroken(base)) return;
    if (game.crateTarget(base)) {
        const unsigned before=game.crateStage(base);
        game.damageDefense(base,power);
        // crateDamage runs both transitions for a single heavy impact.
        // The explosion and burst 15 are visual. No secondary damage.
        const auto center=game.defenseCenter(base);
        auto &rng=session.sequence();
        for (unsigned stage=before;stage<game.crateStage(base);++stage) {
            effects.explode(center,0,rng);
            effects.gunSmoke(center,rng);
            session.effectAt(98+rng.next()%6,center);
        }
        return;
    }
    game.damageDefense(base,power);
    if (!game.targetBroken(base)) return;
    auto &batch=bursts[burstCursor];
    if (!batch.targets) batch.firstTarget=destroyed;
    ++batch.targets;
    auto &entry=destructions[destroyed++];
    const auto center=game.destructionOrigin(base);
    entry.event={center,source,kind};
    if (game.gunTarget(base)) {
        const bool deer=game.defenseModel(base)==423;
        auto &rng=session.sequence();
        effects.explode(center,deer ? 0 : 1,rng);
        effects.gunSmoke(center,rng);
        session.effectAt(98+rng.next()%(deer ? 6 : 5),center);
        ++actions.gunsDestroyed;
        return;
    }
    const bool blue=game.defenseModel(base)==201;
    if (blue) {
        session.effect(24);
        entry.cue=10;
    } else session.effectAt(98+session.sequence().next()%6,center);
    effects.explode(center,blue ? 2 : 5,session.sequence());
    if (rules.mode==6) effects.debris(center,game.defensePosition(base).y,blue,session.sequence());
}

void Roster::burstAt(const Flight &f,Point center,unsigned style)
{
    auto &rng=session.sequence();
    session.effectAt(98+rng.next()%6,center);
    effects.explode(center,style,rng);
    if (ActionRule::attached(f.kind)) effects.impactSmoke(center,rng);
    // Each flight can publish only one event before leaving the pool.
    auto &batch=bursts[burstCursor];
    batch.events[batch.count++]={center,f.source,f.kind};
    ++actions.bursts;
}

bool Roster::advanceBurstFlight(Flight &f,const SegmentHit *obstruction)
{
    auto &game=session.game();
    const auto &collision=game.environment().collision();
    const Point before=f.origin, d=f.velocity;
    const bool timed=f.kind==10 || f.kind==13;
    const bool accelerating=f.kind<=9;
    ++f.age;
    if (accelerating && f.age>=Effects::flightTicks) { ++actions.expired; return false; }
    SegmentHit hit=obstruction ? *obstruction : SegmentHit{};
    bool impact=obstruction || collision.blocked(f.origin,offset(f.origin,d,1),114,&hit);
    if (!timed && !obstruction) {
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
                hit.roomSurface=false;
                impact=true;
            }
        }
        for (unsigned i=0;i<game.damageTargets();++i) {
            if (i==f.mount || game.targetBroken(i)) continue;
            const float t=game.defenseContact(i,f.origin,d);
            if (t<=hit.fraction) {
                hit.fraction=t;
                hit.roomSurface=false;
                impact=true;
            }
        }
    }
    if (game.environment().glassLeft()) hitGlass(f.origin,offset(f.origin,d,hit.fraction),f.power,f.source,f.kind);
    if ((impact && !timed) || f.age>=Effects::flightTicks) {
        const Point center=offset(f.origin,d,impact ? hit.fraction : 0);
        const unsigned style=accelerating || f.kind==13 ? 0 : timed ? 4 : f.kind==11 ? 2 : 3;
        burstAt(f,center,style);
        if (impact && hit.roomSurface)
            game.environment().markSurface(center,hit.normal,f.kind,session.sequence());
        return false;
    }
    if (impact) {
        f.origin=offset(offset(f.origin,d,hit.fraction),hit.normal,.01f);
        const Point reflected=offset(d,hit.normal,-2*dot(d,hit.normal));
        f.velocity=offset({},reflected,.7f);
        if (dot(f.velocity,f.velocity)<.0025f) f.velocity={};
        else {
            f.velocity.y-=1.f/120;
            if (f.rebounds<4) session.effectAt(179+f.rebounds,f.origin);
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
    followFlight(f,before);
    effects.trail(f.origin,f.kind,f.age,session.sequence(),f.trailHandle);
    return true;
}

void Roster::followFlight(Flight &f,Point before)
{
    const Point delta{f.origin.x-before.x,f.origin.y-before.y,f.origin.z-before.z};
    const auto room=session.game().environment().graph().follow(f.room,before,delta);
    if (room!=f.room) ++actions.flightCrossings;
    f.room=uint16_t(room);
}

bool Roster::advanceThrown(Flight &f,const SegmentHit *obstruction)
{
    ++f.age;
    const bool timed=ActionRule::timedThrow(f.kind);
    if (timed) {
        // Preserve the original single-precision clock and comparison at
        // the start of each tick, including while the model is stationary.
        f.elapsedSeconds+=1.f/60;
        if (f.elapsedSeconds>=(f.kind==17 ? 1.7f : 1.f)) {
            ++actions.timedBursts;
            burstAt(f,f.origin,4);
            return false;
        }
        if (f.settled) {
            f.rotation=f.angularVelocity;
            f.rotation.x+=90;
            f.angularVelocity=offset({},f.angularVelocity,.95f);
            effects.timedTrail(f.origin,f.age,session.sequence(),f.trailHandle,f.sparkHandle,false);
            return true;
        }
    }
    if (f.fadeTicks) {
        if (--f.fadeTicks) return true;
        ++actions.faded;
        return false;
    }
    auto &world=session.game().environment();
    const auto before=f.origin,d=f.velocity;
    Point from=before;
    const float inset=timed || obstruction ? 0.f : .07f;
    from.y-=inset;
    const auto to=offset(from,d,1);
    SegmentHit hit=obstruction ? *obstruction : SegmentHit{};
    bool impact=obstruction || world.collision().blocked(from,to,112,&hit);
    unsigned target=count,region=0;
    if (!timed && !obstruction) {
        auto nearby=contactCandidates(from,to,contactRadius);
        for (unsigned i=nearby.next();i<count;i=nearby.next()) {
            ++actions.bodyCandidates;
            if (!actors[i].active || i==f.source) continue;
            Point normal{};
            unsigned part=0;
            const float t=traceActor(i,from,d,part,nullptr,&normal);
            if (t>hit.fraction) continue;
            hit={t,normal};
            target=i;
            region=part;
            impact=true;
        }
    }
    const auto end=offset(from,d,hit.fraction);
    if (world.glassLeft()) hitGlass(from,end,f.power,f.source,f.kind);
    if (!impact) {
        f.origin=offset(before,d,1);
        f.velocity.y-=1.f/120;
        f.velocity=offset({},f.velocity,.99f);
        f.rotation=offset(f.rotation,f.angularVelocity,1);
        for (float *a:{&f.rotation.x,&f.rotation.y,&f.rotation.z}) {
            if (*a<0) *a+=360;
            if (*a>=360) *a-=360;
        }
    } else {
        if (target<count) {
            damage(target,{f.source,f.power,int(f.kind),region,false,false,f.velocity,end,true});
            ++actions.contacts;
        }
        const auto n=hit.normal;
        f.origin=offset(end,n,.01f);
        f.origin.y+=inset;
        const auto reflected=offset(d,n,-2*dot(d,n));
        f.velocity=timed ? offset({},reflected,.7f) :
                           Point{.4f*reflected.x,.5f*reflected.y,.4f*reflected.z};
        if (timed && dot(f.velocity,f.velocity)<.0025f) {
            f.velocity={};
            f.angularVelocity=f.rotation;
            f.settled=true;
            ++actions.settled;
        } else if (!timed && target==count && n.y>.8f && dot(f.velocity,f.velocity)<.0064f) {
            constexpr float degrees=57.295779513f;
            f.rotation.x=90+degrees*std::atan2(n.z,n.y);
            f.rotation.z=-degrees*std::atan2(n.x,std::sqrt(n.y*n.y+n.z*n.z));
            f.velocity={};
            f.fadeTicks=200;
            ++actions.settled;
        } else {
            f.velocity.y-=1.f/120;
            f.angularVelocity=offset({},f.angularVelocity,.9f);
            f.angularVelocity.x=-f.angularVelocity.x;
            if (!timed) session.effectAt(136,f.origin);
            else if (f.rebounds<4) session.effectAt(179+f.rebounds,f.origin);
            ++f.rebounds;
            ++actions.rebounds;
        }
    }
    followFlight(f,before);
    if (timed) effects.timedTrail(f.origin,f.age,session.sequence(),f.trailHandle,f.sparkHandle,true);
    return true;
}

bool Roster::advanceProximity(Flight &f)
{
    auto &m=f.attachment;
    auto &world=session.game().environment();
    const auto root=propPose(f.origin,f.rotation);
    auto &clip=m.clip;
    auto &core=m.core;
    auto move=[&](Flight::Attachment::Piece &part) {
        const auto next=world.graph().follow(part.room,part.center,part.velocity);
        if (next) part.room=uint16_t(next);
        part.center=offset(part.center,part.velocity,1);
        part.velocity.y-=.006f;
    };
    // Local sockets from the base mesh. The pieces acquire independent
    // rooms when they leave the parent, even across a portal boundary.
    if (m.stage<2) {
        clip.center=socket(root,{.000674f,.163311f,-.055302f});
        clip.rotation=f.rotation;
        clip.room=f.room;
    } else {
        move(clip);
        clip.rotation.x+=16;
        clip.rotation.z-=12;
        if (m.normal.y>.95f && clip.center.y<m.floor) {
            clip.center.y=m.floor;
            clip.velocity=offset({},clip.velocity,.5f);
            clip.velocity.y=-clip.velocity.y;
        }
    }
    if (m.stage<4) {
        core.center=socket(root,{0,.088052f,0});
        core.rotation=f.rotation;
        core.room=f.room;
    } else {
        const Point end=offset(core.center,core.velocity,1);
        if (world.glassLeft()) hitGlass(core.center,end,f.power,f.source,f.kind);
        if (f.elapsedSeconds>.65f || world.collision().blocked(core.center,end,48)) {
            burstAt(f,core.center,0);
            ++actions.proximity;
            return false;
        }
        move(core);
    }
    switch (m.stage) {
    case 0:
        if (f.elapsedSeconds>3) { ++m.stage; f.elapsedSeconds=0; }
        break;
    case 1: {
        auto nearby=contactCandidates(f.origin,f.origin,5);
        for (unsigned i=nearby.next();i<count;i=nearby.next()) {
            if (!actors[i].active) continue;
            auto p=actors[i].feet;
            p.y+=1;
            const Point d=offset(p,f.origin,-1);
            if (dot(d,d)<25 && !world.collision().blocked(f.origin,p,0xfffd)) {
                ++m.stage;
                break;
            }
        }
        break;
    }
    case 2: {
        auto random=[&]() { return float(session.sequence().next())*0x1p-32f; };
        m.floor=f.origin.y;
        clip.velocity={.1f*(m.normal.x+random()-.5f),.1f*(1+random()),
                       .1f*(m.normal.z+random()-.5f)};
        ++m.stage;
        break;
    }
    case 3:
        if (f.elapsedSeconds>.75f) {
            core.velocity={.08f*m.normal.x,.15f*m.normal.y,.08f*m.normal.z};
            f.elapsedSeconds=0;
            ++m.stage;
        }
        break;
    case 4: ++m.stage; break;
    }
    if (m.sounds < unsigned(f.elapsedSeconds*.5f)) {
        ++m.sounds;
        session.effectAt(193,f.origin);
    }
    return true;
}

bool Roster::advanceAttachment(Flight &f,const SegmentHit *obstruction)
{
    auto &m=f.attachment;
    auto &world=session.game().environment();
    ++f.age;
    f.elapsedSeconds+=1.f/60;
    if (f.kind==14 && m.linked && f.settled && f.source>=local && f.source<count &&
        actors[f.source].active && f.elapsedSeconds>2.65f) {
        const auto delta=offset(f.origin,actors[f.source].feet,-1);
        m.triggered=dot(delta,delta)>49 || f.elapsedSeconds>6;
    }
    if (m.triggered || (f.kind==15 && f.elapsedSeconds>=6)) {
        burstAt(f,f.origin,0);
        return false;
    }
    if (f.settled && m.host!=~0u) {
        if (m.host>=count || !followAttachment(f)) {
            m.host=~0u;
            f.settled=false;
            ++actions.released;
        } else f.origin=offset(f.origin,m.normal,.015f);
    }
    if (!f.settled) {
        const auto before=f.origin,end=offset(before,f.velocity,1);
        SegmentHit hit=obstruction ? *obstruction : SegmentHit{};
        bool contact=obstruction || world.collision().blocked(before,end,112,&hit);
        auto nearby=contactCandidates(before,end,contactRadius);
        for (unsigned i=obstruction ? count : nearby.next();i<count;i=nearby.next()) {
            if (!actors[i].active || i==f.source) continue;
            unsigned region=0;
            Point normal{};
            Flight::Attachment candidate{};
            const float t=traceActor(i,before,f.velocity,region,nullptr,&normal,&candidate);
            if (t>hit.fraction) continue;
            hit={t,normal};
            m.host=i;
            m.generation=actors[i].respawns;
            m.model=actors[i].model;
            m.weights=candidate.weights;
            m.facing=candidate.facing;
            for (unsigned j=0;j<3;++j) m.vertices[j]=candidate.vertices[j];
            contact=true;
        }
        f.origin=offset(before,f.velocity,hit.fraction);
        if (world.glassLeft()) hitGlass(before,f.origin,f.power,f.source,f.kind);
        if (contact) {
            m.normal=hit.normal;
            f.origin=offset(f.origin,m.normal,.015f);
            f.velocity={};
            f.settled=true;
            ++actions.mounted;
            session.effectAt(194,f.origin);
        } else {
            f.velocity.y-=1.f/120;
            f.rotation.y+=12;
        }
        followFlight(f,before);
    }
    if (f.settled) {
        const auto n=m.normal;
        constexpr float degrees=57.295779513f;
        f.rotation={degrees*std::atan2(n.z,n.y),0,
                    -degrees*std::atan2(n.x,std::sqrt(n.y*n.y+n.z*n.z))};
    }
    if (f.kind==16) return advanceProximity(f);
    if (f.kind==15) {
        f.spin+=.1f;
        f.angle+=f.spin;
        if (f.angle>360) f.angle-=360;
        if (int(m.sounds)<int(2*f.elapsedSeconds-1)) {
            ++m.sounds;
            if (m.sounds<=10) session.effectAt(m.sounds==10 ? 192 : 191,f.origin);
        }
    }
    return true;
}

void Roster::detach(unsigned slot,Point direction)
{
    auto &a=actors[slot];
    const auto *pose=contactPose(slot);
    if (!pose || !a.room) return;
    if (heads.count==headLimit) {
        heads.first=(heads.first+1)%headLimit;
        --heads.count;
        ++heads.evicted;
    }
    auto &piece=heads.items[(heads.first+heads.count++)%headLimit];
    piece={};
    piece.model=a.headModel;
    piece.room=a.room;
    piece.basis=pose[a.contactMesh->rig()[11].output].world;
    const auto &origin=piece.basis.rows[3];
    piece.center={origin.x,origin.y,origin.z};
    const float scale=rules.cheats&1 ? 2.f : rules.cheats&2 ? .5f : 1.f;
    for (unsigned i=0;i<3;++i) {
        auto &axis=piece.basis.rows[i];
        axis.x*=scale; axis.y*=scale; axis.z*=scale;
    }
    // headPropTick adds upward bias before normalizing to 12 units/s.
    direction.y+=.5f;
    const float length=std::sqrt(dot(direction,direction));
    piece.velocity=length>.001f ? offset({},direction,.2f/length) : Point{0,.2f,0};
    piece.spin={15,0,0};
    a.detached=true;
    ++heads.spawned;
    session.effectAt(211,piece.center);
}

void Roster::tickHeads()
{
    auto &world=session.game().environment();
    for (unsigned i=0;i<heads.count;++i) {
        auto &h=heads.items[(heads.first+i)%headLimit];
        if (++h.age>=240 || !h.room || !dot(h.velocity,h.velocity)) continue;
        const Point before=h.center;
        auto &v=h.velocity;
        SegmentHit hit{};
        if (world.collision().blocked(before,offset(before,v,1),48,&hit)) {
            ++heads.bounces;
            h.center=offset(offset(before,v,hit.fraction),hit.normal,.02f);
            v=offset(v,hit.normal,-2*dot(v,hit.normal));
            v={v.x*.6f,v.y*.6f,v.z*.6f};
            if (hit.normal.y>.5f && dot(v,v)<.001f) v={};
            h.spin={v.z*120,0,-v.x*120};
        } else {
            h.center=offset(before,v,1);
            v={v.x*.98f,(v.y-1.f/120)*.98f,v.z*.98f};
        }
        h.rotation=offset(h.rotation,h.spin,1);
        h.room=uint16_t(world.graph().follow(h.room,before,offset(h.center,before,-1)));
    }
    while (heads.count && heads.items[heads.first].age>=240) {
        heads.first=(heads.first+1)%headLimit;
        --heads.count;
    }
}

void Roster::advanceCase(SpentCase &piece)
{
    auto &v=piece.velocity;
    if (!v.x && !v.y && !v.z) return;
    const auto before=piece.center;
    piece.center=offset(before,v,1);
    piece.rotation=offset(piece.rotation,piece.spin,1);
    v.y-=.00272222236f;
    v.x*=.97f;
    v.z*=.97f;
    if (piece.center.y<=piece.floor) {
        ++cases.bounces;
        piece.center.y=piece.floor;
        v={v.x*.5f,-v.y*.5f,v.z*.5f};
        if (v.y<.01f) v={};
        piece.spin={v.x*1000,0,v.z*1000};
    }
    const Point delta=offset(piece.center,before,-1);
    piece.room=uint16_t(session.game().environment().graph().follow(piece.room,before,delta));
}

void Roster::tickCases()
{
    // Ordered by launch time. Expire oldest entries before allowing new
    // shots to claim slots, including multiple hands firing this tick.
    for (unsigned i=0;i<cases.count;++i) {
        auto &piece=cases.items[(cases.first+i)%caseLimit];
        if (++piece.age<100) advanceCase(piece);
    }
    while (cases.count && cases.items[cases.first].age>=100) {
        cases.first=(cases.first+1)%caseLimit;
        --cases.count;
    }
}

bool Roster::placeSpawns(unsigned &placements,unsigned &used)
{
    // Sample once for the display. All cameras share the resulting poses.
    for (unsigned i=0;i<meshCount;++i) {
        auto &piece=spawnMeshes[i];
        if (piece.age<=0) continue;
        constexpr float pi=3.14159265359f;
        const auto phase=pi*float(piece.age)/piece.duration;
        const float wave=Effects::wave(phase);
        float width=1,height=wave;
        if (piece.model>=304) width=.9f;
        else if (piece.model>=300) width=piece.age<45 ? 1.f : wave;
        else if (piece.model>=296) width=wave;
        else height=2.9f+2.2f*Effects::wave(phase+pi);
        const auto degrees=spawnAngle(piece.model,piece.initialAngle,unsigned(piece.age)+piece.delay);
        const float angle=degrees*(pi/180.f);
        const float c=Effects::wave(angle+pi*.5f),s=Effects::wave(angle);
        const bool shell=piece.model>=296 && piece.model<300;
        const float cx=shell ? c : 1.f,sx=shell ? s : 0.f;
        const auto p=piece.center;
        // Scale local axes before applying pitch and yaw, once for all views.
        const Matrix root{{{c*width,0,-s*width,0},
                           {sx*s*height,cx*height,sx*c*height,0},
                           {cx*s*width,-sx*width,cx*c*width,0},{p.x,p.y,p.z,1}}};
        if (piece.model>=296) ++turnFrames[(piece.model-296)/4];
        auto &entry=flightPoses[used++];
        if (!session.game().placeSpawn(objects[placements],entry.pose,entry.windows,
                                       piece.room,piece.model,root)) return false;
        if (piece.model==294) {
            // Original bottom/top RGB pairs, packed as Xbox vertex BGRA.
            constexpr float ramps[][6]={{.931f,.69f,.958f,1,.9f,1},
                                        {1,.3f,.1f,1,.65f,.4f},{1,1,.2f,1,1,.4f}};
            auto pack=[](const float *rgb,float opacity) {
                const unsigned alpha=columnAlpha(opacity);
                return (alpha<<24)|(unsigned(rgb[0]*127)<<16)|
                       (unsigned(rgb[1]*127)<<8)|unsigned(rgb[2]*127);
            };
            const auto *rgb=ramps[piece.gradient];
            const float bottom=Effects::wave((piece.age/60.f-.2f)*pi);
            piece.colors={{},pack(rgb,1.1f*bottom),pack(rgb+3,1.1f*wave)};
            objects[placements].object.column=&piece.colors;
            if (bottom<0) {
                ++columnNegative;
                if (piece.colors.bottom>>24) ++columnLeaks;
            }
            ++columnFrames[piece.gradient];
        }
        ++placements;
        ++meshDraws;
    }
    return true;
}

bool Roster::placeFlights(unsigned &placements)
{
    // Simulation may compact the pool several times before a display.
    // Publish stable pose and clip addresses only after the final tick.
    unsigned used=0;
    if (!placeSpawns(placements,used)) return false;
    auto transformFor=[](const auto &piece) {
        const auto turn=propPose(piece.center,piece.rotation);
        Matrix transform=turn;
        for (unsigned j=0;j<3;++j) {
            const auto axis=piece.basis.rows[j];
            const auto *b=turn.rows;
            transform.rows[j]={axis.x*b[0].x+axis.y*b[1].x+axis.z*b[2].x,
                               axis.x*b[0].y+axis.y*b[1].y+axis.z*b[2].y,
                               axis.x*b[0].z+axis.y*b[1].z+axis.z*b[2].z,0};
        }
        return transform;
    };
    for (unsigned i=0;i<heads.count;++i) {
        const auto &piece=heads.items[(heads.first+i)%headLimit];
        if (!piece.room) continue;
        auto &entry=flightPoses[used++];
        if (!session.game().placeRigid(objects[placements],entry.pose,entry.windows,
                                       piece.room,piece.model,transformFor(piece))) return false;
        if (piece.age>180) entry.pose.root.world.rows[3].w=(240-piece.age)/60.f;
        ++placements;
        ++heads.draws;
    }
    for (unsigned i=0;i<cases.count;++i) {
        const auto &piece=cases.items[(cases.first+i)%caseLimit];
        if (!piece.room) continue;
        auto &entry=flightPoses[used++];
        if (!session.game().placeCase(objects[placements],entry.pose,entry.windows,
                                      piece.room,piece.model,transformFor(piece))) return false;
        ++placements;
        ++cases.placements;
    }
    for (unsigned i=0;i<flying;++i) {
        const auto &f=flights[i];
        if (!ActionRule::movingModel(f.kind)) continue;
        if (ActionRule::attached(f.kind)) {
            const auto &m=f.attachment;
            const auto base=propPose(f.origin,f.rotation);
            for (unsigned piece=0;piece<ActionRule::pieces(f.kind);++piece) {
                auto &entry=flightPoses[used++];
                auto transform=base;
                const uint16_t *room=&f.room;
                if (f.kind==15 && !piece) {
                    const float a=f.angle*.017453292519943295f;
                    const float c=std::cos(a),s=std::sin(a);
                    const auto x=base.rows[0],z=base.rows[2];
                    transform.rows[0]={c*x.x-s*z.x,c*x.y-s*z.y,c*x.z-s*z.z,0};
                    transform.rows[2]={s*x.x+c*z.x,s*x.y+c*z.y,s*x.z+c*z.z,0};
                } else if (f.kind==16 && piece) {
                    const auto &part=piece==1 ? m.clip : m.core;
                    room=&part.room;
                    transform=propPose(part.center,part.rotation);
                }
                if (!session.game().placeFlight(objects[placements],entry.pose,entry.windows,
                                                *room,f.kind,transform,piece)) return false;
                ++placements;
                ++actions.flightPlacements;
            }
            continue;
        }
        auto &entry=flightPoses[used++];
        if (ActionRule::thrown(f.kind)) {
            if (!session.game().placeFlight(objects[placements],entry.pose,entry.windows,f.room,
                                            f.kind,propPose(f.origin,f.rotation))) return false;
            if (f.fadeTicks) entry.pose.root.world.rows[3].w=float(f.fadeTicks)/200;
            ++actions.flightPlacements;
            ++placements;
            continue;
        }
        // The authored axis roll has the opposite sine signs to yaw.
        const float angle=(f.kind<10 ? f.angle : -f.angle)*.017453292519943295f;
        const float c=std::cos(angle),s=std::sin(angle),t=1-c;
        const auto [x,y,z]=f.axis;
        const Matrix root{{{c+t*x*x,t*x*y+s*z,t*x*z-s*y,0},
                           {t*y*x-s*z,c+t*y*y,t*y*z+s*x,0},
                           {t*z*x+s*y,t*z*y-s*x,c+t*z*z,0},
                           {f.origin.x,f.origin.y,f.origin.z,1}}};
        if (!session.game().placeFlight(objects[placements],entry.pose,entry.windows,f.room,
                                        f.kind,root)) return false;
        ++actions.flightPlacements;
        ++placements;
    }
    return true;
}

// Called after flight movement. Each removed mine publishes one new
// event in the current bucket, never in the 18-tick-old bucket being read.
void Roster::chainMines(Point center)
{
    const auto &collision=session.game().environment().collision();
    unsigned kept=0;
    for (unsigned i=0;i<flying;++i) {
        auto &f=flights[i];
        if (ActionRule::attached(f.kind)) {
            const auto delta=offset(center,f.origin,-1);
            const auto action=chainAction(f.kind,f.attachment.stage,dot(delta,delta));
            if (action!=Chain::Skip) {
                if (collision.blocked(f.origin,center,0)) ++actions.chainBlocked;
                else if (action==Chain::Release) {
                    f.attachment.stage=2;
                    ++actions.chainReleased;
                } else {
                    burstAt(f,f.origin,0);
                    ++actions.chainBursts;
                    continue;
                }
            }
        }
        if (kept!=i) flights[kept]=f;
        ++kept;
    }
    flying=kept;
}

void Roster::advanceBursts()
{
    auto &game=session.game();
    auto &rng=session.sequence();
    const auto &collision=game.environment().collision();
    // Chain reactions and damage are shared across all views and advance
    // independently of sprite life.
    const auto &chains=bursts[(burstCursor+burstHistory-18)%burstHistory];
    for (unsigned i=0;i<chains.count+chains.targets && flying;++i)
        chainMines(chains.at(i,destructions.get()).center);
    constexpr float weights[]={1,.15f,.05f};
    for (unsigned phase=0;phase<3;++phase) {
        const unsigned age=6+30*phase;
        const auto &batch=bursts[(burstCursor+burstHistory-age)%burstHistory];
        for (unsigned i=0;i<batch.count+batch.targets;++i) {
            const auto &b=batch.at(i,destructions.get());
            if (i>=batch.count) ++actions.sceneryPulses;
            ++actions.pulses;
            const float radius=blastRadius(b.kind);
            const float energy=2.3f*weights[phase]*(.8f+.2f*float(rng.next())*0x1p-32f);
            auto strength=[&](Point p) {
                const Point delta{b.center.x-p.x,b.center.y-p.y,b.center.z-p.z};
                const float square=dot(delta,delta);
                if (square>=radius*radius) return 0.f;
                if (collision.blocked(p,offset(p,delta,.95f),0xfffd)) {
                    ++actions.obstructed;
                    return 0.f;
                }
                if (square>=16.f) ++actions.outerContacts;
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
            for (unsigned j=0;j<game.damageTargets();++j) {
                if (game.targetBroken(j)) continue;
                auto point=game.defensePosition(j);
                point.y=game.defenseCenter(j).y;
                const float amount=strength(point);
                if (amount>0) hitBase(j,(game.gunTarget(j) ? 2.3f : .5f)*amount,b.source,b.kind);
            }
        }
    }
    burstCursor=(burstCursor+1)%burstHistory;
    bursts[burstCursor].count=bursts[burstCursor].targets=0;
}
}
