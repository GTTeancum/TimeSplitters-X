#include "run_log.h"
#ifdef TSX_TITLE
#include "roster.h"
#include "campaign.h"
#include "mapmaker.h"
#include "signon.h"
#include "preview.h"
#include "../xbox_log.h"
#include <cstdio>
#include <hal/xbox.h>
#include <xboxkrnl/xboxkrnl.h>
#include <cstring>
#include <new>

#include "../pbkit/ts_scan.h"

namespace tsx {
namespace {
struct Arena { uint32_t number, modes; char name[32]; uint8_t kind,key,difficulty,pad; };
struct ModeOptions {
    unsigned minutes=0, score=0;
    bool teams=false, friendly=true, radar=true, killsOnly=false, oneShot=false;
};
struct Arcade {
    // gameoptionsMake keeps independent mode settings and shared switches.
    ModeOptions options[9]{{},{5},{0,10,true},{0,20},{0,0,true},{0,10,true},{0,0,true}};
    bool teamStarts=false, carrierCanShoot=false, handicaps=false;
    // Live sign-on preferences outlast the selector and any forced team.
    unsigned handicap[4]{3,3,3,3}, preferredTeam[4]{1,1,1,1};
    bool selectTeams() const { return mode<=5 && mode!=4 && options[mode].teams; }
    unsigned flags() const {
        const auto &o=options[mode];
        unsigned bits=o.radar ? 2 : 0;
        if (o.teams) {
            bits|=1;
            if (o.friendly) bits|=8;
            if ((mode==1 || mode==3) && !teamStarts) bits|=0x20000;
        }
        if (handicaps) bits|=0x10000;
        if (mode==1 && !carrierCanShoot) bits|=0x800;
        if (mode==3 && !o.killsOnly) bits|=16;
        if (mode==3 && o.oneShot) bits|=4;
        return bits;
    }
    Campaign story;
    struct Cheat {
        uint8_t modes,kind,key,difficulty;
        uint32_t ticks;
        char name[32];
    } cheats[15]{};
    unsigned enabled=0;
    unsigned availableCheats() const {
        if (mode==8) return 0;
        unsigned mask=0;
        for (unsigned i=0;i<15;++i) {
            const auto &c=cheats[i];
            if (!(c.modes&(mode==7 ? 1 : 2))) continue;
            if (story.playable({0,c.kind,c.key,c.difficulty,c.ticks,{}})) mask|=1u<<i;
        }
        return mask;
    }
    // Expose only choices with a native gameplay implementation.
    static constexpr unsigned supported=0x7fff;
    unsigned activeCheats() const { return availableCheats()&enabled&supported; }
    void toggle(unsigned i) {
        const auto bit=1u<<i;
        if (enabled&bit) { enabled&=~bit; return; }
        for (unsigned group:{3u,0xc0u,0x1f00u}) if (bit&group) enabled&=~group;
        enabled|=bit;
    }
    SignOn profiles;
    Challenge scenario{};
    unsigned challenge=0;
    Arena maps[18],customArena{};
    unsigned customStarts=0;
    static constexpr bool missingStarts(unsigned mode,bool teams,bool useStarts,unsigned mask) {
        const bool required=mode==2 || mode==5 || ((mode==1 || mode==3) && useStarts);
        return teams && required && !(mask&(mask-1));
    }
    std::unique_ptr<MapMaker> custom;
    const Arena &arena() const { return custom ? customArena : maps[map]; }
    void selectLayout(std::unique_ptr<MapMaker> &maker) {
        const auto &m=maker->active;
        unsigned starts=0,bases=0;
        for (unsigned i=0;i<m.info.items;++i) {
            const unsigned k=m.items[i].kind;
            if (k>=1 && k<=4) starts|=1u<<(k-1);
            if (k>=5 && k<=8) bases|=1u<<(k-5);
        }
        customStarts=starts;
        const unsigned teams=starts&bases;
        customArena={100,m.info.modes|(teams*0x111100u)};
        std::snprintf(customArena.name,sizeof customArena.name,"%s",m.info.name);
        custom.swap(maker);
        maker.reset();
    }
    Playable cast[64]{};
    struct BotSet { uint8_t kind,key,ids[10]; } presets[8]{};
    uint8_t bonus[5]{};
    char weaponNames[32][24]{};
    uint8_t weaponSets[9][5]{}, brickChallenge=0;
    // weaponsetAvail (0x232dd4) and chrAvail (0x224c78..0x224cd8)
    // both use unlockedEx, which tests the combined score at 0x57c.
    bool brickAvailable() const { return story.challengeQualified(brickChallenge); }
    WeaponSettings weaponSettings() const {
        auto settings=story.weapons();
        // checkUnavailableThings falls back to the third preset and
        // compacts the custom list if the Brick reward is unavailable.
        if (!brickAvailable()) {
            if (settings.selected==9) settings.selected=3;
            unsigned n=0;
            for (auto id:settings.custom) if (id && id!=32) settings.custom[n++]=id;
            while (n<5) settings.custom[n++]=0;
        }
        return settings;
    }
    const uint8_t *weapons(const WeaponSettings &s) const {
        return s.selected ? weaponSets[s.selected-1] : s.custom;
    }
    bool setAvailable(unsigned index) const {
        if (index>=8) return index<11;
        const auto &set=presets[index];
        return story.playable({0,set.kind,set.key,0,0,{}});
    }
    bool botAvailable(const Playable &c) const {
        if (c.id>=20 && c.id<=24) return story.challengeQualified(bonus[c.id-20]);
        if (story.playable(c)) return true;
        for (unsigned i=0;i<8;++i) if (setAvailable(i))
            for (auto id:presets[i].ids) if (id==c.id) return true;
        return false;
    }
    unsigned botId(const BotSettings &b,unsigned index) const {
        // checkUnavailableThings uses preset zero if the signed-in
        // players have not earned the saved preset. Keep the save intact.
        if (b.selected<8) return presets[setAvailable(b.selected) ? b.selected : 0].ids[index];
        const auto id=b.custom[b.selected-8][index];
        for (const auto &c:cast) if (c.id==id && botAvailable(c)) return id;
        return 255;
    }
    static constexpr unsigned startChoices(unsigned mode,bool teams,bool useStarts,unsigned mask) {
        return teams && useStarts && (mode==1 || mode==3) ? mask<<1 : 30;
    }
    unsigned teamMask(bool bot) const {
        if (custom && (mode==1 || mode==3))
            return startChoices(mode,options[mode].teams,teamStarts,customStarts);
        if (mode==4) return bot ? 6 : 2;
        if (mode!=2 && mode!=5) return 30;
        const unsigned shift=(mode==2 ? 8 : 16)+(bot ? 4 : 0);
        return ((arena().modes>>shift)&15)<<1;
    }
    static constexpr unsigned moveTeam(unsigned team,bool left,unsigned choices) {
        for (unsigned i=0;i<4;++i) {
            team=1+((team+(left ? 2 : 0))%4);
            if (choices&(1u<<team)) return team;
        }
        return 1;
    }
    bool activeBot(const BotSettings &b,unsigned index) const {
        const auto &s=b.slots[index];
        if (!s.enabled || !(teamMask(true)&(1u<<s.team))) return false;
        if (b.selected<8) return setAvailable(b.selected) || setAvailable(0);
        return botId(b,index)!=255;
    }
    unsigned botCount(const BotSettings &b,unsigned filter=0) const {
        unsigned n=0;
        for (unsigned i=0;i<10;++i)
            if ((!filter || filter==b.slots[i].team) && activeBot(b,i)) ++n;
        return n;
    }
    unsigned team[4]{1,2,1,2};
    const char *characterName(unsigned id) const {
        for (const auto &entry:cast) if (entry.id==id) return entry.name;
        return "";
    }
    unsigned count=0, map=0, mode=3, players=1;
    unsigned ports[4]{}, character[4]{0,1,2,3};
    bool dashboard=false, retry=false;
    bool read()
    {
        static_assert(sizeof(Arena)==44 && sizeof(Mission)==116 && sizeof(Playable)==32);
        auto f=std::fopen("D:\\levels\\arcade.xar","rb");
        if (!f) return false;
        char magic[4];
        bool ok=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XAR8",4) &&
                std::fread(&count,4,1,f)==1 && count==18 &&
                std::fread(maps,sizeof(Arena),count,f)==count &&
                std::fread(story.missions,sizeof(Mission),9,f)==9 &&
                std::fread(cast,sizeof(Playable),64,f)==64 &&
                std::fread(presets,1,96,f)==96 && std::fread(bonus,1,5,f)==5 &&
                std::fread(weaponNames,1,sizeof weaponNames,f)==sizeof weaponNames &&
                std::fread(weaponSets,1,sizeof weaponSets,f)==sizeof weaponSets &&
                std::fread(&brickChallenge,1,1,f)==1 && brickChallenge<27 &&
                std::fgetc(f)==EOF && !std::ferror(f);
        std::fclose(f);
        if (!ok) return false;
        static_assert(sizeof(Cheat)==40);
        f=std::fopen("D:\\levels\\cheats.xct","rb");
        if (!f) return false;
        ok=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XCT1",4) &&
            std::fread(cheats,sizeof cheats,1,f)==1 && std::fgetc(f)==EOF && !std::ferror(f);
        std::fclose(f);
        if (!ok) return false;
        for (const auto &c:cheats) {
            if ((c.modes!=1 && c.modes!=3) || !c.name[0] || c.name[31] ||
                !((c.kind==2 && c.key<9 && c.difficulty<3 && c.ticks) ||
                  (c.kind==6 && c.key<27 && !c.difficulty && !c.ticks))) return false;
            for (unsigned char ch:c.name) if (ch && (ch<32 || ch>126)) return false;
        }
        for (const auto &name:weaponNames) {
            if (!name[0] || name[23]) return false;
            for (unsigned char c:name) if (c && (c<32 || c>126)) return false;
        }
        for (unsigned i=0;i<9;++i) for (auto id:weaponSets[i])
            if (i==8 ? id!=32 : !id || id>31) return false;
        bool seen[80]{};
        for (const auto &c:cast) {
            if (c.id>=80 || seen[c.id] || !c.name[0] || c.name[23] ||
                !c.kind || c.kind>6 || (c.kind==2 && (c.key>=9 || c.difficulty>2)) ||
                (c.kind==6 && c.key>=27)) return false;
            for (unsigned char ch:c.name) if (ch && (ch<32 || ch>126)) return false;
            seen[c.id]=true;
        }
        static_assert(sizeof presets==96);
        for (unsigned i=0;i<8;++i) {
            const auto &set=presets[i];
            if (!i ? set.kind!=1 || set.key :
                !((set.kind==2 && set.key<9) || (set.kind==6 && set.key<27))) return false;
            for (auto id:set.ids) if (id>=80 || !seen[id]) return false;
        }
        for (auto key:bonus) if (key>=27) return false;
        for (const auto &m : story.missions) {
            if (!m.number || m.number>28 || m.name[31] || !m.name[0] ||
                m.character[0]>=80 || m.character[1]>=80 || m.character[0]==m.character[1] ||
                !seen[m.character[0]] || !seen[m.character[1]]) return false;
            for (const auto &line:m.objective) {
                if (!line[0] || line[39]) return false;
                for (unsigned char c:line) if (c && (c<32 || c>126)) return false;
            }
            for (unsigned char c : m.name) if (c && (c<32 || c>126)) return false;
        }
        for (unsigned i=0;i<count;++i) {
            const auto &m=maps[i];
            if (!m.number || m.number>28 || !m.name[0] || m.name[31] || m.pad || !(m.modes&63) ||
                !m.kind || m.kind>4 || (m.kind==2 ? m.key>=9 || m.difficulty!=1 : m.key || m.difficulty))
                return false;
            for (unsigned j=0;j<i;++j) if (maps[j].number==m.number) return false;
            for (unsigned shift:{8u,16u}) {
                const auto teams=(maps[i].modes>>shift)&255;
                if (!(teams&15) || !(teams&240)) return false;
            }
            for (unsigned char c : maps[i].name) if (c && (c<32 || c>126)) return false;
        }
        return scenario.read(challenge,&story.challengeComparisons) && cycleMap(1,count-1);
    }
    bool available(unsigned index) const {
        if (index>=count) return false;
        const auto &m=maps[index];
        return story.playable({0,m.kind,m.key,m.difficulty,0,{}});
    }
    // Original frontmpgStoreGoodies snapshots availability before rewards.
    enum { MapStart=2, SetStart=MapStart+18, BotStart=SetStart+8,
           CharacterStart=BotStart+64, CheatStart=CharacterStart+64, RewardCount=CheatStart+15 };
    struct Rewards {
        bool open[RewardCount]{};
        // getNextGoodieString compares a whole unlock mask at a time.
        // Entries are still recorded individually for actual availability.
        enum Group { Challenge, Brick, Cheat, Level, Set, Bot, Character, End };
        static constexpr Group group(unsigned id) {
            return !id ? Challenge : id==1 ? Brick : id<SetStart ? Level :
                   id<BotStart ? Set : id<CharacterStart ? Bot :
                   id<CheatStart ? Character : Cheat;
        }
        Group next() const {
            Group first=End;
            for (unsigned i=0;i<RewardCount;++i) if (open[i]) first=std::min(first,group(i));
            return first;
        }
        void acknowledge(Group g) {
            for (unsigned i=0;i<RewardCount;++i) if (group(i)==g) open[i]=false;
        }
    } pending;
    Rewards availability() const {
        Rewards r;
        for (unsigned i=0;i<15;++i) {
            const auto &c=cheats[i];
            r.open[CheatStart+i]=(supported&(1u<<i)) &&
                story.playable({0,c.kind,c.key,c.difficulty,c.ticks,{}});
        }
        r.open[0]=story.challengeUnlocked(0);
        r.open[1]=brickAvailable();
        for (unsigned i=0;i<count;++i) r.open[MapStart+i]=available(i);
        for (unsigned i=0;i<8;++i) r.open[SetStart+i]=setAvailable(i);
        for (unsigned i=0;i<64;++i) {
            r.open[BotStart+i]=botAvailable(cast[i]);
            r.open[CharacterStart+i]=story.playable(cast[i]);
        }
        return r;
    }
    void logAvailability(const Rewards *before=nullptr) {
        const auto now=availability();
        unsigned levels=0,added=0;
        for (unsigned i=0;i<count;++i) levels+=now.open[MapStart+i];
        if (before) for (unsigned i=0;i<RewardCount;++i)
            if (!before->open[i] && now.open[i]) { pending.open[i]=true; ++added; }
        unsigned bonusMask=0, challengeMask=0;
        for (unsigned i=0;i<5;++i) if (story.challengeQualified(bonus[i])) bonusMask|=1u<<i;
        if (now.open[0]) for (unsigned i=0;i<27;++i)
            if (story.challengeUnlocked(i)) challengeMask|=1u<<i;
        char line[144];
        int n=std::snprintf(line,sizeof line,
            "[TS:availability] arcade=%u challenge=%u brick=%u new=%u bonusBots=%x challengesOpen=%x\n",
            levels,unsigned(now.open[0]),unsigned(now.open[1]),added,bonusMask,challengeMask);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    // The arena determines which rows exist on the Arcade page.
    static const char *modeName(unsigned id) {
        constexpr const char *names[]={"","BagTag","Capture the Bag","Deathmatch","Escort","KnockOut","LastStand"};
        return names[id];
    }
    unsigned arcadeModes(unsigned (&choices)[6]) const
    {
        unsigned size=0;
        for (unsigned id:{3u,1u,2u,5u,4u,6u}) {
            if (id==6 && players>2) continue;
            if (arena().modes&(1u<<(id-1))) choices[size++]=id;
        }
        return size;
    }
    bool cycleMap(int step,unsigned from)
    {
        for (unsigned i=0;i<count;++i) {
            from=(from+count+step)%count;
            if (available(from) && (maps[from].modes&(players>2 ? 31u : 63u))) { map=from; return true; }
        }
        return false;
    }
    // signon_pageTick resets the three selectors after statsCombine.
    // Do this only for a new group, never on the trip back from results.
    bool beginSelections()
    {
        if (!cycleMap(1,count-1)) return false;
        story.index=story.difficulty=0;
        if (challenge && !scenario.read(0)) return false;
        challenge=0;
        unsigned reset=0;
        for (unsigned i=0;i<players;++i) {
            handicap[i]=profiles.handicap(i);
            preferredTeam[i]=profiles.team(i);
            const unsigned saved=profiles.character(i);
            character[i]=0;
            for (const auto &entry:cast) if (entry.id==saved && story.playable(entry)) {
                character[i]=saved;
                break;
            }
            if (saved<80 && character[i]!=saved) reset|=1u<<i;
        }
        char line[144];
        const int n=std::snprintf(line,sizeof line,
            "[TS:signOnChoices] seats=%u arena=%u mission=%u challenge=%u resetCharacters=%x\n",
            players,map,story.index,challenge,reset);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        return true;
    }
    void cycleChallenge(int step)
    {
        unsigned next=challenge;
        for (unsigned n=0;n<27;++n) {
            next=(next+27+step)%27;
            if (!story.challengeUnlocked(next)) continue;
            Challenge data{};
            if (data.read(next)) { scenario=data; challenge=next; }
            break;
        }
    }
};

// Retire the front end's GPU pages before allocating the level. The
// title retains the same physical controllers across that transition.
struct Fence {
    Display &screen;
    ~Fence() { screen.drain(); }
};
struct FrontSound {
    Audio &audio;
    AVSettings settings;
    unsigned cues=0, failed=0, voices=0, entries=0, departures=0;
    unsigned openingFrames=0, openingLast=0, openingGap=0, firstExpansion=0;
    bool start(unsigned tune)
    {
        constexpr uint16_t ids[]={140,141,142,143,144,145,146};
        if (!audio.open() || !audio.preload(ids,sizeof(ids)/sizeof(*ids),512u<<10) || !audio.music(tune,.5f*settings.musicGain())) {
            logStage("front audio failed");
            return false;
        }
        return true;
    }
    void input(unsigned buttons)
    {
        const unsigned cue=buttons&(BackButton|B|Y) ? 142 :
                           buttons&(StartButton|A|X|White) ? 141 :
                           buttons&(Up|Down|Left|Right) ? 140 : 0;
        play(cue);
    }
    void play(unsigned cue,bool throughLoad=false)
    {
        if (!cue) return;
        ++cues;
        if (cue==143 && !throughLoad) ++entries;
        if (cue==142) ++departures;
        if (!audio.menuCue(cue,settings.effectsGain(),throughLoad)) ++failed;
    }
    void acting(unsigned seat,unsigned cue)
    {
        if (cue) ++voices;
        if (!audio.selectionVoice(seat,cue,settings.effectsGain())) ++failed;
    }
    ~FrontSound()
    {
        audio.stopMusic();
        const auto stats=audio.service();
        char line[256];
        const int n=std::snprintf(line,sizeof line,
            "[TS:front] cues=%u failed=%u voices=%u packets=%u returned=%u dry=%u errors=%u peaks=%u,%u peakReadUs=%u firstDryPacket=%u\n",
            cues,failed,voices,stats.packets,stats.completions,stats.starved,
            stats.deviceErrors+stats.streamErrors,stats.peakLeft,stats.peakRight,
            stats.worstReadUs,stats.firstDryPacket);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
        const int nav=std::snprintf(line,sizeof line,
            "[TS:pages] entered=%u backOrDenied=%u\n",entries,departures);
        if (nav>0 && unsigned(nav)<sizeof line) xboxLogWrite(line,unsigned(nav));
        if (openingFrames) {
            const int len=std::snprintf(line,sizeof line,
                "[TS:opening] submitted=%u lastTick=%u largestGap=%u firstExpansion=%u\n",
                openingFrames,openingLast,openingGap,firstExpansion);
            if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        }
        audio.preload(nullptr,0,0);
    }
};

constexpr const char *weaponSetName(unsigned id)
{
    constexpr const char *names[]{"Custom","Default","Retro","Heat","Plasma","Handguns",
                                  "Remote Mines","Proximity Mines","Timed Mines","Bricks"};
    return names[id];
}
constexpr const char *botSetName(unsigned id)
{
    constexpr const char *names[]{"Default","Period Horror","Usual Suspects","Space Opera",
                                  "Horror Shocker","Law and Order","The Living Dead","TimeSplitters",
                                  "Custom 1","Custom 2","Custom 3"};
    return names[id];
}

struct LimitRepeat {
    unsigned direction=0, since=0;
    constexpr unsigned step(unsigned held,unsigned now) {
        const unsigned axis=held&(Left|Right);
        if ((held&(Up|Down)) || axis==(Left|Right) || !axis) {
            direction=0;
            return 0;
        }
        if (axis!=direction) { direction=axis; since=now; }
        return 1+(now-since)/32;
    }
    static constexpr unsigned adjust(unsigned value,unsigned maximum,unsigned delta,bool left) {
        if (left) return delta>=value ? 0 : value-delta;
        return delta>=maximum-value ? maximum : value+delta;
    }
};
static_assert([] {
    LimitRepeat r{};
    for (unsigned i=0;i<16;++i) {
        const bool few=i==0 || i==1 || i==2 || i==4 || i==8;
        for (unsigned m=1;m<=6;++m) for (unsigned flags=0;flags<4;++flags) {
            const bool required=(flags&1) && (m==2 || m==5 || (flags==3 && (m==1 || m==3)));
            if (Arcade::missingStarts(m,flags&1,flags&2,i)!=(few && required)) return false;
        }
    }
    return r.step(Right,0xfffffff0u)==1 && r.step(Right,15)==1 && r.step(Right,16)==2 &&
           r.step(Right,49)==3 && r.step(Left,50)==1 && !r.step(0,51) && r.step(Left,99)==1 &&
           !r.step(Up|Left,100) && !r.step(Left|Right,101) &&
           r.adjust(119,120,3,false)==120 && r.adjust(1,1000000,3,true)==0 &&
           r.adjust(150,1000000,4,true)==146;
}());

struct RuleEditor {
    LimitRepeat repeat{};
    unsigned peakStep=0;
    enum Field { End, Time, Score, Method, Carrier, Teams, Starts, Friendly, Armed, Radar, OneShot, Handicap };
    static constexpr Field fields[7][11]={
        {}, {Time,Carrier,Teams,Starts,Friendly,Armed,Radar,Handicap},
        {Score,Time,Friendly,Armed,Radar,Handicap},
        {Score,Method,Time,Teams,Starts,Friendly,Armed,Radar,OneShot,Handicap},
        {Friendly,Armed,Radar,Handicap}, {Score,Time,Friendly,Armed,Radar,Handicap}, {Friendly,Radar,Handicap}
    };
    unsigned row=0, weapon=0, bots=0;
    bool armed=false;
    unsigned fieldsFor(unsigned mode) const {
        unsigned count=0;
        while (fields[mode][count]!=End) ++count;
        return count;
    }
    void sync(const Arcade &game) {
        const auto settings=game.weaponSettings();
        armed=settings.armed;
        weapon=settings.selected;
        bots=game.story.bots().selected;
        if (!game.setAvailable(bots)) bots=0;
    }
    void open(const Arcade &game) {
        sync(game);
        peakStep=0;
        row=fieldsFor(game.mode)+(game.mode==6 ? 0 : 2);
    }
    enum Action { Stay, Return, Weapons, Bots, Characters };
    Action tick(Arcade &game,unsigned key,unsigned held,Menu &menu,const char *&error) {
        const unsigned step=repeat.step(held,menu.ticks);
        auto &o=game.options[game.mode];
        const auto *list=fields[game.mode];
        auto enabled=[&](Field f) { return o.teams || (f!=Starts && f!=Friendly); };
        const unsigned count=fieldsFor(game.mode);
        const unsigned last=count+(game.mode==6 ? 0 : 2);
        Action action=Stay;
        if (key&(BackButton|B|Y)) action=Return;
        else if (key&(Up|Down)) {
            error=nullptr;
            do { row=(row+((key&Up) ? last : 1))%(last+1); }
            while (row<count && !enabled(list[row]));
        } else if ((row>=count && (key&A)) || (key&StartButton)) {
            error=nullptr;
            action=row==last || row<count || !(key&A) ? Characters : row==count ? Weapons : Bots;
            if (action==Characters) {
                auto selected=game.story.bots();
                selected.selected=bots;
                if (game.mode==4 && !game.botCount(selected,2)) error="Add a blue attacker bot";
                else if (game.mode==4 && !game.botCount(selected,1)) error="Add a red defender bot";
                else if (game.custom && Arcade::missingStarts(game.mode,o.teams,game.teamStarts,game.customStarts)) {
                    error="Map needs starts for two different teams";
                    for (unsigned i=0;i<count;++i) if (list[i]==Starts) row=i;
                    logStage("MapMaker needs starts for two teams");
                    action=Stay;
                } else if (game.selectTeams() && game.players+game.botCount(selected)<2)
                    error="Add a bot or another player";
                if (error && action==Characters) { row=last-1; action=Stay; }
            }
        } else if (row>=count && row<last && (key&(Left|Right))) {
            error=nullptr;
            if (row==count) {
                const unsigned n=game.brickAvailable() ? 10 : 9;
                weapon=(weapon+((key&Left) ? n-1 : 1))%n;
            } else {
                do { bots=(bots+((key&Left) ? 10 : 1))%11; }
                while (!game.setAvailable(bots));
            }
        }
        if (action!=Stay) {
            // Commit once on departure, including before either detailed
            // editor opens. Keep unavailable saved presets until changed.
            bool saved=true;
            auto settings=game.story.weapons();
            if (settings.armed!=armed || game.weaponSettings().selected!=weapon) {
                settings.armed=armed;
                if (game.weaponSettings().selected!=weapon) settings.selected=weapon;
                saved=game.story.saveWeapons(settings);
            }
            auto selected=game.story.bots();
            if ((game.setAvailable(selected.selected) ? selected.selected : 0)!=bots) {
                selected.selected=bots;
                if (!game.story.saveBots(selected)) saved=false;
            }
            if (!saved) error="Options unsaved";
            char report[160];
            const int n=std::snprintf(report,sizeof report,
                "[TS:options] mode=%u row=%u weapons=%u bots=%u action=%u saved=%u peakStep=%u starts=%x\n",
                game.mode,row,weapon,bots,unsigned(action),unsigned(saved),peakStep,game.custom ? game.customStarts : 0);
            if (n>0 && unsigned(n)<sizeof report) xboxLogWrite(report,n);
            return action;
        }
        bool *values[]={nullptr,nullptr,nullptr,&o.killsOnly,&game.carrierCanShoot,&o.teams,
                        &game.teamStarts,&o.friendly,&armed,&o.radar,&o.oneShot,&game.handicaps};
        constexpr const char *names[]={"","Time limit","Score limit","Score method",
            "Bag carrier can shoot","Teamplay","Use team starts","Friendly fire damage",
            "Always start with gun","Display Radar","One shot kill","Handicaps"};
        if (row<count && step && (key&repeat.direction) && !(key&(Up|Down|StartButton))) {
            error=nullptr;
            const Field f=list[row];
            if (values[f]) *values[f]=!*values[f];
            else {
                auto &limit=f==Time ? o.minutes : o.score;
                const unsigned maxValue=f==Time ? 120 : 1000000;
                limit=LimitRepeat::adjust(limit,maxValue,step,repeat.direction==Left);
                if (step>peakStep) peakStep=step;
            }
        }
        menu.layout=Menu::Options;
        menu.previous=menu.next=true;
        menu.row=row;
        menu.rows=last;
        std::snprintf(menu.labels[0],48,"%s",game.modeName(game.mode));
        for (unsigned i=0;i<count;++i) {
            const auto f=list[i];
            auto &option=menu.options[i];
            option.name=names[f];
            option.enabled=enabled(f);
            if (!values[f]) {
                const auto limit=f==Time ? o.minutes : o.score;
                if (limit) std::snprintf(option.value,24,"%u %s",limit,f==Time ? "mins" : "points");
                else std::snprintf(option.value,24,"None");
            } else {
                const char *value=f==Method ? (o.killsOnly ? "Kills" : "Kills - Losses") :
                                  *values[f] ? "Yes" : "No";
                std::snprintf(option.value,24,"%s",value);
            }
        }
        if (count<last) {
            auto &guns=menu.options[count];
            auto &opponents=menu.options[count+1];
            guns.name="Weapon Set";
            opponents.name="Bot Set";
            guns.enabled=opponents.enabled=true;
            std::snprintf(guns.value,24,"%s",weaponSetName(weapon));
            std::snprintf(opponents.value,24,"%s",botSetName(bots));
        }
        std::snprintf(menu.labels[1],48,"%s",row==last ? "A Select" :
                      row>=count ? "Left / Right    A Edit" : "Left / Right   Change");
        std::snprintf(menu.labels[2],48,"%s",error ? error : "");
        return Stay;
    }
};

// Both setup pages have a ten-line scrolling catalogue. The focused
// catalogue row and the destination slot are independent during a move.
struct Catalogue {
    unsigned first=0, index=0;
    constexpr void step(unsigned count,bool up) {
        if (!count) return;
        index=(index+(up ? count-1 : 1))%count;
        if (index<first) first=index;
        if (index>=first+10) first=index-9;
    }
    void paint(Menu::SetPage &page,unsigned count) const {
        page.candidate=index-first;
        page.above=first>0;
        page.below=first+10<count;
    }
};
static_assert([] {
    Catalogue c;
    c.step(31,true);
    if (c.index!=30 || c.first!=21) return false;
    c.step(31,false);
    for (int i=0;i<10;++i) c.step(31,false);
    return c.first==1 && c.index==10;
}());

void logSet(const char *kind,unsigned preset,unsigned count,bool changed,const char *error)
{
    char line[96];
    const int n=std::snprintf(line,sizeof line,
        "[TS:set] %s preset=%u count=%u changed=%u error=%u\n",
        kind,preset,count,unsigned(changed),unsigned(error!=nullptr));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
}

struct WeaponEditor {
    WeaponSettings draft{};
    Catalogue list{};
    bool editing=false, changed=false;
    void open(const Arcade &game) {
        *this={};
        draft=game.weaponSettings();
    }
    bool tick(Arcade &game,unsigned keys,Menu &menu,const char *&error,FrontSound &sound) {
        const bool bricks=game.brickAvailable();
        const unsigned choices=bricks ? 32 : 31;
        if (keys&(Y|B|BackButton)) {
            sound.play(editing ? 140 : 142);
            if (!editing) {
                if (changed) {
                    error=game.story.saveWeapons(draft) ? nullptr : "Weapons changed - save unavailable";
                }
                unsigned count=0;
                const auto *items=game.weapons(draft);
                for (unsigned i=0;i<5;++i) count+=items[i]!=0;
                logSet("weapons",draft.selected,count,changed,error);
                return true;
            }
            editing=false;
        } else if (!editing) {
            if (keys&(Left|Right)) {
                const unsigned n=bricks ? 10 : 9;
                draft.selected=(draft.selected+(keys&Left ? n-1 : 1))%n;
                changed=true;
                sound.play(141);
            } else if ((keys&A) && !draft.selected) {
                editing=true;
                sound.play(140);
            }
        } else if (keys&(Up|Down)) list.step(choices,keys&Up);
        else {
            unsigned used=0;
            while (used<5 && draft.custom[used]) ++used;
            if (keys&A) {
                sound.play(used<5 ? 143 : 142);
                if (used<5) {
                    draft.custom[used]=list.index+1;
                    changed=true;
                }
            } else if ((keys&White) && used) {
                draft.custom[used-1]=0;
                changed=true;
                sound.play(142);
            }
        }
        menu.layout=Menu::Sets;
        auto &page=menu.sets;
        page={};
        page.preset=weaponSetName(draft.selected);
        page.focus=editing;
        page.custom=!draft.selected;
        page.help=editing ? "A Add Weapon    White Remove Weapon" : page.custom ? "A Edit Weapons" : "";
        list.paint(page,choices);
        for (unsigned i=0;i<10;++i) page.available[i]=game.weaponNames[list.first+i];
        const auto *items=game.weapons(draft);
        for (unsigned i=0;i<5;++i) if (items[i]) page.chosen[i]=game.weaponNames[items[i]-1];
        return false;
    }
};

struct BotEditor {
    enum Focus { Set, Available, Selected };
    BotSettings draft{};
    Catalogue list{};
    unsigned ids[64]{}, count=0, slot=0, column=0, source=0;
    Focus focus=Set, pending=Set;
    bool changed=false;
    void open(const Arcade &game) {
        *this={};
        draft=game.story.bots();
        if (!game.setAvailable(draft.selected)) draft.selected=0;
        for (const auto &c:game.cast) if (game.botAvailable(c)) ids[count++]=c.id;
    }
    constexpr void place() {
        auto &items=draft.custom[draft.selected-8];
        auto &settings=draft.slots[slot];
        if (pending==Selected) {
            const auto id=items[source];
            const auto old=draft.slots[source];
            items[source]=items[slot];
            draft.slots[source]=settings;
            items[slot]=id;
            settings=old;
        } else {
            // A new bot inherits the previous occupied row's settings.
            settings.skill=2;
            for (unsigned i=slot;i>0;--i) if (items[i-1]!=255) {
                settings=draft.slots[i-1];
                break;
            }
            settings.enabled=1;
            items[slot]=ids[list.index];
            focus=Available;
        }
        pending=Set;
        changed=true;
    }
    constexpr void clearSlot() {
        auto &items=draft.custom[draft.selected-8];
        for (unsigned i=slot;i<9;++i) {
            items[i]=items[i+1];
            draft.slots[i]=draft.slots[i+1];
        }
        items[9]=255;
        changed=true;
    }
    constexpr void cancelMove() {
        focus=pending;
        if (pending==Selected) slot=source;
        pending=Set;
    }
    bool tick(Arcade &game,unsigned keys,Menu &menu,const char *&error,FrontSound &sound) {
        const bool teams=game.options[game.mode].teams;
        const unsigned minimum=teams ? 1 : 2;
        const bool custom=draft.selected>=8;
        if (keys&(Y|B|BackButton)) {
            sound.play(142);
            if (pending!=Set) {
                cancelMove();
            } else if (focus!=Set) focus=Set;
            else {
                if (changed) {
                    error=game.story.saveBots(draft) ? nullptr : "Bots changed - save unavailable";
                }
                logSet("bots",draft.selected,game.botCount(draft),changed,error);
                return true;
            }
        } else if (focus==Set) {
            if (keys&(Left|Right)) {
                do { draft.selected=(draft.selected+(keys&Left ? 10 : 1))%11; }
                while (!game.setAvailable(draft.selected));
                changed=true;
                sound.play(141);
            } else if (keys&A) {
                sound.play(140);
                slot=0;
                column=custom ? 0 : minimum;
                focus=Selected;
                if (custom) {
                    bool empty=true;
                    for (auto id:draft.custom[draft.selected-8]) if (id!=255) empty=false;
                    if (empty) { focus=Available; list={}; }
                }
            }
        } else if (keys&(Up|Down)) {
            if (focus==Available) list.step(count,keys&Up);
            else slot=(slot+(keys&Up ? 9 : 1))%10;
            sound.play(140);
        } else if (focus==Available) {
            if ((keys&A) && count) {
                pending=Available;
                focus=Selected;
                column=0;
                for (slot=0;slot<10 && draft.custom[draft.selected-8][slot]!=255;++slot) {}
                if (slot==10) slot=list.index-list.first;
                sound.play(143);
            } else if (keys&Right) {
                slot=list.index-list.first;
                focus=Selected;
                column=0;
                sound.play(141);
            }
        } else if (pending!=Set) {
            if (keys&A) {
                sound.play(pending==Selected ? 141 : 143);
                place();
            }
        } else if (keys&(Left|Right)) {
            if (keys&Left) {
                if (!column) {
                    focus=Available;
                    if (list.first+slot<count) list.index=list.first+slot;
                } else if (column>minimum) --column;
                else if (custom) column=0;
            } else if (column<3) column=column ? column+1 : minimum;
            sound.play(141);
        } else if ((keys&White) && custom) {
            clearSlot();
            sound.play(142);
        } else if ((keys&X) && game.botId(draft,slot)!=255) {
            const auto from=draft.slots[slot];
            for (unsigned i=0;i<10;++i) {
                auto &to=draft.slots[i];
                if (!column && custom) {
                    auto &items=draft.custom[draft.selected-8];
                    items[i]=items[slot];
                } else if (column==1) to.team=from.team;
                else if (column==2) to.skill=from.skill;
                else if (column==3) to.enabled=from.enabled;
            }
            changed=true;
            sound.play(144);
        } else if (keys&A) {
            if (!column && custom) {
                pending=Selected;
                source=slot;
                sound.play(141);
            } else {
                auto &s=draft.slots[slot];
                if (column==1) s.team=1+s.team%4;
                else if (column==2) s.skill=(s.skill+1)%5;
                else s.enabled^=1;
                changed=true;
                sound.play(140);
            }
        }
        menu.layout=Menu::Sets;
        auto &page=menu.sets;
        page={};
        page.bots=true;
        page.teams=teams;
        page.custom=draft.selected>=8;
        page.preset=botSetName(draft.selected);
        page.focus=focus;
        page.column=column;
        page.slot=slot;
        page.pending=pending!=Set;
        page.source=pending==Selected ? source : 10;
        page.help=pending!=Set ? "A OK    Y Cancel" : focus==Set ? "A Edit Bots" :
                  focus==Available ? "A Select Bot" : !column ? "A Move    X Copy to all    White Clear" :
                  page.custom ? "A Change    X Copy to all    White Clear" : "A Change    X Copy to all";
        list.paint(page,count);
        for (unsigned i=0;i<10;++i) {
            if (list.first+i<count) page.available[i]=game.characterName(ids[list.first+i]);
            const auto id=game.botId(draft,i);
            if (id!=255) page.chosen[i]=game.characterName(id);
            const auto &s=draft.slots[i];
            page.attributes[i]={s.team,s.skill,bool(s.enabled),bool(game.teamMask(true)&(1u<<s.team))};
        }
        return false;
    }
};

static_assert([] {
    BotEditor e;
    e.draft.selected=8;
    auto &items=e.draft.custom[0];
    items[0]=7;
    items[1]=13;
    e.draft.slots[0]={4,3,0};
    e.pending=BotEditor::Selected;
    e.slot=1;
    e.cancelMove();
    if (e.slot || e.changed || items[0]!=7 || items[1]!=13) return false;
    e.pending=BotEditor::Selected;
    e.slot=1;
    e.place();
    if (items[0]!=13 || items[1]!=7 || e.draft.slots[1].enabled) return false;
    e.slot=2;
    e.pending=BotEditor::Available;
    e.ids[0]=42;
    e.place();
    const auto added=e.draft.slots[2];
    if (items[2]!=42 || added.team!=4 || added.skill!=3 || !added.enabled) return false;
    e.slot=0;
    e.clearSlot();
    return items[0]==7 && items[1]==42 && items[2]==255 && items[9]==255 &&
           !e.draft.slots[0].enabled && e.draft.slots[1].enabled;
}());

// All three level selectors test the same 0x840 edge mask. Keep this
// local to setup so Start cannot select a game type or sign on a seat.
static constexpr bool setupConfirm(unsigned key)
{
    return (key&(A|StartButton)) && !(key&(Y|B|BackButton|Left|Right|Up|Down));
}
static_assert([] {
    Pad pad{};
    pad.attached=true;
    MenuInput input{};
    for (unsigned button:{unsigned(A),unsigned(StartButton)}) {
        pad.pressed=pad.held=button;
        if (!setupConfirm(input.read(pad,1))) return false;
        pad.pressed=0;
        if (setupConfirm(input.read(pad,2))) return false;
        for (unsigned other:{Y,B,BackButton,Left,Right,Up,Down})
            if (setupConfirm(button|other)) return false;
    }
    return !setupConfirm(0);
}());

static void logSetupChoice(unsigned key,unsigned mode,unsigned level,unsigned port)
{
    char line[112];
    const int n=std::snprintf(line,sizeof line,
        "[TS:setupChoice] port=%u mode=%u level=%u start=%u a=%u\n",
        port+1,mode,level,unsigned(bool(key&StartButton)),unsigned(bool(key&A)));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
}

// story_pageTick and the links at 0x354d28. The mission title
// is a horizontal selector. Only the difficulty rows form a cycle.
static constexpr unsigned storyRow(unsigned row,bool up)
{
    return 2+(row-2+(up ? 2 : 1))%3;
}
static_assert(storyRow(2,true)==4 && storyRow(4,false)==2 &&
              storyRow(2,false)==3 && storyRow(4,true)==3);
// A result belongs to one mission and difficulty. Keep storage warnings
// independent of selection, including when switching game types.
static void dismissResult(const char *&notice)
{
    for (const char *result:{"Mission Complete","Mission Failed","Cheats on - no Story progress",
                             "Challenge Complete","Challenge Failed","Match failed - retry"})
        if (!std::strcmp(notice,result)) { notice="Start Game"; break; }
}

static bool storySetup(Arcade &game,Menu &menu,unsigned key,const char *&notice,FrontSound &sound)
{
    auto &story=game.story;
    auto open=[&](unsigned d) { return story.unlocked(game.players,story.index,d); };
    auto canMove=[&](int step) {
        return story.unlocked(game.players,(story.index+9+step)%9,0);
    };
    if (menu.row<2 || menu.row>4) menu.row=2+story.difficulty;
    if (key&(Left|Right)) {
        const int step=(key&Left) ? -1 : 1;
        if (canMove(step)) {
            story.index=(story.index+9+step)%9;
            dismissResult(notice);
            sound.play(140);
        } else sound.play(142);
    } else if (key&(Up|Down)) {
        const auto previous=menu.row;
        menu.row=storyRow(menu.row,key&Up);
        if (menu.row!=previous) dismissResult(notice);
        sound.play(140);
    } else if (setupConfirm(key)) {
        if (open(menu.row-2)) {
            story.difficulty=menu.row-2;
            return true;
        }
        sound.play(142);
    }
    const auto &m=story.missions[story.index];
    auto &label=menu.labels;
    menu.layout=Menu::Story;
    menu.rows=5;
    menu.previous=canMove(-1);
    menu.next=canMove(1);
    std::snprintf(label[1],48,"%s",m.name);
    menu.difficulties=0;
    for (unsigned d=0;d<3;++d) {
        if (open(d)) menu.difficulties|=1u<<d;
        const unsigned t=game.players==1 ? game.profiles.soloBest(story.index,d) : story.best(2,d);
        char duration[32]="--";
        if (t) formatGameTime(duration,t);
        std::snprintf(label[2+d],48,"%s",duration);
    }
    std::snprintf(label[9],48,"%s",std::strcmp(notice,"Start Game") ? notice : "");
    return false;
}

struct CharacterSelection {
    // chrplayer_pageTick states 2..5, jump table at 0x3a1cd0.
    enum Stage { Character, Handicap, Team, Ready };
    static constexpr unsigned accept=A|StartButton;
    static constexpr unsigned back=B|BackButton|Y;
    static constexpr bool launch(bool previouslyReady,bool allReady,unsigned hostPress) {
        return previouslyReady && allReady && (hostPress&accept) && !(hostPress&back);
    }
    struct Seat {
        unsigned index=0,team=1,handicap=3;
        Stage stage=Character;
        constexpr void remember(Stage before,unsigned choices,unsigned &liveHandicap,unsigned &preferredTeam) const {
            // chrplayer_pageTick updates handicap on each step (0x237984)
            // but only stores the team on confirmation (0x237c38).
            if (before==Handicap) liveHandicap=handicap;
            if (before==Team && stage==Ready && (choices&(choices-1))) preferredTeam=team;
        }
        constexpr bool input(unsigned key,bool host,unsigned count,bool handicaps,unsigned teamChoices) {
            const bool teams=teamChoices&(teamChoices-1);
            if (key&back) {
                if (stage==Character) return host;
                if (stage==Ready && teams) stage=Team;
                else if (stage!=Handicap && handicaps) stage=Handicap;
                else stage=Character;
            } else if (key&(Left|Right)) {
                const bool left=key&Left;
                if (stage==Character) index=(index+(left ? count-1 : 1))%count;
                else if (stage==Handicap) handicap=(handicap+(left ? 6 : 1))%7;
                else if (stage==Team) team=Arcade::moveTeam(team,left,teamChoices);
            } else if (key&accept) {
                if (stage==Character && handicaps) stage=Handicap;
                else if (stage!=Ready && stage!=Team && teams) stage=Team;
                else stage=Ready;
            }
            return false;
        }
    } seat[4];
    // fxSelectCharTick moves the outgoing stage offscreen before switching
    // actors. An accept during the incoming half belongs to that actor.
    struct Carousel {
        unsigned direction=0,last=0;
        float travel=0,curve=1;
        bool incoming=false,fast=false,pending=false;
        constexpr float offset() const {
            const float x=fast ? travel : travel*travel*curve;
            return (direction==Left ? 2.7f : -2.7f)*(incoming ? -x : x);
        }
        constexpr unsigned update(unsigned now,unsigned key,unsigned held,Seat &s,unsigned count) {
            if (key&back) { *this={}; return key; }
            if (s.stage!=Character || count<2) return key;
            if (!direction) {
                if (!(key&(Left|Right))) return key;
                direction=key&Left ? Left : Right;
                last=now;
                return 0;
            }
            const float step=(now-last)*(fast ? .075f : .05f);
            last=now;
            if (!incoming) {
                travel+=step;
                if (travel<1) return 0;
                s.index=(s.index+(direction==Left ? count-1 : 1))%count;
                travel=1;
                incoming=true;
                fast=held&direction;
            } else {
                travel-=step;
                if (fast && !(held&direction)) {
                    fast=false;
                    if (travel>0) curve=1/travel;
                }
            }
            pending|=bool(key&accept);
            if (travel>0) return 0;
            if (fast && !pending) {
                incoming=false;
                travel=0;
                return 0;
            }
            const bool select=pending;
            *this={};
            return select ? A : 0;
        }
    } slides[4];
    unsigned teamChoices=0,botTeams=0,lastLineup=~0u;
    // selectableTeam allows any legal team until the last undecided
    // player. That player must leave an opponent in the match.
    constexpr unsigned choicesFor(unsigned player,unsigned players) const {
        unsigned occupied=botTeams;
        for (unsigned i=0;i<players;++i) if (i!=player) {
            if (seat[i].stage!=Ready) return teamChoices;
            occupied|=1u<<seat[i].team;
        }
        return (occupied&(occupied-1)) ? teamChoices : teamChoices&~occupied;
    }
    unsigned available[64]{}, count=0;
    unsigned flashStart[4]{};
    bool flashing[4]{};
    // animTick starts one performance on leaving character browsing.
    // soundDelayStartEx schedules its cue one tick later. Going back
    // to browsing clears the latch, even for the same character.
    struct Performance {
        unsigned started=0;
        bool pending=false;
        constexpr bool cue(unsigned now,bool entering,bool browsing) {
            if (browsing) pending=false;
            else if (entering) { started=now; pending=true; }
            else if (pending && now!=started) { pending=false; return true; }
            return false;
        }
    } performance[4];
    bool teams=false, handicaps=false, confirmed=false;
    // Preserve each seat's selected actor and stage, but discard pending
    // input while the reconnect notice owns the screen. Require a new
    // rendered Ready prompt before a host press can start the match.
    constexpr unsigned interruptSelection(unsigned now) {
        unsigned discarded=0;
        confirmed=false;
        for (unsigned i=0;i<4;++i) {
            auto &slide=slides[i];
            if (slide.pending) discarded|=1u<<i;
            slide.pending=false;
            slide.last=now;
        }
        return discarded;
    }
    void open(Arcade &game)
    {
        *this=CharacterSelection{};
        teams=game.selectTeams();
        teamChoices=teams ? game.teamMask(false) : 0;
        if (teams) {
            const auto &bots=game.story.bots();
            for (unsigned i=0;i<10;++i)
                if (game.activeBot(bots,i)) botTeams|=1u<<bots.slots[i].team;
        }
        handicaps=game.mode<=6 && game.handicaps;
        if (game.mode==8) {
            // challengechr_pageTick displays the challenge's first cast member.
            for (unsigned j=0;j<64;++j)
                if (game.cast[j].id==game.scenario.cast[0].character) available[count++]=j;
        } else if (game.mode==7) {
            // storychr_pageTick uses the mission pair in authored order,
            // independently of Arcade character unlocks and other seats.
            for (auto id:game.story.missions[game.story.index].character)
                for (unsigned j=0;j<64;++j)
                    if (game.cast[j].id==id) { available[count++]=j; break; }
        } else {
            for (unsigned j=0;j<64;++j)
                if (game.story.playable(game.cast[j])) available[count++]=j;
        }
        for (unsigned i=0;i<game.players && count;++i) {
            auto &s=seat[i];
            s.index=i%count;
            s.team=game.preferredTeam[i];
            s.handicap=game.handicap[i];
            if (teams && !(teamChoices&(1u<<s.team))) s.team=Arcade::moveTeam(s.team,false,teamChoices);
            const auto id=game.character[i];
            // After Story, Arcade scans forward from the live choice.
            // A new sign-on already cleared locked choices to zero.
            unsigned best=80;
            for (unsigned j=0;j<count;++j) {
                const unsigned candidate=game.cast[available[j]].id;
                if (game.mode>=7) {
                    if (candidate==id) s.index=j;
                } else {
                    const unsigned distance=(candidate+80-(id<80 ? id : 0))%80;
                    if (distance<best) { best=distance; s.index=j; }
                }
            }
            if (game.mode!=8) game.character[i]=game.cast[available[s.index]].id;
        }
    }
    enum Result { Choosing, Cancel, Launch };
    Result tick(Arcade &game,const unsigned *keys,Menu &menu,FrontSound &sound,
                const MenuInput *navigation)
    {
        // A fresh host press after the last player is ready starts play.
        const bool canStart=confirmed;
        bool flash=false;
        unsigned feedback=0;
        confirmed=true;
        unsigned readyMask=0;
        for (unsigned i=0;i<game.players;++i) {
            auto &s=seat[i];
            const unsigned port=game.ports[i],old=s.index;
            const auto k=slides[i].update(menu.ticks,keys[port],navigation[port].active,s,count);
            if (old!=s.index) {
                // fxSelectCharLeft/Right update the live sign-on at the
                // swap, even if the player backs out before confirming.
                if (game.mode!=8) game.character[i]=game.cast[available[s.index]].id;
                feedback|=slides[i].direction;
                char line[96];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:carousel] seat=%u char=%u fast=%u tick=%u\n",
                    i+1,game.cast[available[s.index]].id,unsigned(slides[i].fast),menu.ticks);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            }
            const auto before=s.stage;
            const auto choices=choicesFor(i,game.players);
            if (teams && before!=Ready) {
                if (before!=Team) s.team=game.preferredTeam[i];
                if (!(choices&(1u<<s.team))) s.team=Arcade::moveTeam(s.team,false,choices);
            }
            if (s.input(k,i==0,count,handicaps,choices)) {
                sound.play(142);
                return Cancel;
            }
            s.remember(before,choices,game.handicap[i],game.preferredTeam[i]);
            if (before!=s.stage) feedback|=(k&back) ? Y : Right;
            else if (before!=Ready) feedback|=k&(Left|Right);
            if ((before==Character)!=(s.stage==Character)) {
                flash=true;
                flashing[i]=true;
                flashStart[i]=menu.ticks;
                if (s.stage==Character) sound.acting(i,0);
            }
            if (performance[i].cue(menu.ticks,before==Character,s.stage==Character) && menu.previews) {
                const auto id=game.cast[available[s.index]].id;
                const unsigned cue=menu.previews->voice(id);
                if (cue) sound.acting(i,cue);
                char line[112];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:acting] seat=%u char=%u voice=%u delay=%u\n",
                    i+1,id,cue,menu.ticks-performance[i].started);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            }
            confirmed&=s.stage==Ready;
            if (s.stage==Ready) readyMask|=1u<<i;
            if (before!=s.stage) {
                char line[128];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:select] seat=%u stage=%u char=%u team=%u handicap=%u choices=%x botTeams=%x preferredTeam=%u\n",
                    i+1,unsigned(s.stage)+2,game.cast[available[s.index]].id,s.team,s.handicap,choices,botTeams,
                    game.preferredTeam[i]);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            }
        }
        menu.seats=game.players;
        auto &lineup=menu.lineup;
        lineup={};
        if (game.mode<=5) {
            lineup.escort=game.mode==4;
            if (game.options[game.mode].teams) lineup.mask=game.teamMask(true)|game.teamMask(false);
            for (unsigned i=0;i<game.players;++i) {
                const auto &s=seat[i];
                if (s.stage==Team || s.stage==Ready)
                    lineup.add(game.cast[available[s.index]].id,lineup.escort ? 1 : s.team);
            }
            const auto &bots=game.story.bots();
            for (unsigned j=0;j<10;++j) if (game.activeBot(bots,j))
                lineup.add(game.botId(bots,j),bots.slots[j].team);
            {
                const unsigned state=lineup.count|(lineup.mask<<8)|(readyMask<<16);
                if (state!=lastLineup) {
                    lastLineup=state;
                    char report[96];
                    const int n=std::snprintf(report,sizeof report,
                        "[TS:lineup] mode=%u entries=%u teams=%x ready=%x\n",game.mode,lineup.count,lineup.mask,readyMask);
                    if (n>0 && unsigned(n)<sizeof report) xboxLogWrite(report,n);
                }
            }
        }
        for (unsigned i=0;i<game.players;++i) {
            auto &p=menu.panels[i];
            const auto &s=seat[i];
            // fxSelectCharTick advances by 4.8 per second. The shutter
            // closes at the midpoint and opens over the second half.
            float t=(menu.ticks-flashStart[i])*(4.8f/60.f);
            if (t>=1) flashing[i]=false;
            menu.flash[i]=!flashing[i] ? 0 : t<.5f ? 2*t : 2-2*t;
            const auto &c=game.cast[available[s.index]];
            menu.character[i]=c.id;
            menu.slide[i]=slides[i].offset();
            menu.ready[i]=s.stage!=Character;
            p={};
            p.key=-1;
            p.highlight=s.stage==Character ? 1 : s.stage==Team ? 2 : s.stage==Handicap ? 4 : -1;
            constexpr const char *labels[]={"Rookie (Health + 10)","Novice (Health + 5)",
                    "Novice (Health + 1)","Normal","Veteran (Health - 1)",
                    "Veteran (Health - 5)","Hero (Health - 10)"};
            // chrplayer_pageTick chooses one two-item menu per stage.
            // The first item is a null text anchor until the player is ready.
            if (s.stage==Character) std::snprintf(p.lines[1],40,"%s",c.name);
            if (s.stage==Team) {
                constexpr const char *teamNames[]={"RED","BLUE","YELLOW","GREEN"};
                p.team=s.team;
                std::snprintf(p.lines[1],40,"%s",teamNames[s.team-1]);
            }
            if (s.stage==Ready) {
                std::snprintf(p.lines[1],40,"%s",!i && confirmed ? "A Start Game" : "Awaiting other players");
                std::snprintf(p.lines[5],40,"Y Back");
                continue;
            }
            // Story uses 0x354ca8 (string 127). Challenge uses 0x353d88
            // (184). Both reuse the waiting and Start Game pages above.
            const char *prompt=game.mode==7 ? "A Start" :
                               i && s.stage==Character ? "A Ok" : "A Ok   Y Back";
            std::snprintf(p.lines[5],40,"%s",prompt);
            if (s.stage==Handicap) std::snprintf(p.lines[1],40,"%s",labels[s.handicap]);
        }
        if (launch(canStart,confirmed,keys[game.ports[0]])) {
            char line[96];
            const int n=std::snprintf(line,sizeof line,
                "[TS:select] launch mode=%u ready=%x start=%u\n",game.mode,readyMask,
                unsigned(bool(keys[game.ports[0]]&StartButton)));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            sound.play(143,true);
            if (game.mode==8) return Launch;
            for (unsigned i=0;i<game.players;++i) {
                game.character[i]=game.cast[available[seat[i].index]].id;
                if (teams) game.team[i]=seat[i].team;
            }
            if (!game.profiles.rememberCharacters(game.character,game.handicap,
                    teams ? game.preferredTeam : nullptr,game.players))
                logStage("character preferences unsaved");
            return Launch;
        }
        if (flash) sound.play(146);
        else sound.input(feedback);
        return Choosing;
    }
};

