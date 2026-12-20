#include "run_log.h"
#ifdef TSX_TITLE
#include "roster.h"
#include "campaign.h"
#include "../xbox_log.h"
#include <cstdio>
#include <hal/xbox.h>
#include <cstring>

#include "../pbkit/ts_scan.h"

namespace tsx {
namespace {
struct Arena { uint32_t number, modes; char name[32]; };
struct Arcade {
    Campaign story;
    Challenge scenario{};
    unsigned challenge=0;
    Arena maps[28];
    unsigned count=0, map=0, mode=3, players=1, bots=6, minutes=10, limit=10;
    unsigned ports[4]{}, character[4]{0,1,2,3};
    bool radar=true, dashboard=false;
    bool read()
    {
        static_assert(sizeof(Arena)==40 && sizeof(Mission)==36);
        auto f=std::fopen("D:\\levels\\arcade.xar","rb");
        if (!f) return false;
        char magic[4];
        bool ok=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XAR2",4) &&
                std::fread(&count,4,1,f)==1 && count && count<=28 &&
                std::fread(maps,sizeof(Arena),count,f)==count &&
                std::fread(story.missions,sizeof(Mission),9,f)==9;
        std::fclose(f);
        if (!ok) return false;
        for (const auto &m : story.missions) {
            if (!m.number || m.number>28 || m.name[31] || !m.name[0] ||
                m.character[0]>=80 || m.character[1]>=80) return false;
            for (unsigned char c : m.name) if (c && (c<32 || c>126)) return false;
        }
        for (unsigned i=0;i<count;++i) {
            if (!maps[i].number || maps[i].number>28 || maps[i].name[31]) return false;
            for (unsigned char c : maps[i].name) if (c && (c<32 || c>126)) return false;
        }
        return scenario.read(challenge) && cycleMap(1,count-1);
    }
    bool cycleMap(int step,unsigned from)
    {
        for (unsigned i=0;i<count;++i) {
            from=(from+count+step)%count;
            if (maps[from].modes&(1u<<(mode-1))) { map=from; return true; }
        }
        return false;
    }
    void change(unsigned row,int step)
    {
        auto move=[step](unsigned &n,unsigned low,unsigned high) {
            if (step>0) n=n>=high ? low : n+1;
            else n=n<=low ? high : n-1;
        };
        if (mode==8 && row) {
            if (row==1) {
                unsigned next=challenge;
                for (unsigned n=0;n<27;++n) {
                    move(next,0,26);
                    if (!story.challengeUnlocked(next)) continue;
                    Challenge data{};
                    if (data.read(next)) { scenario=data; challenge=next; }
                    break;
                }
            }
            return;
        }
        if (mode==7 && row) {
            switch (row) {
            case 1:
                do { move(story.index,0,8); } while (!story.unlocked(players,story.index,0));
                break;
            case 2: move(players,1,2); break;
            case 3:
                do { move(story.difficulty,0,2); }
                while (!story.unlocked(players,story.index,story.difficulty));
                break;
            case 4: story.lead^=1; break;
            }
            if (!story.unlocked(players,story.index,0)) story.index=0;
            if (!story.unlocked(players,story.index,story.difficulty)) story.difficulty=0;
            return;
        }
        switch (row) {
        case 0:
            for (unsigned i=0;i<8;++i) {
                move(mode,1,8);
                if (mode==8) {
                    if (!story.challengeUnlocked(challenge)) continue;
                    players=1;
                    break;
                }
                if (mode==7) {
                    if (players>2) players=2;
                    if (!story.unlocked(players,story.index,0)) story.index=0;
                    if (!story.unlocked(players,story.index,story.difficulty)) story.difficulty=0;
                    break;
                }
                if ((maps[map].modes&(1u<<(mode-1))) || cycleMap(step,map)) break;
            }
            if (mode==4 && !bots) bots=1;
            break;
        case 1: cycleMap(step,map); break;
        case 2: move(players,1,4); break;
        case 3: if (mode!=6) move(bots,mode==4 ? 1 : 0,10); break;
        case 4: move(minutes,0,60); break;
        case 5: move(limit,0,99); break;
        case 6: radar=!radar; break;
        }
    }
};

// Keep the front end's GPU pages alive through its last flip. Destroy its
// controller handles and textures before allocating the level and sample bank.
struct Fence {
    Display &screen;
    ~Fence() { screen.drain(); }
};
bool configure(Display &video,Arcade &game,bool title,const char *notice)
{
    Textures art;
    Hud fonts{};
    Menu menu{&art,&fonts};
    Controllers pads;
    if (!pads.open() || !art.open() || !fonts.open(art)) return false;
    art.beginSelection();
    for (unsigned i=0;i<3;++i) {
        char name[48];
        std::snprintf(name,sizeof name,"textures/misc/splitters_logo_%u.qpm",i+1);
        menu.logo[i]=art.find(name);
        if (!art.select(menu.logo[i])) return false;
    }
    if (!art.select(fonts.atlas[0]) || !art.loadAfterFence(12u<<20)) return false;
    Fence fence{video};
    const char *names[]={"","BagTag","Capture the Bag","Deathmatch","Escort","KnockOut","LastStand","Story","Challenge"};
    unsigned owner=game.ports[0];
    pads.poll();
    bool waiting=false;
    for (;;) {
        pads.poll();
        if (pads.dashboardRequested()) {
            game.dashboard=true;
            return false;
        }
        if (title || !pads.get(owner).attached) {
            for (unsigned i=0;i<4;++i) if (pads.get(i).pressed&StartButton) {
                owner=i;
                title=false;
                logStage("title accepted Start");
                break;
            }
        } else {
            unsigned key=pads.get(owner).pressed;
            if (key&(BackButton|B)) { title=true; waiting=false; key=0; }
            const unsigned last=game.mode==8 ? 1 : game.mode==7 ? 4 : 6;
            if (key&Up) menu.row=menu.row==7 ? last : (menu.row+7)%8;
            if (key&Down) menu.row=menu.row==last ? 7 : (menu.row+1)%8;
            if (key&(Left|Right)) { game.change(menu.row,key&Left ? -1 : 1); waiting=false; }
            if ((key&A) && menu.row==7) {
                game.ports[0]=owner;
                unsigned joined=1;
                for (unsigned i=0;i<4;++i)
                    if (i!=owner && pads.get(i).attached) game.ports[joined++]=i;
                if (joined>=game.players) {
                    constexpr char line[]="[TS:segment] frontend\n";
                    xboxLogWrite(line,sizeof line-1);
                    video.resetMeasurements();
                    return true;
                }
                waiting=true;
            }
        }
        menu.rows=title ? 0 : 8;
        auto &label=menu.labels;
        std::snprintf(label[0],32,"%s",names[game.mode]);
        std::snprintf(label[1],32,"%s",game.maps[game.map].name);
        std::snprintf(label[2],32,"Players     %u",game.players);
        std::snprintf(label[3],32,"Bots     %u",game.bots);
        if (game.mode==6) std::snprintf(label[3],32,"Enemies     Waves");
        std::snprintf(label[4],32,"Minutes     %u",game.minutes);
        std::snprintf(label[5],32,"Score Limit     %u",game.limit);
        std::snprintf(label[6],32,"Radar     %s",game.radar ? "On" : "Off");
        if (game.mode==8) {
            const auto &c=game.scenario;
            std::snprintf(label[1],sizeof label[1],"%s",c.title);
            std::snprintf(label[2],32,"%s",names[c.mode]);
            std::snprintf(label[3],32,"Opponents and allies  %u",unsigned(c.count-1));
            char value[32];
            c.format(value,sizeof value,c.score().target);
            std::snprintf(label[4],32,"Target  %s",value);
            if (game.story.challengePassed(game.challenge)) {
                c.format(value,sizeof value,game.story.challengeBest(game.challenge));
                std::snprintf(label[5],32,"Best  %s",value);
            } else std::snprintf(label[5],32,"Not completed");
            std::snprintf(label[6],32,"Hold Y for briefing");
            menu.brief=(pads.get(owner).held&Y) ? c.brief : nullptr;
        } else if (game.mode==7) {
            const auto &s=game.story;
            const auto &m=s.missions[s.index];
            constexpr const char *difficulty[]={"Easy","Normal","Hard"};
            std::snprintf(label[1],32,"%s",m.name);
            std::snprintf(label[3],32,"Difficulty     %s",difficulty[s.difficulty]);
            std::snprintf(label[4],32,"Player 1 character     %u",unsigned(m.character[s.lead])+1);
            std::snprintf(label[5],32,"%s",game.players==1 ? "Solo" : "Co-operative");
            unsigned ticks=s.best(game.players);
            if (ticks) std::snprintf(label[6],32,"Best     %u:%02u.%02u",ticks/3600,ticks/60%60,ticks%60*100/60);
            else std::snprintf(label[6],32,"Not completed");
        }
        if (game.mode!=8) menu.brief=nullptr;
        std::snprintf(label[7],32,"%s",waiting ? "Connect Controllers" : notice);
        setRunPhase("menu",video.nextFrame());
        if (!video.menu(Menu::paint,&menu,pb_vbl_count())) return false;
    }
}

struct Events {
    unsigned lastActor=0,lastItem=0,deliveries=0;
    static void pickup(const ItemEvent &e,void *context)
    {
        auto &s=*static_cast<Events *>(context);
        s.lastActor=e.actor;
        s.lastItem=e.item;
        if (e.kind==ItemEvent::BagDelivered) ++s.deliveries;
    }
};

bool play(Display &video,Audio &audio,Arcade &game,const char *&notice,bool measure=false)
{
    MatchSetup setup{};
    const bool story=game.mode==7;
    const auto &mission=game.story.missions[game.story.index];
    const bool teams=game.mode==2 || game.mode==4 || game.mode==5 || game.mode==6 || story;
    setup.number=story ? mission.number : game.maps[game.map].number;
    setup.rules={game.mode,story ? game.story.difficulty : 1u,0,
                 (teams ? 1u : 0u)|(!story && game.radar ? 2u : 0u)};
    // Standard arcade starts use the first weapon in the active set.
    // Story, Last Stand and challenges supply their own equipment rules.
    if (game.mode>=1 && game.mode<=5) setup.rules.flags|=0x200u;
    setup.selection.teamMask=teams ? 6 : 0;
    setup.players=game.players;
    setup.timeLimitTicks=story ? 0 : game.minutes*3600;
    setup.scoreLimit=story ? 0 : game.limit;
    setup.levelBudget=2u<<20;
    setup.dynamic.geometryAndTextures=36u<<20;
    ControlProfile controls[4]{};
    Participant actors[108]{};
    unsigned size=game.players+(story || game.mode==6 ? 0 : game.bots);
    for (unsigned i=0;i<size;++i) {
        auto &p=actors[i];
        p.autonomous=i>=game.players;
        p.character=p.autonomous ? i : game.character[i];
        if (teams) p.team=1+i%2;
        if (game.mode==4) p.team=i<=game.players ? 1 : 2;
        if (game.mode==6) p.team=p.autonomous ? 2 : 1;
        if (story) {
            p.character=mission.character[game.story.lead^i];
            p.team=1;
        }
        if (!p.autonomous) {
            controls[i].port=game.ports[i];
            setup.local[i]={i,p.team,false};
        }
    }
    if (story && !loadStoryCast(setup.number,setup.rules.difficulty,actors,size)) return false;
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
    Session session(video,audio);
    Roster roster(session);
    Events events{};
    Fence fence{video};
    SessionSound sound{nullptr,0,4u<<20,1,1};
    char line[224];
    int n=std::snprintf(line,sizeof line,"[TS:load] level=%u mode=%u players=%u bots=%u\n",
                        setup.number,setup.rules.mode,game.players,size-game.players);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    if (!roster.start(setup,sound,pb_vbl_count(),Events::pickup,&events,
                      controls,actors,size,6u<<20)) {
        constexpr char failure[]="[TS:load] failed during roster start\n";
        xboxLogWrite(failure,sizeof failure-1);
        return false;
    }
#ifdef TSX_HARNESS
    if (measure) session.measureFourPlayers();
#endif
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
    logStage("gameplay");
#ifdef TSX_HARNESS
    if (measure) video.beginTrace();
#endif
    bool paused=false;
    unsigned elapsed=0;
    while (roster.objectives().outcome==ObjectiveState::Playing || roster.finishingEffects()) {
        setRunPhase("simulation",video.nextFrame());
        auto time=roster.begin();
        if (session.dashboardRequested()) {
            game.dashboard=true;
            return false;
        }
        if (!time.interfaceTicks) return false;
        unsigned key=0;
        for (unsigned i=0;i<game.players;++i) key|=session.input(i).pressed;
        setRunPhase("render",video.nextFrame());
        if (!roster.submit(nullptr,0,session.game().map().clearColor(),nullptr,nullptr)) {
            n=std::snprintf(line,sizeof line,"[TS:round] submit failed at tick=%u\n",roster.levelTicks());
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
            return false;
        }
#ifdef TSX_HARNESS
        if (measure) video.observeFlash(roster.flashedViews());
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
        if (roster.objectives().outcome!=ObjectiveState::Playing) {
            if (!elapsed) elapsed=roster.completionTick();
            continue;
        }
        if (paused && (key&BackButton)) break;
        if (key&StartButton) session.pause(paused=!paused);
    }
    notice="Start Game";
    if (game.mode==8) {
        const auto result=roster.objectives().outcome;
        if (result==ObjectiveState::ChallengePassed) {
            const bool saved=game.story.passChallenge(game.challenge,roster.challengeScore(),
                                                      game.scenario.score().compare);
            notice=saved ? "Challenge Complete" : "Complete - save failed";
        } else if (result==ObjectiveState::ChallengeFailed) notice="Challenge Failed";
        n=std::snprintf(line,sizeof line,"[TS:challenge] index=%u outcome=%u score=%d ticks=%u\n",
                        game.challenge,unsigned(result),roster.challengeScore(),elapsed);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    }
    if (story) {
        if (roster.objectives().outcome==ObjectiveState::MissionComplete) {
            const bool saved=game.story.complete(game.players,elapsed);
            notice=saved ? "Mission Complete" : "Complete - save failed";
            n=std::snprintf(line,sizeof line,"[TS:story] level=%u difficulty=%u players=%u ticks=%u best=%u saved=%u\n",
                            setup.number,setup.rules.difficulty,game.players,elapsed,game.story.best(game.players),unsigned(saved));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
        } else if (roster.objectives().outcome==ObjectiveState::PlayersLost) notice="Mission Failed";
    }
    n=std::snprintf(line,sizeof line,"[TS:round] level=%u mode=%u outcome=%u lastActor=%u lastItem=%u delivered=%u\n",
                        setup.number,setup.rules.mode,unsigned(roster.objectives().outcome),
                        events.lastActor,events.lastItem,events.deliveries);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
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
    constexpr char banner[]="[TS:boot] TSX-NATIVE-28-HARNESS\n";
#else
    constexpr char banner[]="[TS:boot] TSX-NATIVE-28-MANUAL\n";
#endif
    xboxLogWrite(banner,sizeof banner-1);
    Arcade game{};
    Display video;
    Audio mixer;
    if (!video.open()) { xboxLogWrite("[TS:boot] video failed\n",23); return 1; }
    if (!game.read()) { xboxLogWrite("[TS:boot] catalog failed\n",25); return 1; }
#ifdef TSX_HARNESS
    if (measure) {
        game.players=4;
        game.limit=0;
        for (unsigned i=0;i<4;++i) game.ports[i]=i;
        for (game.map=0;game.map<game.count;++game.map)
            if (!std::strcmp(game.maps[game.map].name,"Tomb")) break;
        const char *notice=nullptr;
        const bool ok=game.map<game.count && play(video,mixer,game,notice,true);
        if (game.dashboard) return 0;
        logStage(ok ? "match released" : "match failed");
        constexpr char done[]="[TS:measure] finished\n",failed[]="[TS:measure] failed\n";
        xboxLogWrite(ok ? done : failed,ok ? sizeof done-1 : sizeof failed-1);
        // Keep the measured output available for inspection after logging.
        if (ok) {
            logStage("holding final frame for 1200 refreshes");
            const unsigned start=pb_vbl_count();
            while (pb_vbl_count()-start<1200) {
                pb_ts_wait_after(pb_vbl_count());
                setRunPhase("final frame hold",video.nextFrame()-1);
            }
        }
        logStage("leaving title");
        return ok ? 0 : 1;
    }
#endif
    bool first=true;
    const char *notice=game.story.readProgress() ? "Start Game" : "Save unavailable";
    while (configure(video,game,first,notice)) {
        first=false;
        if (!play(video,mixer,game,notice)) notice="Match failed - retry";
        if (game.dashboard) return 0;
    }
    return game.dashboard ? 0 : 1;
}
}

int main()
{
    const int result=tsx::guardTitle(tsx::title);
    if (result==0) {
        // XLaunchXBE(NULL) requests the dashboard explicitly and clears
        // stale title launch data before the kernel's quick reboot.
        tsx::logStage("requesting dashboard");
        XLaunchXBE(nullptr);
        tsx::logStage("dashboard request returned unexpectedly");
    } else tsx::logStage("main returning failure");
    return result;
}
#endif
