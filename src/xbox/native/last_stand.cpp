#include "roster.h"
#include <algorithm>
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
        if (s.group>=7 || s.character>=80 || s.alternate>=80 || s.choice>32 || s.hunter>1)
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
        a.clipOffset=stand.models[id].clipOffset;
        a.scale=stand.models[id].scale;
        a.settings.character=site.character;
        a.settings.team=2;
        a.settings.startingChoice=site.choice;
        a.defenseTarget=target;
        equipStart(slot);
        a.feet=start.view.feet;
        a.room=uint16_t(start.view.room);
        a.yaw=start.view.yaw;
        a.pose.current={bank.get(a.clipOffset+3),0,a.scale};
        a.pose.consumeTravel=true;
        bodies[slot]={a.feet,.5f,1.8f,true,false};
        collectors[slot]={a.feet,&a.inventory,true,false,2};
        if (!session.setOtherBodies(bodies.get()+local,count-local)) return false;
        ++stand.spawns;
        if (extra) ++stand.extras;
        standings.revisions=0;
        return true;
    }
    // A blocked group keeps its pending spawn for the next simulation tick.
    ++stand.occupiedStarts;
    return true;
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
                if (!s.repetition && !s.batch && !s.issued) session.effect(220,1,1);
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
        for (unsigned i=0;i<local;++i) actors[i].objectivePoints+=s.bonus;
        s.noticeUntil=time.level+120;
        session.effect(220,1,1);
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
                if (s.spawns!=before) { ++occupied; session.effect(221,1,1); }
            }
            s.extraDelay=-1;
        }
    }
    s.peak=std::max(s.peak,occupied);
    return true;
}
}
