#include "roster.h"
#include <cstdio>

namespace tsx {
namespace {
constexpr bool scoreTiming()
{
    Character::ScorePanel panel{};
    panel.show(304);
    for (unsigned i=1;i<=600;++i) {
        if (panel.slide()!=(i<32 ? i : 32)) return false;
        panel.advance(1);
        panel.show(304);
    }
    if (panel.elapsed!=121) return false;
    panel.advance(183);
    if (panel.slide()!=0) return false;
    panel.show(184);
    panel.advance(169);
    if (panel.slide()!=14) return false;
    panel.show(184);
    return panel.elapsed==14 && panel.slide()==14;
}
static_assert(scoreTiming());

// Equal scores keep the order in which the slots or teams entered the match.
constexpr void order(Standing *rows, unsigned count)
{
    for (unsigned i=1; i<count; ++i) {
        const Standing row = rows[i];
        unsigned j = i;
        while (j && row.score>rows[j-1].score) {
            rows[j] = rows[j-1];
            --j;
        }
        rows[j] = row;
    }
}

constexpr unsigned opponentRows(const Opponents &table,unsigned seat,bool kills,Opponents::Rows &rows)
{
    if (seat>=4) return 0;
    const auto &counts=kills ? table.against[seat] : table.by[seat];
    unsigned n=0;
    for (unsigned i=0;i<Opponents::slots;++i)
        if (counts[i]) rows[n++]={i,counts[i]};
    order(rows,n);
    return n;
}

static_assert([] {
    Opponents t{};
    Opponents::Rows rows{};
    t.record(0,1,2);
    t.record(1,0,2);
    t.record(0,5,2);
    t.record(0,5,2);
    t.record(7,0,2);
    t.record(1,1,2);
    t.record(~0u,0,2);
    return opponentRows(t,0,true,rows)==2 && rows[0].id==5 && rows[0].score==2 &&
           rows[1].id==1 && opponentRows(t,0,false,rows)==2 && rows[0].id==1 &&
           rows[1].id==7 && opponentRows(t,1,false,rows)==2 && rows[1].id==1 &&
           opponentRows(t,2,true,rows)==0;
}());

// gameLevelTick checks the previous timer, then consumes this update.
constexpr unsigned arcadeWarning(unsigned before,unsigned sent)
{
    if (!before || before>=3600) return 0;
    if (!(sent&1)) return 60;
    if (before<600)
        for (unsigned i=10;i;--i)
            if (before<i*60 && !(sent&(1u<<i))) return i;
    return 0;
}

constexpr bool countdownSequence()
{
    unsigned sent=0;
    for (unsigned ticks=3600;ticks;--ticks) {
        const unsigned notice=arcadeWarning(ticks,sent);
        const unsigned expected=ticks==3599 ? 60 :
            ticks<600 && ticks%60==59 ? ticks/60+1 : 0;
        if (notice!=expected) return false;
        if (notice) sent |= notice==60 ? 1u : 1u<<notice;
    }
    return sent==2047 && !arcadeWarning(0,0);
}
static_assert(countdownSequence());

constexpr bool bagLimit(const Standing *teams,unsigned count,unsigned limit)
{
    for (unsigned i=0;i<count;++i)
        if (teams[i].score>=0 && unsigned(teams[i].score)==limit) return true;
    return false;
}

constexpr bool tiedOrder()
{
    Standing rows[]={{2,3},{4,4},{1,4},{3,3}};
    order(rows,4);
    return rows[0].id==4 && rows[1].id==1 && rows[2].id==2 && rows[3].id==3 &&
           bagLimit(rows,4,3) && !bagLimit(rows,4,2);
}
static_assert(tiedOrder());
}

const char *Roster::actorName(unsigned slot) const
{
    const char *name=slot<local ? playerNames[slot] : nullptr;
    const unsigned id=actors[slot].settings.character;
    if ((!name || !*name) && id<80) name=characterNames[id];
    return name && *name ? name : slot<local ? "Player" : "Bot";
}

void Roster::notify(unsigned seat,const char *text,bool sliding,const char *second)
{
    for (unsigned i=0;i<local;++i) {
        if (seat!=~0u && seat!=i) continue;
        auto &m=messages[i][sliding];
        std::snprintf(m.line[0],sizeof m.line[0],"%s",text);
        std::snprintf(m.line[1],sizeof m.line[1],"%s",second);
        m.started=time.level;
        ++m.revision;
        if (*text) ++notices[sliding];
    }
}

void Roster::itemNotice(const ItemEvent &e,const char (*weaponNames)[24])
{
    if (e.kind==ItemEvent::Returned) {
        if (e.variant<4) pickupArrival(e);
        return;
    }
    if (e.kind==ItemEvent::Taken) {
        if (e.actor>=count || e.item>=session.game().itemCount()) return;
        const auto &item=session.game().item(e.item);
        auto &stats=actors[e.actor].stats;
        if (item.category==4) ++stats.healthPickups;
        if (item.category==8) ++stats.armourPickups;
        if (e.actor>=local) return;
        if (item.category==2) ++playerStats[e.actor].weaponsTaken;
        if (item.category==32 && e.variant) ++ammoSwitches;
        // pickupPropTick sends playerMessage only when the combination
        // becomes owned, even when Weapon Change is set to Never.
        if (item.category==2 && e.first && item.value && item.value<=32) {
            char message[48];
            std::snprintf(message,sizeof message,"Got the %s",weaponNames[item.value-1]);
            notify(e.actor,message,false);
            ++weaponNotices;
        }
        return;
    }
    if (e.actor>=count || (rules.mode!=2 && rules.mode!=5)) return;
    if (e.kind==ItemEvent::BagSecured) {
        auto &actor=actors[e.actor];
        ++actor.stats.secured;
        for (unsigned i=0;i<local;++i)
            if (actors[i].settings.team==actor.settings.team)
                notify(i,i==e.actor ? "Bag secured" : "Bag secured by teammate",false);
        return;
    }
    const bool took=e.kind==ItemEvent::BagTaken;
    if (!took && e.kind!=ItemEvent::BagDelivered) return;
    // propDropBagOnDrop shows the score to the scoring side.
    if (!took && e.variant<session.game().itemCount() &&
        session.game().item(e.variant).group!=actors[e.actor].settings.team) {
        for (unsigned i=0;i<local;++i)
            if (actors[i].settings.team==actors[e.actor].settings.team)
                actors[i].scorePanel.show(304);
    }
    notify(e.actor,took ? "Got the bag!" : "Score!");
    if (rules.mode!=2 || (took && !e.first)) return;
    const unsigned bag=took ? e.item : e.variant;
    if (bag>=session.game().itemCount()) return;
    const unsigned owner=session.game().item(bag).group;
    char message[48];
    if (!took) std::snprintf(message,sizeof message,"%.26s scored with your bag",actorName(e.actor));
    for (unsigned i=0;i<local;++i)
        if (actors[i].settings.team==owner)
            notify(i,took ? "Your bag has been stolen!" : message,false);
}

unsigned Opponents::ranked(unsigned seat,bool kills,Rows &rows) const
{
    return opponentRows(*this,seat,kills,rows);
}

void Roster::recordLoss(unsigned victim, unsigned source)
{
    fall(victim,{source,0,-1});
}

void Roster::fall(unsigned victim, const Hit &hit)
{
    const unsigned source = hit.source;
    if (victim>=count || !actors[victim].active ||
        objective.outcome!=ObjectiveState::Playing) return;
    auto &a = actors[victim];
    ++a.deaths;
    a.stats.lost();
    if (source<count) standings.opponents.record(source,victim,local);
    if (source==victim) ++a.stats.suicides;
    // StatsKillMade increments stat 0 before resolving suicides. The
    // separate propDamage stat checks manual sight at lethal impact.
    if (rules.mode==3 && source<local) actors[source].scorePanel.show(184);
    if (source<count) ++actors[source].stats.creditedKills;
    if (source<local && session.motion(source).aiming) ++playerStats[source].aimedKills;
    if (source<count && victim>=local) {
        if (rules.mode==6 && source<local) actors[source].objectivePoints += 10;
        if (rules.mode==4 && victim==objective.escort) ++actors[source].objectivePoints;
    }
    if (source<count && source!=victim &&
        (!(rules.flags&1) || actors[source].settings.team!=a.settings.team)) {
        ++actors[source].kills;
        actors[source].stats.killed(time.level);
        // StatsKillMade credits class 2, including the original Story
        // actor when a cheat substitutes another costume.
        if (source<local && victim>=local &&
            (rules.mode==7 || (rules.flags&0x400)) &&
            splitterClass(rules.mode==7 ? a.settings.post.character : a.settings.character))
            ++playerStats[source].dispatched;
    }
    a.active = false;
    a.pose.strike={};
    session.game().dropBag(equipment(victim),a.feet);
    a.lastSource = source;
    if (victim<local) beginDeathView(victim,source);
    else actions.deathMines+=detonateRemote(victim);
    a.goal = {};
    a.speed = 0;
    a.respawnPending = false;
    auto &rng = session.sequence();
    const int waypoint = session.waypoint(victim);
    unsigned clip;
    if (hit.animationClass==-1) clip = 471;
    else if (waypoint>=0 && (session.game().map().waypoint(waypoint).flags&2)) {
        constexpr unsigned variants[]{570,571,578};
        clip = variants[rng.next()%3];
    } else if (hit.blast && hit.animationClass>=8 && hit.animationClass<=18)
        clip = 572+(rng.next()&3);
    else if (hit.part>=3 && hit.part<=6) {
        constexpr unsigned variants[]{582,584,583,585};
        clip = variants[hit.part-3];
    } else if (hit.animationClass>0 && hit.fromBehind) clip = 566+(rng.next()&1);
    else {
        constexpr unsigned variants[]{568,569,570,571,576,577,578,579,581};
        clip = variants[rng.next()%9];
        if (victim<local && hit.animationClass>0 && (clip==568 || clip==579))
            clip = 576+rng.next()%3;
    }
    // enemyDie tail-calls chrClearGuns at 0x2c6ff4. The gun leaves the
    // live hand before the death animation replaces the contact pose.
    auto &game=session.game();
    if (rules.mode==7 && victim>=local &&
        spawnClass(a.settings.post.character,7,rules.flags,game.map().number(),true)<2) {
        const unsigned choice=equipment(victim).selected;
        if (const unsigned amount=game.dropAmmo(choice,rng)) {
            const auto *joints=contactPose(victim);
            if (!joints || *a.contactMesh->rigCount()<=10) sampleFailed=true;
            else {
                const auto &hand=joints[a.contactMesh->rig()[10].output].world.rows[3];
                if (!game.dropGun(choice,amount,{hand.x,hand.y,hand.z},a.feet,a.yaw,
                                  session.waypoint(victim))) sampleFailed=true;
            }
        }
    }
    a.deathClip = clip+(clip!=471 && a.clipOffset ? 21 : 0);
    const unsigned reaction=a.pose.reactionTicks;
    a.pose = {};
    a.pose.reactionTicks=reaction;
    a.pose.current = {bank.get(a.deathClip),0,a.scale};
    equipment(victim).health = 0;
    // Later pellets in this same tick can still hit the falling actor.
    trackFalling(victim);
    session.removeBody(victim);
}

void Roster::rankRound()
{
    auto &s = standings;
    bool changed = !s.revisions;
    for (unsigned i=0; i<count; ++i) {
        auto &a = actors[i];
        int score = 0;
        switch (rules.mode) {
        case 1: score = int(a.possessionTicks); break;
        case 2: case 5: score = int(equipment(i).captures); break;
        case 3: score = int(a.kills)-((rules.flags&16) ? int(a.deaths) : 0); break;
        case 4: score = int(a.objectivePoints)+(i==objective.escort &&
                            objective.outcome==ObjectiveState::EscortArrived); break;
        case 6: score = int(a.objectivePoints); break;
        }
        if (a.score!=score) changed = true;
        a.score = score;
    }
    if (!changed) return;
    ++s.revisions;
    s.teamCount = 0;
    for (unsigned i=0; i<count; ++i) {
        const auto &a = actors[i];
        s.individuals[i] = {i,a.score};
        const unsigned team = rules.flags&1 ? a.settings.team : i;
        unsigned j = 0;
        while (j<s.teamCount && s.teams[j].id!=team) ++j;
        if (j==s.teamCount) s.teams[s.teamCount++] = {team,0};
        s.teams[j].score += a.score;
    }
    order(s.individuals,count);
    order(s.teams,s.teamCount);
    for (unsigned i=0; i<count; ++i) {
        actors[s.individuals[i].id].rank = i;
        const unsigned team = rules.flags&1 ? actors[i].settings.team : i;
        for (unsigned j=0; j<s.teamCount; ++j)
            if (s.teams[j].id==team) { actors[i].teamRank = j; break; }
    }
}

void Roster::scoreRound()
{
    auto &s = standings;
    s.secondsNotice = s.pointsNotice = 0;
    if (rules.mode==7) {
        // A partner can die on the same tick as the delivery. Finish
        // collecting both seats before deciding whose record can change.
        bool delivered=false;
        for (unsigned i=0;i<local;++i) {
            if (!actors[i].active) objective.eliminated |= 1u<<i;
            delivered|=equipment(i).captures!=0;
        }
        if (delivered) objective.outcome=ObjectiveState::MissionComplete;
        else if (objective.eliminated==(1u<<local)-1)
            objective.outcome=ObjectiveState::PlayersLost;
        return;
    }
    if (rules.mode==1) {
        const unsigned previous=s.carrier;
        s.carrier = ~0u;
        for (unsigned i=0; i<count; ++i) {
            if (!actors[i].active || equipment(i).bag>=session.game().itemCount()) continue;
            s.carrier = i;
            if (previous!=i) {
                char message[48];
                std::snprintf(message,sizeof message,"%.32s got the bag!",actorName(i));
                for (unsigned j=0;j<local;++j)
                    if (j==i) notify(j,"Got the bag!");
                    else notify(j,message,false);
            }
            actors[i].possessionTicks += time.elapsed;
            if (i<local) actors[i].scorePanel.show(304);
            break;
        }
    }
    // chrPropTick credits the rank held during the elapsed interval,
    // before the new scores can change the final order.
    if (!(rules.flags&1)) for (unsigned i=0;i<count;++i)
        if (!actors[i].teamRank) actors[i].stats.leadingTicks+=time.elapsed;
    rankRound();
    if (rules.mode==3 && s.firstPoint==~0u) {
        for (unsigned i=0;i<count;++i) if (actors[i].score>0) {
            s.firstPoint=i;
            char name[48];
            std::snprintf(name,sizeof name,"%.46s!",actorName(i));
            notify(~0u,"First kill:",true,name);
            break;
        }
    }
    if (objective.deadline) {
        const unsigned before=s.remainingTicks;
        s.remainingTicks = time.level<objective.deadline ? objective.deadline-time.level : 0;
        // The Challenge condition table owns both the time boundary
        // and its HUD warning. Arcade countdown sounds use a separate timer.
        if (scenario) return;
        const unsigned seconds=arcadeWarning(before,s.timeWarnings);
        s.secondsNotice=seconds;
        if (seconds==60) {
            s.timeWarnings |= 1;
            notify(~0u,"1 minute left");
            session.countdownCue(199);
        } else if (seconds) {
            s.timeWarnings |= 1u<<seconds;
            char message[24];
            std::snprintf(message,sizeof message,"%u...",seconds);
            notify(~0u,seconds==10 ? "10 seconds left!" : message);
            session.countdownCue();
        }
        if (!s.remainingTicks) {
            objective.outcome = ObjectiveState::TimeExpired;
            session.countdownCue(198);
            return;
        }
    }
    if (!s.scoreLimit || (rules.mode!=2 && rules.mode!=3 && rules.mode!=5)) return;
    const int leader = s.teams[0].score;
    if (rules.mode!=3) {
        if (bagLimit(s.teams,s.teamCount,s.scoreLimit))
            objective.outcome=ObjectiveState::ScoreReached;
        return;
    }
    if (leader>=0 && unsigned(leader)>=s.scoreLimit) {
        objective.outcome = ObjectiveState::ScoreReached;
        return;
    }
    const unsigned left = s.scoreLimit-unsigned(leader);
    if (left>1) s.scoreWarnings &= ~(1u<<1);
    if (left==1 && leader>0 && !(s.scoreWarnings&(1u<<1))) {
        s.scoreWarnings |= 1u<<1;
        const unsigned id=s.teams[0].id;
        constexpr const char *colors[]={"","Red","Blue","Yellow","Green"};
        char team[24];
        std::snprintf(team,sizeof team,"%s Team",id<=4 ? colors[id] : "");
        notify(~0u,(rules.flags&1) ? team : actorName(id),true,"is going for the last kill!");
    }
    if (left>=4) s.scoreWarnings = 0;
    else if (left==3) s.scoreWarnings &= ~(1u<<2);
    if ((left==2 || left==3) && !(s.scoreWarnings&(1u<<left))) {
        s.scoreWarnings |= 1u<<left;
        s.pointsNotice = left;
        notify(~0u,left==3 ? "3 more kills to go..." : "2 more kills to go!...");
        session.countdownCue(199);
    }
}
}