static_assert([] {
    using C=CharacterSelection;
    C match{};
    match.teamChoices=10; // Red and yellow have starts.
    match.botTeams=2;
    if (match.choicesFor(0,1)!=8 || match.choicesFor(0,2)!=10) return false;
    match.botTeams=0;
    match.seat[0].stage=C::Ready;
    if (match.choicesFor(1,2)!=8 || match.choicesFor(1,3)!=10) return false;
    match.seat[1].stage=C::Ready;
    match.seat[1].team=3;
    if (match.choicesFor(2,3)!=10 || match.choicesFor(0,2)!=2) return false;
    for (unsigned mask=0;mask<16;++mask) {
        if (Arcade::startChoices(1,true,true,mask)!=mask*2 ||
            Arcade::startChoices(3,true,true,mask)!=mask*2 ||
            Arcade::startChoices(3,false,true,mask)!=30 ||
            Arcade::startChoices(1,true,false,mask)!=30) return false;
        match.teamChoices=30;
        match.botTeams=mask*2;
        for (unsigned t=1;t<=4;++t) {
            const unsigned bit=1u<<t;
            if (bool(match.choicesFor(0,1)&bit)==(match.botTeams==bit)) return false;
        }
    }
    for (unsigned h=0;h<7;++h) for (unsigned t=1;t<=4;++t) {
        unsigned live=h,preferred=t;
        C::Seat s{};
        s.handicap=h;
        s.team=t;
        auto press=[&](unsigned key,unsigned choices=30) {
            const auto before=s.stage;
            s.input(key,true,4,true,choices);
            s.remember(before,choices,live,preferred);
        };
        press(A); press(Right); press(Y);
        if (live!=(h+1)%7 || preferred!=t) return false;
        press(A); press(A); press(Right); press(Y);
        if (preferred!=t) return false;
        s.team=preferred;
        press(A); press(Right); press(StartButton);
        if (preferred!=s.team || preferred==t) return false;
        const auto saved=preferred;
        s.stage=C::Team;
        s.team=t;
        press(A,1u<<t);
        if (preferred!=saved) return false;
    }
    C::Carousel a{},b{};
    C::Seat one{},two{};
    a.update(~9u,Right,Right,one,3);
    b.update(0,Left,Left,two,3);
    if (a.update(0,A,0,one,3) || a.offset()>=0 || one.index) return false;
    if (a.update(10,0,0,one,3) || a.offset()<=0 || one.index!=1) return false;
    if (a.update(11,StartButton,0,one,3) || a.update(30,0,0,one,3)!=A ||
        a.direction || a.offset()!=0) return false;
    b.update(20,Left,Left,two,3);
    if (!b.fast || b.offset()>=0 || two.index!=2) return false;
    b.update(34,0,Left,two,3);
    b.update(48,0,Left,two,3);
    if (two.index!=1 || !b.incoming) return false;
    b.update(52,0,0,two,3);
    if (b.fast || b.offset()<-1.891f || b.offset()>-1.889f) return false;
    if (b.update(53,Y,0,two,3)!=Y || b.direction || b.pending) return false;
    C interrupted{};
    interrupted.confirmed=true;
    if (interrupted.interruptSelection(42) || interrupted.confirmed) return false;
    auto &slide=interrupted.slides[2];
    auto &seat=interrupted.seat[2];
    slide.update(43,Right,Right,seat,3);
    slide.update(64,A,0,seat,3);
    if (!slide.pending || interrupted.interruptSelection(100)!=4 ||
        slide.update(121,0,0,seat,3) || seat.index!=1 || slide.direction) return false;
    C::Performance p{};
    if (p.cue(0,true,true) || p.cue(1,true,false) || p.cue(1,false,false) ||
        !p.cue(2,false,false) || p.cue(3,false,false) || p.cue(4,false,true) ||
        p.cue(5,true,false) || p.cue(6,false,true) || p.cue(7,false,false) ||
        p.cue(~0u,true,false) || !p.cue(0,false,false)) return false;
    for (unsigned i=0;i<4;++i) {
        const bool prior=i&1, now=i&2;
        if (C::launch(prior,now,A)!=(prior && now) ||
            C::launch(prior,now,StartButton)!=(prior && now) ||
            C::launch(prior,now,Y|StartButton) || C::launch(prior,now,0)) return false;
    }
    for (unsigned flags=0;flags<4;++flags) {
        C::Seat seat;
        const bool handicap=flags&1, teams=flags&2;
        auto step=[&](unsigned key) { return seat.input(key,false,3,handicap,teams ? 10 : 2); };
        if (step(Y) || seat.stage!=C::Character) return false;
        step(Left);
        if (seat.index!=2) return false;
        step(StartButton);
        if (handicap) {
            if (seat.stage!=C::Handicap) return false;
            step(Right);
            if (seat.handicap!=4) return false;
            step(A);
        }
        if (teams) {
            if (seat.stage!=C::Team) return false;
            step(Right);
            if (seat.team!=3) return false;
            step(StartButton);
        }
        if (seat.stage!=C::Ready) return false;
        step(Y);
        if (teams) {
            if (seat.stage!=C::Team) return false;
            step(B);
        }
        if (handicap) {
            if (seat.stage!=C::Handicap) return false;
            step(BackButton);
        }
        if (seat.stage!=C::Character || !seat.input(Y,true,3,handicap,0)) return false;
    }
    return true;
}());

