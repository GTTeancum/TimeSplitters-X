#include "run_log.h"
#include "session.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <new>
#include <pbkit/pbkit.h>

#include "../pbkit/ts_scan.h"

namespace tsx {
namespace {
// A replacement can appear absent for just one poll. Preserve both
// loading polls until the first gameplay sample, in physical port order.
static_assert([] {
    Pad ports[4]{};
    for (unsigned assigned=1;assigned<16;++assigned)
        for (unsigned lost=0;lost<16;++lost) {
            for (unsigned i=0;i<4;++i) ports[i].attached=!(lost&(1u<<i));
            const unsigned first=Controllers::missingPorts(ports,assigned);
            for (auto &pad:ports) pad.attached=true;
            if ((first|Controllers::missingPorts(ports,assigned))!=(lost&assigned)) return false;
        }
    return true;
}());

// Both load polls latch valid exits. A second controller cannot exit
// playback until the controller before it disconnects.
static_assert([] {
    for (unsigned attached=0;attached<16;++attached) {
        Pad ports[4]{};
        unsigned first=0;
        for (unsigned i=0;i<4;++i) {
            ports[i].attached=attached&(1u<<i);
            if (!first && ports[i].attached) first=1u<<i;
            ports[i].lx=1;
            ports[i].ry=-1;
        }
        if (Controllers::demoExitMask(ports) || Controllers::firstHeld(ports,~0u)) return false;
        for (unsigned i=0;i<4;++i) for (unsigned bit=1;bit<=Right;bit<<=1) {
            ports[i].held=bit;
            const bool exit=bit==A || bit==Y || bit==StartButton || bit==BackButton;
            const unsigned owner=first&(1u<<i);
            if (Controllers::firstHeld(ports,~0u)!=owner ||
                Controllers::demoExitMask(ports)!=(exit ? owner : 0)) return false;
            ports[i].held=0;
        }
    }
    return true;
}());

// The two mixed families reverse their first two entries. The rest
// of each list uses the same twelve ordinary ricochets.
constexpr unsigned familyCount(unsigned family)
{
    return !family ? 12 : family==3 || family==27 ? 14 : family==12 ? 3 : family==14 ? 2 : 1;
}
constexpr unsigned surfaceCue(unsigned family,unsigned draw)
{
    const unsigned i=draw%familyCount(family);
    if (!family) return 121+i;
    if ((family==3 || family==27) && i>=2) return 119+i;
    if (!i) return 384+family;
    if (family==12) return 406+i;
    if (family==14) return 410;
    return family==3 ? 411 : 387;
}
static_assert(surfaceCue(3,1)==411 && surfaceCue(27,1)==387 &&
              surfaceCue(12,5)==408 && surfaceCue(14,3)==410 &&
              surfaceCue(3,13)==132 && surfaceCue(27,14)==411);

// frontTick clears the current player's buttons and sticks after the page
// reads them. Keep attachment intact and leave the other controllers alone.
constexpr Pad gameplayPad(Pad pad,bool browsing)
{
    if (browsing || (pad.pressed&BackButton)) {
        const bool attached=pad.attached;
        pad={};
        pad.attached=attached;
    }
    return pad;
}
constexpr bool personalInputCheck()
{
    Pad p{1,-1,1,-1,A|RightTrigger,A,Left,true};
    const Pad quiet=gameplayPad(p,true);
    if (!quiet.attached || quiet.lx || quiet.ly || quiet.rx || quiet.ry ||
        quiet.held || quiet.pressed || quiet.released) return false;
    if (gameplayPad(p,false).held!=p.held || gameplayPad(Pad{},true).attached) return false;
    p.pressed|=BackButton;
    return !gameplayPad(p,false).held;
}
static_assert(personalInputCheck());

// Authored lvSoundsRestart sources. Repeated cue IDs share PCM but have
// distinct playback positions and independent listener gains.
struct LevelSound { unsigned map; uint16_t cue; Point source; float range; };
constexpr LevelSound ambience[]{
    {11,4,{42.5f,3.4f,-22.5f},15},
    {11,4,{16.4f,.7f,4.1f},15},
    {11,5,{21.5f,3.7f,-39.3f},15},
    {21,16,{4.71f,9.69f,30.64f},15},
    {21,16,{7.f,4.65f,34.16f},15},
    {21,15,{3.97f,13.31f,1.43f},5},
    {17,1,{12.09f,2.69f,9.41f},20},
    {17,1,{30.28f,2.61f,27.75f},20}
};

// Collect only mode-enabled placements during load. Each active source
// needs a voice even when several instances use the same resident PCM.
struct SceneSounds {
    struct Source { uint16_t cue; Point position; float range; const Point *tracked; };
    Source sources[Audio::sourceLimit];
    unsigned count=0;

    bool add(uint16_t cue,Point position,float range,const Point *tracked=nullptr)
    {
        if (count==Audio::sourceLimit) return false;
        sources[count++]={cue,position,range,tracked};
        return true;
    }

