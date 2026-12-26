#include "roster.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace tsx {
bool LastStand::read(unsigned level,bool alternate)
{
    static_assert(sizeof(Header)==20 && sizeof(Site)==8 && sizeof(Wave)==12 && sizeof(Batch)==12);
    char path[48];
    std::snprintf(path,sizeof path,"D:\\levels\\a%u.xld",level);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
    auto &h=header;
    if (!f || std::fread(&h,sizeof h,1,f.get())!=1 || std::memcmp(h.magic,"XLD1",4) ||
        h.level!=level || !h.sites || h.sites>36 || !h.waves || h.waves>7 ||
        !h.batches || h.batches>30 || h.extra < -1 || h.extra>0 ||
        !(h.minimum>=0 && h.maximum>=h.minimum && h.maximum<=60) ||
        std::fread(sites,sizeof(Site),h.sites,f.get())!=h.sites ||
        std::fread(waves,sizeof(Wave),h.waves,f.get())!=h.waves ||
        std::fread(batches,sizeof(Batch),h.batches,f.get())!=h.batches ||
        std::fgetc(f.get())!=EOF) return false;
    bool present[7]{};
    for (unsigned i=0;i<h.sites;++i) {
        auto &s=sites[i];
        if (s.group>=7 || s.character>=80 || s.alternate>=80 || s.choice>32 || s.sentry>1)
            return false;
        if (alternate) s.character=s.alternate;
        present[s.group]=true;
    }
    if (h.extra>=0 && !present[h.extra]) return false;
    for (unsigned i=0;i<h.waves;++i) {
        const auto &w=waves[i];
        if (!(w.delay>=0 && w.delay<=60 && w.reference>=-1 && w.reference<=600) ||
            !w.count || w.count>10 || !w.repeats || w.first+w.count>h.batches) return false;
    }
    for (unsigned i=0;i<h.batches;++i) {
        const auto &b=batches[i];
        if (!b.amount || b.group>=7 || !present[b.group] || b.target>=4 ||
            !(b.spacing>=0 && b.spacing<=60 && b.pause>=0 && b.pause<=60)) return false;
    }
    delay=waves[0].delay;
    return true;
}

bool Roster::spawnStand(unsigned group,unsigned target,bool extra)
{
    unsigned ids[36],n=0;
    for (unsigned i=0;i<stand.header.sites;++i)
        if (stand.sites[i].group==group) ids[n++]=i;
    if (!n) return false;
    const unsigned first=session.sequence().next()%n;
    for (unsigned offset=0;offset<n;++offset) {
        unsigned id=ids[(first+offset)%n];
        const auto &site=stand.sites[id];
        unsigned j=0;
        while (j<count && (!actors[j].active || session.waypoint(j)!=site.waypoint)) ++j;
        if (j<count) continue;
        auto &game=session.game();
        PlayerStart start{};
        if (!game.map().playerStart(game.environment(),site.waypoint,1.8f,.1f,start)) return false;
        unsigned slot=local;
        while (slot<count && (actors[slot].active || actors[slot].deathClip)) ++slot;
        if (slot>=local+LastStand::limit) return false;
        if (slot==count) ++count;
        auto &a=actors[slot];
        a=Character{};
        a.model=stand.models[id].model;
        a.headModel=stand.models[id].headModel;
        a.clipOffset=stand.models[id].clipOffset;
        a.scale=stand.models[id].scale;
        a.settings.character=site.character;
        a.settings.team=2;
        a.settings.startingChoice=site.choice;
        a.defenseTarget=target;
        if (site.sentry) {
            a.settings.post.role=StoryPost::Sentry;
            a.holdPost=true;
        }
        setSpawnSpeeds(slot);
        equipStart(slot);
        rollBotSkill(slot);
        a.feet=start.view.feet;
        a.room=uint16_t(start.view.room);
        a.yaw=start.view.yaw;
        if (stand.header.level==8 && !site.choice) a.zombie.clip=518;
        a.pose.current={bank.get(a.zombie.clip ? a.zombie.clip : a.initialMotion(rules,true)),0,a.scale};
        a.pose.consumeTravel=true;
        if (!session.spawnBody(slot,a.feet)) return false;
        appear(slot);
        collectors[slot]={a.feet,&a.inventory,true,false,2};
        session.trackBodies();
        ++stand.spawns;
        if (site.sentry) ++stand.sentries;
        if (extra) ++stand.extras;
        standings.revisions=0;
        return true;
    }
    // A blocked group keeps its pending spawn for the next simulation tick.
    ++stand.occupiedStarts;
    return true;
}