// Item IDs follow the six selectable records at 0x354ff0.
static constexpr unsigned stepGameType(unsigned row,bool up,bool challenge,bool credits)
{
    do row=(row+(up ? 5 : 1))%6;
    while ((row==2 && !challenge) || (row==3 && !credits));
    return row;
}
static_assert([] {
    for (unsigned flags=0;flags<4;++flags) {
        unsigned row=0,seen=0;
        do {
            if (seen&(1u<<row)) return false;
            seen|=1u<<row;
            const unsigned next=stepGameType(row,false,flags&1,flags&2);
            if (stepGameType(next,true,flags&1,flags&2)!=row) return false;
            row=next;
        } while (row);
        if (seen!=(0x33u|(flags<<2))) return false;
    }
    return true;
}());

struct AVMenu {
    unsigned row=0;

    bool tick(FrontSound &sound,unsigned key,Menu &menu)
    {
        auto &v=sound.settings;
        if (key&(B|BackButton|Y) || (row==5 && (key&A))) return true;
        if (key&(Up|Down)) {
            do { row=(row+((key&Up) ? 5 : 1))%6; }
            while ((row==1 && !v.music) || (row==3 && !v.sound));
        } else {
            const int step=key&Left ? -1 : key&Right ? 1 : 0;
            const bool change=step || (key&A);
            const float before=v.musicGain();
            if (row==0 && change) v.music^=1;
            if (row==2 && change) v.sound^=1;
            if (row==1 || row==3) {
                auto &level=row==1 ? v.musicVolume : v.soundVolume;
                if ((step<0 && level) || (step>0 && level<16)) level+=step;
            }
            if (row==4) {
                if (key&X) v.screenX=0;
                else if ((step<0 && v.screenX>-64) || (step>0 && v.screenX<64)) v.screenX+=step;
                outputMode.screenX=v.screenX;
            }
            if (v.musicGain()!=before) sound.audio.musicLevel(.5f*v.musicGain());
        }
        menu.calibrating=row==4;
        menu.promptRows=1u<<6;
        menu.rows=7;
        menu.row=row;
        auto &label=menu.labels;
        std::snprintf(label[0],48,"Music     < %s >",v.music ? "On" : "Off");
        auto volume=[](char *out,const char *name,bool enabled,unsigned value) {
            if (enabled) std::snprintf(out,48,"%s volume    < %u / 16 >",name,value);
            else std::snprintf(out,48,"%s volume    -",name);
        };
        volume(label[1],"Music",v.music,v.musicVolume);
        std::snprintf(label[2],48,"Sound     < %s >",v.sound ? "On" : "Off");
        volume(label[3],"Sound",v.sound,v.soundVolume);
        std::snprintf(label[4],48,"Screen Adjust    < %d >",int(v.screenX));
        std::snprintf(label[5],48,"Exit");
        std::snprintf(label[6],48,"%s",row==4 ? "X Center    Y Back" : "Left / Right    Y Back");
        return false;
    }
};

void logAV(const AVSettings &v,const char *storage)
{
    char line[160];
    const int length=std::snprintf(line,sizeof line,
        "[TS:av] music=%u musicVolume=%u sound=%u soundVolume=%u screenX=%d pixels=%d storage=%s\n",
        unsigned(v.music),unsigned(v.musicVolume),unsigned(v.sound),unsigned(v.soundVolume),
        int(v.screenX),outputMode.shift(),storage);
    if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,unsigned(length));
}

struct LifetimeView {
    struct Page { unsigned category=0, sheet=0; } pages[4]{};

