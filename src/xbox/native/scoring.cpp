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
    if (victim>=count || !actors[victim].active ||
        objective.outcome!=ObjectiveState::Playing) return;
    auto &a = actors[victim];
    ++a.deaths;
    if (source<count && source!=victim &&
        (!(rules.flags&1) || actors[source].settings.team!=a.settings.team)) {
        ++actors[source].kills;
        if (standings.firstPoint==~0u) standings.firstPoint = source;
    }
    a.active = false;
    equipment(victim).health = 0;
    session.solid(victim,false);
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
        case 4: score = i==objective.escort && objective.outcome==ObjectiveState::EscortArrived; break;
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