    bool collect(const Level &level)
    {
        for (const auto &s:ambience)
            if (s.map==level.number() && !add(s.cue,s.source,s.range)) return false;
        for (unsigned i=0;i<level.vehicleCount();++i) {
            const auto &v=level.vehicle(i);
            if (v.route->model==312 && !add(26,v.position,180,&v.position)) return false;
        }
        for (unsigned i=0;i<level.propCount();++i) {
            const auto *p=level.prop(i);
            if (!p) continue;
            switch (p->model) {
            case 246: if (!add(12,p->position,25)) return false; break; // scanner
            case 253: if (!add(6,p->position,40)) return false; break;  // fans
            case 258: if (!add(17,p->position,25)) return false; break; // electricity
            case 276: if (!add(21,p->position,100)) return false; break; // waterfall
            }
        }
        return true;
    }
};
}

bool Session::start(const MatchSetup &setup, const SessionSound &sound,
                    ItemNotify notify, void *context, const ControlProfile *controls)
{
    if ((sound.count && !sound.cues) || sound.count>1215 || !notify ||
        !setup.players || setup.players>4) return false;
    unsigned used = 0;
    for (unsigned i=0; i<setup.players; ++i) {
        const unsigned port = controls ? controls[i].port : i;
        if (port>=4 || (used & (1u<<port))) return false;
        used |= 1u<<port;
    }
    end();
    measurementRead=0;
    recording=nullptr;
    demoExitPorts=0;
    counters = {};
    impacts = {};
    auto stage=[this](const char *name) {
        setRunPhase(name,display.nextFrame());
        char line[80];
        const int n=std::snprintf(line,sizeof line,"[TS:load] stage=%s\n",name);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    };
    if (!display.open()) return false;
    if (!display.loadingWheel()) return false;
    stage("audio");
    if (!audio.open()) return false;
    stage("controllers");
    pads.poll();
    if (pads.dashboardRequested()) return false;
    missingOnLoad=pads.missingPorts(used);
    demoExitPorts=pads.demoExitMask();
    display.resetMeasurements();
    // Drop the old sample pool before reserving the next level's GPU pages.
    stage("match");
    if (!audio.preload(nullptr,0,0) || !match.load(display,setup,random)) return false;
    frozen = personalMenus = 0;
    bodies={};
    std::fill_n(arriving,BodyPool::capacity,false);
    bodyCount = setup.players;
    pursuits.reset();
    pursuitCapacity = 0;
    waypointFrame = waypointSlot = 0;
    for (unsigned i=0; i<setup.players; ++i) {
        profiles[i] = controls ? controls[i] : ControlProfile{i};
        match.equipment(i).autoSwitch=profiles[i].autoSwitch;
        disconnected[i] = 0;
        look[i]={};
        resetMovement(i);
    }
    constexpr uint16_t pickupCues[]{217,207,208,209,210,213,214,140,141,142,222,133,134,135,183,184,185,232,233,171,172,187,137};
    constexpr unsigned n = sizeof(pickupCues)/sizeof(*pickupCues);
    unsigned total = sound.count+n+3;
    // Two actions per choice, defense, glass, story, waves, bursts and impacts.
    SceneSounds scene;
    if (!scene.collect(match.map())) return false;
    constexpr unsigned extraCues=2+8+32*2+2+4+4+4+6+5+5+2+1+17+34+Audio::sourceLimit;
    std::unique_ptr<uint16_t[]> cues(new(std::nothrow) uint16_t[total+extraCues]);
    if (!cues) return false;
    std::copy_n(pickupCues,n,cues.get());
    if (sound.count) std::copy_n(sound.cues,sound.count,cues.get()+n);
    for (unsigned i=0; i<3; ++i) cues[sound.count+n+i] = uint16_t(198+i);
    if (const auto cue=match.objectiveCue();cue && cue!=232) cues[total++]=uint16_t(cue);
    if (match.map().smokeVents()) { cues[total++]=13; cues[total++]=10; }
    if (match.defenseCount()) {
        cues[total++]=24;
        cues[total++]=25;
    }
    if (match.environment().glassCount())
        for (unsigned id=201;id<=204;++id) cues[total++]=uint16_t(id);
    if (setup.rules.mode==7) {
        cues[total++]=196;
        cues[total++]=188;
        cues[total++]=655;
    }
    if (setup.rules.mode==7 && setup.number==27) cues[total++]=45;
    if (setup.rules.mode==7 && setup.number==14) cues[total++]=9;
    if (setup.rules.mode==7 && setup.number==8 && setup.rules.difficulty) cues[total++]=43;
    cues[total++]=211;
    cues[total++]=138;
    if (setup.rules.mode==6) {
        cues[total++]=220;
        cues[total++]=221;
    }
    // NPCs need the same sound bank even when their equipment never
    // appears in local hands. Pickups are already in the foreground set.
    const uint32_t audible=match.foregroundChoices()|setup.npcStarts;
    bool launcher=false, breakAction=false, tnt=false;
    for (unsigned i=1;i<=32;++i) if (match.foregroundChoices()&(1u<<(i-1))) {
        const auto weapon=match.map().equipment(i).primary;
        launcher|=weapon==8;
        tnt|=weapon==18;
        breakAction|=weapon==24;
    }
    if (tnt) { cues[total++]=186; cues[total++]=178; }
    if (launcher) cues[total++]=215;
    if (breakAction) cues[total++]=197;
    if (setup.splitterAttacks) {
        cues[total++]=splitterPulse.sound(setup.rules);
        cues[total++]=170;
    }
    bool lineShots=false,pulses=setup.splitterAttacks;
    bool burst=match.damageTargets()!=0 || setup.guardGrenades, rebound=setup.guardGrenades;
    bool thrown=false, attached=false;
    for (unsigned i=1; i<=32; ++i) if (audible&(1u<<(i-1)))
        for (const auto &a : match.map().equipment(i).actions) {
            if (!a.supported()) continue;
            cues[total++]=a.sound(setup.rules);
            lineShots|=a.kind>=2 && a.kind<=4;
            pulses|=a.kind>=5 && a.kind<=7;
            thrown|=a.kind==19;
            attached|=ActionRule::attached(a.kind);
            burst|=(a.kind>=8 && a.kind<=12) || ActionRule::timedThrow(a.kind);
            rebound|=a.kind==10 || ActionRule::timedThrow(a.kind);
        }
    if (lineShots || pulses) cues[total++]=404;
    if (lineShots) {
        for (unsigned id=121;id<=132;++id) cues[total++]=uint16_t(id);
        const auto mask=match.environment().impactFamilies();
        bool loaded[35]{};
        for (unsigned family=1;family<=34;++family) if (mask&(uint64_t(1)<<family)) {
            for (unsigned i=0;i<familyCount(family);++i) {
                const auto id=surfaceCue(family,i);
                if (id<385 || loaded[id-384]) continue;
                loaded[id-384]=true;
                cues[total++]=uint16_t(id);
            }
        }
    }
    if (pulses) for (unsigned id=174;id<=177;++id) cues[total++]=uint16_t(id);
    if (thrown) cues[total++]=136;
    if (attached) for (unsigned id=191;id<=195;++id) cues[total++]=uint16_t(id);
    if (burst || attached) for (unsigned id=98;id<=103;++id) cues[total++]=uint16_t(id);
    if (rebound) for (unsigned id=179;id<=182;++id) cues[total++]=uint16_t(id);
    for (unsigned i=0;i<scene.count;++i) cues[total++]=scene.sources[i].cue;
    if (!display.loadingWheel()) return false;
    stage("samples");
    if (!audio.preload(cues.get(),sound.effects>0 ? total : 0,sound.budget)) return false;
    if (!display.loadingWheel()) return false;
    stage("dialogue");
    {
        static_assert(sizeof(lines)==3840);
        std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
            std::fopen("D:\\levels\\voices.xvc","rb"),&std::fclose);
        uint32_t magic=0;
        if (!file || std::fread(&magic,4,1,file.get())!=1 || magic!=0x31435658 ||
            std::fread(lines,1,sizeof lines,file.get())!=sizeof lines ||
            std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
    }
    lastPain=0;
    if (sound.effects>0 && !audio.openDialogue()) return false;
    char selection[96];
    const int length=std::snprintf(selection,sizeof selection,
        "[TS:assets] foregroundMask=%08x npcOnlyMask=%08x\n",
        unsigned(match.foregroundChoices()),unsigned(audible & ~match.foregroundChoices()));
    if (length>0 && unsigned(length)<sizeof selection) xboxLogWrite(selection,unsigned(length));
    if (!display.loadingWheel()) return false;
    stage("roster");
    gain = sound.effects;
    if (gain>0) for (unsigned i=0;i<scene.count;++i) {
        const auto &s=scene.sources[i];
        if (!audio.ambience(s.cue,gain,match.local(),s.position,s.range,s.tracked)) ++counters.missedCues;
    }
    listener = notify;
    recipient = context;
    pads.poll();
    missingOnLoad|=pads.missingPorts(used);
    demoExitPorts|=pads.demoExitMask();
    captureMenuButtons();
    time = {};
    debt = remaining = 0;
    display.beginMatch();
    active = resume = true;
    lastBlank = pb_vbl_count();
    // Keep the session active for orderly teardown if the reset chord
    // arrived while audio and level resources were being loaded.
    return !pads.dashboardRequested();
}

void Session::resetMovement(unsigned slot)
{
    if (slot<match.local().count) {
        bodies.activate(slot,match.local().views[slot].feet,true);
        match.local().occupied[slot] = match.map().nearest(bodies[slot].feet);
        movement[slot].start(match.environment(),match.local().views[slot]);
    }
}

bool Session::reserveRoster(unsigned capacity)
{
    const unsigned local=match.local().count;
    if (!active || bodyCount!=local || capacity<local || capacity>BodyPool::capacity) return false;
    pursuitCapacity=capacity-local;
    if (pursuitCapacity) pursuits.reset(new(std::nothrow) Pursuit[pursuitCapacity]{});
    return !pursuitCapacity || pursuits;
}

bool Session::spawnBody(unsigned slot,Point feet)
{
    const unsigned local=match.local().count;
    if (!active || slot<local || slot>bodyCount || slot-local>=pursuitCapacity) return false;
    if (slot==bodyCount) ++bodyCount;
    bodies.activate(slot,feet,false);
    arriving[slot]=true;
    return true;
}

void Session::trackBodies()
{
    // Movement publishes positions immediately. Route state changes only
    // after each complete spawn or movement phase, in roster order.
    const unsigned local=match.local().count;
    for (unsigned slot=local;slot<bodyCount;++slot) {
        const auto &body=bodies[slot];
        auto &state=pursuits[slot-local];
        if (arriving[slot]) {
            arriving[slot]=false;
            state={};
            if (body.solid) state.waypoint=match.map().nearest(body.feet);
        } else if (!body.solid) {
            if (state.waypoint>=0 || state.next>=0) state={};
        } else if (state.next<0) {
            state.waypoint=match.navigation().track(state.waypoint,body.feet);
        }
    }
}

int Session::waypoint(unsigned slot) const
{
    if (!active || slot>=bodyCount) return -1;
    const auto &players = match.local();
    return slot<players.count ? players.occupied[slot] : pursuits[slot-players.count].waypoint;
}

int Session::follow(unsigned slot, int target, Point &destination)
{
    const unsigned local = match.local().count;
    if (!active || slot<local || slot>=bodyCount || !bodies[slot].solid) return -2;
    auto &state = pursuits[slot-local];
    const auto feet = bodies[slot].feet;
    const int id = match.navigation().follow(state,feet,target);
    destination = state.destination;
    return id;
}

int Session::followActor(unsigned slot, unsigned actor, Point &destination)
{
    if (actor>=bodyCount || !bodies[actor].solid || actor==slot) return -2;
    const int target = waypoint(actor);
    if (target<0) return -2;
    const int id = follow(slot,target,destination);
    if (id==-1) destination = bodies[actor].feet;
    return id;
}

int Session::followItem(unsigned slot, unsigned item, Point &destination)
{
    if (!active || !match.available(item)) return -2;
    const auto target = match.itemWaypoint(item);
    const int id = follow(slot,int(target),destination);
    if (id==-1) destination = match.itemPosition(item);
    return id;
}

void Session::setPersonalMenus(unsigned mask)
{
    const unsigned closed=personalMenus&~mask;
    if (closed) for (unsigned i=0;i<match.local().count;++i)
        if (closed&(1u<<i)) menuHeld[i]=pads.get(profiles[i].port).held;
    personalMenus=mask;
}

void Session::captureMenuButtons()
{
    for (unsigned i=0;i<match.local().count;++i)
        menuHeld[i]=pads.get(profiles[i].port).held;
}

void Session::pause(bool enabled,bool click)
{
    if (!active || paused==enabled) return;
    paused = enabled;
    if (enabled) pads.silence();
    else captureMenuButtons();
    resume = !enabled;
    audio.pause(enabled);
    if (click) menuSound(222);
}

unsigned Session::beginResults(unsigned cue)
{
    pause(true,false);
    if (!cue) {
        menuSound(222);
        return 0;
    }
    // Free the music ring before allocating the single result sample.
    audio.stopMusic();
    if (gain<=0) return 0;
    if (audio.prepareResult(cue)) return cue;
    ++counters.missedCues;
    logStage("result sound load failed");
    return 0;
}

void Session::resultSound(unsigned cue,unsigned elapsed)
{
    const bool ok=audio.playResult(cue,gain);
    if (!ok) ++counters.missedCues;
    char line[96];
    const int n=std::snprintf(line,sizeof line,
        "[TS:resultSound] level=%u cue=%u delay=%u started=%u\n",
        match.map().number(),cue,elapsed,unsigned(ok));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
}

void Session::reportSession()
{
    char line[384];
    const auto a = audio.service();
    const int len=std::snprintf(line,sizeof line,
        "[TS:musicBoundary] lastFramePackets=%u lastFrameDry=%u retiredPackets=%u retiredDry=%u\n",
        counters.audio.completions,counters.audio.starved,a.completions,a.starved);
    if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
    const int n = std::snprintf(line,sizeof line,
        "[TS:session] level=%u mode=%u players=%u segment=session levelTicks=%u "
        "updates=%u over2ticks=%u longest=%u items=%u taken=%u "
        "returned=%u carried=%u delivered=%u secured=%u missedCues=%u activeVoices=%u "
        "starved=%u audioErrors=%u samplesBytes=%u worldBytes=%u levelBytes=%u\n",
        match.map().number(),match.map().mode(),match.local().count,
        time.level,counters.updates,counters.lateUpdates,counters.longestUpdate,
        match.itemCount(),counters.taken,counters.returned,
        counters.carried,counters.delivered,counters.secured,counters.missedCues,a.active,a.starved,
        a.deviceErrors+a.streamErrors,a.sampleBytes,match.environment().residentBytes(),
        match.map().residentBytes());
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    match.reportDrops();
    const int impact=std::snprintf(line,sizeof line,
        "[TS:impact] immediate=%u queued=%u dispatched=%u queueFull=%u tagged=%u\n",
        impacts.immediate,impacts.queued,impacts.dispatched,impacts.dropped,impacts.tagged);
    if (impact>0 && unsigned(impact)<sizeof line) xboxLogWrite(line,unsigned(impact));
    const int clock = std::snprintf(line,sizeof line,
        "[TS:clock] simulationTicks=%u catchupTicks=%u pendingTicks=%u peakPending=%u\n",
        time.level,counters.catchupTicks,debt+remaining,counters.peakDebt);
    if (clock>0 && unsigned(clock)<sizeof line) xboxLogWrite(line,unsigned(clock));
    const auto &items=match.itemIndex().stats;
    const auto &world=match.environment();
    const int links=std::snprintf(line,sizeof line,
        "[TS:pickupRooms] moves=%u linksRemovedOrInserted=%u\n",
        world.pickupMoves(),world.pickupLinkChanges());
    if (links>0 && unsigned(links)<sizeof line) xboxLogWrite(line,unsigned(links));
    // Stock CPU runs at 2200/3 cycles per microsecond. Includes callbacks
    // for the effects and audio generated by a pickup or a return.
    auto micros=[](uint64_t cycles) { return unsigned((cycles*3+1100)/2200); };
    const int collection=std::snprintf(line,sizeof line,
        "[TS:collection] ticks=%u avgUs=%u peakUs=%u queries=%u candidates=%u "
        "contactChecks=%u peakChecksPerTick=%u peakQueuedReturns=%u indexBytes=%u\n",
        items.ticks,items.ticks ? micros(counters.collectionCycles/items.ticks) : 0,
        micros(counters.peakCollectionCycles),items.queries,items.candidates,items.checks,
        items.peakChecks,items.peakQueued,items.bytes);
    if (collection>0 && unsigned(collection)<sizeof line) xboxLogWrite(line,unsigned(collection));
    const int voices = std::snprintf(line,sizeof line,
        "[TS:voices] peak=%u stolen=%u rejected=%u missing=%u deviceErrors=%u packets=%u streamErrors=%u\n",
        a.peak,a.stolen,a.rejected,a.missing,a.deviceErrors,a.packets,a.streamErrors);
    if (voices>0 && unsigned(voices)<sizeof line) xboxLogWrite(line,unsigned(voices));
    const int events=std::snprintf(line,sizeof line,
        "[TS:soundEvents] requests=%u duplicates=%u positioned=%u panned=%u beyondRange=%u meleeStarts=%u meleePanned=%u "
        "avgUsPerRequest=%u peakRequestUs=%u\n",
        a.events,a.duplicates,a.positioned,a.panned,a.beyondRange,a.meleeStarts,a.meleePanned,
        a.events ? micros(a.eventCycles/a.events) : 0,micros(a.peakEventCycles));
    if (events>0 && unsigned(events)<sizeof line) xboxLogWrite(line,unsigned(events));
    const int loops=std::snprintf(line,sizeof line,
        "[TS:ambience] loops=%u gainUpdates=%u silentSourceFrames=%u errors=%u\n",
        a.loops,a.loopUpdates,a.loopSilent,a.loopErrors);
    if (loops>0 && unsigned(loops)<sizeof line) xboxLogWrite(line,unsigned(loops));
    for (unsigned i=0;i<match.map().vehicleCount();++i) {
        const auto &v=match.map().vehicle(i);
        const int size=std::snprintf(line,sizeof line,
            "[TS:vehicle] slot=%u model=%u span=%u laps=%u positionCm=%d,%d,%d\n",
            i,unsigned(v.route->model),v.index-unsigned(v.route->first),v.laps,
            int(v.position.x*100),int(v.position.y*100),int(v.position.z*100));
        if (size>0 && unsigned(size)<sizeof line) xboxLogWrite(line,unsigned(size));
    }
    const int dialogueBytes=std::snprintf(line,sizeof line,
        "[TS:dialogue] queued=%u played=%u late=%u dropped=%u errors=%u\n",
        a.linesQueued,a.linesPlayed,a.linesLate,a.linesDropped,a.lineReadErrors);
    if (dialogueBytes>0 && unsigned(dialogueBytes)<sizeof line) xboxLogWrite(line,unsigned(dialogueBytes));
    const int mixer=std::snprintf(line,sizeof line,
        "[TS:audio] services=%u avgServiceUs=%u peakServiceUs=%u statusChecks=%u retries=%u "
        "fullPoolChecks=%u musicReturns=%u peakReadUs=%u firstDryPacket=%u pcmPeaks=%u,%u "
        "pausedRetired=%u pausedPackets=%u\n",
        a.services,a.services ? micros(a.serviceCycles/a.services) : 0,a.peakServiceUs,a.statusChecks,
        a.retries,a.pressureChecks,a.completions,a.worstReadUs,a.firstDryPacket,a.peakLeft,a.peakRight,a.pausedRetired,a.pausedPackets);
    if (mixer>0 && unsigned(mixer)<sizeof line) xboxLogWrite(line,unsigned(mixer));
    const auto &r = match.navigation().stats();
    const int nav = std::snprintf(line,sizeof line,
        "[TS:routes] requests=%u searches=%u expanded=%u failures=%u changes=%u "
        "peakFrontier=%u corrections=%u bytes=%u\n",r.requests,r.searches,r.expanded,r.failures,
        r.changes,r.peakFrontier,r.corrections,match.navigation().residentBytes());
    if (nav>0 && unsigned(nav)<sizeof line) xboxLogWrite(line,unsigned(nav));
    const auto &collision = match.environment().collision();
    const int spatial = std::snprintf(line,sizeof line,
        "[TS:collision] levelTraversals=%u surfacesVisited=%u peakPerTraversal=%u bytes=%u "
        "solidProps=%u propCandidates=%u\n",
        collision.traversals(),collision.visitedSurfaces(),collision.peakSurfaces(),
        collision.residentBytes(),collision.solidProps(),collision.visitedProps());
    if (spatial>0 && unsigned(spatial)<sizeof line) xboxLogWrite(line,unsigned(spatial));
    const auto &sweep=collision.playerSweeps();
    const int sweepLine=std::snprintf(line,sizeof line,
        "[TS:playerSweeps] ticks=%u players=%u sharedTicks=%u avgUs=%u peakUs=%u "
        "groupNodes=%u sharedNodes=%u panelGroups=%u panelCandidates=%u\n",
        sweep.ticks,sweep.players,sweep.sharedTicks,sweep.ticks ? micros(sweep.cycles/sweep.ticks) : 0,
        micros(sweep.peakCycles),sweep.nodes,sweep.sharedNodes,sweep.panelGroups,sweep.panelHits);
    if (sweepLine>0 && unsigned(sweepLine)<sizeof line) xboxLogWrite(line,unsigned(sweepLine));
    const int floors=std::snprintf(line,sizeof line,
        "[TS:playerFloors] players=%u groups=%u shared=%u earlyGroups=%u nodes=%u sharedNodes=%u "
        "avgUsPerTick=%u peakUsPerGroup=%u\n",
        sweep.floorPlayers,sweep.floorGroups,sweep.sharedFloors,sweep.floorBarriers,
        sweep.floorNodes,sweep.sharedFloorNodes,sweep.ticks ? micros(sweep.floorCycles/sweep.ticks) : 0,
        micros(sweep.peakFloorCycles));
    if (floors>0 && unsigned(floors)<sizeof line) xboxLogWrite(line,unsigned(floors));
    const int panels=std::snprintf(line,sizeof line,
        "[TS:panelQueries] individualQueries=%u visitedPanels=%u\n",
        collision.singlePanelQueries(),collision.singlePanelVisits());
    if (panels>0 && unsigned(panels)<sizeof line) xboxLogWrite(line,unsigned(panels));
    const auto &motion=bodies.stats();
    const int actors=std::snprintf(line,sizeof line,
        "[TS:bodies] sweeps=%u candidates=%u peakPerSweep=%u relocations=%u bytes=%u\n",
        motion.queries,motion.candidates,motion.peak,motion.relocations,unsigned(sizeof bodies));
    if (actors>0 && unsigned(actors)<sizeof line) xboxLogWrite(line,unsigned(actors));
    const auto &graph=match.environment().graph();
    const auto &lights=graph.lightStats();
    const int lighting=std::snprintf(line,sizeof line,
        "[TS:lights] sources=%u queries=%u candidates=%u peakPerQuery=%u empty=%u indexBytes=%u "
        "updates=%u stationary=%u palettes=%u\n",
        graph.sources(),lights.queries,lights.candidates,lights.peak,lights.empty,lights.indexBytes,
        lights.updates,lights.stationary,lights.palettes);
    if (lighting>0 && unsigned(lighting)<sizeof line) xboxLogWrite(line,unsigned(lighting));
    const auto &v=graph.visibilityReport();
    const int visibility=std::snprintf(line,sizeof line,
        "[TS:visibility] frames=%u avgUs=%u originGroups=%u linkSteps=%u sharedSteps=%u "
        "portalProjections=%u apertureUses=%u peakProjections=%u workspaceBytes=%u eyeCrossings=%u tighterUses=%u rejectedUses=%u\n",
        v.frames,v.frames ? micros(v.cycles/v.frames) : 0,v.roots,v.linkSteps,v.sharedSteps,
        v.projections,v.apertureUses,v.peakProjections,v.bytes,v.crossings,v.narrowed,v.rejected);
    if (visibility>0 && unsigned(visibility)<sizeof line) xboxLogWrite(line,unsigned(visibility));
    for (unsigned i=0; i<match.local().count; ++i) {
        const auto &m = movement[i];
        const auto &p=profiles[i];
        const int settings=std::snprintf(line,sizeof line,
            "[TS:controls] slot=%u port=%u normal=%u%u%u%u sight=%u%u%u%u "
            "invert=%u toggleAim=%u toggleCrouch=%u lookahead=%u pickup=%u motors=%u mode=%u autoAim=%u "
            "aim=%x zoomIn=%x zoomOut=%x fire=%x alt=%x reload=%x crouch=%x "
            "activate=%x prev=%x next=%x lookPct=%u aimPct=%u crosshair=%u\n",
            i,p.port,unsigned(p.normal.forward),unsigned(p.normal.yaw),
            unsigned(p.normal.strafe),unsigned(p.normal.pitch),
            unsigned(p.sight.forward),unsigned(p.sight.yaw),
            unsigned(p.sight.strafe),unsigned(p.sight.pitch),
            unsigned(p.invert),unsigned(p.toggleAim),unsigned(p.toggleCrouch),
            unsigned(p.centre),unsigned(p.autoSwitch),unsigned(p.motors),unsigned(p.vibration),unsigned(p.autoAim),
            p.aim,p.zoomIn,p.zoomOut,
            p.primary,p.secondary,p.reload,p.crouch,p.interact,p.previous,p.next,25u*(1+p.look.normal),25u*(1+p.look.aim),unsigned(p.look.crosshair));
        if (settings>0 && unsigned(settings)<sizeof line) xboxLogWrite(line,unsigned(settings));
        const auto &stats=look[i];
        const int aim=std::snprintf(line,sizeof line,
            "[TS:look] slot=%u aimEntries=%u sightTicks=%u splitTurnTicks=%u manualStateTicks=%u returningStateTicks=%u idleCrouchTicks=%u movingCrouchTicks=%u\n",
            i,stats.aimEntries,stats.sightTicks,stats.splitTurnTicks,stats.manualTicks,stats.returnTicks,stats.idleCrouch,stats.movingCrouch);
        if (aim>0 && unsigned(aim)<sizeof line) xboxLogWrite(line,unsigned(aim));
        look[i]={};
        const int bytes = std::snprintf(line,sizeof line,
            "[TS:player] slot=%u port=%u disconnectedPolls=%u contacts=%u landings=%u "
            "room=%u falling=%u swayRateMilli=%d swayAmplitudeMilli=%d stepChanges=%u landingImpulses=%u smallMoves=%u cornerStops=%u\n",i,profiles[i].port,disconnected[i],m.contacts,
            m.landings,match.local().views[i].room,unsigned(m.falling),
            int(m.sway.rate*1000),int(m.sway.amplitude*1000),m.stepChanges,m.landingImpulses,m.smallMoves,m.cornerStops);
        if (bytes>0 && unsigned(bytes)<sizeof line) xboxLogWrite(line,unsigned(bytes));
    }
    display.resetMeasurements();
}

void Session::end()
{
    if (active) {
        pads.silence();
        retireMusic();
        logStage("session reports");
        match.reportDoors();
        match.reportTurrets();
        reportSession();
        display.endMatch(match.map().number(),match.map().mode(),match.local().count,
                         recording ? "demo" : measurementRead ? "benchmark" : "player");
        logStage("releasing samples");
        audio.preload(nullptr,0,0);
        audio.pause(false);
        counters.audio = audio.service();
    }
    if (active) logStage("session ended");
    active = pending = paused = resume = false;
}

FrameTime Session::begin(bool playing,unsigned waiting)
{
    startOwner=4;
    if (!active || pending) return {};
    // Pause transitions must not drain the GPU and synchronously flush a
    // full report. Display tracks contiguous active runs by submitted ID.
    const uint32_t blank = resume ? pb_vbl_count() : pb_ts_wait_after(lastBlank);
    const uint32_t elapsed = resume ? 1u : blank-lastBlank;
    lastBlank = blank;
    resume = false;
    playingFrame=playing;
    frameStartTick=time.level;
    frameStartCycles=__builtin_ia32_rdtsc();
    audio.beginFrame();
    pads.poll();
    if (pads.dashboardRequested()) return {};
    if (recording) {
        // Physical exit buttons can only leave the demo. Never route it to an actor.
        demoExitPorts|=pads.demoExitMask();
        if (demoDone()) return {};
        sampled[0].attached=true;
    } else for (unsigned i=0;i<match.local().count;++i) {
        auto &p=sampled[i];
        const unsigned port=profiles[i].port;
        p=pads.get(port);
        if (missingOnLoad&(1u<<port)) p={};
        if (!paused && playing && menuHeld[i]) p.consumeMenuHold(menuHeld[i]);
    }
#ifdef TSX_HARNESS
    if (measurementRead) {
        // Same eight 24-read movements as arcade-4p.pad, staggered by
        // two steps per player. Only this match sees the synthetic pads.
        constexpr float moves[][3]={{0,1,.5f},{0,1,.5f},{0,1,0},{0,1,-.5f},
            {0,1,-.5f},{-.75f,.5f,0},{.75f,.5f,0},{0,-.75f,.25f}};
        const unsigned read=measurementRead++-1;
        for (unsigned i=0;i<4;++i) {
            auto &p=sampled[i];
            p={};
            p.attached=true;
            if (read<30) continue;
            const unsigned t=read-30;
            const auto &m=moves[(t/24+2*i)%8];
            p.lx=m[0]; p.ly=m[1]; p.rx=m[2];
            if (t%24<6) p.held=RightTrigger;
            if (!(t%24)) p.pressed=RightTrigger;
            if (t%24==6) p.released=RightTrigger;
        }
    }
#endif
    if (missingOnLoad) {
        if (!recording && !measurementRead) {
            char line[64];
            const int n=std::snprintf(line,sizeof line,"[TS:loadPads] missingPorts=%x\n",missingOnLoad);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
        }
        missingOnLoad=0;
    }
    // Check the assigned seats after harness substitution, before advancing
    // doors, movement or catch-up ticks. Completion effects must still finish.
    if (playing) for (unsigned i=0;i<match.local().count;++i) {
        if (sampled[i].attached) continue;
        ++disconnected[i];
        pause(true);
    }
    // Stop before scheduling simulation ticks. An unplugged pad takes
    // precedence and a Start inside a personal page belongs to its UI.
    if (playing && !paused && !recording) {
        unsigned edges[4]{};
        const unsigned count=match.local().count;
        for (unsigned i=0;i<count;++i) edges[i]=sampled[i].pressed;
        const unsigned owner=pauseInitiator(count,personalMenus|waiting,edges);
        if (owner<count) {
            startOwner=owner;
            pause(true);
        }
    }
    for (unsigned i=0;i<match.local().count;++i) {
        navigation[i]=sampled[i];
        if (!paused && playing && !recording)
            sampled[i]=gameplayPad(sampled[i],personalMenus&(1u<<i));
    }
    time.interfaceTicks = elapsed;
    remaining=0;
    if (!paused) {
        // Bound recovery work per presentation without throwing away game
        // time. Paused refreshes never enter the simulation clock.
        debt+=elapsed;
        unsigned batch=std::min<uint32_t>(debt,5);
        if (recording) batch=std::min(batch,duration-time.level);
        debt-=batch;
        remaining=batch-1;
        counters.peakDebt=std::max<unsigned>(counters.peakDebt,debt);
        ++counters.updates;
        counters.lateUpdates += elapsed>2;
        counters.longestUpdate = std::max<unsigned>(counters.longestUpdate,elapsed);
    }
    // Sample pads and settle pause ownership before touching a target.
    // The preclear is ordered after the previous frame in the same ring.
    if (playing && !paused && !display.prepareTarget(match.map().clearColor(),
            match.environment().graph().usesRoomLight())) return {};
    pending=true;
    return step();
}

FrameTime Session::nextTick()
{
    if (!pending || paused || !remaining) return {};
    --remaining;
    ++counters.catchupTicks;
    // Reuse held and analog state, consuming toggle and button edges once.
    for (auto &pad : sampled) pad.pressed=pad.released=0;
    return step();
}

FrameTime Session::step()
{
    time.elapsed = paused ? 0 : 1;
    if (recording && time.elapsed) {
        const auto &sample=recording[time.level];
        // Native systems can consume different numbers of random draws.
        // Restore only at original record boundaries, never mid-span.
        if (sample.carry && random.syncRecording(sample.checkpoint())) {
            if (!demoDrift) firstDrift=time.level;
            ++demoDrift;
        }
        const unsigned old=time.level ? recording[time.level-1].buttons : 0;
        sampled[0]=sample.input(old);
    }
    time.level += time.elapsed;
    if (!paused) {
        for (auto &hit:impacts.pending) if (hit.due()) {
            effectAt(hit.cue,hit.position);
            ++impacts.dispatched;
        }
        audio.advanceDialogue(time.level,gain,match.local());
        if (match.advanceDoors(time.elapsed)) effect(45);
        match.advanceVehicles();
        match.environment().graph().advanceLights(random);
        auto &players = match.local();
        Sweep intent[4]{};
        unsigned moving=0;
        for (unsigned i=0; i<players.count; ++i) {
            movement[i].path.count=0;
            movement[i].landingStrength=0;
            const auto &pad = input(i);
            if (!bodies[i].solid) {
                // playerTick clears stance and sight in death state 4
                // (0x2815dc, 0x281620). Do this on the next simulation
                // tick so the lethal tick retains its sampled aim flag.
                auto &m=movement[i];
                m.aiming=m.crouching=m.idleCrouch=false;
                continue;
            }
            if (frozen & (1u<<i)) continue;
            if ((pad.pressed&profiles[i].interact) && match.interact(i)) effect(9);
            const unsigned choice=match.equipment(i).drawn;
            if (choice>32) return {};
            const bool aiming=movement[i].aiming;
            if (const unsigned span=updateSpan()) {
                movement[i].plan(players.views[i],pad,profiles[i],float(span),
                                 choice,match.map().equipment(choice));
                if (recording) ++demoPlans;
            }
            intent[i]=movement[i].travel(players.views[i],float(time.elapsed));
            auto &stats=look[i];
            stats.aimEntries+=!aiming && movement[i].aiming;
            stats.sightTicks+=movement[i].aiming;
            stats.splitTurnTicks+=!movement[i].aiming && profiles[i].normal.yaw!=profiles[i].sight.yaw &&
                                  stickAxis(pad.lx)!=stickAxis(pad.rx);
            stats.idleCrouch+=movement[i].idleCrouch;
            stats.movingCrouch+=movement[i].crouching && !movement[i].idleCrouch;
            stats.manualTicks+=movement[i].lookahead==Movement::Lookahead::Manual;
            stats.returnTicks+=profiles[i].centre && movement[i].lookahead==Movement::Lookahead::Returning;
            moving|=1u<<i;
        }
        if (moving) Movement::resolvePlayers(match.environment(),players,movement,bodies,
                                             bodyCount,float(time.elapsed),intent,moving);
        for (unsigned i=0;i<players.count;++i) {
            if (!(moving&(1u<<i))) continue;
            players.occupied[i] = match.navigation().track(players.occupied[i],bodies[i].feet);
        }
        if (++waypointFrame==7) {
            waypointFrame = 0;
            const auto &view = players.views[waypointSlot];
            int &id = players.occupied[waypointSlot];
            id = match.navigation().correct(id,-1,view.feet,view.eye,match.environment().collision());
            waypointSlot = (waypointSlot+1)%players.count;
        }
    }
    return time;
}

void Session::effect(unsigned cue)
{
    if (gain>0 && !audio.event(cue,gain,match.local(),nullptr)) ++counters.missedCues;
}

static constexpr bool lineDue(bool fatal,uint32_t now,uint32_t previous)
{
    return fatal || now-previous>60;
}
static_assert(!lineDue(false,80,20) && lineDue(false,81,20) && lineDue(true,20,20));

void Session::guardCall(unsigned character,bool ordinary,Point position)
{
    if (!time.level || !gain) return;
    if (character==78 || character==79)
        audio.queueLine(character==78 ? 816 : 655,position,time.level);
    else if (character==49) effectAt(655,position);
    else if (ordinary) effectAt(188,position);
}

void Session::damageSound(unsigned character,bool fatal,int kind,Point position)
{
    if (kind==1) effectAt(207+(random.next()&3),position);
    if (character>=80 || !lineDue(fatal,time.level,lastPain)) return;
    lastPain=time.level;
    const auto &set=lines[character];
    const auto *list=fatal ? set.death : set.pain;
    unsigned count=0;
    while (count<(fatal ? 6u : 18u) && list[count]) ++count;
    if (!count) return;
    const unsigned cue=list[random.next()%count];
    if (gain>0) audio.queueLine(cue,position,time.level);
}

void Session::actorImpact(Point position)
{
    ++impacts.immediate;
    effectAt(404,position);
}

void Session::surfaceImpact(unsigned kind,Point position,unsigned family,unsigned draw)
{
    static_assert([] {
        Impact hit{{},121,15};
        for (unsigned i=1;i<15;++i) if (hit.due()) return false;
        return hit.due() && !hit.due();
    }());
    if (kind>=5) family=0;
    if (family) ++impacts.tagged;
    const unsigned cue=kind<=4 ? surfaceCue(family,draw) : 174+(draw&3);
    for (auto &hit:impacts.pending) if (!hit.ticks) {
        hit={position,cue,family ? 5u : kind<=4 ? 15u : 20u};
        ++impacts.queued;
        return;
    }
    ++impacts.dropped;
}

void Session::effectAt(unsigned cue,Point position,float range)
{
    if (gain>0 && !audio.event(cue,gain,match.local(),&position,range)) ++counters.missedCues;
}

void Session::countdownCue(unsigned cue)
{
    effect(cue);
}

void Session::event(const ItemEvent &item, void *context)
{
    auto &s = *static_cast<Session *>(context);
    switch (item.kind) {
    case ItemEvent::Landed: s.effectAt(item.sound,item.position); return;
    case ItemEvent::Taken: ++s.counters.taken; break;
    case ItemEvent::Returned: ++s.counters.returned; break;
    case ItemEvent::BagTaken: ++s.counters.carried; break;
    case ItemEvent::BagSecured: ++s.counters.secured; break;
    case ItemEvent::BagDelivered: ++s.counters.delivered; break;
    }
    if (item.sound) {
        if (item.kind==ItemEvent::Returned) s.effect(item.sound);
        else s.effectAt(item.sound,item.position);
    }
    s.listener(item,s.recipient);
}

bool Session::collect(const Collector *actors, unsigned actorCount)
{
    if (!active || !pending) return false;
    if (!time.elapsed) return true;
    const auto start=__builtin_ia32_rdtsc();
    const bool ok=match.tickItems(float(time.elapsed),time.level,actors,actorCount,random,event,this);
    const uint64_t elapsed=__builtin_ia32_rdtsc()-start;
    counters.collectionCycles+=elapsed;
    counters.peakCollectionCycles=std::max(counters.peakCollectionCycles,elapsed);
    return ok;
}

bool Session::submit(const Placement *objects,
                     unsigned count,
                     uint32_t clearColor, Display::GameOverlay overlay)
{
    if (!active || !pending || remaining) return false;
    pending = false;
    audio.listeners(match.local());
    counters.audio = audio.service();
    display.recordSimulation(time.level-frameStartTick,__builtin_ia32_rdtsc()-frameStartCycles,playingFrame);
    return match.render(display,objects,count,clearColor,display.nextFrame(),
                        time.level,overlay);
}
}