    void draw(Menu &menu,const Arcade &game,const unsigned *keys)
    {
        constexpr const char *categories[]={"Overall","Story","Arcade","Challenge"};
        menu.seats=game.players;
        for (unsigned i=0;i<game.players;++i) {
            const unsigned k=keys[game.ports[i]];
            auto &page=pages[i];
            if (k&(Left|Right)) page.category=(page.category+((k&Left) ? 3 : 1))%4;
            if (k&(Up|Down)) page.sheet=(page.sheet+((k&Up) ? 5 : 1))%6;
            auto &panel=menu.panels[i];
            panel={};
            panel.highlight=panel.key=-1;
            auto &lines=panel.lines;
            const auto t=game.profiles.totals(i,page.category);
            auto number=[&](unsigned row,const char *label,unsigned value) {
                std::snprintf(lines[row],40,"%s   %u",label,value);
            };
            auto percent=[&](unsigned row,const char *label,unsigned value,unsigned total) {
                if (total) std::snprintf(lines[row],40,"%s   %u%%",label,
                    unsigned(100.0*value/total));
                else std::snprintf(lines[row],40,"%s   N/A",label);
            };
            std::snprintf(lines[0],40,"< %s >   %u/6",categories[page.category],page.sheet+1);
            std::snprintf(lines[5],40,"%.12s   %s",game.profiles.name(i),i ? "Up/Down" : "Up/Down   Y Back");
            switch (page.sheet) {
            case 0: {
                number(1,"Total games",t.games);
                const unsigned seconds=t.ticks/60;
                std::snprintf(lines[2],40,"Played   %u:%02u:%02u",seconds/3600,seconds/60%60,seconds%60);
                number(3,"Total kills",t.kills);
                number(4,"Total losses",t.losses);
                break;
            }
            case 1:
                number(1,"Kills without dying",t.bestLife);
                number(2,"Kills in 3 seconds",t.bestThree);
                number(3,"Longest spree",t.bestSpree);
                if (page.category==1 || page.category==3)
                    percent(4,"Success rate",t.completed,t.games);
                else number(4,"Bullets on target",t.connected);
                break;
            case 2: {
                unsigned character=0, gun=0, awards=0;
                for (unsigned j=1;j<80;++j) if (t.character[j]>t.character[character]) character=j;
                for (unsigned j=1;j<33;++j) if (t.held[j]>t.held[gun]) gun=j;
                for (auto bits:t.earned) while (bits) { ++awards; bits&=bits-1; }
                const char *name=game.characterName(character);
                std::snprintf(lines[1],40,"Character   %.18s",t.character[character] && *name ? name : "None");
                std::snprintf(lines[2],40,"Weapon   %.19s",!t.held[gun] ? "None" :
                              gun ? game.weaponNames[gun-1] : "Unarmed");
                number(3,"Awards earned",awards);
                number(4,"Bullets fired",t.fired);
                break;
            }
            case 3:
                percent(1,"Accuracy",t.connected,t.fired);
                percent(2,"Head shots",t.head,t.connected);
                percent(3,"Body shots",t.body,t.connected);
                percent(4,"Arm shots",t.arms,t.connected);
                break;
            case 4: {
                percent(1,"Leg shots",t.legs,t.connected);
                const auto combat=game.profiles.combatTotals(i,page.category);
                number(2,"Heads shot off",combat.shotOff);
                number(3,"Heads punched off",combat.punchedOff);
                number(4,"Glass panes broken",t.glass);
                break;
            }
            case 5: {
                if (page.category==1)
                    number(1,"TimeSplitters dispatched",game.profiles.combatTotals(i,1).dispatched);
                else std::snprintf(lines[1],40,"TimeSplitters dispatched   N/A");
                const unsigned level=game.profiles.favouriteLevel(i,page.category);
                const char *name=page.category==3 ? "N/A" : "None";
                for (const auto &mission:game.story.missions)
                    if (mission.number==level) name=mission.name;
                for (unsigned j=0;j<game.count;++j)
                    if (game.maps[j].number==level) name=game.maps[j].name;
                std::snprintf(lines[2],40,"Favourite level   %.21s",name);
                const double miles=t.centimetres/160934.4;
                const unsigned distance=unsigned(miles*100);
                std::snprintf(lines[3],40,"Distance   %u.%02u miles",distance/100,distance%100);
                const unsigned speed=t.ticks ? unsigned(miles*2160000/t.ticks) : 0;
                std::snprintf(lines[4],40,"Average   %u.%u mph",speed/10,speed%10);
                break;
            }
            }
        }
    }
};

// Changing the acknowledgement controller consumes the transition edge.
// Physical ports can be sparse and the first seat need not be on port 0.
struct RewardInput {
    unsigned port=4;
    constexpr unsigned read(unsigned present,const unsigned (&ports)[4],const unsigned (&keys)[4])
    {
        unsigned seat=0;
        while (seat<4 && !(present&(1u<<seat))) ++seat;
        const unsigned next=seat<4 ? ports[seat] : 4;
        const bool changed=next!=port;
        port=next;
        return !changed && port<4 ? keys[port]&A : 0;
    }
};
constexpr bool rewardInputChecks()
{
    const unsigned ports[]={2,0,3,1};
    for (unsigned mask=0;mask<16;++mask) {
        RewardInput input;
        unsigned keys[]={A,A,A,A};
        if (input.read(mask,ports,keys)) return false;
        for (unsigned i=0;i<4;++i) {
            for (unsigned j=0;j<4;++j) keys[ports[j]]=StartButton|Y|(i==j ? A : 0);
            const bool first=(mask&(1u<<i)) && !(mask&((1u<<i)-1));
            if (bool(input.read(mask,ports,keys))!=first) return false;
        }
        if (input.read(0,ports,keys) || input.read(mask,ports,keys)) return false;
    }
    return true;
}
static_assert(rewardInputChecks());

// goodies_pageTick uses a two-unit clock. Each fresh press can skip
// only the current stage, with a short guard after the text arrives.
constexpr unsigned rewardStep(unsigned age,bool accept)
{
    // The no-input branch at 0x240d6c reloads the clock unchanged.
    if (age>=68 && age<188) return accept ? 188 : age;
    if (accept && age<60) return 60;
    if (accept && age>=188) return 241;
    return age+2;
}
static_assert(rewardStep(1,true)==60 && rewardStep(60,true)==62 &&
              rewardStep(67,true)==69 && rewardStep(68,true)==188 &&
              rewardStep(187,true)==188 && rewardStep(188,true)==241 &&
              rewardStep(69,false)==69 && rewardStep(239,false)==241);

// A disconnect can coincide with a confirm or cancel on another pad.
// Only a new edge after the same missing-seat notice may dismiss the group.
constexpr bool leaveDisconnected(unsigned missing,unsigned shown,bool hostPresent,
                                 bool hostBack,bool anyStart,unsigned pending) {
    return missing && missing==shown && pending>=4 && (hostPresent ? hostBack : anyStart);
}
static_assert(!leaveDisconnected(1,0,false,false,true,4) &&
              !leaveDisconnected(2,1,true,true,false,4) &&
              !leaveDisconnected(2,2,true,false,true,4) &&
               leaveDisconnected(2,2,true,true,false,4) &&
               leaveDisconnected(1,1,false,false,true,4) &&
              !leaveDisconnected(1,1,false,false,true,0));

// Opt-in captures from ordinary menus, global pauses and results. Never
// generate pad input or write images while the simulation is running.
struct MenuEvidence {
    uint64_t taken=0;
    unsigned gameLayouts=0;
    bool enabled=false;
    Audio *audio=nullptr;
    void open(Audio &mixer) {
        audio=&mixer;
        if (auto *f=std::fopen("D:\\capture.menu","rb")) {
            std::fclose(f);
            enabled=true;
        }
    }
    // Pause has stopped simulation, but its overlay has not yet been
    // submitted. Read the preceding gameplay target without staging an
    // additional full-screen buffer or writing during an advancing tick.
    void gameFrame(Display &video,unsigned players,unsigned level,unsigned mode,unsigned tick) {
        if (!enabled || !players || players>4 || !video.lastWasGameplay()) return;
        const unsigned bit=1u<<(players-1);
        if (gameLayouts&bit) return;
        char path[48],line[192];
        std::snprintf(path,sizeof path,"D:\\game-%up.565",players);
        const bool saved=video.captureLast(path,audio);
        if (saved) gameLayouts|=bit;
        const int n=std::snprintf(line,sizeof line,
            "[TS:gameCapture] frame=%u tick=%u players=%u level=%u mode=%u size=%ux%u saved=%u\n",
            video.lastFrame(),tick,players,level,mode,unsigned(outputMode.width),
            unsigned(outputMode.height),unsigned(saved));
        if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    }
    void save(Display &video,unsigned id,const char *screen,unsigned tick) {
        if (!enabled || id>=64 || (taken&(uint64_t(1)<<id))) return;
        taken|=uint64_t(1)<<id;
        char path[48],line[192];
        std::snprintf(path,sizeof path,"D:\\menu-%s.565",screen);
        const auto frame=video.lastFrame();
        const auto before=audio->service();
        const auto start=__builtin_ia32_rdtsc();
        const bool ok=video.captureLast(path,audio);
        const unsigned ms=unsigned((__builtin_ia32_rdtsc()-start)*3/2200000);
        const auto after=audio->service();
        const int n=std::snprintf(line,sizeof line,
            "[TS:menuCapture] screen=%s frame=%u tick=%u size=%ux%u saved=%u ms=%u dryBefore=%u dryAfter=%u\n",
            screen,frame,tick,unsigned(outputMode.width),unsigned(outputMode.height),unsigned(ok),
            ms,before.starved,after.starved);
        if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    }
};

static MenuEvidence evidence;

