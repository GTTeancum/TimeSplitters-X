#include "roster.h"

namespace tsx {
namespace {
// Equal scores keep the order in which the slots or teams entered the match.
void order(Standing *rows, unsigned count)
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
    if (source==victim) ++a.stats.suicides;
    if (source<count && victim>=local) {
        if (rules.mode==6 && source<local) actors[source].objectivePoints += 10;
        if (rules.mode==4 && victim==objective.escort) ++actors[source].objectivePoints;
    }
    if (source<count && source!=victim &&
        (!(rules.flags&1) || actors[source].settings.team!=a.settings.team)) {
        ++actors[source].kills;
        actors[source].stats.killed(time.level);
        if (scenario && !source && hit.part==2) ++headCount;
        if (standings.firstPoint==~0u) standings.firstPoint = source;
    }
    a.active = false;
    a.pose.strike={};
    session.game().dropBag(equipment(victim),a.feet);
    a.lastSource = source;
    if (victim<local) beginDeathView(victim,source);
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
    a.deathClip = clip+(clip!=471 && a.clipOffset ? 21 : 0);
    a.pose = {};
    a.pose.current = {bank.get(a.deathClip),0,a.scale};
    equipment(victim).health = 0;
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
        for (unsigned i=0;i<local;++i) {
            if (!actors[i].active) objective.eliminated |= 1u<<i;
            if (equipment(i).captures) {
                objective.outcome=ObjectiveState::MissionComplete;
                return;
            }
        }
        if (objective.eliminated==(1u<<local)-1)
            objective.outcome=ObjectiveState::PlayersLost;
        return;
    }
    if (rules.mode==1) {
        s.carrier = ~0u;
        for (unsigned i=0; i<count; ++i) {
            if (!actors[i].active || equipment(i).bag>=session.game().itemCount()) continue;
            s.carrier = i;
            actors[i].possessionTicks += time.elapsed;
            break;
        }
    }
    rankRound();
    if (objective.deadline) {
        s.remainingTicks = time.level<objective.deadline ? objective.deadline-time.level : 0;
        if (!s.remainingTicks) {
            objective.outcome = ObjectiveState::TimeExpired;
            session.countdownCue(198);
            return;
        }
        const unsigned seconds = (s.remainingTicks-1)/60+1;
        if (seconds<=60 && seconds>10 && !(s.timeWarnings&1)) {
            s.timeWarnings |= 1;
            s.secondsNotice = 60;
            session.countdownCue(199);
        }
        if (seconds<=10 && !(s.timeWarnings&(1u<<seconds))) {
            s.timeWarnings |= 1u<<seconds;
            s.secondsNotice = seconds;
            session.countdownCue();
        }
    }
    if (!s.scoreLimit || (rules.mode!=2 && rules.mode!=3 && rules.mode!=5)) return;
    const int leader = s.teams[0].score;
    if (leader>=0 && unsigned(leader)>=s.scoreLimit) {
        objective.outcome = ObjectiveState::ScoreReached;
        return;
    }
    if (rules.mode!=3) return;
    const unsigned left = s.scoreLimit-unsigned(leader);
    if (left>=4) s.scoreWarnings = 0;
    else if (left==3) s.scoreWarnings &= ~(1u<<2);
    if ((left==2 || left==3) && !(s.scoreWarnings&(1u<<left))) {
        s.scoreWarnings |= 1u<<left;
        s.pointsNotice = left;
        session.countdownCue(199);
    }
}
}
