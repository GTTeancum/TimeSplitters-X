#include "signon.h"
#include "campaign.h"
#include "roster.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>

namespace tsx {
namespace {
void add(uint32_t &total,uint32_t value)
{
    total+=std::min(value,UINT32_MAX-total);
}
}

void LifetimeCombat::merge(const LifetimeCombat &other)
{
    add(shotOff,other.shotOff);
    add(punchedOff,other.punchedOff);
    add(dispatched,other.dispatched);
}

LifetimeCombat SignOn::combatTotals(unsigned player,unsigned category) const
{
    LifetimeCombat sum{};
    if (player>=4 || category>3 || seat[player].page!=Ready || seat[player].index>=16) return sum;
    const auto &records=bank.combat[seat[player].index];
    if (category) return records[category-1];
    for (const auto &r:records) sum.merge(r);
    return sum;
}

void Lifetime::merge(const Lifetime &other)
{
    add(games,other.games);
    add(ticks,other.ticks);
    add(kills,other.kills);
    add(losses,other.losses);
    add(completed,other.completed);
    bestLife=std::max(bestLife,other.bestLife);
    bestThree=std::max(bestThree,other.bestThree);
    bestSpree=std::max(bestSpree,other.bestSpree);
    add(fired,other.fired);
    add(connected,other.connected);
    add(head,other.head);
    add(body,other.body);
    add(arms,other.arms);
    add(legs,other.legs);
    add(glass,other.glass);
    add(centimetres,other.centimetres);
    for (unsigned i=0;i<33;++i) add(held[i],other.held[i]);
    for (unsigned i=0;i<80;++i) add(character[i],other.character[i]);
    for (unsigned i=0;i<2;++i) earned[i]|=other.earned[i];
}

Lifetime SignOn::totals(unsigned player,unsigned category) const
{
    Lifetime sum{};
    if (player>=4 || seat[player].page!=Ready || category>3) return sum;
    const auto &history=bank.history[seat[player].index];
    if (category) return history[category-1];
    for (const auto &entry:history) sum.merge(entry);
    return sum;
}

ChallengeRecord SignOn::challengeRecord(unsigned index) const
{
    const auto &s=seat[0];
    if (s.page!=Ready || s.index>=16 || index>=27) return {};
    return bank.challenges[s.index][index];
}

bool SignOn::challengeWin(unsigned index,int score,unsigned comparison)
{
    const auto &s=seat[0];
    if (s.page!=Ready || s.index>=16 || index>=27 || comparison>4) return false;
    auto &record=bank.challenges[s.index][index];
    // challengeIsBestScore compares only successful attempts. A score
    // of zero is meaningful in Heist, so track the win count separately.
    const bool improved=!record.wins || (comparison<2 ? score<record.best :
                        comparison==2 ? score==record.best : score>record.best);
    if (improved) record.best=score;
    if (record.wins!=UINT32_MAX) ++record.wins;
    // The update page commits this win with the matching round statistics.
    return improved;
}

// statsCombine selects the best successful score, including zero. A
// completed challenge and one that counts toward an unlock can differ.
static constexpr int combinedScore(int previous,int next,unsigned comparison)
{
    return comparison<2 ? std::min(previous,next) :
           comparison>2 ? std::max(previous,next) : previous;
}
static_assert([] {
    for (unsigned rule=0;rule<5;++rule)
        for (int a=-2;a<=2;++a) for (int b=-2;b<=2;++b) {
            const bool replace=rule<2 ? b<a : rule>2 && b>a;
            if (combinedScore(a,b,rule)!=(replace ? b : a)) return false;
        }
    return true;
}());

bool SignOn::combine(Campaign &campaign,unsigned players) const
{
    if (!players || players>4) return false;
    Campaign::Progress group{};
    unsigned members=0;
    for (unsigned i=0;i<players;++i) {
        const auto &s=seat[i];
        if (s.page!=Ready || s.index>=16 || (members&(1u<<s.index))) return false;
        members|=1u<<s.index;
        for (unsigned m=0;m<9;++m) for (unsigned d=0;d<3;++d) {
            group.include(0,m,d,bank.solo[s.index][m][d]);
            group.include(1,m,d,bank.coop[s.index][m][d]);
        }
        for (unsigned j=0;j<27;++j) {
            const auto &entry=bank.challenges[s.index][j];
            if (!entry.wins) continue;
            auto &score=group.scores[j];
            score=(group.passed&(1u<<j)) ?
                combinedScore(score,entry.best,campaign.challengeComparisons[j]) : entry.best;
            group.passed|=1u<<j;
        }
    }
    // Older saves have no co-op owners. Keep their shared times accessible
    // to returning pairs without copying them to any profile or new seat.
    const bool legacy=players==2 && !(members&~bank.legacyCoop);
    if (legacy) for (unsigned m=0;m<9;++m) for (unsigned d=0;d<3;++d)
        group.include(1,m,d,campaign.record.times[1][m][d]);
    campaign.combined=group;
    unsigned qualified=0;
    for (unsigned j=0;j<27;++j)
        if (campaign.challengeQualified(j)) qualified|=1u<<j;
    char line[128];
    const int n=std::snprintf(line,sizeof line,
        "[TS:progress] seats=%u profiles=%x challenges=%x qualified=%x legacyCoop=%u\n",
        players,members,unsigned(group.passed),qualified,unsigned(legacy));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}

unsigned SignOn::soloBest(unsigned mission,unsigned difficulty) const
{
    const auto &s=seat[0];
    if (s.page!=Ready || s.index>=16 || mission>=9 || difficulty>=3) return 0;
    return bank.solo[s.index][mission][difficulty];
}

constexpr LevelVisits tiedLevels{{0,1,2},{0,1,0,2}};
static_assert(tiedLevels.favourite(0)==1 && tiedLevels.favourite(1)==2 &&
              tiedLevels.favourite(2)==3 && tiedLevels.favourite(3)==30 &&
              LevelVisits{}.favourite(0)==30);

unsigned SignOn::favouriteLevel(unsigned player,unsigned category) const
{
    if (player>=4 || seat[player].page!=Ready || seat[player].index>=16) return 30;
    return bank.visits[seat[player].index].favourite(category);
}

// gameStatusUpdated compares each surviving seat with its own record.
// Equal times also set that player's result flag.
static constexpr bool storyRecord(unsigned &best,unsigned ticks,bool eliminated)
{
    if (eliminated || !ticks || (best && best<ticks)) return false;
    best=ticks;
    return true;
}
static_assert([] {
    for (unsigned lost=0;lost<4;++lost)
        for (unsigned first:{0u,59u,60u,61u}) for (unsigned second:{0u,59u,60u,61u}) {
            unsigned best[]={first,second};
            for (unsigned seat=0;seat<2;++seat) {
                const auto old=best[seat];
                const bool changed=storyRecord(best[seat],60,lost&(1u<<seat));
                const bool expected=!(lost&(1u<<seat)) && old!=59;
                if (changed!=expected || best[seat]!=(expected ? 60 : old)) return false;
            }
        }
    return true;
}());

bool SignOn::record(Roster &roster,unsigned mode,unsigned mission,unsigned difficulty,unsigned level,unsigned &storyBests)
{
    const auto result=roster.objectives().outcome;
    const unsigned players=roster.playerCount();
    if (result==ObjectiveState::Playing || !players || players>4) return false;
    for (unsigned i=0;i<players;++i)
        if (seat[i].page!=Ready || seat[i].index>=16) return false;
    if (mode==7 && players<=2 && result==ObjectiveState::MissionComplete) {
        if (mission>=9 || difficulty>=3) return false;
        const unsigned ticks=roster.completionTick();
        for (unsigned i=0;i<players;++i) {
            const auto id=seat[i].index;
            auto &best=players==1 ? bank.solo[id][mission][difficulty] : bank.coop[id][mission][difficulty];
            if (storyRecord(best,ticks,roster.objectives().eliminated&(1u<<i))) storyBests|=1u<<i;
        }
    }
    const unsigned category=mode==7 ? 0 : mode==8 ? 2 : 1;
    for (unsigned i=0;i<players;++i) {
        const auto &a=roster.actor(i);
        const auto &s=a.stats;
        const auto &p=roster.playerStats[i];
        Lifetime round{};
        round.games=1;
        round.ticks=roster.completionTick();
        round.kills=a.kills;
        round.losses=a.deaths;
        round.completed=result==ObjectiveState::MissionComplete || result==ObjectiveState::ChallengePassed;
        round.bestLife=s.bestLife;
        round.bestThree=s.bestThree;
        round.bestSpree=s.bestSpree;
        round.fired=s.fired;
        round.connected=s.connected;
        round.head=s.head;
        round.body=s.body;
        round.arms=s.arms;
        round.legs=s.legs;
        round.glass=p.glass;
        round.centimetres=uint32_t(std::clamp(s.metres*100.0+.5,0.0,double(UINT32_MAX)));
        if (a.settings.character<80) round.character[a.settings.character]=1;
        std::copy_n(p.held,33,round.held);
        if (category==1 && mode!=6) std::copy_n(p.earned,2,round.earned);
        // The original 30 level slots exclude custom maps and challenges.
        if (level<30 && category!=2) {
            auto &visits=bank.visits[seat[i].index];
            add(category ? visits.arcade[level] : visits.story[level],1);
        }
        bank.history[seat[i].index][category].merge(round);
        const LifetimeCombat combat{p.heads-p.punchedOff,p.punchedOff,p.dispatched};
        bank.combat[seat[i].index][category].merge(combat);
        char report[112];
        const int bytes=std::snprintf(report,sizeof report,
            "[TS:combat] seat=%u category=%u shotOff=%u punchedOff=%u dispatched=%u\n",
            i+1,category+1,combat.shotOff,combat.punchedOff,combat.dispatched);
        if (bytes>0 && unsigned(bytes)<sizeof report) xboxLogWrite(report,unsigned(bytes));
    }
    // Results remain live while each player decides whether to save.
    char line[192];
    const int n=std::snprintf(line,sizeof line,
        "[TS:lifetime] category=%u players=%u ticks=%u generation=%u pending=%u soloBest=%u level=%u favourite=%u\n",
        category+1,players,roster.completionTick(),unsigned(bank.generation),prompts,
        mode==7 && players==1 ? soloBest(mission,difficulty) : 0u,
        level,favouriteLevel(0,category+1));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