bool configure(Display &video,Audio &audio,Controllers &pads,Arcade &game,bool title,const char *notice,
               bool boot,bool &attract)
{
    Textures art;
    Hud fonts{};
    Menu menu{&art,&fonts};
    if (!art.open() || !fonts.open(art)) return false;
    static_assert(sizeof(Menu::Layer)==60 && sizeof(Menu::Flare)==60);
    auto f=std::fopen("D:\\levels\\front.xfe","rb");
    if (!f) return false;
    char magic[4];
    unsigned tune=0;
    const bool valid=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XFE3",4) &&
        std::fread(&tune,4,1,f)==1 && tune>=1001 && tune<=1027 &&
        std::fread(menu.layers,sizeof menu.layers,1,f)==1 &&
        std::fread(menu.notice,sizeof menu.notice,1,f)==1 &&
        std::fread(menu.flares,sizeof menu.flares,1,f)==1 && std::fgetc(f)==EOF;
    std::fclose(f);
    if (!valid) return false;
    for (const auto &line:menu.notice) {
        if (line[127]) return false;
        for (unsigned char c:line) if (c && (c<32 || c>126)) return false;
    }
    for (const auto &l:menu.layers) {
        if ((l.texture!=1 && l.texture!=2) || !(l.start>=0 && l.start<l.end && l.end<=6)) return false;
        for (float v:{l.fromX,l.fromY,l.toX,l.toY}) if (!(v>=0 && v<=4)) return false;
        for (float v:l.from) if (!(v>=0 && v<=4)) return false;
        for (float v:l.to) if (!(v>=0 && v<=4)) return false;
    }
    art.beginSelection();
    constexpr const char *textures[]={"logoglow","logoback","logo10","logotop1","logotop2","clouds","back1"};
    for (unsigned i=0;i<7;++i) {
        char name[48];
        std::snprintf(name,sizeof name,"textures/misc/%s.qpm",textures[i]);
        auto &id=i<5 ? menu.logo[i] : menu.background[i-5];
        id=art.find(name);
        if (id==Textures::None || !art.select(id)) return false;
    }
    menu.edge=art.find("textures/misc/mm_edge.qpm");
    if (menu.edge==Textures::None || !art.select(menu.edge)) return false;
    // Briefings and name entry are also reachable after a match.
    if (!art.select(fonts.atlas[1]) || !art.select(fonts.atlas[2]) || !art.select(fonts.atlas[4])) return false;
    for (unsigned i=0;i<5;++i) {
        auto &id=menu.buttons[i];
        id=art.find(Hud::assets[Hud::buttonStart+i]);
        if (id==Textures::None || !art.select(id)) return false;
    }
    // guiPreload numbers the cursor files from 1. Image IDs 20 and 21
    // are the two selectors used on level and challenge pages.
    for (unsigned i=0;i<2;++i) {
        auto &id=menu.arrows[i];
        id=art.find(i ? "textures/misc/mm_cursor22.qpm" : "textures/misc/mm_cursor21.qpm");
        if (id==Textures::None || !art.select(id)) return false;
    }
    for (unsigned i=0;i<2;++i) {
        auto &id=menu.rosterIcons[i];
        id=art.find(i ? "textures/misc/mm_cursor24.qpm" : "textures/misc/mm_cursor23.qpm");
        if (id==Textures::None || !art.select(id)) return false;
    }
    // guiPreload IDs for skill, state, warning, scrolling and moving a bot.
    constexpr const char *icons[]={"textures/misc/mm_cursor18.qpm","textures/misc/mm_cursor19.qpm",
                                   "textures/misc/mm_cursor20.qpm","textures/misc/mm_cursor37.qpm",
                                   "textures/misc/mm_cursor6.qpm","textures/misc/mm_cursor7.qpm",
                                   "textures/misc/mm_cursor4.qpm"};
    for (unsigned i=0;i<7;++i) {
        auto &id=menu.botIcons[i];
        id=art.find(icons[i]);
        if (id==Textures::None || !art.select(id)) return false;
    }
    if (title) for (unsigned i=0;i<5;++i) {
        const auto &flare=menu.flares[i];
        if (!flare.name[0] || flare.name[47] || !(flare.offset>=-2 && flare.offset<=2) ||
            !(flare.radius>0 && flare.radius<=256) || (flare.tint&0xff808080u)) return false;
        auto &id=menu.flareIds[i];
        id=art.find(flare.name);
        if (id==Textures::None || !art.select(id)) return false;
    }
    if (boot) {
        for (unsigned i=0;i<3;++i) {
            char name[48];
            std::snprintf(name,sizeof name,"textures/misc/loading%ub.qpm",i+1);
            menu.loading[i]=art.find(name);
            if (menu.loading[i]==Textures::None || !art.select(menu.loading[i])) return false;
        }
    }
    // Sign-on can unlock credits without reopening the front end.
    {
        constexpr const char *tunnels[]={"textures/misc/tunnel.qpm","textures/misc/tunnel3.qpm",
                                         "textures/misc/tunnel2.qpm"};
        for (unsigned i=0;i<3;++i) {
            menu.tunnels[i]=art.find(tunnels[i]);
            if (menu.tunnels[i]==Textures::None || !art.select(menu.tunnels[i])) return false;
        }
        if (!art.select(fonts.atlas[2])) return false;
    }
    if (!art.select(fonts.atlas[0]) || !art.loadAfterFence(12u<<20)) return false;
    std::unique_ptr<Previews> previews;
    Fence fence{video};
    if (boot) {
        setRunPhase("boot notice",video.nextFrame());
        if (!video.menu(Menu::boot,&menu,pb_vbl_count())) return false;
        video.drain();
        evidence.open(audio);
        evidence.save(video,16,"boot",0);
        const unsigned start=pb_vbl_count();
        for (unsigned now=start;now-start<10;now=pb_ts_wait_after(now)) {
            pads.poll();
            if (pads.dashboardRequested()) { game.dashboard=true; return false; }
        }
        logStage("boot notice displayed");
    }
    FrontSound sound{audio,game.story.av()};
    AVMenu avMenu{};
    if (!sound.start(tune)) return false;
    const unsigned opened=pb_vbl_count();
    MenuInput navigation[4]{};
    unsigned arenaRow=0, cheatRow=0, previousRow=0, lastInput=0;
    if (!title && game.mode<=6) {
        unsigned modes[6];
        const auto size=game.arcadeModes(modes);
        for (unsigned i=0;i<size;++i) if (modes[i]==game.mode) arenaRow=i;
    }
    unsigned owner=game.ports[0];
    CharacterSelection selection{};
    auto openCharacters=[&]() {
        selection.open(game);
        if (!selection.count || (game.mode==7 && selection.count!=2) || (game.mode==8 && selection.count!=1)) return false;
        unsigned ids[64];
        for (unsigned i=0;i<selection.count;++i) ids[i]=game.cast[selection.available[i]].id;
        previews.reset(new(std::nothrow) Previews);
        if (!previews || !previews->load(ids,selection.count)) {
            logStage("character preview load failed");
            previews.reset();
        }
        char line[112];
        const int n=std::snprintf(line,sizeof line,
            "[TS:characterPage] mode=%u seats=%u choices=%u preview=%u\n",
            game.mode,game.players,selection.count,unsigned(bool(previews)));
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        return true;
    };
    BotEditor editor{};
    WeaponEditor weapons{};
    RuleEditor rules{};
    LifetimeView history{};
    enum Page { Count, SignIn, Type, Setup, Characters, Bots, Weapons, Options, Statistics, AudioVideo, Goodies, Update, ViewCredits, Cheats, Maps };
    std::unique_ptr<MapMaker> maker,parkedMap;
    // The last level slot is the MapMaker entry even before a file is loaded.
    bool mapSlot=bool(game.custom);
    std::unique_ptr<Credits> credits;
    unsigned creditsOpened=0;
    using Rewards=Arcade::Rewards;
    auto reward=game.pending.next();
    unsigned rewardAge=0,rewardLast=0,rewardSweep=0;
    RewardInput rewardInput;
    unsigned missingUpdateSeat=4;
    menu.opening=title;
    auto afterGoodies=[&]() { return game.profiles.nextUpdate()<4 ? Update : Setup; };
    Page page=title ? Count : reward!=Rewards::End ? Goodies : afterGoodies();
    bool updateFailed=false, updateArmed=false;
    const char *lastHeading=nullptr;
    bool reconnecting=false;
    unsigned lastMissing=0, lastCheatMask=0;
    unsigned choice=0;
    if (!title && game.mode>6) menu.row=1;
    const char *error=nullptr;
    pads.poll();
    for (unsigned i=0;i<4;++i) navigation[i].read(pads.get(i),0,false);
    for (;;) {
        pads.poll();
        if (pads.dashboardRequested()) {
            game.dashboard=true;
            return false;
        }
        audio.service();
        // Selection can also end via controller loss. Retire the last
        // GPU read before freeing its mesh packets or texture pages.
        if (previews && page!=Characters) {
            for (unsigned i=0;i<4;++i) sound.acting(i,0);
            video.drain();
            previews.reset();
        }
        menu.ticks=pb_vbl_count()-opened;
        const auto drawnPage=page;
        menu.title=page==Count;
        if (!menu.title) menu.opening=false;
        menu.calibrating=false;
        menu.seats=menu.available=menu.rows=0;
        menu.zoomSeat=0;
        for (auto &list:menu.signOns) list.rows=0;
        menu.layout=Menu::List;
        menu.promptRows=0;
        menu.rewardAge=0;
        menu.brief=nullptr;
        menu.mapDescription=nullptr;
        menu.selector=-1;
        menu.previous=menu.next=false;
        menu.heading=nullptr;
        switch (page) {
        case SignIn: menu.heading="Sign On"; break;
        case Update: menu.heading="Save Sign On"; break;
        case Maps: menu.heading=maker->selecting ? "Select Map" : "MapMaker"; break;
        case Type: menu.heading="Select Game Type"; break;
        case Setup: menu.heading=game.mode==8 ? "Select Challenge" : "Select Level"; break;
        case Cheats: menu.heading="CHEATS"; break;
        case Options: menu.heading="Options"; break;
        case Weapons: menu.heading="Setup Weapons"; break;
        case Bots: menu.heading="Setup Bots"; break;
        case Statistics: menu.heading="Statistics"; break;
        case AudioVideo: menu.heading="Audio / Video Options"; break;
        default: break;
        }
        menu.maker=nullptr;
        menu.credits=nullptr;
        menu.previews=nullptr;
        auto &label=menu.labels;
        unsigned attached=0,keys[4]{};
        if (page!=Count || pads.titleActive()) lastInput=menu.ticks;
        for (unsigned i=0;i<4;++i) {
            const auto &physical=pads.get(i);
            attached+=physical.attached;
            keys[i]=navigation[i].read(pads.get(i),menu.ticks);
            // A valid title command from any Xbox port wins a timeout tie.
            if (page==Count && (keys[i]&(Left|Right|A|StartButton))) lastInput=menu.ticks;
        }
        bool connected=true;
        unsigned present=0;
        for (unsigned i=0;i<game.players;++i) {
            if (pads.get(game.ports[i]).attached) present|=1u<<i;
            else connected=false;
        }
        // Save decisions belong to the current seat alone. A missing
        // controller must not prevent another seat from saving.
        const unsigned updateSeat=game.profiles.nextUpdate();
        if (page==Update) {
            if (updateSeat>=game.players) return false;
            connected=pads.get(game.ports[updateSeat]).attached;
        }
        unsigned key=keys[owner];
        if (page!=Options || !connected || reconnecting) rules.repeat={};
        if (page==Goodies) {
            // Notices are shared. Pass only acknowledgement to the first
            // connected seat, leaving ownership and all save ports intact.
            connected=present!=0;
            const unsigned previous=rewardInput.port;
            key=rewardInput.read(present,game.ports,keys);
            if (previous!=rewardInput.port) {
                char line[96];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:rewardInput] seats=%x port=%u pendingSeat=%u\n",
                    present,connected ? rewardInput.port+1 : 0,updateSeat<4 ? updateSeat+1 : 0);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
            }
        }
        const bool back=key&(BackButton|B|Y);
        if (page!=Count && page!=Goodies && page!=AudioVideo && page!=Characters && page!=Weapons && page!=Bots && page!=SignIn && connected && !reconnecting) {
            unsigned feedback=page==Update ? keys[game.ports[updateSeat]] : key;
            if (page==Statistics)
                for (unsigned i=1;i<game.players;++i) feedback|=keys[game.ports[i]];
            // pageIn owns the entry cue. Ignore Start on pages where
            // it is not an action and avoid a second click before entry.
            if (page==Type || page==Setup || page==Options) {
                feedback&=~StartButton;
                if (!back && ((page==Type && (key&A)) ||
                    (page==Setup && (game.mode==7 || (key&(A|X)))) ||
                    (page==Options && (key&(A|StartButton|Left|Right))))) feedback=0;
            }
            if (page!=Maps || maker->mode!=MapMaker::Text) sound.input(feedback);
        }
        const auto savedRow=menu.row;
        const bool reconnectPanel=page!=Count && (!connected || reconnecting);
        if (page!=Update || connected) missingUpdateSeat=4;
        if (page==Count) {
            // A new set of seats cannot inherit an interrupted editor
            // or a layout from the previous sign-on.
            if (mapSlot || parkedMap || maker) {
                maker.reset();
                parkedMap.reset();
                game.custom.reset();
                mapSlot=false;
                arenaRow=0;
            }
            // nplayers_pageTick owns the title. The pad confirming the
            // count owns the first seat, including non-contiguous ports.
            reconnecting=false;
            menu.available=attached;
            if (menu.row>=attached) menu.row=attached ? attached-1 : 0;
            for (unsigned i=0;i<4;++i) std::snprintf(label[i],48,"%uup",i+1);
            // demoplaybackTick resets its 0x1518 timer on input.
            if (menu.ticks-lastInput>5400) {
                attract=true;
                logStage("title idle, opening recording");
                menu.loadingLevel=true;
            } else if ((!menu.opening || menu.ticks>=138) && attached) for (unsigned i=0;i<4;++i) {
                const auto buttons=keys[i]&(Left|Right|A|StartButton);
                if (!buttons) continue;
                if (buttons&(A|StartButton)) {
                    sound.play(143);
                    owner=i;
                    game.players=menu.row+1;
                    game.ports[0]=owner;
                    unsigned joined=1;
                    for (unsigned j=0;j<4;++j)
                        if (j!=owner && pads.get(j).attached) game.ports[joined++]=j;
                    game.profiles.reset();
                    page=SignIn;
                    logStage("title player count confirmed");
                } else if (buttons&Left) {
                    if (menu.row) { --menu.row; sound.play(140); }
                } else if ((buttons&Right) && menu.row+1<attached) {
                    ++menu.row;
                    sound.play(140);
                }
                break;
            }
        } else if (!connected || reconnecting) {
            if (page==Characters) {
                const bool hadPrompt=selection.confirmed;
                const unsigned discarded=selection.interruptSelection(menu.ticks);
                if (discarded || hadPrompt) {
                    char line[96];
                    const int n=std::snprintf(line,sizeof line,
                        "[TS:selectInterrupted] ready=%u clearedSeats=%x tick=%u\n",
                        unsigned(hadPrompt),discarded,menu.ticks);
                    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
                }
            }
            reconnecting=!connected;
            updateArmed=false;
            rewardLast=menu.ticks;
            menu.row=0;
            // Preserve physical port ownership even when player one is
            // on a higher port. Each absent seat needs its own instruction.
            menu.rows=0;
            for (unsigned i=0;i<game.players;++i) if (!(present&(1u<<i)))
                std::snprintf(label[menu.rows++],48,"P%u   Connect Controller %u",i+1,game.ports[i]+1);
            if (!menu.rows) std::snprintf(label[menu.rows++],48,"Controller connected");
            if (!connected && page!=Update && page!=Goodies && updateSeat>=4 && attached)
                std::snprintf(label[menu.rows++],48,"%s   Return to title",
                              pads.get(owner).attached ? "P1 Y" : "Start");
            const bool adjusting=page==AudioVideo;
            const bool viewing=page==ViewCredits;
            if (page==Update && !connected) {
                std::snprintf(label[0],48,"Reconnect Controller %u",game.ports[updateSeat]+1);
                // A fresh explicit skip can only decline the absent player.
                // Never accept their save using another player's pad.
                menu.rows=2;
                std::snprintf(label[1],48,"Hold Back + Y to skip Player %u",updateSeat+1);
                // Display this specific seat's notice before accepting a skip.
                const bool shown=missingUpdateSeat==updateSeat;
                missingUpdateSeat=updateSeat;
                for (unsigned i=0;shown && i<4;++i) {
                    const auto &p=pads.get(i);
                    if (!p.attached || !(p.held&BackButton) || !(p.pressed&Y)) continue;
                    if (!game.profiles.update(updateSeat,false)) return false;
                    updateFailed=false;
                    page=afterGoodies();
                    break;
                }
            } else if (!connected && page!=Goodies) {
                const unsigned missing=((1u<<game.players)-1)&~present;
                const bool start=(keys[0]|keys[1]|keys[2]|keys[3])&StartButton;
                if (leaveDisconnected(missing,lastMissing,pads.get(owner).attached,back,start,updateSeat)) {
                    game.profiles.reset();
                    page=Count;
                    logStage("controller disconnect return to title");
                }
            }
            if (viewing && page==Count) {
                menu.creditTicks=0;
                if (!audio.music(tune,.5f*sound.settings.musicGain())) return false;
            }
            if (adjusting && page==Count) {
                sound.settings=game.story.av();
                outputMode.screenX=sound.settings.screenX;
                audio.musicLevel(.5f*sound.settings.musicGain());
            }
        } else if (page==Goodies) {
            static constexpr const char *headings[Rewards::End]={
                "Challenge Mode available!", "The Brick is now available!",
                "New Cheat available!", "New Arcade level available!",
                "New Arcade Bot Set available!", "New Arcade Bot available!",
                "New Playable Character available!"};
            if (!rewardAge) {
                rewardAge=1;
                sound.play(145);
                char line[80];
                const int n=std::snprintf(line,sizeof line,"[TS:reward] group=%u cue=145\n",unsigned(reward));
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
            } else {
                const unsigned elapsed=menu.ticks-rewardLast;
                rewardSweep=(rewardSweep+elapsed)%220;
                // Do not pass an input edge on to the next reward.
                for (unsigned i=1;i<elapsed && rewardAge<240;++i) {
                    const unsigned next=rewardStep(rewardAge,false);
                    if (next==rewardAge) break;
                    rewardAge=next;
                }
                if (elapsed || (key&A)) rewardAge=rewardStep(rewardAge,key&A);
            }
            rewardLast=menu.ticks;
            if (rewardAge>=240) {
                game.pending.acknowledge(reward);
                reward=game.pending.next();
                rewardAge=0;
                if (reward==Rewards::End) { page=afterGoodies(); menu.row=1; }
                continue;
            }
            menu.rewardAge=rewardAge;
            menu.rewardSweep=rewardSweep;
            std::snprintf(label[0],48,"%s",headings[reward]);
        } else if (page==Update) {
            // statsupdate_pageTick asks the signed-in seats in order.
            // Require release on entry, retry and controller replacement.
            const unsigned seat=updateSeat;
            const unsigned port=game.ports[seat];
            constexpr unsigned cancel=Y|B|BackButton;
            menu.rows=4;
            menu.row=0;
            std::snprintf(label[0],48,"Player %u",seat+1);
            std::snprintf(label[1],48,"%s",game.profiles.name(seat));
            std::snprintf(label[2],48,"%s",updateFailed ? "Save failed" : "Update saved game data ?");
            menu.promptRows=1u<<3;
            std::snprintf(label[3],48,"%s",updateFailed ? "A Retry    Y Cancel" : "A Yes    Y No");
            if (!updateArmed) updateArmed=!(pads.get(port).held&(A|cancel));
            else if (keys[port]&(A|cancel)) {
                updateArmed=false;
                updateFailed=!game.profiles.update(seat,!(keys[port]&cancel));
                if (!updateFailed) {
                    page=afterGoodies();
                    menu.row=1;
                    continue;
                }
                sound.play(142);
            }
        } else if (page==SignIn) {
            bool cancel=false;
            unsigned cue=0;
            const bool done=game.profiles.tick(keys,game.ports,game.players,cancel,menu,cue);
            sound.play(cue);
            if (done) {
                if (!game.profiles.combine(game.story,game.players)) return false;
                game.logAvailability();
                game.pending={};
                game.enabled=0;
                if (!game.beginSelections()) return false;
                arenaRow=0;
                if (!title) notice="Start Game";
                page=Type;
                choice=1; // gametype initial item 2, Arcade
                error=nullptr;
                logStage("all players signed on");
            } else if (cancel) {
                page=Count;
                menu.row=game.players-1;
            }
            game.profiles.draw(menu,game.players);
        } else if (page==Options) {
            const auto action=rules.tick(game,key,navigation[owner].active,menu,error);
            if (action==RuleEditor::Stay && ((key&(StartButton|Left|Right)) || ((key&A) && error)))
                sound.play(error ? 142 : (key&(Up|Down)) ? 140 : 141);
            if (action!=RuleEditor::Stay) {
                if (action!=RuleEditor::Return) sound.play(143);
                if (action==RuleEditor::Return) page=Setup;
                else if (action==RuleEditor::Weapons) { weapons.open(game); page=Weapons; }
                else if (action==RuleEditor::Bots) { editor.open(game); page=Bots; }
                else {
                    if (!openCharacters()) return false;
                    page=Characters;
                    logStage("arcade character selection");
                }
                continue;
            }
        } else if (page==Weapons) {
            if (weapons.tick(game,key,menu,error,sound)) {
                rules.sync(game);
                page=Options;
                continue;
            }
        } else if (page==Bots) {
            if (editor.tick(game,key,menu,error,sound)) {
                rules.sync(game);
                page=Options;
                continue;
            }
        } else if (page==Characters) {
            menu.previews=previews.get();
            menu.fixedCharacter=game.mode==8;
            const auto result=selection.tick(game,keys,menu,sound,navigation);
            if (result==CharacterSelection::Cancel) {
                page=game.mode<=6 ? Options : Setup;
                menu.row=game.mode==7 ? game.story.difficulty+2 : 1;
                continue;
            }
            if (result==CharacterSelection::Launch) {
                if (game.mode==7) {
                    char report[128];
                    const int n=std::snprintf(report,sizeof report,
                        "[TS:story-start] level=%u difficulty=%u players=%u first=%u second=%u\n",
                        unsigned(game.story.missions[game.story.index].number),game.story.difficulty,
                        game.players,game.character[0],game.players==2 ? game.character[1] : 255u);
                    if (n>0 && unsigned(n)<sizeof report) xboxLogWrite(report,n);
                } else if (game.mode==8) logStage("challenge character and start confirmed");
                else logStage("arcade characters and start confirmed");
                menu.loadingLevel=true;
            }
        } else if (page==AudioVideo) {
            const bool done=avMenu.tick(sound,key,menu);
            sound.input(key);
            if (done) {
                const bool saved=game.story.saveAV(sound.settings);
                logAV(sound.settings,saved ? "ready" : "unsaved");
                error=saved ? nullptr : "Options unsaved";
                page=Type;
                continue;
            }
        } else if (page==Statistics) {
            if (back) { page=Type; continue; }
            history.draw(menu,game,keys);
        } else if (page==ViewCredits) {
            if (back || (key&StartButton)) {
                page=Type;
                menu.creditTicks=0;
                if (!audio.music(tune,.5f*sound.settings.musicGain())) return false;
                logStage("credits exit");
                continue;
            }
            menu.credits=credits.get();
            menu.creditTicks=menu.ticks-creditsOpened;
        } else if (page==Maps) {
            if (maker->mode==MapMaker::Text) {
                if (key) {
                    const unsigned length=std::strlen(maker->draft);
                    maker->update(key);
                    sound.play(TextKeys::feedback(maker->key,key,length,maker->notice!=nullptr));
                }
            } else if (maker->selecting && (key&A) && !back) {
                if (!maker->active.info.count) {
                    maker->notice="Place a tile first";
                } else {
                    game.selectLayout(maker);
                    arenaRow=0;
                    page=Setup;
                    error=nullptr;
                    continue;
                }
            } else if (!maker->update(key)) {
                page=Setup;
                logStage("MapMaker return to Arcade");
                maker.reset();
                continue;
            }
            menu.maker=maker.get();
            menu.previous=menu.next=maker->mode==MapMaker::Browse;
        } else if (page==Type) {
            const bool creditsOpen=game.story.playable({0,5,0,0,0,{}});
            const bool challengeOpen=game.story.challengeUnlocked(0);
            if (key&(Up|Down)) {
                choice=stepGameType(choice,key&Up,challengeOpen,creditsOpen);
                error=nullptr;
            }
            if (back) {
                game.profiles.reset();
                page=SignIn;
                continue;
            } else if (key&A) {
                if (choice==5) {
                    sound.play(143);
                    avMenu={};
                    page=AudioVideo;
                    error=nullptr;
                    continue;
                }
                if (choice==3) {
                    if (!credits) {
                        credits.reset(new(std::nothrow) Credits);
                        if (!credits || !credits->load()) {
                            credits.reset();
                            error="Credits unavailable";
                            logStage("credits load failed");
                            continue;
                        }
                    }
                    if (!audio.music(credits->tune,.5f*sound.settings.musicGain())) {
                        error="Credits music unavailable";
                        if (!audio.music(tune,.5f*sound.settings.musicGain())) return false;
                        continue;
                    }
                    creditsOpened=menu.ticks;
                    page=ViewCredits;
                    error=nullptr;
                    logStage("credits start");
                    continue;
                }
                if (choice==4) {
                    sound.play(143);
                    history={};
                    page=Statistics;
                    error=nullptr;
                    logStage("view lifetime statistics");
                    continue;
                }
                if (!choice && game.players>2) error="Story requires 1 or 2 players";
                else if (choice==2 && game.players!=1) error="Challenge requires 1 player";
                else if (choice==2 && !game.story.challengeUnlocked(game.challenge)) error="Challenge locked";
                else {
                    error=nullptr;
                    if (!choice) {
                        game.mode=7;
                        auto &s=game.story;
                        if (!s.unlocked(game.players,s.index,0)) s.index=0;
                        if (!s.unlocked(game.players,s.index,s.difficulty)) s.difficulty=0;
                    } else if (choice==2) game.mode=8;
                    else if (game.mode>6) {
                        game.mode=3;
                        if (!game.cycleMap(1,(game.map+game.count-1)%game.count)) return false;
                    }
                    dismissResult(notice);
                    page=Setup;
                    sound.play(143);
                    logStage("game type confirmed");
                }
            }
            if ((key&A) && error) sound.play(142);
            menu.layout=Menu::GameType;
            menu.players=game.players;
            menu.challengeOpen=challengeOpen;
            menu.creditsOpen=creditsOpen;
            menu.row=choice;
            std::snprintf(label[0],48,"%s",error ? error : "");
            if (page==Setup) {
                menu.row=game.mode==7 ? 2+game.story.difficulty : 0;
                continue;
            }
        } else if (page==Cheats || (game.mode!=8 && (key&X) && !back &&
                                      (game.availableCheats()&Arcade::supported))) {
            if (page!=Cheats) {
                previousRow=menu.row;
                cheatRow=0;
                page=Cheats;
                sound.play(143);
                continue;
            }
            if (back || (key&X)) {
                page=Setup;
                menu.row=previousRow;
                continue;
            }
            unsigned indices[15],total=0;
            const unsigned available=game.availableCheats()&Arcade::supported;
            for (unsigned i=0;i<15;++i) if (available&(1u<<i)) indices[total++]=i;
            if (!total) { page=Setup; continue; }
            if (key&(Up|Down)) cheatRow=(cheatRow+(key&Up ? total-1 : 1))%total;
            else if (key&(A|Left|Right)) game.toggle(indices[cheatRow]);
            const unsigned top=cheatRow<8 ? 0 : cheatRow-7;
            const unsigned shown=std::min(8u,total-top);
            menu.row=cheatRow-top;
            menu.rows=shown+1;
            for (unsigned i=0;i<shown;++i) {
                const unsigned id=indices[top+i];
                std::snprintf(label[i],48,"%s   %s",game.cheats[id].name,
                              game.enabled&(1u<<id) ? "On" : "Off");
            }
            if (!game.activeCheats()) menu.promptRows=1u<<shown;
            std::snprintf(label[shown],48,"%s",game.activeCheats() ?
                          "Cheats on - no stats or progress" : "A Toggle    Y Back");
        } else if (game.mode==8) {
            // challenge_pageTick cycles unlocked entries and confirms
            // directly from the briefing into the assigned character page.
            if (back) {
                page=Type;
                choice=2;
                error=nullptr;
                continue;
            }
            if (key&(Left|Right)) {
                const auto previous=game.challenge;
                game.cycleChallenge(key&Left ? -1 : 1);
                if (previous!=game.challenge) dismissResult(notice);
            } else if (setupConfirm(key) && game.story.challengeUnlocked(game.challenge)) {
                logSetupChoice(key,game.mode,game.scenario.level,owner);
                if (!openCharacters()) return false;
                page=Characters;
                sound.play(143);
                logStage("challenge character confirmation");
                continue;
            }
            const auto &c=game.scenario;
            menu.brief=c.brief;
            menu.previous=menu.next=true;
            std::snprintf(label[1],48,"%s",c.title);
            const auto personal=game.profiles.challengeRecord(game.challenge);
            if (personal.wins) c.format(label[2],48,personal.best);
            else std::snprintf(label[2],48,"--");
            std::snprintf(label[3],48,"%s",std::strcmp(notice,"Start Game") ? notice : "");
        } else if (game.mode==7) {
            if (back) {
                page=Type;
                choice=0;
                error=nullptr;
                continue;
            }
            if (storySetup(game,menu,key,notice,sound)) {
                logSetupChoice(key,game.mode,game.story.missions[game.story.index].number,owner);
                sound.play(143);
                if (!openCharacters()) return false;
                page=Characters;
                logStage("story character selection");
                continue;
            }
        } else {
            if (back) {
                page=Type;
                choice=1;
                game.custom.reset();
                parkedMap.reset();
                mapSlot=false;
                error=nullptr;
                continue;
            }
            if (key&(Left|Right)) {
                // arcade_pageTick wraps over 18 arenas and level 100.
                // Keep the loaded map when browsing the built-in arenas.
                unsigned index=mapSlot ? game.count : game.map;
                if (mapSlot) parkedMap.swap(game.custom);
                do index=(index+(key&Left ? game.count : 1))%(game.count+1);
                while (index!=game.count && (!game.available(index) ||
                       !(game.maps[index].modes&(game.players>2 ? 31u : 63u))));
                mapSlot=index==game.count;
                if (mapSlot) {
                    game.custom.swap(parkedMap);
                    logStage("Arcade MapMaker slot");
                } else game.map=index;
                error=nullptr;
                arenaRow=0;
            }
            unsigned modes[6];
            const unsigned size=mapSlot && !game.custom ? 0 : game.arcadeModes(modes);
            const unsigned rows=size+(mapSlot ? 2 : 0);
            if (!rows) return false;
            if (arenaRow>=rows) arenaRow=rows-1;
            if (key&(Up|Down)) arenaRow=(arenaRow+(key&Up ? rows-1 : 1))%rows;
            else if (setupConfirm(key)) {
                if (arenaRow>=size) {
                    maker.reset(new(std::nothrow) MapMaker);
                    if (maker && maker->open()) {
                        if (game.custom && !maker->load(game.custom->selected))
                            maker->notice="Previous map unavailable";
                        maker->selecting=arenaRow==size;
                        sound.play(140);
                        logStage(maker->selecting ? "Arcade Load Map" : "Arcade Edit/Create New Map");
                        page=Maps;
                        error=nullptr;
                        continue;
                    }
                    maker.reset();
                    sound.play(142);
                    error="Map load failed";
                } else {
                    sound.play(143);
                    game.mode=modes[arenaRow];
                    logSetupChoice(key,game.mode,game.arena().number,owner);
                    error=nullptr;
                    rules.open(game);
                    page=Options;
                    char report[112];
                    const int n=std::snprintf(report,sizeof report,
                        "[TS:arcade] level=%u mode=%u players=%u choices=%u\n",
                        game.arena().number,game.mode,game.players,size);
                    if (n>0 && unsigned(n)<sizeof report) xboxLogWrite(report,n);
                    continue;
                }
            }
            menu.layout=Menu::Arcade;
            if (mapSlot && game.custom) menu.mapDescription=game.custom->active.info.description;
            menu.row=arenaRow;
            menu.modes=size;
            menu.mapActions=rows-size;
            menu.rows=rows+1;
            menu.previous=menu.next=true;
            std::snprintf(label[0],48,"%s",mapSlot && !game.custom ? "MapMaker" : game.arena().name);
            for (unsigned i=0;i<size;++i) std::snprintf(label[i+1],48,"%s",game.modeName(modes[i]));
            std::snprintf(label[9],48,"%s",error ? error :
                std::strcmp(notice,"Start Game") ? notice : "");
        }
        if (page==Setup && game.mode!=8 && !reconnectPanel &&
            (game.availableCheats()&Arcade::supported) && menu.rows<(menu.layout==Menu::Arcade ? 9u : 10u) && menu.rows) {
            std::snprintf(label[menu.rows++],48,"X Cheats Menu");
        }
        // The character pages bypass the warning in pagebackgroundGfx.
        // Use the rendered page and the same mode mask as match setup.
        const bool showCheats=drawnPage==Setup || drawnPage==Cheats || drawnPage==Options ||
                              drawnPage==Bots || drawnPage==Weapons;
        const unsigned cheatMask=showCheats && !reconnectPanel && !menu.loadingLevel && game.enabled
                                 ? game.activeCheats() : 0;
        menu.cheatsOn=cheatMask!=0;
        if (cheatMask!=lastCheatMask) {
            lastCheatMask=cheatMask;
            char line[96];
            const int n=std::snprintf(line,sizeof line,
                "[TS:menuCheats] page=%u mode=%u active=%x\n",unsigned(drawnPage),game.mode,cheatMask);
            if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
        }
        const unsigned missing=reconnectPanel && !connected ?
            (drawnPage==Update ? 1u<<updateSeat : ((1u<<game.players)-1)&~present) : 0;
        if (missing!=lastMissing) {
            lastMissing=missing;
            char line[112];
            const int n=std::snprintf(line,sizeof line,
                "[TS:menuPads] page=%u missingSeats=%x ownerPort=%u attached=%u\n",
                unsigned(drawnPage),missing,owner+1,attached);
            if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
        }
        if (menu.heading!=lastHeading) {
            lastHeading=menu.heading;
            if (lastHeading) logStage(lastHeading);
        }
        setRunPhase(menu.loadingLevel ? "loading" : "menu",video.nextFrame());
        if (!video.menu(Menu::paint,&menu,pb_vbl_count())) return false;
        if (evidence.enabled) {
            constexpr const char *screens[]={"title","signon","type","arcade","characters",
                "bots","weapons","options","stats","av","reward","save","credits","cheats","maps"};
            static_assert(sizeof screens/sizeof screens[0]==Maps+1);
            if (menu.loadingLevel) evidence.save(video,17,"loading",menu.ticks);
            else if (missing) evidence.save(video,18,"reconnect",menu.ticks);
            else if (!reconnectPanel && page==drawnPage && (!menu.opening || menu.ticks>=138)) {
                if (page==Setup && game.mode==7) evidence.save(video,19,"story",menu.ticks);
                else if (page==Setup && game.mode==8) evidence.save(video,20,"challenge",menu.ticks);
                else evidence.save(video,page,screens[page],menu.ticks);
            }
        }
        if (menu.loadingLevel) {
            video.drain();
            logStage("loading overlay submitted");
            char fit[96];
            const int written=std::snprintf(fit,sizeof fit,
                "[TS:panel] compact=%u scaled=%u\n",fonts.compactLabels,fonts.scaledLabels);
            if (written>0 && unsigned(written)<sizeof fit) xboxLogWrite(fit,unsigned(written));
            constexpr char line[]="[TS:segment] frontend\n";
            xboxLogWrite(line,sizeof line-1);
            video.resetMeasurements();
            return true;
        }
        if (menu.opening && menu.ticks<198) {
            ++sound.openingFrames;
            if (!sound.firstExpansion && menu.ticks>=18) sound.firstExpansion=menu.ticks;
            if (menu.ticks-sound.openingLast>sound.openingGap)
                sound.openingGap=menu.ticks-sound.openingLast;
            sound.openingLast=menu.ticks;
        }
        if (reconnectPanel) menu.row=page==Count ? 0 : savedRow;
    }
}