bool Roster::moveZombie(unsigned slot,Point destination)
{
    constexpr float radians=0.01745329252f;
    auto &a=actors[slot];
    auto &z=a.zombie;
    auto &layer=a.pose.current;
    const float dt=time.elapsed/60.f;
    auto start=[&](unsigned clip) {
        z={};
        z.clip=clip;
        layer={bank.get(clip),0,a.scale};
    };
    if (z.clip>=526) {
        if (layer.seconds<layer.clip->duration())
            return applyTravel(slot,layer.travel(dt,1,false));
        start(518);
        return applyTravel(slot,{});
    }
    const float dx=destination.x-a.feet.x,dz=destination.z-a.feet.z;
    const float limit=a.settings.turnSpeed*time.elapsed;
    if (dx || dz)
        a.yaw+=std::clamp(std::remainder(std::atan2(dx,dz)/radians-a.yaw,360.f),-limit,limit);
    auto &rng=session.sequence();
    if (a.goal.kind==Destination::Actor && a.goal.index<local && actors[a.goal.index].active) {
        const auto target=actors[a.goal.index].feet;
        const float x=target.x-a.feet.x,y=target.y-a.feet.y,r=target.z-a.feet.z;
        if (x*x+y*y+r*r<6.25f && std::fabs(std::remainder(std::atan2(x,r)/radians-a.yaw,360.f))<20 &&
            !session.game().environment().collision().blocked(
                {a.feet.x,a.feet.y+1,a.feet.z},{target.x,target.y+1,target.z},56)) {
            session.effectAt(171+(rng.next()&1),a.feet);
            // The upper half of the original selection range shares clip 529.
            const unsigned choice=rng.next()>>30;
            start(choice<2 ? 526+choice : 529);
            ++stand.swipes;
            return applyTravel(slot,{});
        }
    }
    if (dx*dx+dz*dz<0.0001f) {
        if (z.clip!=518) start(518);
        layer.advance(dt,1,true);
        return applyTravel(slot,{});
    }
    if (z.clip==518 || layer.seconds>=layer.clip->duration()) {
        const float p=float(rng.next())*0x1p-32f;
        start(p<.45f ? 513 : p<.9f ? 514 : 515);
    }
    return applyTravel(slot,layer.travel(dt,2,false));
}

bool Roster::advanceStand()
{
    auto &s=stand;
    const auto &w=s.waves[s.index];
    const float dt=float(time.elapsed)/60;
    s.elapsed+=dt;
    unsigned occupied=0;
    for (unsigned i=local;i<count;++i)
        if (actors[i].active || actors[i].deathClip) ++occupied;
    if (s.extraDelay<0)
        s.extraDelay=s.header.minimum+(s.header.maximum-s.header.minimum)*
                     float(session.sequence().next())*0x1p-32f;
    auto &game=session.game();
    const unsigned bases=game.defenseCount();
    if (occupied<LastStand::limit) {
        s.delay-=dt;
        s.interval-=dt;
        if (s.delay<=0 && s.interval<=0 && s.repetition<w.repeats) {
            const auto &b=s.batches[w.first+s.batch];
            const unsigned before=s.spawns;
            if (!spawnStand(b.group,b.target,false)) return false;
            if (s.spawns!=before) {
                ++occupied;
                if (!s.repetition && !s.batch && !s.issued) {
                    char phase[32];
                    std::snprintf(phase,sizeof phase,"Phase %u",s.number);
                    for (unsigned i=0;i<local;++i)
                        if (actors[i].active) notify(i,phase,false);
                    session.effect(220);
                }
                s.interval=b.spacing;
                if (++s.issued==b.amount) {
                    s.interval=b.pause;
                    s.issued=0;
                    if (++s.batch==w.count) { s.batch=0; ++s.repetition; }
                }
            }
        }
    }
    if (s.repetition==w.repeats && !occupied && s.interval<=0) {
        unsigned points=0;
        if (bases) {
            for (unsigned i=0;i<bases;++i)
                points+=unsigned(std::max(0.f,1.f-game.defenseDamage(i))*1000);
        } else if (w.reference>0 && s.elapsed>0) {
            points=unsigned(1000*(w.reference/s.elapsed));
        }
        s.bonus=points*s.number;
        char complete[48],bonus[48];
        std::snprintf(complete,sizeof complete,"Phase %u Complete !",s.number);
        std::snprintf(bonus,sizeof bonus,"Phase Bonus: %u points",s.bonus);
        s.bonusSeats=0;
        for (unsigned i=0;i<local;++i) {
            // A dead defender can rejoin a base defense. Survival deaths are final.
            if (!actors[i].active && !bases) continue;
            s.bonusSeats|=1u<<i;
            actors[i].objectivePoints+=s.bonus;
            notify(i,complete,true,bonus);
        }
        session.effect(220);
        if (s.index+1<s.header.waves) ++s.index;
        ++s.number;
        s.repetition=s.batch=s.issued=0;
        s.interval=s.elapsed=0;
        s.delay=s.waves[s.index].delay;
    } else if (s.header.extra>=0 && s.delay<=0 && s.repetition<w.repeats) {
        s.extraDelay-=dt;
        if (s.extraDelay<=0) {
            if (occupied<LastStand::limit) {
                unsigned target=session.sequence().next()%(bases ? bases : local);
                for (unsigned i=0;i<bases && game.defenseDamage(target)>=1;++i)
                    target=(target+1)%bases;
                const unsigned before=s.spawns;
                if (!spawnStand(s.header.extra,target,true)) return false;
                if (s.spawns!=before) { ++occupied; session.effect(221); }
            }
            s.extraDelay=-1;
        }
    }
    s.peak=std::max(s.peak,occupied);
    return true;
}
}
