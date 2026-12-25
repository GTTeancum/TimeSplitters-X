#include "roster.h"
#include <cstdio>
#include <cstring>

namespace tsx {
bool Challenge::read(unsigned index,uint8_t (*comparisons)[27])
{
    if (index>=27) return false;
    auto file=std::fopen("D:\\levels\\challenges.xch","rb");
    if (!file) return false;
    struct Header { char magic[4]; uint32_t entries,stride; } h;
    bool ok=std::fread(&h,sizeof h,1,file)==1 && !std::memcmp(h.magic,"XCH2",4) &&
        h.entries==27 && h.stride==sizeof *this;
    if (ok && comparisons) {
        // Read the comparison rules once at boot. Combining profiles should
        // never reopen a level file or depend on the currently selected round.
        Challenge entry{};
        for (unsigned i=0;i<h.entries && ok;++i) {
            ok=std::fread(&entry,sizeof entry,1,file)==1 && entry.valid();
            if (!ok) break;
            (*comparisons)[i]=entry.score().compare;
            if (i==index) *this=entry;
        }
    } else if (ok) {
        ok=!std::fseek(file,sizeof h+index*sizeof *this,SEEK_SET) &&
            std::fread(this,sizeof *this,1,file)==1 && valid();
    }
    std::fclose(file);
    return ok;
}

bool Challenge::valid() const
{
    if (displayRank>1 || counter>BagsLost || !level || level>28 || !mode || mode>6 || !count || count>11 ||
        !checks || checks>5 || !(flags&32) || choice>32 || title[39] || brief[255]) return false;
    for (unsigned char c:title) if (c && (c<32 || c>126)) return false;
    for (unsigned char c:brief) if (c && c!=10 && (c<32 || c>126)) return false;
    for (auto id:items) if (id>32) return false;
    for (unsigned i=0;i<count;++i) {
        const auto &m=cast[i];
        if (m.character>=80 || m.team>4 || !(m.incoming>0 && m.incoming<=5 &&
            m.outgoing>0 && m.outgoing<=5)) return false;
    }
    unsigned scores=0,heads=0;
    for (unsigned i=0;i<checks;++i) {
        const auto &c=conditions[i];
        if (c.metric>11 || c.compare>4 || (c.metric<=6 && c.subject>=count) ||
            (c.metric==7 && c.subject!=23)) return false;
        scores+=bool(c.role&8);
        if (c.metric==7 && c.target>0) ++heads;
    }
    return scores==1 && (counter!=Heads || heads==1) &&
           (counter!=BagsLost || score().metric==6);
}

const Challenge::Condition &Challenge::score() const
{
    for (unsigned i=0;i<checks;++i) if (conditions[i].role&8) return conditions[i];
    return conditions[0];
}

unsigned Challenge::deadline() const
{
    for (unsigned i=0;i<checks;++i) {
        const auto &c=conditions[i];
        if (!c.metric && (c.role&5)) return unsigned(c.target)+(c.compare==3);
    }
    return 0;
}

// gameFormatTime displays tenths from the 60 Hz simulation clock.
void formatGameTime(char (&duration)[32],unsigned t)
{
    if (t>=216000) std::snprintf(duration,sizeof duration,"%uh %um %u.%us",
        t/216000>99 ? 99 : t/216000,t/3600%60,t/60%60,t%60/6);
    else if (t>=3600) std::snprintf(duration,sizeof duration,"%um %u.%us",t/3600,t/60%60,t%60/6);
    else std::snprintf(duration,sizeof duration,"%u.%us",t/60,t%60/6);
}

void Challenge::format(char *out,unsigned length,int value) const
{
    switch (score().role>>4) {
    case 1: {
        char duration[32];
        formatGameTime(duration,value>0 ? unsigned(value) : 0);
        std::snprintf(out,length,"%s",duration);
        break;
    }
    case 2: std::snprintf(out,length,"%d Kills",value); break;
    case 3: {
        const unsigned tenths=value>0 ? unsigned((int64_t(value)*1000+32768)/65536) : 0;
        std::snprintf(out,length,"Health Remaining %u.%u%%",tenths/10,tenths%10);
        break;
    }
    case 4: std::snprintf(out,length,"%d",value/65536); break;
    default: std::snprintf(out,length,"%d",value); break;
    }
}

static_assert([] {
    Challenge c{};
    c.checks=2;
    c.conditions[0]={4,0,0,3,7200};
    c.conditions[1]={1,5,1,4,1};
    if (c.hurry(7200)) return false;
    c.conditions[0].role=1;
    return !c.hurry(6600) && c.hurry(6601);
}());

// The in-game counter and challengeGetDisplayFailed use the same
// objective values. The Heist failure can precede the score condition.
const char *Roster::challengeCounter(char (&value)[32]) const
{
    if (!scenario) return nullptr;
    switch (scenario->counter) {
    case Challenge::Heads:
        for (unsigned i=0;i<scenario->checks;++i) if (scenario->conditions[i].metric==7) {
            std::snprintf(value,sizeof value,"%u/%d",playerStats[0].heads,scenario->conditions[i].target/65536);
            return "HEADS";
        }
        break;
    case Challenge::Glass:
        std::snprintf(value,sizeof value,"%u",session.game().environment().glassLeft());
        return "GLASS LEFT";
    case Challenge::Barrels:
        std::snprintf(value,sizeof value,"%u",session.game().barrelsLeft());
        return "BARRELS LEFT";
    case Challenge::BagsLost:
        std::snprintf(value,sizeof value,"%d",standings.teams[actors[scenario->score().subject].teamRank].score);
        return "BAGS LOST";
    case Challenge::None: break;
    }
    return nullptr;
}

void Roster::challengeFailure(char (&line)[40]) const
{
    char value[32]{};
    if (rules.mode==4 && objective.escort<count && !actors[objective.escort].active) {
        std::snprintf(line,sizeof line,"%.30s died!",actorName(objective.escort));
    } else if (const char *heading=challengeCounter(value)) {
        std::snprintf(line,sizeof line,"%s   %.16s",heading,value);
    } else if (count>1 && rules.challenge>=12 && rules.challenge<=14) {
        if (!actors[1].active)
            std::snprintf(line,sizeof line,"The King died!");
        else if (rules.challenge==14 && actors[0].kills>=4)
            std::snprintf(line,sizeof line,"Do not compete with the King!");
        else
            std::snprintf(line,sizeof line,"Your Score:   %d Kills",standings.teams[actors[0].teamRank].score);
    } else {
        scenario->format(value,sizeof value,challengeValue);
        std::snprintf(line,sizeof line,"Your Score:   %.25s",value);
    }
}

void Roster::evaluateChallenge()
{
    if (!hurryTick && scenario->hurry(time.level)) {
        hurryTick=time.level;
        notify(0,"Hurry up!");
        session.countdownCue(200);
    }
    bool passed=true, gated=false, finished=false;
    for (unsigned i=0;i<scenario->checks;++i) {
        const auto &c=scenario->conditions[i];
        const unsigned id=c.subject;
        int value=0;
        switch (c.metric) {
        case 0: value=int(time.level); break;
        case 1: value=int(actors[id].rank); break;
        case 2: value=int(actors[id].teamRank); break;
        case 3: value=int(equipment(id).health*65536); break;
        case 4: value=int(actors[id].kills); break;
        case 5: value=int(actors[id].deaths); break;
        case 6: value=standings.teams[actors[id].teamRank].score; break;
        case 7: value=int(playerStats[0].heads*65536); break;
        case 8: value=objective.outcome==ObjectiveState::EscortArrived; break;
        case 9: value=objective.outcome==ObjectiveState::BasesLost; break;
        case 10: value=rules.glassChallenge() && session.game().environment().glassLeft()==0; break;
        case 11: value=rules.barrelBlast() && session.game().barrelsLeft()==0; break;
        }
        const bool match=c.compare==0 ? value<c.target : c.compare==1 ? value<=c.target :
                         c.compare==2 ? value==c.target : c.compare==3 ? value>c.target : value>=c.target;
        if (c.role&8) challengeValue=value;
        if (c.role&2) passed&=match;
        if ((c.role&1) && match) {
            objective.outcome=ObjectiveState::ChallengeFailed;
            return;
        }
        if (c.role&4) { gated=true; finished=match; }
    }
    if (passed && (!gated || finished)) objective.outcome=ObjectiveState::ChallengePassed;
    else if (finished || objective.outcome!=ObjectiveState::Playing)
        objective.outcome=ObjectiveState::ChallengeFailed;
}
}