// Both pause and the finished round use the simulation's ordered standings.
// Four rows fit even the smallest split viewport.
struct RoundPages {
    bool stats, opponents, scores, outcome;
    static constexpr RoundPages select(unsigned mode,unsigned challenge,bool displayRank) {
        // Original ingamemenuRoot challenge dispatch, in challenge catalog order.
        constexpr unsigned rankedChallenges=0x1fc70c0u;
        const bool ranked=mode==8 && challenge<27 && displayRank &&
                          (rankedChallenges&(1u<<challenge));
        return {mode!=8,mode<=5,mode<=6 || ranked,mode==4 || mode>=6};
    }
    static RoundPages forGame(const Arcade &game) {
        return select(game.mode,game.challenge,game.mode==8 && game.scenario.displayRank);
    }
};
static_assert([] {
    for (unsigned mode=1;mode<=7;++mode) {
        const auto p=RoundPages::select(mode,0,false);
        if (!p.stats || p.opponents!=(mode<6) || p.scores!=(mode!=7) ||
            p.outcome!=(mode==4 || mode==6 || mode==7)) return false;
    }
    unsigned ranked=0;
    for (unsigned i=0;i<27;++i) {
        const auto p=RoundPages::select(8,i,true);
        if (p.stats || p.opponents || !p.outcome || RoundPages::select(8,i,false).scores) return false;
        ranked+=p.scores;
    }
    return ranked==12;
}());

struct Rankings {
    unsigned opponentPage[2]{};
    void drawOpponents(Menu::Panel &panel,const Arcade &game,Roster &roster,
                       unsigned seat,unsigned key,bool kills)
    {
        Opponents::Rows rows{};
        const unsigned count=roster.scores().opponents.ranked(seat,kills,rows);
        const unsigned pages=count ? (count+3)/4 : 1;
        auto &current=opponentPage[kills];
        if (key&(Up|Down)) current=(current+((key&Up) ? pages-1 : 1))%pages;
        if (current>=pages) current=0;
        // topmenuGfx replaces the # in the two opponent tabs per seat.
        panel.tabHeading=true;
        std::snprintf(panel.lines[0],40,"P%u %s",seat+1,kills ? "KILLS" : "LOSSES");
        if (!count) std::snprintf(panel.lines[1],40,"None");
        for (unsigned i=current*4;i<count && i<current*4+4;++i) {
            const auto &row=rows[i];
            const char *name=row.id<game.players ? game.profiles.name(row.id) :
                             game.characterName(roster.actor(row.id).settings.character);
            char fallback[16];
            if (!*name) {
                std::snprintf(fallback,sizeof fallback,"Bot %u",row.id+1);
                name=fallback;
            }
            std::snprintf(panel.lines[i%4+1],40,"%u   %.15s   %d",i+1,name,row.score);
        }
    }
    unsigned page=0;
    void draw(Menu::Panel &panel,const Arcade &game,Roster &roster,unsigned seat,unsigned key)
    {
        const auto &table=roster.scores();
        const bool teams=game.mode==8 ? bool(game.scenario.flags&1) : game.options[game.mode].teams;
        const unsigned teamPages=teams ? (table.teamCount+3)/4 : 0;
        const unsigned pages=teamPages+(roster.size()+3)/4;
        if (!pages) return;
        if (key&(Up|Down)) page=(page+((key&Up) ? pages-1 : 1))%pages;
        if (page>=pages) page=0;
        const bool byTeam=page<teamPages;
        const auto *entries=byTeam ? table.teams : table.individuals;
        const unsigned count=byTeam ? table.teamCount : roster.size();
        const unsigned first=4*(byTeam ? page : page-teamPages);
        panel.tabHeading=true;
        std::snprintf(panel.lines[0],40,"SCORES");
        for (unsigned i=first;i<first+4 && i<count;++i) {
            const auto &row=entries[i];
            const char *name="";
            char fallback[16];
            if (byTeam) {
                constexpr const char *colors[]={"","Red","Blue","Yellow","Green"};
                if (row.id<5) name=colors[row.id];
                if (row.id==roster.actor(seat).settings.team) panel.highlight=int(i-first+1);
            } else {
                name=row.id<game.players ? game.profiles.name(row.id) :
                     game.characterName(roster.actor(row.id).settings.character);
                if (row.id==seat) panel.highlight=int(i-first+1);
            }
            if (!*name) {
                std::snprintf(fallback,sizeof fallback,"%s %u",byTeam ? "Team" : "Bot",
                              byTeam ? row.id : row.id+1);
                name=fallback;
            }
            char value[16];
            if ((game.mode==8 ? game.scenario.mode : game.mode)==1) std::snprintf(value,sizeof value,"%d:%02d",row.score/3600,row.score/60%60);
            else std::snprintf(value,sizeof value,"%d",row.score);
            std::snprintf(panel.lines[i-first+1],40,"%u   %.15s   %s",i+1,name,value);
        }
    }
};

struct StatPages {
    unsigned page=0;
    void draw(Menu::Panel &panel,const Arcade &game,Roster &roster,unsigned i,unsigned key)
    {
        if (key&(Up|Down)) page=(page+((key&Up) ? 2 : 1))%3;
        auto &lines=panel.lines;
        const auto &actor=roster.actor(i);
        const auto &s=actor.stats;
        panel.tabHeading=true;
        std::snprintf(lines[0],40,"STATISTICS");
        if (!page) {
            std::snprintf(lines[1],40,"Kills   %u    Losses   %u",actor.kills,actor.deaths);
            std::snprintf(lines[2],40,"Kills without dying   %u",s.bestLife);
            std::snprintf(lines[3],40,"Kills in 3 seconds   %u",s.bestThree);
            std::snprintf(lines[4],40,"Longest spree   %u",s.bestSpree);
        } else if (page==1) {
            std::snprintf(lines[1],40,"Bullets fired   %u",s.fired);
            if (s.fired) std::snprintf(lines[2],40,"Accuracy   %u%%",unsigned(100*s.accuracy()));
            else std::snprintf(lines[2],40,"Accuracy   Not available");
            if (s.connected) std::snprintf(lines[3],40,"Head shots   %u%%",unsigned(100.f*s.head/s.connected));
            else std::snprintf(lines[3],40,"Head shots   None");
            const unsigned favorite=roster.playerStats[i].favorite();
            std::snprintf(lines[4],40,"Favorite   %.18s",favorite ? game.weaponNames[favorite-1] : "Unarmed");
        } else {
            std::snprintf(lines[1],40,"Head   %u    Body   %u",s.head,s.body);
            std::snprintf(lines[2],40,"Arms   %u    Legs   %u",s.arms,s.legs);
            std::snprintf(lines[3],40,"Punches landed   %u",s.punches);
            std::snprintf(lines[4],40,"Punches taken   %u",s.punched);
        }
    }
};

// main_pageTick permits each ordinary result page to toggle readiness
// independently. tickRetryQuit instead belongs to player one's outcome page.
struct ResultInput {
    unsigned ready=0, armed=0;
    bool restartReady=false;
    enum Action { Stay, Leave, Retry };

    // Check the whole group before reading player one. A press on the
    // reconnect frame still belongs to the reconnect screen.
    constexpr void group(unsigned missing,const Pad &host)
    {
        if (missing) restartReady=false;
        else if (!((host.held|host.pressed)&A)) restartReady=true;
    }
    static constexpr bool retryPage(unsigned mode,ObjectiveState::Outcome result)
    {
        return mode==4 || mode==6 || mode==8 || (mode==7 && result!=ObjectiveState::MissionComplete);
    }

    constexpr Action read(unsigned i,const Pad &pad,bool retry,bool outcome)
    {
        const unsigned bit=1u<<i;
        if (!pad.attached) {
            armed&=~bit;
            ready&=~bit;
            return Stay;
        }
        if (!(armed&bit)) {
            if (!(pad.held&(StartButton|A|Y|B|BackButton))) armed|=bit;
            return Stay;
        }
        if (!retry) {
            if (pad.pressed&StartButton) ready^=bit;
        } else if (!i && outcome) {
            if (pad.pressed&(Y|B|BackButton)) return Leave;
            if (restartReady && (pad.pressed&A)) return Retry;
        }
        return Stay;
    }

    constexpr bool finished(unsigned players) const { return ready==(1u<<players)-1; }
};

constexpr bool resultChecks()
{
    for (unsigned count=1;count<=4;++count) {
        ResultInput input{};
        Pad p{};
        p.attached=true;
        for (unsigned i=0;i<count;++i) {
            p.held=p.pressed=StartButton;
            input.read(i,p,false,true);
            if (input.ready&(1u<<i)) return false;
            p.held=p.pressed=0;
            input.read(i,p,false,true);
            p.held=p.pressed=A;
            if (input.read(i,p,false,true)!=ResultInput::Stay || input.finished(count)) return false;
            p.held=p.pressed=StartButton;
            input.read(i,p,false,false);
            if (input.finished(count)!=(i+1==count)) return false;
        }
        input.read(0,p,false,false);
        if (input.finished(count)) return false;
        input.read(0,p,false,true);
        input.read(0,Pad{},false,true);
        if (input.finished(count)) return false;
        p.held=p.pressed=A;
        if (input.read(0,p,true,true)!=ResultInput::Stay) return false;
        p.held=p.pressed=0;
        input.read(0,p,true,true);
        input.group(0,p);
        p.held=p.pressed=A;
        if (input.read(0,p,true,false)!=ResultInput::Stay ||
            input.read(1,p,true,true)!=ResultInput::Stay ||
            input.read(0,p,true,true)!=ResultInput::Retry) return false;
        p.held=p.pressed=Y;
        if (input.read(0,p,true,true)!=ResultInput::Leave) return false;
        for (unsigned missing=1;missing<(1u<<count);++missing) {
            p.held=p.pressed=A;
            input.group(missing,p);
            if (input.read(0,p,true,true)!=ResultInput::Stay) return false;
            if (!(missing&1)) {
                p.held=p.pressed=Y;
                input.group(missing,p);
                if (input.read(0,p,true,true)!=ResultInput::Leave) return false;
            }
            p.held=p.pressed=A;
            input.group(0,p);
            if (input.read(0,p,true,true)!=ResultInput::Stay) return false;
            p.held=p.pressed=0;
            input.group(0,p);
            p.held=p.pressed=A;
            input.group(0,p);
            if (input.read(0,p,true,true)!=ResultInput::Retry) return false;
        }
    }
    return true;
}
static_assert(resultChecks());
static_assert(ResultInput::retryPage(7,ObjectiveState::EndedByPlayer) &&
              ResultInput::retryPage(8,ObjectiveState::EndedByPlayer) &&
             !ResultInput::retryPage(3,ObjectiveState::EndedByPlayer) &&
              ResultInput::retryPage(7,ObjectiveState::PlayersLost) &&
             !ResultInput::retryPage(7,ObjectiveState::MissionComplete) &&
              ResultInput::retryPage(8,ObjectiveState::ChallengePassed));

// gameEndLevelSound selects the lower cue of each pair on success.
// Other modes and levels outside the original dispatch use sound 222.
constexpr unsigned resultCue(unsigned mode,unsigned level,ObjectiveState::Outcome outcome)
{
    if (mode!=4 && mode!=6 && mode!=7 && mode!=8) return 0;
    constexpr unsigned char victory[]={0,0,47,0,0,49,0,0,51,53,55,57,59,61,
                                      63,65,67,69,71,0,0,73,75,77,79,0,83,85};
    if (level>=sizeof victory || !victory[level]) return 0;
    const bool won=outcome==ObjectiveState::MissionComplete ||
                   outcome==ObjectiveState::ChallengePassed || outcome==ObjectiveState::EscortArrived;
    return victory[level]+unsigned(!won);
}
static_assert(resultCue(7,27,ObjectiveState::MissionComplete)==85 &&
              resultCue(7,27,ObjectiveState::EndedByPlayer)==86 &&
              resultCue(8,12,ObjectiveState::ChallengePassed)==59 &&
              resultCue(4,2,ObjectiveState::EscortArrived)==47 &&
              resultCue(6,26,ObjectiveState::BasesLost)==84 &&
              !resultCue(3,2,ObjectiveState::ScoreReached) &&
              !resultCue(8,25,ObjectiveState::ChallengeFailed) &&
              !resultCue(4,100,ObjectiveState::EscortLost));

struct Results {
    unsigned cue=0, started=0;
    unsigned bestSeats=0;
    bool profileFailed=false;
    enum Tab { Stats, Losses, Kills, Scores, Outcome, Awards, Count };
    static bool visible(Tab tab,const RoundPages &pages,unsigned mode) {
        if (tab==Stats) return pages.stats;
        if (tab==Scores) return pages.scores && mode!=4 && mode!=6;
        if (tab==Outcome) return pages.outcome;
        return pages.opponents;
    }
    struct Seat {
        Tab tab=Outcome;
        Rankings rankings{};
        StatPages stats{};
        MenuInput input{};
    } seats[4];

    void draw(const Arcade &game,Roster &roster,unsigned i,unsigned key,
              bool retry,unsigned ready,unsigned missing,bool restartReady)
    {
        auto &seat=seats[i];
        auto &panel=roster.pausePanel(i);
        panel={};
        panel.highlight=-1;
        const unsigned mode=game.mode;
        const auto result=roster.objectives().outcome;
        auto &lines=panel.lines;
        if (missing&(1u<<i)) {
            std::snprintf(lines[2],40,"Reconnect Controller %u",game.ports[i]+1);
            return;
        }
        if (ready&(1u<<i)) {
            std::snprintf(lines[2],40,"Awaiting other players");
            std::snprintf(lines[5],40,"Start   View results");
            return;
        }
        if (key&(Left|Right)) {
            const auto pages=RoundPages::forGame(game);
            do {
                seat.tab=Tab((seat.tab+((key&Left) ? Count-1 : 1))%Count);
            } while (!visible(seat.tab,pages,mode));
        }
        const auto &a=roster.actor(i);
        const unsigned ticks=roster.completionTick();
        if (seat.tab==Scores) {
            seat.rankings.draw(panel,game,roster,i,key);
        } else if (seat.tab==Losses || seat.tab==Kills) {
            seat.rankings.drawOpponents(panel,game,roster,i,key,seat.tab==Kills);
        } else if (seat.tab==Stats) {
            seat.stats.draw(panel,game,roster,i,key);
        } else if (seat.tab==Awards) {
            const auto &awards=roster.playerStats[i].awards;
            panel.tabHeading=true;
            std::snprintf(lines[0],40,"AWARDS");
            std::snprintf(lines[1],40,"%s",game.profiles.name(i));
            if (!awards[0]) std::snprintf(lines[3],40,"None");
            for (unsigned j=0;j<3 && awards[j];++j)
                std::snprintf(lines[j+2],40,"%s",awards[j]);
        } else if (mode==8) {
            std::snprintf(lines[0],40,"< %s >",result==ObjectiveState::ChallengePassed ? "Completed" : "Failed");
            // challenge_pageGfx reports the achieved score. The comparison
            // threshold can be a failure boundary, not a goal to display.
            panel.challengeResult=true;
            std::snprintf(lines[1],40,"%s",game.scenario.title);
            if (result==ObjectiveState::ChallengePassed) {
                std::snprintf(lines[2],40,"%s",bestSeats ? "New Best Score!" : "Your Score:");
                game.scenario.format(lines[3],40,roster.challengeScore());
            } else roster.challengeFailure(lines[3]);
            if (!bestSeats) {
                const auto personal=game.profiles.challengeRecord(game.challenge);
                char best[28]="--";
                if (personal.wins) game.scenario.format(best,sizeof best,personal.best);
                std::snprintf(lines[4],40,"Best Score: %s",best);
            }
        } else if (mode==7) {
            const auto &s=game.story;
            const auto &m=s.missions[s.index];
            std::snprintf(lines[0],40,"< %s >",result==ObjectiveState::MissionComplete ? "Level Completed" : "Game Over");
            std::snprintf(lines[1],40,"%s",m.name);
            char duration[32];
            formatGameTime(duration,ticks);
            std::snprintf(lines[2],40,"Your Time:   %s",duration);
            if (s.best(game.players)) {
                formatGameTime(duration,s.best(game.players));
                std::snprintf(lines[3],40,"Best Time:   %s",duration);
            }
            if (roster.cheatsActive()) std::snprintf(lines[4],40,"Cheats on - no Story progress");
            else if (bestSeats&(1u<<i)) std::snprintf(lines[4],40,"New Best Time!");
        } else if (mode==4) {
            std::snprintf(lines[0],40,"< %s >",result==ObjectiveState::EscortArrived ?
                          "DEFENDERS Win!" : "DEFENDERS Lose!");
            if (result==ObjectiveState::EscortLost) std::snprintf(lines[2],40,"Escortee died");
        } else {
            std::snprintf(lines[0],40,"< %s >","GAME OVER");
            std::snprintf(lines[2],40,"Your Score:   %d",a.score);
        }
        if (profileFailed) std::snprintf(lines[4],40,"Statistics unsaved");
        std::snprintf(lines[5],40,"%s",!retry ? (game.players==1 ? "Start   Continue" : "Start   Ready") :
            i ? "Awaiting other players" : seat.tab!=Outcome ? "Return to result for options" :
            missing ? "Reconnect controllers    Y Quit" :
            !restartReady ? "Release A    Y Quit" : "A Restart    Y Quit");
    }

    bool run(Display &video,Arcade &game,Session &session,Roster &roster)
    {
        logStage("round results");
        if (RoundPages::forGame(game).opponents) for (unsigned i=0;i<game.players;++i) {
            Opponents::Rows rows{};
            const auto &table=roster.scores().opponents;
            const unsigned victims=table.ranked(i,true,rows);
            const unsigned attackers=table.ranked(i,false,rows);
            char line[96];
            const int n=std::snprintf(line,sizeof line,"[TS:opponents] seat=%u victims=%u attackers=%u\n",
                                      i+1,victims,attackers);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        }
        if (game.mode<=5 && game.mode!=4) for (auto &s:seats) s.tab=Scores;
        ResultInput input{};
        for (unsigned i=0;i<game.players;++i)
            seats[i].input.read(session.menuInput(i),0,false);
        const bool retry=ResultInput::retryPage(game.mode,roster.objectives().outcome);
        unsigned missing=0;
        for (;;) {
            setRunPhase("results",video.nextFrame());
            const auto time=roster.begin();
            if (session.dashboardRequested()) { game.dashboard=true; return false; }
            if (!time.interfaceTicks) return false;
            const unsigned elapsed=pb_vbl_count()-started;
            if (cue && elapsed>=5) {
                session.resultSound(cue,elapsed);
                cue=0;
            }
            const unsigned before=input.ready, absent=missing;
            missing=0;
            for (unsigned i=0;i<game.players;++i)
                if (!session.input(i).attached) missing|=1u<<i;
            const bool wasReady=input.restartReady;
            if (retry) input.group(missing,session.input(0));
            ResultInput::Action action=ResultInput::Stay;
            const auto tick=pb_vbl_count();
            for (unsigned i=0;i<game.players;++i) {
                const auto &pad=session.input(i);
                unsigned key=seats[i].input.read(pad,tick);
                const auto choice=input.read(i,pad,retry,seats[i].tab==Outcome && !(key&(Left|Right)));
                if (choice!=ResultInput::Stay) action=choice;
                if ((before^input.ready)&(1u<<i)) {
                    seats[i].tab=game.mode<=5 && game.mode!=4 ? Scores : Outcome;
                    key=0;
                }
                if (!(input.ready&(1u<<i)) && (key&(Left|Right|Up|Down))) session.menuSound(140);
                draw(game,roster,i,key,retry,input.ready,missing,input.restartReady);
            }
            if (before!=input.ready) session.menuSound(222);
            if (before!=input.ready || absent!=missing || wasReady!=input.restartReady) {
                char line[96];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:results] readySeats=%x missingSeats=%x players=%u restartReady=%u\n",
                    input.ready,missing,game.players,unsigned(input.restartReady));
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            }
            if (!roster.submit(nullptr,0,session.game().map().clearColor(),nullptr,nullptr))
                return false;
            if (evidence.enabled && session.isPaused() && !missing && elapsed>=5) {
                if (retry) evidence.save(video,29,"retry",elapsed);
                else if (input.ready) evidence.save(video,30,"ready",elapsed);
                else evidence.save(video,31,"results",elapsed);
            }
            if (input.finished(game.players) || action!=ResultInput::Stay) {
                game.retry=action==ResultInput::Retry;
                logStage(game.retry ? "results retry" : "results return to setup");
                return true;
            }
        }
    }
};

// Waiting players may join with Start or Back. Cancel only closes a
// menu already open. An editor or confirmation owns its own input.
constexpr unsigned pauseSeats(unsigned mask,unsigned seat,unsigned keys,bool nested)
{
    const unsigned bit=1u<<seat;
    if (nested) return mask;
    if (mask&bit) return keys&(StartButton|BackButton|Y|B) ? mask&~bit : mask;
    return keys&(StartButton|BackButton) ? mask|bit : mask;
}
static_assert(pauseSeats(1,3,Y|A|Right,false)==1 &&
              pauseSeats(1,3,BackButton,false)==9 &&
              pauseSeats(9,3,StartButton,true)==9 &&
              pauseSeats(9,0,Y,false)==8 &&
              pauseSeats(8,3,StartButton,false)==0 &&
              pauseSeats(pauseSeats(1,0,StartButton,false),2,StartButton,false)==4);

