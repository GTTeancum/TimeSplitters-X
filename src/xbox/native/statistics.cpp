#include "roster.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>

namespace tsx {
void RoundStats::killed(unsigned tick)
{
    // StatsKillMade retains the latest twenty kills of the current life.
    // The last three seconds and a chain of gaps under two seconds are
    // separate records. A kill on the boundary is outside either window.
    spree=life && tick-recent[(life-1)%20]<120 ? spree+1 : 1;
    recent[life%20]=tick;
    bestLife=std::max(bestLife,++life);
    bestSpree=std::max(bestSpree,spree);
    unsigned rapid=0;
    for (unsigned j=0;j<std::min(life,20u);++j)
        rapid+=tick-recent[j]<180;
    bestThree=std::max(bestThree,rapid);
}

namespace {
static_assert([] {
    RoundStats s{};
    if (s.maniac() || s.fallenRatio()!=0) return false;
    s.fired=30;
    for (unsigned i=0;i<10;++i) s.shotContact(1,i==0);
    if (s.maniac() || s.body!=10 || s.fallenHits!=1) return false;
    s.fired=31;
    if (s.maniac()) return false;
    s.shotContact(2,true);
    if (!s.maniac() || s.connected!=11 || s.head!=1) return false;
    s.fired=30;
    if (s.maniac()) return false;
    for (unsigned i=0;i<20;++i) s.shotContact(6,false);
    return s.connected==30 && s.legs==20 && s.fallenHits==2;
}());

// StatsCalcMedals uses signed movement before collision for direction
// ratios, but actual prop displacement for the distance awards.
constexpr unsigned movementMedals(const PlayerStats &p,float metres,float average,unsigned ticks)
{
    unsigned mask=0;
    if (average>0 && metres>0 && .5f/(metres/average)>=1) mask|=1u<<21;
    if (p.forwardMetres>0) {
        if (p.backMetres/p.forwardMetres*2.7f>=1) mask|=1u<<23;
        if (p.sideMetres/p.forwardMetres*1.2f>=1) mask|=1u<<24;
    }
    if (ticks && p.airSeconds/(ticks*(1.f/60))>.1f) mask|=1u<<25;
    return mask;
}
constexpr bool frantic(float metres,float average)
{
    return average>0 && metres/average*.8f>=1;
}
static_assert([] {
    PlayerStats p{};
    p.travel(-1,-1,false);
    if (movementMedals(p,0,0,60)) return false;
    p.travel(1,0,false);
    if (movementMedals(p,1,2,60)!=((1u<<21)|(1u<<23)|(1u<<24))) return false;
    p.airSeconds=.1f;
    if (movementMedals(p,1,1,60)&(1u<<25)) return false;
    p.travel(0,0,true);
    return (movementMedals(p,1,1,60)&(1u<<25)) && !frantic(1,0) &&
           !frantic(4.99f,4) && frantic(5,4);
}());

constexpr unsigned innings(unsigned entrants,bool shortest,unsigned longest)
{
    if (entrants<4) return 0;
    return (shortest ? 1u<<12 : 0u) | (longest>25*60 ? 3u<<13 : 0u);
}
static_assert(!innings(3,true,1501) && innings(4,true,1500)==0x1000 &&
              innings(4,false,1501)==0x6000 && innings(5,true,1501)==0x7000);
static_assert([] {
    RoundStats s{};
    if (s.shortest!=~0u || s.longest) return false;
    s.aliveTicks=300;
    s.lost();
    s.aliveTicks=12;
    s.lost();
    if (s.shortest!=12 || s.longest!=300 || s.aliveTicks) return false;
    PlayerStats p{};
    p.crouchTicks=300;
    if (p.dodger(0) || p.dodger(4501) || !p.dodger(4500)) return false;
    p.aimedKills=4;
    if (p.marksman(4)) return false;
    p.aimedKills=6;
    return !p.marksman(20) && p.marksman(19);
}());

constexpr bool hoarder(unsigned pickups,unsigned ticks,float metres,float average)
{
    if (!ticks || !pickups || !(metres>0 && average>0)) return false;
    return (1.f/(metres/average))*65.f*(pickups/(ticks*(1.f/60)))>=1;
}
constexpr bool seldomSeen(unsigned players,unsigned seen,unsigned ticks)
{
    return players>=2 && ticks && (1.f-float(seen)/ticks)*1.2f>=1;
}
static_assert(!hoarder(0,3900,1,1) && !hoarder(1,3900,0,1) &&
              hoarder(2,3900,1,1) && !hoarder(1,3960,1,1));
static_assert(!seldomSeen(1,0,600) && seldomSeen(2,100,600) &&
              !seldomSeen(2,101,600) && !seldomSeen(4,900,600));

constexpr bool concentrated(unsigned total,unsigned entrants,unsigned against)
{
    if (total<20 || entrants<3) return false;
    // The original divides as integers before comparing the ratio.
    const unsigned mean=total/entrants;
    return mean && against>3*mean;
}
constexpr bool outgunned(float relative)
{
    return relative==0 || 1.f/relative-1.f+.7f>=1.f;
}
constexpr bool bestEquipped(float relative)
{
    return (relative-1.f)*.5f+.7f>=1.f;
}
static_assert(!concentrated(19,5,18) && !concentrated(20,2,20) &&
              !concentrated(20,4,15) && concentrated(21,4,16));
static_assert([] {
    RoundStats s{};
    s.holdWeapon(99,10);
    s.holdWeapon(40,2);
    return s.equipmentWeight==130 && outgunned(0) && outgunned(.76f) &&
           !outgunned(.78f) && !bestEquipped(1.59f) && bestEquipped(1.6f);
}());

constexpr unsigned pickupMedals(unsigned id,unsigned pickups,unsigned maximum,bool first,unsigned ticks)
{
    // StatsCalcMedals only considers a missed pickup after a leader qualifies.
    if (maximum< (id==16 ? 4u : 3u)) return 0;
    if (first) return 1u<<id;
    return !pickups && ticks>7200 ? 1u<<(id+2) : 0;
}
static_assert(!pickupMedals(16,0,3,false,7201) && !pickupMedals(17,0,2,false,7201) &&
              !pickupMedals(16,0,4,false,7200) && !pickupMedals(17,1,3,false,7201) &&
              pickupMedals(16,0,4,false,7201)==(1u<<18) &&
              pickupMedals(17,0,3,false,7201)==(1u<<19) &&
              pickupMedals(16,4,4,true,3601)==(1u<<16) &&
              pickupMedals(17,3,3,true,3601)==(1u<<17) &&
              !pickupMedals(16,4,4,false,7201));
}

void Roster::assignAwards()
{
    if (rules.mode>=6 || (rules.flags&32)) return;
    // Indices follow StatsCalcMedals. Keep all 48 positions so draws
    // landing on an ineligible award consume an attempt.
    constexpr const char *names[]={
        "Most Lethal","Most Losses","Lemming Award","Most Professional",
        "Multi Kill","Longest Spree","Most Effective","Pathetic Shot",
        "Maniac","Brain Surgeon","Fists of Fury","Glass Jaw",
        "Decapitator","Fists of Steel","Betrayer","Vandalism Award",
        "Hypochondriac","AC -10 Award","Where's the Health?","Where's the Armor?",
        "Hoarder","Sloth","Most Frantic","Backpeddler","Sidestepper","Ledgehopper",
        "Most Sneaky","Most Cowardly","Dodger","Most Outgunned","Best Equipped","Unlucky to Lose"
    };
    const unsigned entrants=count;
    float sum=0;
    for (unsigned j=0;j<entrants;++j) sum+=actors[j].stats.metres;
    const float average=entrants ? sum/entrants : 0;
    // At 222b2c the second accumulator starts with StatsGetAverage.
    // It traverses the entrants a second time before normalizing.
    float distance=average;
    for (unsigned j=0;j<entrants;++j) distance+=actors[j].stats.metres;
    if (entrants) distance/=entrants;
    unsigned eligible[4]{};
    auto mark=[&](unsigned i,unsigned id) {
        if (i<local) eligible[i]|=1u<<id;
    };
    auto leader=[&](auto metric,unsigned limit) {
        unsigned first=0;
        for (unsigned i=1;i<limit;++i)
            if (metric(actors[first])<metric(actors[i])) first=i;
        return first;
    };
    unsigned i=leader([](const Character &a){return a.stats.creditedKills;},entrants);
    if (actors[i].stats.creditedKills>15) mark(i,0);
    i=leader([](const Character &a){return a.deaths;},entrants);
    if (actors[i].deaths>10) mark(i,1);
    i=leader([](const Character &a){return a.stats.suicides;},entrants);
    if (actors[i].stats.suicides>4) mark(i,2);
    for (unsigned j=0;j<local;++j) {
        const auto &s=actors[j].stats;
        eligible[j]|=movementMedals(playerStats[j],s.metres,average,roundEndTick);
        if (frantic(s.metres,distance)) mark(j,22);
        if (playerStats[j].dodger(roundEndTick)) mark(j,28);
        if (s.bestLife>=7) mark(j,3);
        if (s.bestThree>=4) mark(j,4);
        if (s.bestSpree>10) mark(j,5);
        // The twenty-pane minimum already guarantees a positive match mean.
        const unsigned panes=playerStats[j].glass;
        if (panes>=20 && (!s.fired || float(panes)/s.fired>=.04f)) mark(j,15);
    }
    i=leader([](const Character &a){return a.stats.accuracy();},local);
    if (actors[i].stats.fired>20 && actors[i].stats.accuracy()>.7f) mark(i,6);
    auto misses=[](const Character &a) {
        const auto &s=a.stats;
        return s.fired ? float(s.fired-s.connected)/s.fired : 1.f;
    };
    i=leader(misses,local);
    if (actors[i].stats.fired>20 && misses(actors[i])>.7f) mark(i,7);
    // Stat 22 ranks all local players before testing the winner's shot count.
    i=leader([](const Character &a){return a.stats.fallenRatio();},local);
    if (actors[i].stats.maniac()) mark(i,8);
    i=leader([](const Character &a){return a.stats.head;},local);
    const auto &s=actors[i].stats;
    if (s.fired>15 && s.connected && float(s.head)/s.connected>.1f) mark(i,9);
    i=leader([](const Character &a){return a.stats.punches;},entrants);
    if (actors[i].stats.punches>6) mark(i,10);
    i=leader([](const Character &a){return a.stats.punched;},entrants);
    if (actors[i].stats.punched>6) mark(i,11);
    // Only human attackers can detach heads. Stat 23 includes punches.
    unsigned heads=0, fists=0;
    for (unsigned j=1;j<local;++j) {
        if (playerStats[j].heads>playerStats[heads].heads) heads=j;
        if (playerStats[j].punchedOff>playerStats[fists].punchedOff) fists=j;
    }
    if (playerStats[heads].heads>5) mark(heads,12);
    if (playerStats[fists].punchedOff>3) mark(fists,13);
    const auto health=leader([](const Character &a){return a.stats.healthPickups;},entrants);
    const auto armour=leader([](const Character &a){return a.stats.armourPickups;},entrants);
    for (unsigned j=0;j<local;++j) {
        const auto &stats=actors[j].stats;
        if (stats.friendlyHits>=20) mark(j,14);
        eligible[j]|=pickupMedals(16,stats.healthPickups,actors[health].stats.healthPickups,
                                  j==health,roundEndTick);
        eligible[j]|=pickupMedals(17,stats.armourPickups,actors[armour].stats.armourPickups,
                                  j==armour,roundEndTick);
    }
    // StatsCalcMedals uses the first maximum for recoveries (stat 38)
    // and the last tied scorer for deliveries (stat 39).
    const unsigned defender=leader([](const Character &a){return a.stats.secured;},entrants);
    unsigned carrier=0;
    for (unsigned j=1;j<entrants;++j)
        if (equipment(j).captures>=equipment(carrier).captures) carrier=j;
    // Upper word uses the same indices as the saved awards bitset.
    constexpr const char *upperNames[]={
        "Weapons Expert","Porter","Bag Man","Most Useless","Ricochet King","Underequipped","Victim","Bully",
        "Most Peaceful","Most Dishonorable","Most Manic",nullptr,"Shortest Innings","Longest Innings",
        "Survivor","Marksmanship Award"
    };
    unsigned upper[4]{};
    if (!(rules.flags&1)) {
        const auto first=leader([](const Character &a){return a.stats.leadingTicks;},entrants);
        if (actors[first].stats.leadingTicks && actors[first].teamRank) mark(first,31);
    }
    if (rules.mode==2 || rules.mode==5) {
        unsigned fewest=0,total=0;
        for (unsigned j=0;j<entrants;++j) {
            if (equipment(j).captures<=equipment(fewest).captures) fewest=j;
            total+=actors[j].stats.creditedKills;
        }
        if (fewest<local && actors[fewest].stats.creditedKills*entrants<total)
            upper[fewest]|=1u<<3;
    }
    unsigned killSum=0;
    for (unsigned j=0;j<entrants;++j) killSum+=actors[j].stats.creditedKills;
    float totalWeight=0;
    for (unsigned j=0;j<entrants;++j) totalWeight+=actors[j].stats.equipmentWeight;
    const float meanWeight=entrants ? totalWeight/entrants : 0;
    for (unsigned j=0;j<local;++j) {
        const auto &stats=actors[j].stats;
        const auto credits=stats.creditedKills;
        const auto &p=playerStats[j];
        if (hoarder(p.weaponsTaken,roundEndTick,stats.metres,average)) mark(j,20);
        if (seldomSeen(local,p.seenTicks,roundEndTick)) {
            mark(j,27);
            if (credits*entrants>killSum) {
                mark(j,26);
                upper[j]|=1u<<9;
            }
        }
        if (stats.ricochetHits>=5) upper[j]|=1u<<4;
        if (!credits) upper[j]|=1u<<8;
        const float relative=meanWeight ? actors[j].stats.equipmentWeight/meanWeight : 0;
        if (outgunned(relative)) {
            mark(j,29);
            upper[j]|=1u<<5;
        }
        if (bestEquipped(relative)) mark(j,30);
        for (unsigned k=0;k<entrants && k<Opponents::slots;++k) {
            if (!concentrated(credits,entrants,standings.opponents.against[j][k])) continue;
            upper[j]|=1u<<7;
            if (k<local && actors[k].deaths>20) upper[k]|=1u<<6;
        }
    }
    // StatsCalcMedals clears Victim after all attackers have been checked.
    for (unsigned j=0;j<local;++j)
        if (upper[j]&(1u<<7)) upper[j]&=~(1u<<6);
    unsigned expert=0,marksman=0;
    for (unsigned j=1;j<local;++j) {
        if (playerStats[j].cyclePresses>playerStats[expert].cyclePresses) expert=j;
        if (playerStats[j].aimedKills>playerStats[marksman].aimedKills) marksman=j;
    }
    if (playerStats[expert].cyclePresses>=15) upper[expert]|=1u;
    if (playerStats[marksman].marksman(actors[marksman].stats.creditedKills)) upper[marksman]|=1u<<15;
    const unsigned shortest=leader([](const Character &a){return ~a.stats.shortest;},entrants);
    const unsigned longest=leader([](const Character &a){return a.stats.longest;},entrants);
    for (unsigned j=0;j<local;++j) {
        upper[j]|=innings(entrants,j==shortest && actors[j].stats.shortest!=~0u,
                         j==longest ? actors[j].stats.longest : 0);
        if (rules.mode==2 && j==defender && actors[j].stats.secured>=4) upper[j]|=1u<<1;
        if ((rules.mode==2 || rules.mode==5) && j==carrier && equipment(j).captures>=4)
            upper[j]|=1u<<2;
        if (eligible[j]&(1u<<22)) upper[j]|=1u<<10;
    }
    bool taken[48]{};
    auto &random=session.sequence();
    for (unsigned slot=0;slot<3;++slot) {
        for (unsigned j=0;j<local;++j) {
            auto &awards=playerStats[j].awards;
            if (roundEndTick<=3600 || (slot && !awards[slot-1])) continue;
            if (count==1) {
                if (!slot && random.next()%10==0) {
                    awards[slot]="Cartographer?";
                    playerStats[j].earned[1]|=1u<<(43-32);
                }
                continue;
            }
            for (unsigned attempt=0;attempt<24;++attempt) {
                const unsigned id=random.next()%48;
                if (taken[id]) continue;
                if (id>=32 && (upper[j]&(1u<<(id-32)))) awards[slot]=upperNames[id-32];
                else if (id<sizeof(names)/sizeof(*names) && (eligible[j]&(1u<<id)))
                    awards[slot]=names[id];
                if (awards[slot]) {
                    playerStats[j].earned[id/32]|=1u<<(id%32);
                    taken[id]=true;
                    break;
                }
            }
        }
    }
    for (unsigned j=0;j<local;++j) {
        char line[320];
        const auto &awards=playerStats[j].awards;
        const auto &p=playerStats[j];
        const auto &s=actors[j].stats;
        const int visibility=std::snprintf(line,sizeof line,
            "[TS:exposure] player=%u seenTicks=%u weaponsTaken=%u ricochetHits=%u\n",
            j+1,p.seenTicks,p.weaponsTaken,s.ricochetHits);
        if (visibility>0 && unsigned(visibility)<sizeof line) xboxLogWrite(line,unsigned(visibility));
        const int records=std::snprintf(line,sizeof line,
            "[TS:innings] player=%u upper=%x shortestTicks=%d longestTicks=%u cycles=%u aimed=%u credited=%u crouchTicks=%u weight=%u meanWeight=%u leadingTicks=%u\n",
            j+1,upper[j],s.shortest==~0u ? -1 : int(s.shortest),s.longest,
            p.cyclePresses,p.aimedKills,s.creditedKills,p.crouchTicks,s.equipmentWeight,unsigned(meanWeight),s.leadingTicks);
        if (records>0 && unsigned(records)<sizeof line) xboxLogWrite(line,unsigned(records));
        const int travel=std::snprintf(line,sizeof line,
            "[TS:travel] player=%u metres=%u mean=%u franticMean=%u forward=%u back=%u side=%u airTicks=%u\n",
            j+1,unsigned(actors[j].stats.metres),unsigned(average),unsigned(distance),
            unsigned(p.forwardMetres),unsigned(p.backMetres),unsigned(p.sideMetres),unsigned(p.airSeconds*60+.5f));
        if (travel>0 && unsigned(travel)<sizeof line) xboxLogWrite(line,unsigned(travel));
        const int n=std::snprintf(line,sizeof line,"[TS:awards] player=%u eligible=%x secured=%u captures=%u friendlyHits=%u health=%u armour=%u selected=%s,%s,%s\n",
            j+1,eligible[j],actors[j].stats.secured,equipment(j).captures,
            actors[j].stats.friendlyHits,actors[j].stats.healthPickups,actors[j].stats.armourPickups,
            awards[0] ? awards[0] : "-",awards[1] ? awards[1] : "-",
            awards[2] ? awards[2] : "-");
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
}
}