constexpr bool personalMenuChecks()
{
    constexpr unsigned keys[]{StartButton,BackButton,StartButton,0};
    for (unsigned count=1;count<=4;++count)
        for (unsigned mask=0;mask<16;++mask) for (unsigned starts=0;starts<16;++starts) {
            unsigned edges[4]{},first=count;
            for (unsigned i=0;i<4;++i) {
                const unsigned bit=1u<<i;
                edges[i]=RightTrigger|A|((starts&bit) ? StartButton : BackButton);
                if (i<count && (starts&bit) && !(mask&bit) && first==count) first=i;
            }
            if (pauseInitiator(count,mask,edges)!=first) return false;
        }
    for (unsigned mask=0;mask<16;++mask) {
        for (unsigned i=0;i<4;++i) {
            if (pauseSeats(mask,i,BackButton,false)!=(mask^(1u<<i))) return false;
            if (pauseSeats(mask,i,BackButton,true)!=mask) return false;
        }
    }
    return pauseInitiator(4,0,keys)==0 && pauseInitiator(4,1,keys)==2 &&
           pauseInitiator(4,5,keys)==4 && pauseInitiator(2,1,keys)==2;
}
static_assert(personalMenuChecks());

// playerOnGroundDie opens a personal menu only in Story. Last Stand
// also records eliminations, including temporary losses before respawn.
constexpr unsigned storyWaiting(unsigned mode,unsigned players,unsigned eliminated)
{
    const unsigned all=(1u<<players)-1;
    return mode==7 && (eliminated&all)!=all ? eliminated&all : 0;
}
static_assert(storyWaiting(7,2,1)==1 && storyWaiting(7,2,2)==2 &&
              !storyWaiting(7,2,3) && !storyWaiting(7,1,1) && !storyWaiting(6,2,1));

struct PauseMenu {
    char standBrief[128]{};
    bool loadStand(unsigned level) {
        auto *f=std::fopen("D:\\levels\\stand.xbf","rb");
        if (!f) return false;
        char magic[4];
        const bool ok=std::fread(magic,sizeof magic,1,f)==1 && !std::memcmp(magic,"XBF1",4) &&
            !std::fseek(f,level==8 ? 4 : 132,SEEK_SET) &&
            std::fread(standBrief,sizeof standBrief,1,f)==1;
        std::fclose(f);
        if (!ok || !standBrief[0] || standBrief[127]) return false;
        unsigned rows=1,columns=0;
        for (const char *c=standBrief;*c;++c) {
            if (*c=='\n') {
                if (!columns || ++rows>3) return false;
                columns=0;
            } else if (*c<32 || *c>126 || ++columns>63) return false;
        }
        return columns!=0;
    }
    enum Tab { Statistics, Losses, Kills, Scores, Story, ChallengeInfo, Pause, Setup, EndGame, Count };
    struct Seat {
        Tab tab=Pause;
        Rankings rankings{};
        StatPages stats{};
        unsigned scroll=0;
        unsigned row=0;
        bool editing=false, preferences=false, confirming=false, rejected=false;
        SignOn::Editor editor{};
    } seats[4];
    unsigned owner=0, browsing=0, finished=0;
    bool active=false; // Global pause. Individual Back menus leave time running.
    SignOn *pending=nullptr;
    unsigned pendingSeats=0, failedSeats=0;
    unsigned editorSounds[3]{};

    void flushControls()
    {
        if (!pending) return;
        // One bank write covers all accepted edits. Keep failures outside
        // Seat so closing a page cannot discard its warning or retry.
        const bool saved=pending->flushControls();
        char line[96];
        const int n=std::snprintf(line,sizeof line,
            "[TS:controlsSave] seats=%x retry=%x saved=%u\n",
            pendingSeats,failedSeats,unsigned(saved));
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        failedSeats=saved ? 0 : pendingSeats;
        if (saved) {
            pending=nullptr;
            pendingSeats=0;
            logStage("personal menu controls saved");
        } else logStage("personal menu controls unsaved");
    }
    ~PauseMenu() {
        flushControls();
        if (editorSounds[0] || editorSounds[1] || editorSounds[2]) {
            char line[112];
            const int n=std::snprintf(line,sizeof line,
                "[TS:controlMenu] moveOrOpen=%u adjust=%u exit=%u\n",
                editorSounds[0],editorSounds[1],editorSounds[2]);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        }
    }

    void report(const Arcade &game) const
    {
        char line[128];
        const int n=std::snprintf(line,sizeof line,
            "[TS:pause] global=%u initiator=%u port=%u browsingSeats=%x mode=%u standBytes=%u waiting=%x\n",
            unsigned(active),active ? owner+1 : 0,active ? game.ports[owner]+1 : 0,
            browsing,game.mode,unsigned(std::strlen(standBrief)),
            active ? ((1u<<game.players)-1)&~(browsing|finished) : 0u);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }

    bool visible(Tab tab,const Arcade &game) const
    {
        const auto pages=RoundPages::forGame(game);
        const unsigned mode=game.mode;
        if (tab==Statistics) return pages.stats;
        if (tab==Losses || tab==Kills) return pages.opponents;
        if (tab==Pause) return active;
        if (tab==Story) return mode==7;
        if (tab==ChallengeInfo) return mode==8;
        if (tab==Scores) return pages.scores;
        return true;
    }

    void draw(Arcade &game,Roster &roster,unsigned i)
    {
        auto &p=roster.pausePanel(i);
        auto &s=seats[i];
        p={};
        p.highlight=-1;
        auto line=[&](unsigned row,const char *text) {
            std::snprintf(p.lines[row],40,"%s",text);
        };
        if (finished&(1u<<i)) {
            if (s.tab==Statistics) {
                s.stats.draw(p,game,roster,i,s.scroll);
                s.scroll=0;
                line(5,"Up / Down   Page");
            } else {
                p.tabHeading=true;
                line(0,"STORY");
                line(2,"Game Over");
                line(4,"Awaiting other players");
            }
            return;
        }
        if (!(browsing&(1u<<i))) {
            p.pauseView=Menu::Panel::Waiting;
            return;
        }
        if (s.tab==Pause) {
            // pause_pageGfx delegates to drawPause. The title and arrows
            // belong to topmenuGfx and are positioned from the viewport.
            p.pauseView=Menu::Panel::Paused;
            return;
        }
        line(5,!active ? "Back   Close" : game.players==1 ? "Start Resume" : "Start   Ready");
        switch (s.tab) {
        case Statistics:
            s.stats.draw(p,game,roster,i,s.scroll);
            s.scroll=0;
            line(5,"Up / Down   Page");
            break;
        case Losses: case Kills:
            s.rankings.drawOpponents(p,game,roster,i,s.scroll,s.tab==Kills);
            s.scroll=0;
            line(5,"Up / Down   Page");
            break;
        case Scores:
            if (game.mode==6) {
                p.tabHeading=true;
                line(0,"SCORES");
                p.briefing=standBrief;
                break;
            }
            s.rankings.draw(p,game,roster,i,s.scroll);
            s.scroll=0;
            line(5,"Up / Down   Page");
            break;
        case Story: {
            const auto &story=game.story;
            const auto &mission=story.missions[story.index];
            p.tabHeading=true;
            line(0,"STORY");
            line(1,mission.objective[0]);
            line(2,mission.objective[1]);
            char duration[32];
            formatGameTime(duration,roster.levelTicks());
            std::snprintf(p.lines[3],40,"Your time so far: %s",duration);
            const unsigned best=story.best(game.players);
            if (best) formatGameTime(duration,best);
            std::snprintf(p.lines[4],40,"Best Time: %s",best ? duration : "--");
            break;
        }
        case ChallengeInfo:
            p.tabHeading=true;
            line(0,"CHALLENGE");
            line(1,game.scenario.title);
            p.briefing=game.scenario.brief;
            break;
        case Setup:
            if (!s.editing) {
                p.pauseView=Menu::Panel::SetupTab;
                p.highlight=s.preferences;
                if (s.rejected || (failedSeats&(1u<<i))) line(4,"Changes unsaved");
                break;
            }
            s.editor.draw(p.lines,p.highlight);
            p.promptRows=s.editor.promptRows();
            break;
        case EndGame:
            p.pauseView=s.confirming ? Menu::Panel::ConfirmEnd : Menu::Panel::EndTab;
            p.highlight=s.row;
            break;
        case Pause: case Count: break;
        }
    }

    // Called immediately after submission, before tick changes the selected
    // tab. Only inspect the menu owner while globally paused.
    void capture(Display &video,unsigned tick) const
    {
        if (interrupted) {
            if (absent) evidence.save(video,21,"padlost",tick);
            else if (released) evidence.save(video,36,"padready",tick);
            else evidence.save(video,35,"padheld",tick);
            return;
        }
        if (!active || !(browsing&(1u<<owner))) return;
        const auto &s=seats[owner];
        if (s.editing) {
            if (s.editor.editingBindings()) evidence.save(video,34,"bindings",tick);
            else if (s.preferences) evidence.save(video,22,"preferences",tick);
            else evidence.save(video,23,"controls",tick);
        } else if (s.confirming && s.row) evidence.save(video,33,"confirm",tick);
        else if (s.confirming) evidence.save(video,24,"endgame",tick);
        else if (s.tab==EndGame) evidence.save(video,32,"endtab",tick);
        else if (s.tab==Pause) evidence.save(video,25,"pause",tick);
        else if (s.tab==Setup) evidence.save(video,26,"setup",tick);
        else if (s.tab==Scores) evidence.save(video,27,"scores",tick);
        else if (s.tab==Statistics) evidence.save(video,37,"statistics",tick);
        else if (s.tab==Losses) evidence.save(video,38,"losses",tick);
        else if (s.tab==Kills) evidence.save(video,39,"kills",tick);
        else if (s.tab==Story || s.tab==ChallengeInfo) evidence.save(video,28,"briefing",tick);
    }

    bool interrupted=false, released=false;
    unsigned absent=0;

    // Session has already stopped the clock. Keep the current pause tabs,
    // edits and owner intact while the reconnect panel covers them.
    bool reconnect(Arcade &game,Session &session,Roster &roster)
    {
        unsigned missing=0,held=0;
        for (unsigned i=0;i<game.players;++i) {
            const auto &pad=session.input(i);
            if (!pad.attached) missing|=1u<<i;
            held|=pad.held;
        }
        if (!missing && !interrupted) return false;
        if (missing!=absent) {
            absent=missing;
            released=false;
            char line[96];
            const int n=std::snprintf(line,sizeof line,
                "[TS:pads] missingSeats=%x pausedBeforeLoss=%u\n",missing,unsigned(active));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        }
        if (!interrupted) {
            interrupted=true;
            if (!active) {
                owner=0;
                while (!(missing&(1u<<owner))) ++owner;
            }
        }
        if (!missing) {
            if (!held) released=true;
            if (released && (session.input(owner).pressed&StartButton) &&
                !(held&~StartButton)) {
                interrupted=false;
                if (active) {
                    for (unsigned i=0;i<game.players;++i) draw(game,roster,i);
                } else {
                    for (unsigned i=0;i<game.players;++i)
                        if ((finished|browsing)&(1u<<i)) draw(game,roster,i);
                    session.pause(false);
                    logStage("controller reconnected and game resumed");
                }
                return true;
            }
        }
        for (unsigned i=0;i<game.players;++i) {
            auto &panel=roster.pausePanel(i);
            panel={};
            panel.highlight=-1;
            std::snprintf(panel.lines[0],40,"Game Paused");
            unsigned row=1;
            for (unsigned j=0;j<game.players;++j) if (missing&(1u<<j))
                std::snprintf(panel.lines[row++],40,"Reconnect Controller %u",game.ports[j]+1);
            if (!missing) {
                if (!released) std::snprintf(panel.lines[2],40,"Release Buttons");
                else std::snprintf(panel.lines[2],40,"Player %u   Press Start",owner+1);
            }
        }
        return true;
    }

    // Consume each physical seat's own edges once per presented frame.
    // Only an explicit Confirm on the end page terminates the match.
    bool tick(Arcade &game,Session &session,Roster &roster,const unsigned *keys)
    {
        const unsigned lost=storyWaiting(game.mode,game.players,roster.objectives().eliminated);
        const unsigned opened=lost&~finished;
        if (lost!=finished) {
            finished=lost;
            browsing&=~finished;
            char line[96];
            const int n=std::snprintf(line,sizeof line,"[TS:story] waitingSeats=%x tick=%u\n",
                                      finished,roster.levelTicks());
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        }
        for (unsigned i=0;i<game.players;++i) if (finished&(1u<<i)) {
            auto &s=seats[i];
            const unsigned key=keys[i];
            if (opened&(1u<<i)) { s=Seat{}; s.tab=Story; }
            else if (key&(Left|Right)) {
                s.tab=s.tab==Story ? Statistics : Story;
                session.menuSound(140);
            } else if (s.tab==Statistics && (key&(Up|Down))) {
                s.scroll=key;
                session.menuSound(140);
            } else continue;
            draw(game,roster,i);
        }
        const unsigned before=browsing;
        unsigned started=0;
        if (!active) {
            const unsigned i=session.pauseStarter();
            if (i<game.players) {
                owner=i;
                active=true;
                started=1u<<i;
                browsing|=started;
                seats[i]=Seat{};
                flushControls();
            }
        }
        // Existing personal pages participate in a new global pause. Only
        // the initiator's Start edge was already consumed above.
        {
            bool move=false;
            unsigned editorCue=0;
            for (unsigned i=0;i<game.players;++i) {
                const unsigned k=keys[i];
                if (!k || ((finished|started)&(1u<<i))) continue;
                auto &s=seats[i];
                const unsigned bit=1u<<i;
                const unsigned next=pauseSeats(browsing,i,k,s.confirming || s.editing);
                if (next!=browsing) {
                    browsing=next;
                    if (next&bit) {
                        s=Seat{};
                        if (!active || i!=owner) s.tab=game.mode==7 ? Story :
                                            game.mode==8 ? ChallengeInfo : Scores;
                    }
                    continue;
                }
                if (!(browsing&bit)) continue;
                const bool back=k&(BackButton|Y|B);
                if (s.confirming) {
                    if (back || (k&StartButton)) { s.confirming=false; s.row=0; }
                    else if ((!s.row && (k&Right)) || (s.row && (k&Left))) {
                        s.row^=1;
                        move=true;
                        logStage(s.row ? "end game focus confirm" : "end game focus cancel");
                    } else if (k&A) {
                        if (s.row) { logStage("end game confirmed"); return true; }
                        browsing&=~bit;
                    }
                } else if (s.editing) {
                    const auto result=s.editor.input(k);
                    if (result==SignOn::Editor::Accept) {
                        // Keep synchronous profile writes off live gameplay frames.
                        s.rejected=!game.profiles.stageControls(i,s.editor);
                        if (s.rejected) logStage("pause controls rejected");
                        else {
                            pending=&game.profiles;
                            pendingSeats|=bit;
                            session.changeControls(i,game.profiles.controls(i));
                            if (active) flushControls();
                            else logStage("personal menu controls pending");
                        }
                    }
                    s.editing=result==SignOn::Editor::Editing;
                    if (s.editor.cue) editorCue=s.editor.cue;
                } else if (s.tab==Setup && (k&(Up|Down))) {
                    s.preferences=!s.preferences;
                    move=true;
                } else if ((s.tab==Scores || s.tab==Statistics || s.tab==Losses || s.tab==Kills) && (k&(Up|Down))) {
                    s.scroll=k;
                    move=true;
                } else if (k&(Left|Right)) {
                    do { s.tab=Tab((s.tab+((k&Left)?Count-1:1))%Count); }
                    while (!visible(s.tab,game));
                    move=true;
                } else if (k&A) {
                    if (s.tab==EndGame) { s.confirming=true; s.row=0; }
                    if (s.tab==Setup) {
                        s.editing=true;
                        s.editor=game.profiles.edit(i,s.preferences);
                        editorCue=140;
                        logStage(s.preferences ? "pause preferences opened" : "pause controls opened");
                    }
                }
            }
            // Resolve all edges before resuming, including simultaneous
            // joins and exits from different controllers.
            if (before!=browsing || opened) {
                report(game);
                session.setPersonalMenus(active ? 0 : browsing);
                roster.livePanels(finished|(active ? 0 : browsing));
            }
            if (active && !browsing) {
                flushControls();
                active=false;
                session.pause(false);
                logStage("pause resumed");
                return false;
            }
            if (active && !started && before!=browsing) session.menuSound(222);
            else if (editorCue>=140 && editorCue<=142) {
                ++editorSounds[editorCue-140];
                session.menuSound(editorCue);
            }
            else if (move) session.menuSound(140);
        }
        for (unsigned i=0;i<game.players;++i)
            if (active || (browsing&(1u<<i))) draw(game,roster,i);
        return false;
    }
};

struct Events {
    Roster *roster;
    const char (*weaponNames)[24];
    unsigned lastActor=0,lastItem=0,deliveries=0;
    static void pickup(const ItemEvent &e,void *context)
    {
        auto &s=*static_cast<Events *>(context);
        s.roster->itemNotice(e,s.weaponNames);
        s.lastActor=e.actor;
        s.lastItem=e.item;
        if (e.kind==ItemEvent::BagDelivered) ++s.deliveries;
    }
};

struct TitleDemo {
    AVSettings av{};
    DemoSample samples[3800];
    // playerRestart selects configuration 2 for recordings. Only the
    // normal movement axes change. Manual sight keeps the default layout.
    static constexpr ControlProfile controls() {
        ControlProfile c{};
        c.look={3,3,0}; // Play back the original camera and HUD.
        c.normal=ControlProfile::presetB();
        c.motors=false;
        c.vibration=1;
        return c;
    }
    unsigned ticks=0;
    uint8_t cast[5]{},bots=0;

    bool load(unsigned index,Arcade &game) {
        char path[48];
        std::snprintf(path,sizeof path,"D:\\levels\\demo%u.xdm",index);
        auto f=std::fopen(path,"rb");
        if (!f) return false;
        char magic[4];
        uint8_t setup[4];
        const bool ok=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XDM2",4) &&
            std::fread(&ticks,4,1,f)==1 && ticks>=3600 && ticks<=3800 &&
            std::fread(setup,4,1,f)==1 && std::fread(cast,5,1,f)==1 &&
            std::fread(samples,sizeof(DemoSample),ticks,f)==ticks && std::fgetc(f)==EOF && !std::ferror(f);
        std::fclose(f);
        if (!ok || setup[3]>=80) return false;
        for (auto id:cast) if (id>=80) return false;
        unsigned checkpoints=0;
        for (unsigned i=0;i<ticks;++i) {
            const auto &s=samples[i];
            if ((s.buttons&~0x80e1u) || s.carry>2 || (!s.carry && (!i || s.low))) return false;
            if (s.carry && recordedSpan(samples,ticks,i)>5) return false;
            checkpoints+=s.carry!=0;
        }
        if (checkpoints!=3600) return false;
        game.mode=setup[1];
        bots=setup[2];
        if (game.mode==7 && !bots) {
            for (unsigned i=0;i<9;++i) if (game.story.missions[i].number==setup[0]) {
                game.story.index=i;
                game.character[0]=setup[3];
                return true;
            }
        } else if (game.mode==3 && bots==5) {
            for (unsigned i=0;i<game.count;++i) if (game.maps[i].number==setup[0]) {
                game.map=i;
                game.character[0]=setup[3];
                return true;
            }
        }
        return false;
    }
};

bool play(Display &video,Audio &audio,Controllers &pads,Arcade &game,const char *&notice,bool measure=false,
          const TitleDemo *demo=nullptr)
{
    if (!measure && !demo && game.mode<=6 && !game.custom && !game.available(game.map)) return false;
    if (!video.loadingWheel(true)) return false;
    if (!measure && !demo && !game.profiles.reserveResults(game.players)) {
        logStage("result snapshot reservation failed");
        return false;
    }
    PauseMenu pause;
    if (game.mode==6 && !pause.loadStand(game.arena().number)) {
        logStage("Last Stand briefing missing or invalid");
        return false;
    }
    MatchSetup setup{};
    const bool story=game.mode==7;
    const auto &mission=game.story.missions[game.story.index];
    const auto &options=game.options[game.mode];
    const bool teams=!demo && (options.teams || story);
    if (!measure && !demo && game.mode<=5) setup.map=game.custom.get();
    setup.number=story ? mission.number : setup.map ? 100 : game.maps[game.map].number;
    // gameReset (0x21ebb4) clears radar and sets playback on the
    // recorded flags. Both supported recording types then have only
    // the playback bit. Do not inherit live Story teams or Arcade limits.
    setup.rules={game.mode,story ? game.story.difficulty : 1u,0,
                 demo ? 0x2000u : story ? 1u : measure ? 2u : game.flags()};
    setup.rules.cheats=(measure || demo) ? 0 : game.activeCheats();
    // The same five choices feed gun pickups, matching ammo boxes and
    // playerSetStartGun. Keep the measurement route on the authored map set.
    const auto weapons=game.weaponSettings();
    if (!demo && game.mode>=1 && game.mode<=5) {
        if (measure || weapons.armed) setup.rules.flags|=0x200u;
        if (!measure) setup.selection.custom=game.weapons(weapons);
    }
    setup.selection.teamMask=teams && !game.selectTeams() ? 6 : 0;
    setup.players=game.players;
    setup.timeLimitTicks=demo ? 0 : measure ? 36000 : options.minutes*3600;
    setup.scoreLimit=(measure || demo) ? 0 : options.score;
    setup.levelBudget=2u<<20;
    setup.dynamic.geometryAndTextures=36u<<20;
    ControlProfile controls[4]{};
    Participant actors[108]{};
    const auto &bots=game.story.bots();
    unsigned size=game.players+(demo ? demo->bots : game.mode<=5 ? (measure ? 6 : game.botCount(bots)) : 0);
    unsigned nextBot=0;
    for (unsigned i=0;i<size;++i) {
        auto &p=actors[i];
        p.autonomous=i>=game.players;
        if (p.autonomous) {
            if (demo) {
                p.character=demo->cast[i-1];
            } else if (measure) {
                p.character=i; // Preserve the hardware benchmark cast.
            } else {
                while (nextBot<10 && !game.activeBot(bots,nextBot)) ++nextBot;
                if (nextBot==10) return false;
                p.character=game.botId(bots,nextBot);
                p.skill=bots.slots[nextBot].skill;
                if (teams) p.team=bots.slots[nextBot].team;
                ++nextBot;
            }
        } else {
            p.character=game.character[i];
            if (setup.rules.flags&0x10000) p.handicap=game.handicap[i];
            if (teams) p.team=game.mode==4 ? 1 : game.team[i];
        }
        if (game.selectTeams()) setup.selection.teamMask|=1u<<p.team;
        if (game.mode==6) p.team=p.autonomous ? 2 : 1;
        if (story && !demo) {
            if (p.character!=mission.character[0] && p.character!=mission.character[1]) return false;
            p.team=1;
        }
        if (!p.autonomous) {
            controls[i]=demo ? TitleDemo::controls() : game.profiles.controls(i);
            controls[i].port=game.ports[i];
            setup.local[i]={i,p.team,false};
        }
    }
    if (story) {
        if (!loadStoryCast(setup,actors,size)) return false;
        for (unsigned i=game.players;i<size;++i) {
            auto &a=actors[i];
            a.character=setup.rules.enemyCharacter(a.character);
            a.startingChoice=setup.rules.weaponChoice(a.startingChoice);
        }
    }
    if (game.mode==8) {
        const auto &c=game.scenario;
        setup.scenario=&c;
        setup.number=c.level;
        setup.rules={c.mode,1,game.challenge,c.flags};
        setup.selection.custom=c.items;
        setup.timeLimitTicks=c.deadline();
        setup.scoreLimit=0;
        size=c.count;
        for (unsigned i=0;i<size;++i) {
            auto &p=actors[i];
            p.character=c.cast[i].character;
            p.team=c.cast[i].team;
            p.autonomous=i!=0;
            if (c.flags&1) setup.selection.teamMask|=1u<<p.team;
        }
        actors[0].startingChoice=c.choice;
        actors[0].startReference=c.start;
        setup.local[0]={0,actors[0].team,false,c.start};
    }
    Session session(video,audio,pads);
    Roster roster(session);
    Events events{&roster,game.weaponNames};
    Fence fence{video};
    const auto &av=demo ? demo->av : game.story.av();
    SessionSound sound{nullptr,0,4u<<20,av.effectsGain(),av.musicGain()};
    char line[224];
    const int ruleLength=std::snprintf(line,sizeof line,
        "[TS:rules] mode=%u flags=%x cheats=%x teams=%x deadlineTicks=%u scoreLimit=%u\n",
        setup.rules.mode,setup.rules.flags,setup.rules.cheats,setup.selection.teamMask,setup.timeLimitTicks,setup.scoreLimit);
    if (ruleLength>0 && unsigned(ruleLength)<sizeof line) xboxLogWrite(line,ruleLength);
    int n=std::snprintf(line,sizeof line,"[TS:load] level=%u mode=%u players=%u bots=%u\n",
                        setup.number,setup.rules.mode,game.players,size-game.players);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    for (unsigned i=0;i<game.players;++i) {
        n=std::snprintf(line,sizeof line,"[TS:seat] player=%u port=%u character=%u team=%u handicap=%u\n",
                        i+1,controls[i].port,actors[i].character,actors[i].team,actors[i].handicap);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    if (game.mode<=5 && !measure && !demo) {
        const auto *items=setup.selection.custom;
        n=std::snprintf(line,sizeof line,
            "[TS:weapons] set=%u armed=%u choices=%u,%u,%u,%u,%u\n",
            weapons.selected,weapons.armed,items[0],items[1],items[2],items[3],items[4]);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    if (game.mode<=5) for (unsigned i=game.players;i<size;++i) {
        n=std::snprintf(line,sizeof line,"[TS:bot] set=%u actor=%u character=%u team=%u skill=%u\n",
                        bots.selected,i,actors[i].character,actors[i].team,actors[i].skill);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    if (!video.loadingWheel() || !roster.start(setup,sound,demo ? 1u : pb_vbl_count(),Events::pickup,&events,
                      controls,actors,size,6u<<20)) {
        if (pads.dashboardRequested()) { game.dashboard=true; return false; }
        constexpr char failure[]="[TS:load] failed during roster start\n";
        xboxLogWrite(failure,sizeof failure-1);
        return false;
    }
#ifdef TSX_HARNESS
    if (measure) session.measureFourPlayers();
#endif
    for (unsigned i=0;i<game.players;++i) roster.namePlayer(i,game.profiles.name(i));
    for (const auto &entry:game.cast) roster.nameCharacter(entry.id,entry.name);
    if (demo) {
        session.playback(demo->samples,demo->ticks);
        if (session.demoDone()) {
            n=std::snprintf(line,sizeof line,
                "[TS:demo] cancelled during load ports=%x ticks=0\n",session.demoInputPorts());
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
            return true;
        }
        n=std::snprintf(line,sizeof line,
            "[TS:demoInput] level=%u ticks=%u run=%u pitch=%u sightRun=%u sightPitch=%u actor=%u flags=%x\n",
            setup.number,demo->ticks,unsigned(controls[0].normal.forward),unsigned(controls[0].normal.pitch),
            unsigned(controls[0].sight.forward),unsigned(controls[0].sight.pitch),game.character[0],setup.rules.flags);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    const auto &world=session.game().environment();
    n=std::snprintf(line,sizeof line,
                    "[TS:geometry] worldBytes=%u packetBytes=%u packetOverhead=%u textureBytes=%u "
                    "sourcePagesBytes=%u materialBytes=%u\n",
                    world.residentBytes(),world.residentPacketBytes(),world.packetOverhead(),
                    world.art().residentBytes(),world.art().sourcePageBytes(),world.materials().residentBytes());
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    n=std::snprintf(line,sizeof line,
                    "[TS:mesh] allocations=%u pageBytesSaved=%u allocationSplits=%u linearLinks=%u sharedBases=%u\n",
                    world.meshAllocations(),world.meshBytesSaved(),world.meshAllocationSplits(),
                    world.streamLinks().linearLinks,world.streamLinks().sharedBases);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    n=std::snprintf(line,sizeof line,
                    "[TS:meshCalls] staticRuns=%u callWords=%u\n",
                    world.streamLinks().staticRuns,world.streamLinks().callWords);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    unsigned pools=0,vertices=0,materials=0,ranges=0,contactBytes=0;
    for (unsigned i=0;const auto *mesh=world.model(i);++i) {
        if (!*mesh->shapeCount()) continue;
        ++pools;
        vertices+=mesh->draws()[0].vertexCount;
        materials+=mesh->drawCount;
        const auto &last=mesh->parts()[mesh->partCount-1];
        ranges+=last.first+last.count;
        contactBytes+=mesh->vertices(mesh->draws()[0])-reinterpret_cast<const uint8_t *>(mesh->contacts());
    }
    n=std::snprintf(line,sizeof line,
                    "[TS:actorMesh] pools=%u vertices=%u materialSpans=%u contactRanges=%u contactBytesAligned=%u\n",
                    pools,vertices,materials,ranges,contactBytes);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    n=std::snprintf(line,sizeof line,"[TS:lighting] sources=%u actors=%u\n",
                    session.game().environment().graph().sources(),size);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    MM_STATISTICS memory{};
    memory.Length=sizeof memory;
    MmQueryStatistics(&memory);
    n=std::snprintf(line,sizeof line,
        "[TS:matchMemory] size=%ux%u players=%u actors=%u freeKiB=%u totalKiB=%u poolKiB=%u\n",
        outputMode.width,outputMode.height,game.players,size,unsigned(memory.AvailablePages*4),
        unsigned(memory.TotalPhysicalPages*4),unsigned(memory.PoolPagesCommitted*4));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    unsigned routeTick=0;
    struct RouteActor { Point feet; unsigned slot,room,clip; };
    struct RouteView {
        PlayerView camera;
        RouteActor subjects[16];
        unsigned count;
    } route{};
    if (!demo) video.beginFlashCapture(measure);
    else if (auto *request=std::fopen("D:\\capture.route","rb")) {
        unsigned tick=0;
        if (std::fread(&tick,sizeof tick,1,request)==1 && tick<=demo->ticks) routeTick=tick;
        std::fclose(request);
    }
    // DirectSoundDoWork runs with the game loop. Starting the stream
    // before roster loading and disk reports can exhaust the six packets
    // before the first service call. Finish all loading I/O first.
    const unsigned tune=session.game().map().tune();
    if (tune && sound.music>0) {
        logStage("starting match music");
        if (!audio.music(tune,sound.music)) {
            logStage("match music failed");
            return false;
        }
    }
    logStage("gameplay");
#ifdef TSX_HARNESS
    if (measure) video.beginTrace();
#endif
    MenuInput pauseInput[4]{};
    unsigned elapsed=0;
    while (roster.objectives().outcome==ObjectiveState::Playing || roster.finishingEffects()) {
        setRunPhase("simulation",video.nextFrame());
        auto time=roster.begin(pause.finished);
        if (session.dashboardRequested()) {
            game.dashboard=true;
            return false;
        }
        if (!time.interfaceTicks && session.demoDone()) break;
        if (!time.interfaceTicks) return false;
        unsigned keys[4]{};
        const unsigned menuTick=pb_vbl_count();
        unsigned heldDirections=0;
        for (unsigned i=0;i<game.players;++i) {
            const bool navigating=!pause.interrupted && ((pause.browsing|pause.finished)&(1u<<i));
            keys[i]=pauseInput[i].read(session.menuInput(i),menuTick,navigating);
            if (pauseInput[i].waiting) heldDirections|=1u<<i;
        }
        const bool interrupted=roster.objectives().outcome==ObjectiveState::Playing &&
            pause.reconnect(game,session,roster);
        // Paint every paused viewport on the initiating frame. Consume
        // these edges only once, even when other seats join or back out.
        const bool entering=!interrupted && session.pauseStarter()<game.players;
        if (entering && !demo && !measure && !roster.lastHadPanels() &&
            session.isPaused() && !time.elapsed)
            evidence.gameFrame(video,game.players,setup.number,setup.rules.mode,time.level);
        const bool endOnEntry=entering && pause.tick(game,session,roster,keys);
        if (entering) {
            n=std::snprintf(line,sizeof line,
                "[TS:pause-entry] seat=%u tick=%u advanced=%u queued=%u panels=%x heldDirections=%x\n",
                session.pauseStarter()+1,time.level,time.elapsed,unsigned(session.moreTicks()),pause.browsing,heldDirections);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        }
        setRunPhase("render",video.nextFrame());
        if (!roster.submit(nullptr,0,session.game().map().clearColor(),nullptr,nullptr)) {
            n=std::snprintf(line,sizeof line,"[TS:round] submit failed at tick=%u\n",roster.levelTicks());
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            return false;
        }
        if (!demo) roster.observeFlash(video);
        else if (routeTick && time.level>=routeTick) {
            routeTick=0;
            video.observeRoute(time.level);
            route.camera=session.game().local().views[0];
            for (unsigned i=1;i<roster.size() && route.count<16;++i) {
                const auto &a=roster.actor(i);
                if (a.active && (a.palette.visibleViews&1))
                    route.subjects[route.count++]={a.feet,i,a.room,a.activeClip};
            }
        }
        if (evidence.enabled && !demo && !measure && session.isPaused() && !time.elapsed)
            pause.capture(video,time.level);
#ifdef TSX_HARNESS
        if (measure && time.level>=1800) {
            // Finish timing before any synchronous journal writes.
            setRunPhase("drain",video.nextFrame()-1);
            video.drain();
            // End the stream at the gameplay boundary. Synchronous trace
            // and image writes can occupy the disk for seconds.
            setRunPhase("retiring music",video.nextFrame()-1);
            audio.service();
            audio.stopMusic();
            logStage("final frame drained and music retired; saving frame timings");
            const bool traced=video.saveTrace();
            logStage(traced ? "scan saved; saving last.565" : "scan failed; saving last.565");
            const bool saved=video.captureLast("D:\\last.565");
            logStage(saved ? "frame saved" : "frame save failed");
            n=std::snprintf(line,sizeof line,"[TS:capture] ticks=%u saved=%u traced=%u\n",time.level,unsigned(saved),unsigned(traced));
            xboxLogWrite(line,n);
            break;
        }
#endif
        if (demo) {
            if (session.demoDone()) break;
            continue;
        }
        if (roster.objectives().outcome!=ObjectiveState::Playing) {
            if (!elapsed) elapsed=roster.completionTick();
            continue;
        }
        if (endOnEntry || (!entering && !interrupted && pause.tick(game,session,roster,keys))) {
            roster.endByPlayer();
            elapsed=roster.completionTick();
            logStage("end game entering results");
            break;
        }
    }
    if (demo) {
        n=std::snprintf(line,sizeof line,"[TS:demo] ticks=%u duration=%u outcome=%u randomCorrections=%u firstDriftTick=%u exitPorts=%x inputPlans=%u\n",
                        session.demoTicks(),demo->ticks,unsigned(roster.objectives().outcome),
                        session.driftCount(),session.driftStart(),session.demoInputPorts(),session.plannedInputs());
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        if (route.camera.room) {
            video.saveRoute();
            const auto &v=route.camera;
            n=std::snprintf(line,sizeof line,
                "[TS:routeEye] room=%u mm=%d,%d,%d milliDegrees=%d,%d fovMilli=%d\n",
                v.room,int(v.eye.x*1000),int(v.eye.y*1000),int(v.eye.z*1000),
                int((v.yaw+v.yawOffset)*1000),int((v.pitch+v.pitchOffset)*1000),int(v.fov*1000));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            for (unsigned i=0;i<route.count;++i) {
                const auto &a=route.subjects[i];
                n=std::snprintf(line,sizeof line,
                    "[TS:routeActor] slot=%u room=%u clip=%u feetMm=%d,%d,%d\n",
                    a.slot,a.room,a.clip,int(a.feet.x*1000),int(a.feet.y*1000),int(a.feet.z*1000));
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            }
        }
        return true;
    }
    video.saveFlashCapture();
    pause.flushControls();
    Results results;
    notice="Start Game";
    const auto before=game.availability();
    if (!measure && roster.objectives().outcome!=ObjectiveState::Playing) {
        results.started=pb_vbl_count();
        results.cue=session.beginResults(resultCue(game.mode,setup.number,roster.objectives().outcome));
        roster.assignAwards();
        // gameStatusUpdated returns after calculating the round and medals
        // when cheats are active. Keep any earlier retry's staged data intact.
        if (roster.cheatsActive()) {
            logStage("cheats active, lifetime and progression unchanged");
        } else {
            results.profileFailed=!game.profiles.stageResults(game.players);
            if (!results.profileFailed && game.mode==8 && roster.objectives().outcome==ObjectiveState::ChallengePassed)
                results.bestSeats=game.profiles.challengeWin(game.challenge,roster.challengeScore(),
                                                           game.scenario.score().compare);
            if (!results.profileFailed)
                results.profileFailed=!game.profiles.record(roster,game.mode,game.story.index,
                                                            game.story.difficulty,setup.number,results.bestSeats);
            if (!game.profiles.combine(game.story,game.players)) return false;
        }
    }
    if (game.mode==8) {
        const auto result=roster.objectives().outcome;
        if (result==ObjectiveState::ChallengePassed) {
            const bool staged=!results.profileFailed;
            game.logAvailability(&before);
            notice=staged ? "Challenge Complete" : "Statistics unavailable";
        } else if (result==ObjectiveState::ChallengeFailed) notice="Challenge Failed";
        const auto personal=game.profiles.challengeRecord(game.challenge);
        n=std::snprintf(line,sizeof line,"[TS:challenge] index=%u outcome=%u score=%d ticks=%u wins=%u personal=%d passed=%u hurryTick=%u newBest=%u\n",
                        game.challenge,unsigned(result),roster.challengeScore(),elapsed,
                        unsigned(personal.wins),int(personal.best),unsigned(game.story.challengePassed(game.challenge)),roster.challengeWarning(),
                        unsigned(results.bestSeats!=0));
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    if (story) {
        if (roster.objectives().outcome==ObjectiveState::MissionComplete && setup.rules.cheats) {
            notice="Cheats on - no Story progress";
            logStage("Story completion excluded from records by cheats");
        } else if (roster.objectives().outcome==ObjectiveState::MissionComplete) {
            const bool staged=!results.profileFailed;
            game.logAvailability(&before);
            notice=staged ? "Mission Complete" : "Statistics unavailable";
            n=std::snprintf(line,sizeof line,"[TS:story] level=%u difficulty=%u players=%u ticks=%u best=%u staged=%u\n",
                            setup.number,setup.rules.difficulty,game.players,elapsed,game.story.best(game.players),unsigned(staged));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        } else if (roster.objectives().outcome==ObjectiveState::PlayersLost) notice="Mission Failed";
    }
    n=std::snprintf(line,sizeof line,"[TS:round] level=%u mode=%u outcome=%u lastActor=%u lastItem=%u delivered=%u\n",
                        setup.number,setup.rules.mode,unsigned(roster.objectives().outcome),
                        events.lastActor,events.lastItem,events.deliveries);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    if (!measure && roster.objectives().outcome!=ObjectiveState::Playing) {
        n=std::snprintf(line,sizeof line,"[TS:results] ticks=%u bestChanged=%u stageFailed=%u teams=%u actors=%u bestSeats=%x eliminated=%x\n",
                        roster.completionTick(),unsigned(results.bestSeats!=0),unsigned(results.profileFailed),
                        roster.scores().teamCount,roster.size(),results.bestSeats,roster.objectives().eliminated);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        return results.run(video,game,session,roster);
    }
    return true;
}
}

int title()
{
    beginRunLog();
    xboxLogInit();
#ifdef TSX_HARNESS
    auto *request=std::fopen("D:\\measure.4p","rb");
    const bool measure=request!=nullptr;
    if (request) std::fclose(request);
    constexpr char banner[]="[TS:boot] TSX-NATIVE-327-HARNESS-WARM\n";
#else
    constexpr char banner[]="[TS:boot] TSX-NATIVE-327-MANUAL\n";
#endif
    xboxLogWrite(banner,sizeof banner-1);
    Arcade game{};
    Display video;
    Audio mixer;
    if (!video.open()) { xboxLogWrite("[TS:boot] video failed\n",23); return 1; }
    Controllers pads;
    if (!pads.open()) { logStage("controller initialization failed"); return 1; }
    pads.poll();
    if (pads.dashboardRequested()) return 0;
    if (!game.read()) { xboxLogWrite("[TS:boot] catalog failed\n",25); return 1; }
#ifdef TSX_HARNESS
    if (measure) {
        game.players=4;
        for (unsigned i=0;i<4;++i) game.ports[i]=i;
        for (game.map=0;game.map<game.count;++game.map)
            if (!std::strcmp(game.maps[game.map].name,"Tomb")) break;
        const char *notice=nullptr;
        const bool ok=game.map<game.count && play(video,mixer,pads,game,notice,true);
        if (game.dashboard) return 0;
        logStage(ok ? "match released" : "match failed");
        constexpr char done[]="[TS:measure] finished\n",failed[]="[TS:measure] failed\n";
        xboxLogWrite(ok ? done : failed,ok ? sizeof done-1 : sizeof failed-1);
        // The host finishes measurements with an XBDM warm reboot. A timed
        // dashboard exit can load the retail dashboard before it arrives.
        waitForWarmReboot();
    }
#endif
    bool first=true;
    const bool settings=game.story.readProgress();
    const bool profiles=game.profiles.load();
    const char *notice=!profiles ? "Sign On save unavailable" :
                       !settings ? "Options save unavailable" : "Start Game";
    outputMode.screenX=game.story.av().screenX;
    logAV(game.story.av(),settings ? "ready" : "unavailable");
    char storage[80];
    const int length=std::snprintf(storage,sizeof storage,
        "[TS:storage] settings=%u profiles=%u\n",unsigned(settings),unsigned(profiles));
    if (length>0 && unsigned(length)<sizeof storage) xboxLogWrite(storage,length);
    unsigned nextDemo=1;
    bool title=true,attract=false;
    while (configure(video,mixer,pads,game,title,notice,first,attract)) {
        first=false;
        title=attract;
        if (attract) {
            attract=false;
            pads.poll();
            if (pads.dashboardRequested()) return 0;
            if (pads.demoExitMask()) {
                logStage("title demo cancelled before load");
                continue;
            }
            // Never give the demo a signed-in profile, personal options or a
            // path to results. Front-end textures have retired before loading.
            std::unique_ptr<Arcade> idle(new(std::nothrow) Arcade{});
            std::unique_ptr<TitleDemo> clip(new(std::nothrow) TitleDemo{});
            if (idle && clip && idle->read() && clip->load(nextDemo,*idle)) {
                clip->av=game.story.av();
                if (!play(video,mixer,pads,*idle,notice,false,clip.get())) {
                    if (idle->dashboard) return 0;
                    logStage("title demo failed");
                }
            } else logStage("title demo unavailable");
            nextDemo=nextDemo%7+1;
            continue;
        }
        do {
            game.retry=false;
            if (!play(video,mixer,pads,game,notice)) {
                if (game.dashboard) return 0;
                notice="Match failed - retry";
                break;
            }
        } while (game.retry);
    }
    return game.dashboard ? 0 : 1;
}
}

int main()
{
    const int result=tsx::guardTitle(tsx::title);
#ifdef TSX_HARNESS
    // A test may exit before play(), including while loading the catalog.
    // Keep all harness exits under host control, including a physical IGR.
    tsx::logStage(result ? "test exited with failure" : "test reset requested");
    tsx::waitForWarmReboot();
#else
    if (result==0) {
        // XLaunchXBE(NULL) requests the dashboard explicitly and clears
        // stale title launch data before the kernel's quick reboot.
        tsx::logStage("requesting dashboard");
        XLaunchXBE(nullptr);
        tsx::logStage("dashboard request returned unexpectedly");
    } else tsx::logStage("main returning failure");
    return result;
#endif
}
#endif
