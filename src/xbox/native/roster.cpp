#include "roster.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
namespace {
static_assert(Character::spawnTicks(0)==150 && Character::spawnTicks(5)==150 &&
              !Character::spawnTicks(6) && !Character::spawnTicks(7));
constexpr float radians = 0.017453292519943295f;
constexpr uint16_t movementClips[]{3,4,5,6,7,8,9,10,11,113,114,115,116,117,118,119,120,121};
float approach(float value, float target, float step)
{
    return value+std::clamp(target-value,-step,step);
}
// chrPropTick groups the movement clips in sets of eleven. Dual
// wield and bag carry each reserve the left hand for a distinct prop.
constexpr unsigned playerStance(bool armed,bool dual,bool bag,bool raised,unsigned flags)
{
    const bool rifle=flags&2;
    const unsigned occupied=bag ? 7 : dual ? 5 : 0;
    if (!armed) return bag ? 7 : 0;
    if (!occupied) return (rifle ? 3 : 1)+unsigned(raised);
    if (!raised && !(rifle && (flags&4))) return bag ? 7 : 0;
    return occupied+unsigned(bag)+unsigned(rifle);
}
static_assert(playerStance(true,false,false,true,2)==4 &&
              playerStance(true,true,false,true,0)==5 &&
              playerStance(true,true,false,false,6)==6 &&
              playerStance(false,false,true,false,0)==7 &&
              playerStance(true,false,true,true,0)==8 &&
              playerStance(true,false,true,true,2)==9);

unsigned stride(float forward, float right, bool crouching)
{
    const bool lateral = std::abs(right)>std::abs(forward);
    const float major = lateral ? right : forward;
    if (!major) return crouching ? 113 : 3;
    const bool fast = std::abs(major)>4;
    if (!crouching) return (fast ? 4 : 8)+(lateral ? 2 : 0)+(major<0);
    if (lateral) return fast ? (major>0 ? 119 : 118) : (major>0 ? 117 : 116);
    return (fast ? 114 : 120)+(major<0);
}
}

void Roster::end()
{
    if (!count) return;
    session.retireMusic();
    report();
    session.end();
    effects=Effects{};
    flying=0;
    destructions.reset();
    flights.reset();
    flightPoses.reset();
    count = 0;
}

// Both enemySetup and the first enemyTick visit every placed character.
// Only the second pass checks the difficulty mask after assigning speeds.
static unsigned inactiveBefore(Random &rng,const uint32_t (&mask)[4],unsigned &cursor,unsigned end)
{
    unsigned pairs=0;
    for (;cursor<end;++cursor) {
        if (!(mask[cursor/32]&(1u<<(cursor%32)))) continue;
        rng.next();
        rng.next();
        ++pairs;
    }
    return pairs;
}

bool Roster::start(const MatchSetup &setup, const SessionSound &sound, uint32_t seed,
                   ItemNotify listener, void *context, const ControlProfile *profiles,
                   const Participant *members, unsigned size, unsigned motionBudget)
{
    if (!members || !setup.players || setup.players>4 || size<setup.players || size>BodyPool::capacity ||
        setup.modelCount>65535-size || (setup.modelCount && !setup.models) ||
        setup.dynamic.instances>65535-size || setup.dynamic.links>65535-size ||
        setup.dynamic.joints>65535-32*size) return false;
    end();
    for (auto &player:playerStats) player={};
    for (auto &view:deathViews) view={};
    for (auto &seat:messages) for (auto &message:seat) message={};
    notices[0]=notices[1]=weaponNotices=ammoSwitches=0;
    deathTracks=deathSearches=deathLowTicks=deathNotices=respawnRequests=0;
    scenario=setup.scenario;
    challengeValue=0;
    hurryTick=0;
    if (scenario && (scenario->count!=size || setup.players!=1 ||
        setup.rules.mode!=scenario->mode || setup.number!=scenario->level)) return false;
    waves.reset();
    waveCount=wavePeak=missedSpawns=0;
    grenadeStarts=grenadeReleases=grenadeHidden=0;
    crateStarts=crateBursts=0;
    windowBursts=crouchBursts=coverAttempts=ducks=0;
    wallBursts=wallAttempts=0;
    entrances=returnsToCover=transformations=0;
    warnings=heardNear=heardRoom=0;
    for (auto &n:noise) n={};
    heardShot=sensedClose=sawPlayer=0;
    carrierPicks=nearestPicks=retargets=attackCalls=0;
    fixedCount=size;
    storySpawnPending=setup.rules.mode==7;
    storySpawnDraws=0;
    std::memcpy(inactiveSpeeds,setup.inactiveSpeeds,sizeof inactiveSpeeds);
    stand={};
    if (setup.rules.mode==6 && (size!=setup.players ||
        !stand.read(setup.number,scenario && setup.rules.challenge==26))) return false;
    if (setup.rules.mode==7 && !loadWaves(setup.number,setup.rules.difficulty)) return false;
    const unsigned capacity=size+(stand.header.sites ? LastStand::limit : waveCount ? 10 : 0);
    const unsigned modelSlots=2*(size+waveCount+stand.header.sites);
    if (capacity>BodyPool::capacity || setup.modelCount>65535-modelSlots ||
        setup.dynamic.instances>65535-capacity-corpseLimit-flightPieces ||
        setup.dynamic.links>65535-setup.players*(capacity+corpseLimit+flightPieces) ||
        setup.dynamic.joints>65535-32*capacity) return false;
    actors.reset();
    corpses.reset();
    bodiesCreated=shortFades=bodiesSkipped=0;
    openingSpawns=true;
    spawnFull=waitTicks=0;
    columnNegative=columnLeaks=0;
    meshCount=meshDrops=meshDraws=0;
    for (auto &v:turnFrames) v=0;
    for (auto &count:columnFrames) count=0;
    for (auto &v:arrivals) v=0;
    objects.reset();
    collectors.reset();
    static_assert(sizeof(Definition)==56);
    std::unique_ptr<Definition[]> table(new(std::nothrow) Definition[80]);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
        std::fopen("D:\\roster.xrc","rb"),std::fclose);
    struct Header { char magic[4]; uint32_t entries; } h;
    if (!file || !table || std::fread(&h,sizeof h,1,file.get())!=1 ||
        std::memcmp(h.magic,"XRC1",4) || h.entries!=80 ||
        std::fread(table.get(),sizeof(Definition),80,file.get())!=80) return false;
    file.reset();
    struct HeadModel { char name[48]; uint8_t normal,pad[3]; };
    static_assert(sizeof(HeadModel)==52);
    std::unique_ptr<HeadModel[]> headTable(new(std::nothrow) HeadModel[80]);
    file.reset(std::fopen("D:\\levels\\heads.xhd","rb"));
    if (!file || !headTable || std::fread(h.magic,4,1,file.get())!=1 ||
        std::memcmp(h.magic,"XHD1",4) || std::fread(headTable.get(),52,80,file.get())!=80 ||
        std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
    file.reset();
    file.reset(std::fopen("D:\\levels\\barrels.xbr","rb"));
    if (!file || std::fread(h.magic,4,1,file.get())!=1 || std::memcmp(h.magic,"XBR2",4) ||
        std::fread(carriedBarrel,sizeof carriedBarrel,1,file.get())!=1 ||
        std::fread(stanceFlags,sizeof stanceFlags,1,file.get())!=1 ||
        std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
    for (auto p:carriedBarrel)
        if (!(std::abs(p.x)<=2 && std::abs(p.y)<=2 && std::abs(p.z)<=2)) return false;
    file.reset();
    heads={};
    MatchSetup plan = setup;
    constexpr unsigned extraArt=sizeof(Hud::assets)/sizeof(*Hud::assets)+9+
                                sizeof(Effects::streakAssets)/sizeof(*Effects::streakAssets);
    if (setup.effectCount>65535-extraArt || (setup.effectCount && !setup.effects)) return false;
    std::unique_ptr<const char *[]> art(new(std::nothrow) const char *[setup.effectCount+extraArt]);
    if (!art) return false;
    if (setup.effectCount) std::copy_n(setup.effects,setup.effectCount,art.get());
    for (auto name : Hud::assets) if (name) art[plan.effectCount++] = name;
    art[plan.effectCount++]=Effects::asset;
    art[plan.effectCount++]=Effects::smokeAsset;
    art[plan.effectCount++]=Effects::starAsset;
    art[plan.effectCount++]=Effects::gunAsset;
    for (auto name:Effects::streakAssets) art[plan.effectCount++]=name;
    plan.effects = art.get();
    extraCapacity = setup.dynamic.instances;
    plan.dynamic.instances += capacity+corpseLimit+flightPieces;
    plan.dynamic.links += setup.players*(capacity+corpseLimit+flightPieces);
    plan.dynamic.joints += 32*capacity;
    std::unique_ptr<ModelRequest[]> models(new(std::nothrow) ModelRequest[setup.modelCount+modelSlots]);
    corpses.reset(new(std::nothrow) Corpse[corpseLimit]{});
    if (!corpses) return false;
    actors.reset(new(std::nothrow) Character[capacity]{});
    objects.reset(new(std::nothrow) Placement[plan.dynamic.instances]{});
    collectors.reset(new(std::nothrow) Collector[capacity]{});
    flightPoses.reset(new(std::nothrow) FlightPose[flightPieces]);
    flights.reset(new(std::nothrow) Flight[flightLimit]);
    if (!models || !actors || !objects || !collectors || !flightPoses || !flights) return false;
    if (setup.modelCount) std::copy_n(setup.models,setup.modelCount,models.get());
    plan.models = models.get();
    local = setup.players;
    bool sets[2]{},undeadActors=false;
    auto registerModel=[&](unsigned character,auto &a,unsigned original,bool npc=true) {
        if (character>=80) return false;
        if (npc && splitterAttackClass(original,setup.rules.mode,setup.rules.flags)) plan.splitterAttacks=true;
        if (npc && undeadAttackClass(original,setup.rules.mode,setup.rules.flags,stand.header.level))
            undeadActors=true;
        const auto &def = table[character];
        if (!def.name[0] || def.name[47] || def.female>1 || !(def.scale>0)) return false;
        sets[def.female] = true;
        a.clipOffset = def.female*220;
        a.scale = def.scale*(def.female ? 1.03999f : 1.f);
        unsigned index = 0;
        while (index<plan.modelCount && (models[index].room || !models[index].name ||
               std::strcmp(models[index].name,def.name))) ++index;
        if (index==plan.modelCount) models[plan.modelCount++] = {def.name,0};
        a.model = index;
        if (original>=80 || headTable[original].normal>1) return false;
        const char *head=headTable[character].name;
        if (head[47]) return false;
        a.headModel=~0u;
        if (npc && *head && (headTable[original].normal || (setup.rules.cheats&Rules::Detachable))) {
            unsigned id=0;
            while (id<plan.modelCount && (models[id].room || !models[id].name ||
                   std::strcmp(models[id].name,head))) ++id;
            if (id==plan.modelCount) models[plan.modelCount++]={head,0};
            a.headModel=id;
        }
        return true;
    };
    for (unsigned i=0; i<size; ++i) {
        const unsigned original=setup.rules.mode==7 && i>=local ?
                                members[i].post.character : members[i].character;
        if (!registerModel(members[i].character,actors[i],original,i>=local) || members[i].startingChoice>=33 ||
            !(members[i].runSpeed>0) || !(members[i].acceleration>0) || !(members[i].turnSpeed>0)) return false;
        actors[i].settings=members[i];
        if (i<local) {
            plan.local[i].team=members[i].team;
            models[actors[i].model].separateParts=true;
        }
    }
    unsigned chargeSlots=0;
    for (unsigned i=local;i<size;++i) chargeSlots+=actors[i].splitter(setup.rules);
    // Wave entries share the same ten recycling slots. Reserve geometry
    // for simultaneous casters only, regardless of reinforcement count.
    for (unsigned i=0;i<waveCount;++i) {
        auto &w=waves[i];
        const unsigned original=w.data.character;
        if (splitterAttackClass(original,setup.rules.mode,setup.rules.flags))
            chargeSlots=std::min(capacity-local,chargeSlots+w.data.simultaneous);
        w.original=original;
        w.data.character=setup.rules.enemyCharacter(original);
        w.data.choice=setup.rules.weaponChoice(w.data.choice);
        if (!registerModel(w.data.character,w,original)) return false;
        if (w.data.choice && spawnClass(original,7,setup.rules.flags,setup.number,true)<2)
            plan.storyDrops[w.data.choice]+=w.data.total;
        if (w.data.choice) plan.npcStarts|=1u<<(w.data.choice-1);
    }
    for (unsigned i=0;i<stand.header.sites;++i) {
        const auto &site=stand.sites[i];
        if (!registerModel(site.character,stand.models[i],site.character)) return false;
        if (splitterAttackClass(site.character,setup.rules.mode,setup.rules.flags))
            chargeSlots=capacity-local;
        if (site.choice) plan.npcStarts|=1u<<(site.choice-1);
    }
    uint16_t ids[456];
    unsigned n = 0;
    ids[n++] = 471;
    const bool defenseEffects=setup.rules.mode==6;
    // Particle groups 18 and 20 both reference texture 3.
    if (defenseEffects || plan.splitterAttacks) art[plan.effectCount++]=Effects::barrelAsset;
    art[plan.effectCount++]=Effects::radiusAsset;
    if (defenseEffects) art[plan.effectCount++]=Effects::baseStarAsset;
    if (plan.splitterAttacks) {
        art[plan.effectCount++]=Effects::handAsset;
        art[plan.effectCount++]=Effects::electricAsset;
        using S=SplitterMotion;
        for (auto id:{S::Run,S::LowRun,S::Bound,S::Walk,S::Rise,S::Scream,S::ShortScream,
                      S::Shoot,S::Stand,S::Lower,S::TurnLeft,S::TurnRight})
            ids[n++]=id;
    }
    for (unsigned set=0; set<2; ++set) {
        if (!sets[set]) continue;
        ids[n++]=set ? 503 : 465;
        // Both banks store ten eleven-clip stances per movement. NPCs
        // use only idle and forward travel unless sharing a local set.
        bool human=false;
        for (unsigned i=0;i<local;++i) human|=actors[i].clipOffset==220*set;
        for (unsigned stance=0;stance<10;++stance) for (unsigned id:movementClips) {
            const bool coverIdle=setup.rules.mode==7 && id==113;
            if (stance && !human && !coverIdle && id!=3 && id!=4 && id!=8) continue;
            ids[n++]=uint16_t(id+11*stance+220*set);
        }
        for (unsigned id=566; id<=585; ++id) ids[n++] = uint16_t(id+21*set);
    }
    if (undeadActors) {
        for (unsigned id : {516,517,519}) ids[n++]=uint16_t(id);
    }
    if (stand.header.level==8) {
        for (unsigned id : {513,514,515,518,526,527,529}) ids[n++]=uint16_t(id);
    }
    if (setup.rules.mode==7) {
        unsigned roles=0;
        for (unsigned i=local;i<size;++i) roles|=1u<<members[i].post.role;
        for (unsigned i=0;i<waveCount;++i) roles|=1u<<waves[i].data.role;
        auto addPair=[&](StoryPost::Role role,unsigned first) {
            if (!(roles&(1u<<role))) return;
            ids[n++]=uint16_t(first);
            ids[n++]=uint16_t(first+1);
        };
        plan.guardGrenades=(roles&(1u<<StoryPost::Crouch))!=0;
        if (plan.guardGrenades) ids[n++]=459;
        addPair(StoryPost::Crouch,477);
        addPair(StoryPost::Right,447);
        if (sets[0]) addPair(StoryPost::Left,608);
        if (sets[1]) addPair(StoryPost::Left,611);
        addPair(StoryPost::WallLeft,455);
        addPair(StoryPost::WallRight,457);
        addPair(StoryPost::Pillar,475);
    }
    if (!bank.open() || !bank.select(ids,n,motionBudget)) return false;
    for (unsigned i=0; i<n; ++i) {
        const auto *clip = bank.get(ids[i]);
        if (!clip || clip->bones!=18) return false;
    }
    for (unsigned i=0; i<size; ++i) {
        const auto choice = members[i].startingChoice;
        if (choice) {
            if (setup.rules.mode==7 && i>=local &&
                spawnClass(members[i].post.character,7,setup.rules.flags,setup.number,true)<2)
                ++plan.storyDrops[choice];
            auto &mask=i<local ? plan.playerStarts : plan.npcStarts;
            mask|=1u<<(choice-1);
        }
    }
    // playerRestart creates the local characters before lvLevelSetup
    // assigns pickup phases, ambient effects and spawn points.
    rules=setup.rules;
    session.sequence().seed(seed);
    for (unsigned i=0;i<local;++i) setSpawnSpeeds(i);
    if (!session.start(plan,sound,listener,context,profiles)) return false;
    auto &match = session.game();
    const auto &map = match.map();
    auto &world = match.environment();
    if (!world.reserveActors(capacity+corpseLimit)) { session.end(); return false; }
    if (plan.rules.glassChallenge() && !world.glassCount()) { session.end(); return false; }
    for (unsigned i=0;i<stand.header.sites;++i) {
        const auto *mesh=world.model(stand.models[i].model);
        if (stand.sites[i].waypoint>=map.waypointCount() || !mesh || !*mesh->shapeCount() ||
            !*mesh->rigCount() || mesh->jointCount>32) { session.end(); return false; }
    }
    for (unsigned i=0;i<waveCount;++i) {
        const auto &w=waves[i];
        const auto *mesh=world.model(w.model);
        const auto valid=[&](unsigned id) { return id==65535 || id<map.waypointCount(); };
        if (!mesh || !*mesh->rigCount() || !*mesh->shapeCount() || mesh->jointCount>32 ||
            !valid(w.data.trigger) || !valid(w.data.start) || !valid(w.data.watch)) {
            session.end();
            return false;
        }
    }
    if (!hudState.openGameplay(world.art(),map.bagIcon()) || !hudState.openGlows(map.number(),world,setup.map) ||
        !effects.open(world,setup.players,chargeSlots,defenseEffects)) {
        session.end();
        return false;
    }
    destroyed=0;
    const auto targets=session.game().damageTargets();
    destructions.reset(targets ? new(std::nothrow) Destruction[targets]{} : nullptr);
    if (targets && !destructions) { session.end(); return false; }
    objective = {};
    objective.deadline = setup.timeLimitTicks;
    standings = {};
    actions = {};
    aimPair=0;
    // bgLineTest starts with FLT_MAX squared distance. Use a finite
    // segment spanning the level to keep native intersection math stable.
    Point lo{},hi{};
    for (unsigned id=1;id<=world.graph().size();++id) {
        const auto &room=world.graph().get(id);
        lo={std::min(lo.x,room.lower.x),std::min(lo.y,room.lower.y),std::min(lo.z,room.lower.z)};
        hi={std::max(hi.x,room.upper.x),std::max(hi.y,room.upper.y),std::max(hi.z,room.upper.z)};
    }
    const float dx=hi.x-lo.x,dy=hi.y-lo.y,dz=hi.z-lo.z;
    sightReach=std::max(1000.f,std::sqrt(dx*dx+dy*dy+dz*dz)+Body::height*2);
    coopCursor=coopPhase=coopChecks=coopSwitches=sentryRequests=0;
    coopObserver=sleeperObserver=~0u;
    sleeperCursor=wakeViews=wakeRays=sleepChecks=sleepReturns=0;
    foreground = {};
    cases = {};
    bursts.reset(new(std::nothrow) BurstTick[burstHistory]{});
    if (!bursts) { session.end(); return false; }
    burstCursor=0;
    flying = 0;
    standings.scoreLimit = setup.scoreLimit;
    standings.remainingTicks = setup.timeLimitTicks;
    if (setup.rules.mode==4) {
        for (unsigned i=local; i<size; ++i) {
            if (members[i].team!=1) continue;
            objective.escort = i;
            break;
        }
        if (objective.escort==~0u || !map.escortCount()) { session.end(); return false; }
    }
    if (!session.reserveRoster(capacity)) { session.end(); return false; }
    effects.startVents(map);
    int occupied[BodyPool::capacity];
    unsigned ordinal=0,filtered=0;
    for (unsigned i=0; i<size; ++i) {
        if (rules.mode==7 && i>=local)
            filtered+=inactiveBefore(session.sequence(),inactiveSpeeds,ordinal,members[i].post.ordinal);
        if (i>=local) setSpawnSpeeds(i);
        auto &a = actors[i];
        const Mesh *mesh = world.model(a.model);
        if (!mesh || !*mesh->rigCount() || !*mesh->shapeCount() || mesh->jointCount>32)
            { session.end(); return false; }
        PlayerStart start{};
        if (i<local) {
            start.view = match.local().views[i];
            start.waypoint = match.local().occupied[i];
        } else {
            if (setup.rules.mode==7) {
                a.startPost();
                const auto &post=members[i].post;
                if (post.trigger!=65535 && post.trigger>=map.waypointCount()) { session.end(); return false; }
                for (unsigned k=0;k<post.length;++k)
                    if (post.route[k]>=map.waypointCount()) { session.end(); return false; }
            }
            const int ref = members[i].startReference;
            const int spot = i==objective.escort ? int(map.escortPoint(0)) :
                ref>=0 ? map.lookup(unsigned(ref)) :
                map.choose({i,members[i].team,true},occupied,i,session.sequence());
            if (!map.playerStart(world,spot,1.8f,0.1f,start)) { session.end(); return false; }
        }
        occupied[i] = start.waypoint;
        equipStart(i);
        a.protectionTicks=a.spawnTicks(setup.rules.mode);
        a.feet = start.view.feet;
        a.yaw = start.view.yaw;
        a.room = uint16_t(start.view.room);
        a.pose.current = {bank.get(a.initialMotion(setup.rules,i>=local)),0,a.scale};
        a.pose.consumeTravel = true;
        if (i>=local && !session.spawnBody(i,a.feet)) { session.end(); return false; }
        collectors[i] = {a.feet,&equipment(i),true,false,members[i].team};
    }
    if (rules.mode==7) {
        filtered+=inactiveBefore(session.sequence(),inactiveSpeeds,ordinal,128);
        char line[112];
        const int n=std::snprintf(line,sizeof line,
            "[TS:storySetup] activePosts=%u inactiveRollPairs=%u draws=%u\n",
            size-local,filtered,session.sequence().draws());
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    session.trackBodies();
    count = size;
    rankRound();
    botSkillTotal=0;
    for (unsigned i=local;i<count;++i) {
        botSkillTotal+=std::min(actors[i].settings.skill,4u);
        if (!storySpawnPending) rollBotSkill(i);
    }
    time = {};
    roundEndTick=0;
    report();
    return true;
}

// chrRespawn assigns independent run and walk limits once per life.
// The turn limit is degrees per tick. Player movement uses its own controls.
namespace {
struct SpawnSpeeds { float run, walk, turn; };
constexpr SpawnSpeeds spawnSpeeds(unsigned kind,float run,float walk)
{
    if (kind==1) return {2+run,1+.75f*walk,3.5f};
    if (kind==2) return {8,3,6.5f};
    if (kind==3) return {8,4,10};
    return {8-2*run,4-walk,8};
}
static_assert(spawnSpeeds(0,.75f,.25f).run==6.5f && spawnSpeeds(0,.75f,.25f).walk==3.75f &&
              spawnSpeeds(1,.25f,.5f).run==2.25f && spawnSpeeds(1,.25f,.5f).walk==1.375f &&
              spawnSpeeds(1,0,0).turn==3.5f && spawnSpeeds(2,1,1).walk==3 &&
              spawnSpeeds(2,0,0).turn==6.5f && spawnSpeeds(3,1,1).turn==10);
}

void Roster::setSpawnSpeeds(unsigned slot)
{
    auto &p=actors[slot].settings;
    const unsigned id=rules.mode==7 && slot>=local ? p.post.character : p.character;
    const unsigned kind=spawnClass(id,rules.mode,rules.flags,stand.header.level,slot>=local);
    float run=0,walk=0;
    if (kind<2) {
        auto &random=session.sequence();
        run=float(random.next())*0x1p-32f;
        walk=float(random.next())*0x1p-32f;
    }
    const auto limits=spawnSpeeds(kind,run,walk);
    p.runSpeed=limits.run;
    p.walkSpeed=limits.walk;
    p.turnSpeed=limits.turn;
}

static constexpr float storySkill(unsigned difficulty,float roll)
{
    return (2.f-float(difficulty)+roll)*.2f;
}
static_assert(storySkill(0,0)==.4f && storySkill(0,1)==.6f &&
              storySkill(1,.5f)==.3f && storySkill(2,0)==0 && storySkill(2,1)==.2f);

void Roster::spawnStoryPosts()
{
    // Keep this after the opening recording checkpoint. State 0x20
    // dispatches spawn instead of the post's normal movement decision.
    auto &rng=session.sequence();
    const unsigned before=rng.draws();
    unsigned ordinal=0;
    for (unsigned i=local;i<fixedCount;++i) {
        inactiveBefore(rng,inactiveSpeeds,ordinal,actors[i].settings.post.ordinal);
        setSpawnSpeeds(i);
        rollBotSkill(i);
    }
    inactiveBefore(rng,inactiveSpeeds,ordinal,128);
    storySpawnDraws=rng.draws()-before;
    storySpawnPending=false;
}

void Roster::rollBotSkill(unsigned slot)
{
    auto &a=actors[slot];
    if (!a.settings.autonomous) return;
    // spawn uses the same per-life roll for recovery and aim dispersion.
    const float roll=float(session.sequence().next())*0x1p-32f;
    if (rules.mode==7) {
        a.recoveryThreshold=storySkill(rules.difficulty,roll);
        return;
    }
    a.recoveryThreshold=(4-std::min(a.settings.skill,4u)+roll+.01f)*.2f;
}

void Roster::report() const
{
    unsigned blocked = 0, contacts = 0, stopped = 0, choices = 0, failures = 0;
    unsigned hits = 0, absorbed = 0, friendly = 0, protectedHits = 0, deaths = 0, returns = 0;
    for (unsigned i=0; i<count; ++i) {
        hits += actors[i].hits;
        absorbed += actors[i].absorbedHits;
        friendly += actors[i].blockedHits;
        protectedHits += actors[i].protectedHits;
        deaths += actors[i].deaths;
        returns += actors[i].respawns;
        if (i<local) continue;
        blocked += actors[i].blockedRoutes;
        contacts += actors[i].contacts;
        choices += actors[i].choices;
        failures += actors[i].routeFailures;
        stopped = std::max(stopped,actors[i].stationaryTicks);
    }
    char line[320];
    const int n = std::snprintf(line,sizeof line,
        "[TS:roster] levelTicks=%u participants=%u local=%u randomDraws=%u motionBytes=%u "
        "unreachable=%u contacts=%u stationaryTicks=%u choices=%u reroutes=%u\n",time.level,count,local,
        session.sequence().draws(),bank.residentBytes(),blocked,contacts,stopped,choices,failures);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    const auto &scenery=session.game().environment();
    const int assistBytes=std::snprintf(line,sizeof line,
        "[TS:autoAim] sightChecks=%u blocked=%u trackingTicks=%u shots=%u manualSightShots=%u sightViews=%u candidates=%u rejectedOnRefresh=%u\n",
        actions.aimChecks,actions.aimBlocks,actions.aimTicks,actions.assistedShots,
        actions.manualSightShots,hudState.sightViews,actions.aimCandidates,actions.aimRejected);
    if (assistBytes>0 && unsigned(assistBytes)<sizeof line) xboxLogWrite(line,unsigned(assistBytes));
    const int headLog=std::snprintf(line,sizeof line,
        "[TS:heads] spawned=%u live=%u evicted=%u bounces=%u placements=%u\n",
        heads.spawned,heads.count,heads.evicted,heads.bounces,heads.draws);
    if (headLog>0 && unsigned(headLog)<sizeof line) xboxLogWrite(line,unsigned(headLog));
    const auto &marks=scenery.decalReport();
    const int decals=std::snprintf(line,sizeof line,
        "[TS:decals] contacts=%u missed=%u candidates=%u fragments=%u replaced=%u packets=%u replays=%u culled=%u\n",
        marks.contacts,marks.missed,marks.candidates,marks.fragments,marks.replaced,marks.packets,marks.replays,marks.culled);
    if (decals>0 && unsigned(decals)<sizeof line) xboxLogWrite(line,unsigned(decals));
    if (rules.cheats&Rules::Paintball) {
        const int paint=std::snprintf(line,sizeof line,"[TS:paint] surfaces=%u glass=%u\n",
                                      marks.paintSurfaces,marks.paintGlass);
        if (paint>0 && unsigned(paint)<sizeof line) xboxLogWrite(line,unsigned(paint));
    }
    if (scenery.glassCount()) {
        const int holes=std::snprintf(line,sizeof line,
            "[TS:glassMarks] added=%u full=%u clippedAway=%u faded=%u evicted=%u\n",
            marks.glassAdded,marks.glassFull,marks.glassMissed,marks.glassFaded,marks.glassEvicted);
        if (holes>0 && unsigned(holes)<sizeof line) xboxLogWrite(line,unsigned(holes));
        const int glass=std::snprintf(line,sizeof line,
            "[TS:glass] panes=%u intact=%u breaks=%u crossings=%u restored=%u levelTicks=%u queries=%u candidates=%u\n",
            scenery.glassCount(),scenery.glassLeft(),scenery.glassBreaks(),scenery.glassCrossings(),
            scenery.glassBreaks()-(scenery.glassCount()-scenery.glassLeft()),time.level,
            scenery.glassQueries(),scenery.glassCandidates());
        if (glass>0 && unsigned(glass)<sizeof line) xboxLogWrite(line,unsigned(glass));
    }
    if (session.game().damageTargets()) {
        const auto &scenery=session.game();
        unsigned shells[3]{};
        for (unsigned i=0;i<scenery.damageTargets();++i)
            if (scenery.crateTarget(i)) ++shells[scenery.crateStage(i)-1];
        if (shells[0] || shells[1] || shells[2]) {
            const int n=std::snprintf(line,sizeof line,
                "[TS:crates] intact=%u damaged=%u broken=%u ticks=%u\n",
                shells[0],shells[1],shells[2],time.level);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
        }
        const auto &game=session.game();
        const auto &debris=effects.stats;
        const int damage=std::snprintf(line,sizeof line,
            "[TS:scenery] targets=%u barrelsLeft=%u levelTicks=%u destroyed=%u sceneryPulses=%u "
            "debrisGroups=%u sprites=%u views=%u bounces=%u gunsDestroyed=%u\n",
            game.damageTargets(),game.barrelsLeft(),time.level,destroyed,actions.sceneryPulses,
            debris.debrisGroups,debris.debrisSprites,debris.debrisViews,debris.debrisBounces,actions.gunsDestroyed);
        if (damage>0 && unsigned(damage)<sizeof line) xboxLogWrite(line,unsigned(damage));
    }
    if (rules.mode==7 && count) {
        const int init=std::snprintf(line,sizeof line,
            "[TS:storySpawn] posts=%u draws=%u pending=%u difficulty=%u\n",
            fixedCount-local,storySpawnDraws,unsigned(storySpawnPending),rules.difficulty);
        if (init>0 && unsigned(init)<sizeof line) xboxLogWrite(line,unsigned(init));
        // Bit positions are the original placement numbers, stable across difficulties.
        uint32_t present[4]{}, routes[4]{}, triggers[4]{}, alerted[4]{};
        for (unsigned i=local;i<fixedCount;++i) {
            const auto &a=actors[i];
            const unsigned id=a.settings.post.ordinal, word=id/32;
            if (word>=4) continue;
            const uint32_t bit=1u<<(id%32);
            present[word]|=bit;
            if (a.patrolled) routes[word]|=bit;
            if (a.triggered) triggers[word]|=bit;
            if (a.alerted) alerted[word]|=bit;
        }
        for (unsigned i=0;i<4;++i) if (present[i]) {
            int len=std::snprintf(line,sizeof line,
                "[TS:cast] difficulty=%u first=%u present=%08x patrol=%08x trigger=%08x alert=%08x\n",
                rules.difficulty,i*32,present[i],routes[i],triggers[i],alerted[i]);
            if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        }
        unsigned activated=0,spawns=0;
        for (unsigned i=0;i<waveCount;++i) {
            activated+=waves[i].activated;
            spawns+=waves[i].spawned;
        }
        int len=std::snprintf(line,sizeof line,
            "[TS:waves] groups=%u triggered=%u spawns=%u peak=%u missed=%u\n",
            waveCount,activated,spawns,wavePeak,missedSpawns);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:storyMotion] entrances=%u returns=%u transformations=%u wallBursts=%u wallAttempts=%u\n",
            entrances,returnsToCover,transformations,wallBursts,wallAttempts);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:grenades] starts=%u releases=%u hidden=%u\n",
            grenadeStarts,grenadeReleases,grenadeHidden);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:cover] windowBursts=%u crouchBursts=%u attempts=%u ducks=%u crates=%u crateBursts=%u\n",
            windowBursts,crouchBursts,coverAttempts,ducks,crateStarts,crateBursts);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:storyAlert] broadcasts=%u near=%u room=%u\n",warnings,heardNear,heardRoom);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:storyTarget] carrier=%u nearest=%u redirects=%u attackCalls=%u "
            "coopChecks=%u coopSwitches=%u sentryRequests=%u\n",
            carrierPicks,nearestPicks,retargets,attackCalls,coopChecks,coopSwitches,sentryRequests);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:dormant] checks=%u viewWake=%u rayWake=%u returns=%u\n",
            sleepChecks,wakeViews,wakeRays,sleepReturns);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
        len=std::snprintf(line,sizeof line,
            "[TS:storyWake] sight=%u projectile=%u close=%u\n",sawPlayer,heardShot,sensedClose);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
    }
    const int lives = std::snprintf(line,sizeof line,
        "[TS:lives] hits=%u armourOnly=%u friendlyBlocked=%u protectedHits=%u deaths=%u respawns=%u\n",
        hits,absorbed,friendly,protectedHits,deaths,returns);
    if (lives>0 && unsigned(lives)<sizeof line) xboxLogWrite(line,unsigned(lives));
    const int messageLength=std::snprintf(line,sizeof line,
        "[TS:messages] fixed=%u sliding=%u weaponNotices=%u ammoSwitches=%u\n",
        notices[0],notices[1],weaponNotices,ammoSwitches);
    if (messageLength>0 && unsigned(messageLength)<sizeof line) xboxLogWrite(line,unsigned(messageLength));
    const int deathLength=std::snprintf(line,sizeof line,
        "[TS:death] trackingTicks=%u searches=%u lowEyeTicks=%u messages=%u respawnRequests=%u corpses=%u shortFades=%u poolFull=%u\n",
        deathTracks,deathSearches,deathLowTicks,deathNotices,respawnRequests,bodiesCreated,shortFades,bodiesSkipped);
    if (deathLength>0 && unsigned(deathLength)<sizeof line) xboxLogWrite(line,unsigned(deathLength));
    const int spawnLength=std::snprintf(line,sizeof line,
        "[TS:spawn] styles=%u,%u,%u,%u,%u botWaitTicks=%u poolFull=%u meshes=%u placed=%u dropped=%u rampFrames=%u,%u,%u shellBlastRing=%u,%u,%u\n",
        arrivals[0],arrivals[1],arrivals[2],arrivals[3],arrivals[4],waitTicks,spawnFull,
        meshCount,meshDraws,meshDrops,columnFrames[0],columnFrames[1],columnFrames[2],
        turnFrames[0],turnFrames[1],turnFrames[2]);
    if (spawnLength>0 && unsigned(spawnLength)<sizeof line) xboxLogWrite(line,unsigned(spawnLength));
    if (columnNegative) {
        const int n=std::snprintf(line,sizeof line,
            "[TS:column] negativeBottom=%u nonzeroAlpha=%u\n",columnNegative,columnLeaks);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    const int actionLength = std::snprintf(line,sizeof line,
        "[TS:actions] emitted=%u peak=%u poolFull=%u stopped=%u expired=%u "
        "specialRequests=%u reloads=%u cycles=%u breakActions=%u completed=%u leftShots=%u leftReloads=%u\n",actions.emitted,actions.peak,actions.exhausted,
        actions.stopped,actions.expired,actions.specialRequests,actions.reloads,
        actions.cycles,actions.breakActions,actions.completedReloads,actions.leftShots,actions.leftReloads);
    if (actionLength>0 && unsigned(actionLength)<sizeof line) xboxLogWrite(line,unsigned(actionLength));
    if (rules.mode==7) {
        const int n=std::snprintf(line,sizeof line,
            "[TS:storyDamage] difficulty=%u hits=%u rawMilli=%u preArmourMilli=%u\n",
            unsigned(rules.difficulty),actions.storyHits,unsigned(actions.storyRaw*1000),
            unsigned(actions.storyScaled*1000));
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    const int feedbackLength=std::snprintf(line,sizeof line,
        "[TS:damageResponse] rawImpactChanges=%u easyUndeadFinishes=%u pairedMotorTicks=%u\n",
        actions.rawImpactChanges,actions.easyUndeadFinishes,actions.pairedMotorTicks);
    if (feedbackLength>0 && unsigned(feedbackLength)<sizeof line)
        xboxLogWrite(line,unsigned(feedbackLength));
    const auto &st=actions.stances;
    const int poseLength=std::snprintf(line,sizeof line,
        "[TS:stance] ticks=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u muzzle=%u posed=%u low=%u alignmentWait=%u planted=%u chest=%u\n",
        st[0],st[1],st[2],st[3],st[4],st[5],st[6],st[7],st[8],st[9],
        actions.muzzleShots,actions.posedTargets,actions.lowTargets,actions.alignmentWait,
        actions.plantedShots,actions.chestShots);
    if (poseLength>0 && unsigned(poseLength)<sizeof line) xboxLogWrite(line,unsigned(poseLength));
    const int rangeLength=std::snprintf(line,sizeof line,
        "[TS:attackRange] stops=%u held=%u sightLost=%u beyondRange=%u\n",
        actions.rangeStops,actions.rangeHolds,actions.rangeLost,actions.rangeDepartures);
    if (rangeLength>0 && unsigned(rangeLength)<sizeof line) xboxLogWrite(line,unsigned(rangeLength));
    const int hiddenLength=std::snprintf(line,sizeof line,
        "[TS:offscreen] skillTotal=%u volleys=%u contacts=%u accepted=%u storySkips=%u reactionSamples=%u objectWaits=%u reactionResets=%u obscured=%u obscuredResets=%u\n",
        botSkillTotal,actions.hiddenVolleys,actions.hiddenContacts,actions.hiddenAccepted,actions.hiddenStorySkips,
        actions.reactionSamples,actions.objectWaits,actions.reactionResets,actions.obscuredUpdates,actions.obscuredResets);
    if (hiddenLength>0 && unsigned(hiddenLength)<sizeof line) xboxLogWrite(line,unsigned(hiddenLength));
    const int volleyLength=std::snprintf(line,sizeof line,
        "[TS:npcFire] volleys=%u emitted=%u shotgunPellets=%u splitterShots=%u poseWait=%u leftAttempts=%u pairedAttempts=%u splitterCasts=%u splitterReleases=%u specialPoseWait=%u undeadStops=%u blendWait=%u bearingWait=%u\n",
        actions.npcVolleys,actions.npcProjectiles,actions.npcPellets,actions.splitterShots,
        actions.poseWait,actions.leftAttempts,actions.pairedAttempts,actions.splitterCasts,actions.splitterReleases,
        actions.specialPoseWait,actions.undeadStops,actions.blendWait,actions.bearingWait);
    if (volleyLength>0 && unsigned(volleyLength)<sizeof line) xboxLogWrite(line,unsigned(volleyLength));
    if (actions.lowRuns || actions.bounds || actions.rises || actions.splitterCasts || actions.idleVocals || actions.turns) {
        const int motion=std::snprintf(line,sizeof line,
            "[TS:splitterMotion] lowRuns=%u bounds=%u rises=%u screams=%u "
            "idleVocals=%u turns=%u handFrames=%u radiusFrames=%u particles=%u particleViews=%u\n",
            actions.lowRuns,actions.bounds,actions.rises,actions.screams,
            actions.idleVocals,actions.turns,actions.handFrames,actions.radiusFrames,
            effects.stats.chargeEmitted,effects.stats.chargeViews);
        if (motion>0 && unsigned(motion)<sizeof line) xboxLogWrite(line,unsigned(motion));
    }
    const int reflectionLength=std::snprintf(line,sizeof line,
        "[TS:ricochet] lines=%u pulses=%u glassDisabled=%u\n",
        actions.reflectedLines,actions.reflectedPulses,actions.glassStops);
    if (reflectionLength>0 && unsigned(reflectionLength)<sizeof line) xboxLogWrite(line,unsigned(reflectionLength));
    const int reloadLength=std::snprintf(line,sizeof line,
        "[TS:reload] manual=%u idle=%u press=%u heldDryWithReserve=%u mechanism=%u,%u leverReturns=%u reserveClicks=%u\n",
        actions.manualRefills,actions.idleRefills,actions.pressRefills,actions.heldDry,
        actions.mechanismResets[0],actions.mechanismResets[1],actions.leverReturns,actions.reserveClicks);
    if (reloadLength>0 && unsigned(reloadLength)<sizeof line) xboxLogWrite(line,unsigned(reloadLength));
    const int recoilLength=std::snprintf(line,sizeof line,
        "[TS:recoil] rightKickMilli=%u leftKickMilli=%u rightLiftMilliDeg=%u leftLiftMilliDeg=%u swings=%u,%u playerAttempts=%u,%u pairedWaits=%u deferredSlides=%u,%u driftXMicro=%u,%u driftYMicro=%u,%u\n",
        unsigned(foreground.peakKick[0]*1000+.5f),unsigned(foreground.peakKick[1]*1000+.5f),
        unsigned(foreground.peakLift[0]*1000+.5f),unsigned(foreground.peakLift[1]*1000+.5f),
        foreground.swings[0],foreground.swings[1],
        actions.playerAttempts[0],actions.playerAttempts[1],actions.pairedWaits,
        foreground.deferredSlides[0],foreground.deferredSlides[1],
        unsigned(foreground.peakDriftX[0]*1e6f+.5f),unsigned(foreground.peakDriftX[1]*1e6f+.5f),
        unsigned(foreground.peakDriftY[0]*1e6f+.5f),unsigned(foreground.peakDriftY[1]*1e6f+.5f));
    if (recoilLength>0 && unsigned(recoilLength)<sizeof line) xboxLogWrite(line,unsigned(recoilLength));
    const int originLength=std::snprintf(line,sizeof line,
        "[TS:origin] right=%u left=%u obstructed=%u\n",
        foreground.launches[0],foreground.launches[1],foreground.obstructed);
    if (originLength>0 && unsigned(originLength)<sizeof line) xboxLogWrite(line,unsigned(originLength));
    const int fuseLength=std::snprintf(line,sizeof line,
        "[TS:fuse] primed=%u released=%u expiredInHand=%u alternate=%u\n",
        foreground.primed,foreground.released,foreground.expired,foreground.quick);
    if (fuseLength>0 && unsigned(fuseLength)<sizeof line) xboxLogWrite(line,unsigned(fuseLength));
    const int muzzleLength=std::snprintf(line,sizeof line,
        "[TS:muzzle] opaque=%u alpha=%u rotated=%u hiddenChambers=%u skippedPulses=%u consecutiveHands=%u\n",
        foreground.opaqueFlashes,foreground.alphaFlashes,foreground.rotatedFlashes,foreground.drumHidden,
        foreground.skippedMuzzles,foreground.repeatedHands);
    if (muzzleLength>0 && unsigned(muzzleLength)<sizeof line) xboxLogWrite(line,unsigned(muzzleLength));
    const int sightLength=std::snprintf(line,sizeof line,
        "[TS:sight] manualRays=%u actors=%u bases=%u surfaces=%u misses=%u\n",
        actions.sightRays,actions.sightActors,actions.sightBases,actions.sightSurfaces,actions.sightMisses);
    if (sightLength>0 && unsigned(sightLength)<sizeof line) xboxLogWrite(line,unsigned(sightLength));
    const int sightSeats=std::snprintf(line,sizeof line,
        "[TS:sightSeats] ticks=%u,%u,%u,%u releases=%u,%u,%u,%u reach=%u beyondCamera=%u\n",
        actions.sightTicks[0],actions.sightTicks[1],actions.sightTicks[2],actions.sightTicks[3],
        actions.sightHands[0],actions.sightHands[1],actions.sightHands[2],actions.sightHands[3],
        unsigned(sightReach),actions.sightBeyondCamera);
    if (sightSeats>0 && unsigned(sightSeats)<sizeof line) xboxLogWrite(line,unsigned(sightSeats));
    const int sightLife=std::snprintf(line,sizeof line,
        "[TS:sightLife] deaths=%u views=%u lastDeath=%u lastView=%u right=%u left=%u respawns=%u\n",
        actions.sightDeaths,actions.deathSightViews,actions.lastSightDeath,actions.lastDeathSightView,
        actions.sightRightShots,actions.sightLeftShots,actions.localRespawns);
    if (sightLife>0 && unsigned(sightLife)<sizeof line) xboxLogWrite(line,unsigned(sightLife));
    const int zoomLength=std::snprintf(line,sizeof line,
        "[TS:zoom] hiddenViews=%u,%u,%u,%u hiddenShotViews=%u\n",
        foreground.zoomHidden[0],foreground.zoomHidden[1],foreground.zoomHidden[2],
        foreground.zoomHidden[3],foreground.zoomPulses);
    if (zoomLength>0 && unsigned(zoomLength)<sizeof line) xboxLogWrite(line,unsigned(zoomLength));
    const int timingLength=std::snprintf(line,sizeof line,
        "[TS:windup] started=%u right=%u left=%u late=%u\n",
        actions.windups,actions.windupShots[0],actions.windupShots[1],actions.lateShots);
    if (timingLength>0 && unsigned(timingLength)<sizeof line) xboxLogWrite(line,unsigned(timingLength));
    const int cycleLength=std::snprintf(line,sizeof line,
        "[TS:selection] inputs=%u bagChanges=%u restrictedChanges=%u\n",
        actions.cycleInputs,actions.bagChoices,actions.restrictedChoices);
    if (cycleLength>0 && unsigned(cycleLength)<sizeof line) xboxLogWrite(line,unsigned(cycleLength));
    const int switchLength=std::snprintf(line,sizeof line,
        "[TS:draw] lowered=%u raised=%u triggerDuringChange=%u staggeredTicks=%u mixedTicks=%u bagLower=%u stows=%u redraws=%u\n",
        actions.lowered,actions.raised,actions.triggerDuringChange,actions.staggeredTicks,actions.mixedTicks,
        actions.bagLower,actions.stows,actions.redraws);
    if (switchLength>0 && unsigned(switchLength)<sizeof line) xboxLogWrite(line,unsigned(switchLength));
    const int burstsLength=std::snprintf(line,sizeof line,
        "[TS:bursts] started=%u rebounds=%u pulses=%u affected=%u obstructed=%u outerContacts=%u "
        "chainBursts=%u chainReleased=%u chainBlocked=%u\n",
        actions.bursts,actions.rebounds,actions.pulses,actions.affected,actions.obstructed,
        actions.outerContacts,actions.chainBursts,actions.chainReleased,actions.chainBlocked);
    if (burstsLength>0 && unsigned(burstsLength)<sizeof line) xboxLogWrite(line,unsigned(burstsLength));
    const int broad = std::snprintf(line,sizeof line,
        "[TS:contactIndex] queries=%u rosterSlots=%u spatialCandidates=%u\n",
        actions.bodyQueries,actions.bodySlots,actions.bodyCandidates);
    if (broad>0 && unsigned(broad)<sizeof line) xboxLogWrite(line,unsigned(broad));
    for (unsigned i=0;i<local;++i) {
        const auto &s=actors[i].stats;
        const int stats=std::snprintf(line,sizeof line,
            "[TS:stats] player=%u shots=%u contacts=%u head=%u life=%u three=%u spree=%u favorite=%u fallenHits=%u\n",
            i+1,s.fired,s.connected,s.head,s.bestLife,s.bestThree,s.bestSpree,playerStats[i].favorite(),s.fallenHits);
        if (stats>0 && unsigned(stats)<sizeof line) xboxLogWrite(line,unsigned(stats));
    }
    const int melee=std::snprintf(line,sizeof line,
        "[TS:punch] swings=%u hits=%u\n",actions.punches,actions.punchHits);
    if (melee>0 && unsigned(melee)<sizeof line) xboxLogWrite(line,unsigned(melee));
    const int traces = std::snprintf(line,sizeof line,
        "[TS:contacts] candidates=%u sampled=%u reused=%u parts=%u triangles=%u hits=%u hitReactions=%u\n",
        actions.candidates,actions.samples,actions.reused,actions.parts,actions.triangles,actions.contacts,actions.reactions);
    if (traces>0 && unsigned(traces)<sizeof line) xboxLogWrite(line,unsigned(traces));
    const int topology=std::snprintf(line,sizeof line,
        "[TS:contactGeometry] blocks=%u posedPoints=%u corners=%u\n",
        actions.contactBlocks,actions.contactPoints,3u*actions.triangles);
    if (topology>0 && unsigned(topology)<sizeof line) xboxLogWrite(line,unsigned(topology));
    const int ui = std::snprintf(line,sizeof line,
        "[TS:hud] views=%u quads=%u batches=%u glyphs=%u textWords=%u frames=%u "
        "radarSources=%u radarDots=%u preparedLabelDraws=%u labelReplays=%u scaledLabels=%u\n",
        hudState.views,hudState.quads,hudState.batches,hudState.glyphs,hudState.textWords,
        hudState.frames,hudState.radarSources,hudState.radarDots,hudState.sharedLabels,hudState.labelReplays,hudState.scaledLabels);
    if (ui>0 && unsigned(ui)<sizeof line) xboxLogWrite(line,unsigned(ui));
    const int lamps=std::snprintf(line,sizeof line,
        "[TS:glows] views=%u flickerRolls=%u dips=%u actorBlocks=%u seats=%u,%u,%u,%u\n",
        hudState.glowViews,hudState.glowRolls,hudState.glowDips,hudState.glowOccluded,
        hudState.glowSeats[0],hudState.glowSeats[1],hudState.glowSeats[2],hudState.glowSeats[3]);
    if (lamps>0 && unsigned(lamps)<sizeof line) xboxLogWrite(line,unsigned(lamps));
    const int plans=std::snprintf(line,sizeof line,
        "[TS:hudPlans] elements=%u numericLayouts=%u sharedNumbers=%u retainedNumbers=%u bagViews=%u painViews=%u gameplayBytes=%u\n",
        hudState.plannedElements,hudState.readoutLayouts,hudState.sharedReadouts,
        hudState.retainedReadouts,hudState.bagViews,hudState.painViews,unsigned(sizeof(Hud::Gameplay)));
    if (plans>0 && unsigned(plans)<sizeof line) xboxLogWrite(line,unsigned(plans));
    const int radar=std::snprintf(line,sizeof line,
        "[TS:radar] markerBatches=%u edgeDots=%u objectiveDots=%u carrierSources=%u\n",
        hudState.radarBatches,hudState.radarEdge,hudState.radarObjectives,hudState.radarCarriers);
    if (radar>0 && unsigned(radar)<sizeof line) xboxLogWrite(line,unsigned(radar));
    const int casing=std::snprintf(line,sizeof line,
        "[TS:cases] spawned=%u recycled=%u bounces=%u placements=%u active=%u\n",
        cases.spawned,cases.recycled,cases.bounces,cases.placements,cases.count);
    if (casing>0 && unsigned(casing)<sizeof line) xboxLogWrite(line,unsigned(casing));
    const int shells=std::snprintf(line,sizeof line,
        "[TS:shells] ejected=%u inserted=%u draws=%u dryClicks=%u\n",
        foreground.ejected,foreground.inserted,foreground.shellDraws,foreground.dryClicks);
    if (shells>0 && unsigned(shells)<sizeof line) xboxLogWrite(line,unsigned(shells));
    const int fg=std::snprintf(line,sizeof line,
        "[TS:foreground] views=%u paired=%u draws=%u triangles=%u missing=%u carrying=%u pairedActors=%u bags=%u clearPixels=%u partial=%u nearBoxes=%u flashes=%u hidden=%u slidingHands=%u rotatingHands=%u openBarrels=%u\n",
        foreground.views,foreground.paired,foreground.draws,foreground.triangles,foreground.missing,
        foreground.carried,foreground.pairedActors,foreground.carriedBags,foreground.clearPixels,
        foreground.partialClears,foreground.nearBoxes,
        foreground.flashes,foreground.hidden,foreground.slidingHands,foreground.rotatingHands,foreground.openBarrels);
    if (fg>0 && unsigned(fg)<sizeof line) xboxLogWrite(line,unsigned(fg));
    const auto &fx=effects.stats;
    if (fx.ventSites) {
        const int vents=std::snprintf(line,sizeof line,
            "[TS:vents] sites=%u checks=%u continuations=%u bursts=%u puffs=%u views=%u\n",
            fx.ventSites,fx.ventChecks,fx.ventContinuations,fx.ventBursts,fx.ventPuffs,fx.ventViews);
        if (vents>0 && unsigned(vents)<sizeof line) xboxLogWrite(line,unsigned(vents));
    }
    const int returnsLog=std::snprintf(line,sizeof line,
        "[TS:pickupFX] groups=%u quads=%u\n",fx.returnGroups,fx.returnViews);
    if (returnsLog>0 && unsigned(returnsLog)<sizeof line) xboxLogWrite(line,unsigned(returnsLog));
    const int projectionLog=std::snprintf(line,sizeof line,
        "[TS:particleProjection] trails=%u gunSmoke=%u vents=%u debris=%u hands=%u radius=%u\n",
        fx.trailViews,fx.gunCloudViews,fx.ventViews,fx.debrisViews,fx.handViews,fx.radiusViews);
    if (projectionLog>0 && unsigned(projectionLog)<sizeof line) xboxLogWrite(line,unsigned(projectionLog));
    const int arrivalLog=std::snprintf(line,sizeof line,
        "[TS:arrival] ringGroups=%u ringQuads=%u sphereGroups=%u sphereQuads=%u\n",
        fx.ringGroups,fx.ringViews,fx.sphereGroups,fx.sphereViews);
    if (arrivalLog>0 && unsigned(arrivalLog)<sizeof line) xboxLogWrite(line,unsigned(arrivalLog));
    const int planets=std::snprintf(line,sizeof line,
        "[TS:planet] groups=%u sprites=%u submitted=%u\n",
        fx.planetGroups,fx.planetSprites,fx.planetViews);
    if (planets>0 && unsigned(planets)<sizeof line) xboxLogWrite(line,unsigned(planets));
    const int sparks=std::snprintf(line,sizeof line,
        "[TS:gunSparks] groups=%u draws=%u quads=%u views=%x\n",
        fx.gunGroups,fx.gunDraws,fx.gunQuads,fx.gunMask);
    if (sparks>0 && unsigned(sparks)<sizeof line) xboxLogWrite(line,unsigned(sparks));
    const int programs=std::snprintf(line,sizeof line,
        "[TS:effectPrograms] activeViews=%u particleLoads=%u streakLoads=%u worldRestores=%u\n",
        fx.activeViews,fx.particleLoads,fx.streakLoads,fx.worldRestores);
    if (programs>0 && unsigned(programs)<sizeof line) xboxLogWrite(line,unsigned(programs));
    const int moving=std::snprintf(line,sizeof line,
        "[TS:flightProps] placements=%u roomChanges=%u throws=%u settled=%u faded=%u\n",
        actions.flightPlacements,actions.flightCrossings,actions.throws,actions.settled,actions.faded);
    if (moving>0 && unsigned(moving)<sizeof line) xboxLogWrite(line,unsigned(moving));
    const int timed=std::snprintf(line,sizeof line,
        "[TS:timedProps] thrown=%u bursts=%u embers=%u\n",actions.timedThrows,actions.timedBursts,fx.embers);
    if (timed>0 && unsigned(timed)<sizeof line) xboxLogWrite(line,unsigned(timed));
    const int mounts=std::snprintf(line,sizeof line,
        "[TS:attachments] mounted=%u released=%u remote=%u proximity=%u "
        "heldDetonations=%u deathMines=%u emptyDetonators=%u\n",
        actions.mounted,actions.released,actions.manual,actions.proximity,
        actions.heldDetonations,actions.deathMines,actions.emptyDetonators);
    if (mounts>0 && unsigned(mounts)<sizeof line) xboxLogWrite(line,unsigned(mounts));
    const int materials=std::snprintf(line,sizeof line,
        "[TS:overlayMaterials] hudCalls=%u effectCalls=%u\n",hudState.materialCalls,fx.materialCalls);
    if (materials>0 && unsigned(materials)<sizeof line) xboxLogWrite(line,unsigned(materials));
    const int particles=std::snprintf(line,sizeof line,
        "[TS:effects] spawned=%u peak=%u replaced=%u quads=%u batches=%u lights=%u batchWords=%u\n",
        fx.spawned,fx.peak,fx.replaced,fx.submitted,fx.batches,fx.lights,fx.billboardWords);
    if (particles>0 && unsigned(particles)<sizeof line) xboxLogWrite(line,unsigned(particles));
    const int streaks=std::snprintf(line,sizeof line,
        "[TS:streaks] segments=%u submittedLines=%u submittedPulseQuads=%u draws=%u drawWords=%u\n",
        fx.movingSegments,fx.streakQuads,fx.pulseQuads,fx.streakBatches,fx.streakWords);
    if (streaks>0 && unsigned(streaks)<sizeof line) xboxLogWrite(line,unsigned(streaks));
    const int lines=std::snprintf(line,sizeof line,
        "[TS:lineStream] packets=%u replays=%u culledSegments=%u personal=%u carried=%u\n",
        fx.linePackets,fx.lineCopies,fx.lineCulled,fx.personalShots,fx.carriedShots);
    if (lines>0 && unsigned(lines)<sizeof line) xboxLogWrite(line,unsigned(lines));
    const int pulses=std::snprintf(line,sizeof line,
        "[TS:pulseStream] packets=%u replays=%u draws=%u peakSegmentsPerView=%u culledSegments=%u\n",
        fx.pulsePackets,fx.pulseCopies,fx.pulseRuns,fx.peakPulses,fx.pulseCulled);
    if (pulses>0 && unsigned(pulses)<sizeof line) xboxLogWrite(line,unsigned(pulses));
    const int smoke=std::snprintf(line,sizeof line,
        "[TS:trails] emitted=%u peak=%u replaced=%u submittedAcrossViews=%u "
        "liveAcrossViews=%u culledBeforeProjection=%u\n",
        fx.smokeEmitted,fx.smokePeak,fx.smokeReplaced,fx.smokeSubmitted,
        fx.smokeCandidates,fx.smokeCulled);
    if (smoke>0 && unsigned(smoke)<sizeof line) xboxLogWrite(line,unsigned(smoke));
    const int clouds=std::snprintf(line,sizeof line,
        "[TS:impactSmoke] groups=%u samples=%u submittedAcrossViews=%u\n",
        fx.impacts,fx.impactSprites,fx.impactViews);
    if (clouds>0 && unsigned(clouds)<sizeof line) xboxLogWrite(line,unsigned(clouds));
    const int sprites=std::snprintf(line,sizeof line,
        "[TS:billboards] drawPackets=%u drawReplays=%u sparkViewsCulled=%u hiddenCloudViews=%u hiddenExplosionViews=%u\n",
        fx.worldPackets,fx.worldReplays,fx.sparkCulled,fx.hiddenCloudViews,fx.hiddenExplosionViews);
    if (sprites>0 && unsigned(sprites)<sizeof line) xboxLogWrite(line,unsigned(sprites));
    const int projection=std::snprintf(line,sizeof line,
        "[TS:fxViews] uniqueSamples=%u submittedViews=%u sharedSpans=%u peakSpansPerView=%u storageBytes=%u\n",
        fx.uniqueSprites,fx.submitted,fx.sharedSpans,fx.peakSpans,fx.storage);
    if (projection>0 && unsigned(projection)<sizeof line) xboxLogWrite(line,unsigned(projection));
    if (count) {
        const auto &light=session.game().environment().ambientReport();
        const int ambient=std::snprintf(line,sizeof line,
            "[TS:ambient] queries=%u nodes=%u triangles=%u hits=%u portalHits=%u misses=%u\n",
            light.queries,light.nodes,light.triangles,light.hits,light.portalHits,light.misses);
        if (ambient>0 && unsigned(ambient)<sizeof line) xboxLogWrite(line,unsigned(ambient));
        const auto &s = standings;
        const int length = std::snprintf(line,sizeof line,
            "[TS:round] mode=%u outcome=%u ranksUpdated=%u teams=%u bestScore=%d "
            "remaining=%u timeWarnings=%u scoreWarnings=%u firstPoint=%d\n",rules.mode,unsigned(objective.outcome),
            s.revisions,s.teamCount,s.teams[0].score,s.remainingTicks,s.timeWarnings,s.scoreWarnings,int(s.firstPoint));
        if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,unsigned(length));
    }
    if (rules.mode==6) {
        const int wave=std::snprintf(line,sizeof line,
            "[TS:stand] wave=%u spawns=%u extras=%u peak=%u occupiedStarts=%u lastBonus=%u bonusSeats=%x\n",
            stand.number,stand.spawns,stand.extras,stand.peak,stand.occupiedStarts,stand.bonus,stand.bonusSeats);
        if (wave>0 && unsigned(wave)<sizeof line) xboxLogWrite(line,unsigned(wave));
        const int posts=std::snprintf(line,sizeof line,
            "[TS:standSentries] spawned=%u requests=%u attempts=%u\n",
            stand.sentries,sentryRequests,coverAttempts);
        if (posts>0 && unsigned(posts)<sizeof line) xboxLogWrite(line,unsigned(posts));
        if (stand.header.level==8) {
            const int zombies=std::snprintf(line,sizeof line,
                "[TS:zombies] swipes=%u sweeps=%u hits=%u\n",stand.swipes,stand.sweeps,stand.swipeHits);
            if (zombies>0 && unsigned(zombies)<sizeof line) xboxLogWrite(line,unsigned(zombies));
        }
    }
    if (rules.mode==4 || rules.mode==6) {
        const auto &game = session.game();
        const int length = std::snprintf(line,sizeof line,
            "[TS:objective] mode=%u outcome=%u escortStep=%u routeLength=%u "
            "lostBases=%u bases=%u eliminatedMask=%u\n",rules.mode,unsigned(objective.outcome),
            objective.routeIndex,game.map().escortCount(),objective.base,game.defenseCount(),
            objective.eliminated);
        if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,unsigned(length));
    }
}

bool Roster::specialMovement(const Character &a) const
{
    const unsigned id=rules.mode==7 ? a.settings.post.character : a.settings.character;
    const bool undead=undeadAttackClass(id,rules.mode,rules.flags,stand.header.level);
    return undead || a.splitter(rules) || id>=79;
}

unsigned Roster::locomotion(unsigned slot,unsigned clip)
{
    auto &a=actors[slot];
    const auto &inv=equipment(slot);
    const bool player=slot<local,bag=inv.bag!=~0u;
    const unsigned choice=player ? a.action.selected : rules.gunAllowed(inv.bag) ? inv.selected : 0;
    const bool dual=!bag && (player ? a.action.leftChoice!=0 :
                    choice && session.game().map().equipment(choice).hands==2);
    const unsigned flags=stanceFlags[choice];
    unsigned stance=0;
    if (player) {
        bool raised=session.motion(slot).aiming;
        for (unsigned i=0;i<count && !raised;++i)
            raised=actors[i].active && (actors[i].seenBy&(1u<<slot));
        stance=playerStance(choice!=0,dual,bag,raised,flags);
    } else {
        if (specialMovement(a)) {
            a.stance=0;
            ++actions.stances[0];
            return clip;
        }
        const bool raised=a.goal.kind==Destination::Actor || a.goal.kind==Destination::Base;
        const auto old=a.stance;
        auto roll=[&] { return float(session.sequence().next())*0x1p-32f; };
        const bool rifle=flags&2;
        if (!choice) stance=bag ? 7 : 0;
        else if (bag) {
            if (!rifle) stance=raised ? 8 : old==7 || old==8 ? old : roll()>.5f ? 7 : 8;
            else if (raised) stance=old>=8 ? old : roll()>.5f ? 8 : 9;
            else if (old>=7) stance=old;
            else { const float t=roll(); stance=t<.33f ? 7 : t<.66f ? 8 : 9; }
        } else if (dual && rifle) {
            if (flags&4) stance=6;
            else if (old==6 || old==9 || (raised ? old==5 : old<2)) stance=old;
            else {
                const float t=roll();
                stance=raised ? (t<.33f ? 6 : t<.66f ? 9 : 5) :
                                (t<.25f ? 0 : t<.5f ? 1 : t<.75f ? 6 : 9);
            }
        } else if (raised) {
            if (dual) stance=old==2 || old==5 ? old : roll()>.9f ? 2 : 5;
            else if (!rifle) stance=2;
            else if (flags&4) stance=4;
            else if (old==2 || old==4) stance=old;
            else stance=((rules.mode==7 || rules.mode==6) && a.settings.post.role==StoryPost::Sentry) || roll()<=.5f ? 4 : 2;
        } else if (rifle) {
            stance=flags&4 ? 3 : old==1 || old==3 ? old : roll()<.5f ? 1 : 3;
        } else stance=old<2 ? old : roll()>.5f ? 0 : 1;
    }
    a.stance=stance;
    ++actions.stances[stance];
    return clip+11*stance;
}

Float4 Roster::animate(Character &a, unsigned clip, float speed, float turn)
{
    MotionPose &pose = a.pose;
    const bool splitter=clip>=SplitterMotion::Run;
    const bool armedZombie=clip==516 || clip==517 || clip==519;
    const bool scripted=!armedZombie && !splitter && a.scriptedPose();
    const unsigned desiredId=(splitter || armedZombie) ? clip : scripted ? a.postClip : clip+a.clipOffset;
    const MotionClip *desired = bank.get(desiredId);
    if (desired!=(pose.incoming.clip ? pose.incoming.clip : pose.current.clip)) {
        if (pose.blend>=0.5f) {
            pose.current = pose.incoming;
            a.movementId=a.incomingId;
            a.activeClip=a.incomingClip;
        }
        // chrPropTick changes the stance in the same stride with a .3 s
        // blend. Keep the leg cycle instead of restarting at each aim change.
        const bool sameStride=!armedZombie && !splitter && !scripted && (clip>=113)==(a.movementId>=113) && clip%11==a.movementId%11 &&
                              pose.current.clip==bank.get(a.movementId+a.clipOffset);
        a.incomingId=uint16_t(scripted ? 0 : clip);
        const float duration=pose.current.clip->duration();
        const float phase=sameStride && duration>0 ? pose.current.seconds/duration : 0;
        pose.incoming = {desired,phase*desired->duration(),a.scale};
        a.movementBlend=(armedZombie || splitter || a.cover==Character::Cover::Throw) ? .25f : scripted ? .4f : sameStride ? .3f : .1f;
        pose.blend = 0;
    }
    // A logical animation change can reuse the same compressed keys.
    if (pose.incoming.clip) a.incomingClip=uint16_t(desiredId);
    else a.activeClip=uint16_t(desiredId);
    const float dt = float(time.elapsed)/60;
    auto advance = [&](MotionLayer &layer) {
        const auto &m = *layer.clip;
        const auto start = m.root(0), end = m.root(m.duration());
        const float distance = std::max(std::abs(end.x-start.x),std::abs(end.z-start.z))*layer.scale;
        float rate = 1;
        const unsigned id=&layer==&pose.current ? a.movementId : a.incomingId;
        if (id==516 || id==517 || id==519)
            return layer.travel(dt,2,id==519);
        if (id>=SplitterMotion::Run) {
            using S=SplitterMotion;
            const bool stride=id==S::Run || id==S::Walk || id==S::LowRun || id==S::Bound;
            if (id==S::Shoot) rate=2;
            else if (stride && speed>0 && distance>0)
                rate=speed*(m.duration()+1.f/60)/(distance*1.05f);
            // Finish a pursuit stride before rising. The decision on the
            // next tick either starts the rise or restarts this stride.
            return layer.travel(dt,rate,id==S::Run || id==S::Walk);
        }
        if (distance>0.0001f && speed>0)
            rate = speed*(m.duration()+1.f/60)*(1-std::abs(turn)*(0.7f/180))/(distance*1.05f);
        if (!id && layer.clip==desired && a.cover==Character::Cover::Throw) rate=1.6f;
        return layer.travel(dt,rate,id!=0);
    };
    Float4 result = advance(pose.current);
    if (pose.incoming.clip) {
        const auto next = advance(pose.incoming);
        pose.blend = std::min(1.f,pose.blend+dt/a.movementBlend);
        result.x += (next.x-result.x)*pose.blend;
        result.z += (next.z-result.z)*pose.blend;
        if (pose.blend>=1) {
            pose.current = pose.incoming;
            a.movementId=a.incomingId;
            a.activeClip=a.incomingClip;
            pose.incoming = {};
            pose.blend = 0;
        }
    }
    return result;
}

FrameTime Roster::begin(unsigned waiting)
{
    if (!count) return {};
    if (objective.outcome!=ObjectiveState::Playing) session.freezePlayers((1u<<local)-1);
    time = session.begin(objective.outcome==ObjectiveState::Playing,waiting);
    animateLocals();
    return time;
}

void Roster::animateLocals()
{
    if (!time.elapsed || objective.outcome!=ObjectiveState::Playing) return;
    session.game().environment().tickGlass(time.elapsed,rules.mode!=7 && !(rules.flags&64));
    for (unsigned i=0; i<local; ++i) {
        auto &a = actors[i];
        if (!a.active) continue;
        const auto &view = session.game().local().views[i];
        const auto &m = session.motion(i);
        const float dx=view.feet.x-a.feet.x, dz=view.feet.z-a.feet.z;
        const float dy=view.feet.y-a.feet.y;
        a.stats.metres+=std::sqrt(dx*dx+dy*dy+dz*dz);
        playerStats[i].travel(m.forward,m.strafe,m.falling);
        if (m.crouching) playerStats[i].crouchTicks+=time.elapsed;
        cases.movement[i]={dx,dy,dz};
        a.feet = view.feet;
        a.yaw = view.yaw;
        a.room = uint16_t(view.room);
        const float f = m.forward*8, r = m.strafe*7;
        animate(a,locomotion(i,stride(f,r,m.crouching)),std::max(std::abs(f),std::abs(r)),0);
        if (m.path.count) crossGlass(i,m.path);
    }
}

// attack (0x2c1d78, 0x2c20c0) changes how far a gunner advances
// independently of the firing clock. Keep turning toward a visible
// target while braking. Lost sight must return control to navigation.
bool Roster::holdAttackRange(unsigned slot,unsigned target)
{
    auto &a=actors[slot];
    auto &state=a.action;
    const unsigned previous=state.rangedTarget;
    state.rangedTarget=~0u;
    if (target>=count || !actors[target].active || a.guarding() || a.splitter(rules) ||
        ((rules.flags&1) && actors[target].settings.team==a.settings.team)) return false;
    const auto id=rules.mode==7 ? a.settings.post.character : a.settings.character;
    if (undeadAttackClass(id,rules.mode,rules.flags,stand.header.level)) return false;
    const auto &inv=equipment(slot);
    if (!inv.selected || !rules.gunAllowed(inv.bag)) return false;
    const int weapon=session.game().map().equipment(inv.selected).primary;
    const auto *range=attackRange(weapon);
    if (!range) return false;

    const bool settled=previous==target && state.rangedWeapon==weapon;
    Point from=a.feet,to=actors[target].feet;
    const float x=to.x-from.x,y=to.y-from.y,z=to.z-from.z;
    if (!range->stop(x*x+y*y+z*z,y,settled)) {
        actions.rangeDepartures+=settled;
        return false;
    }
    from.y+=1.5f;
    to.y+=1.5f;
    if (target<local) to=session.game().local().views[target].eye;
    if (session.game().environment().collision().blocked(from,to,56)) {
        actions.rangeLost+=settled;
        return false;
    }
    state.rangedTarget=target;
    state.rangedWeapon=weapon;
    actions.rangeStops+=!settled;
    ++actions.rangeHolds;
    return true;
}

bool Roster::pursue(unsigned slot)
{
    auto &a = actors[slot];
    if (!a.active) return true;
    if (rules.mode==7 && a.entrance!=Character::Entrance::Mobile) return storyEntrance(slot);
    const auto &goal = a.goal;
    Point target = a.feet;
    int next = -1;
    if (goal.kind!=Destination::Actor) a.action.rangedTarget=~0u;
    switch (goal.kind) {
    case Destination::Hold: break;
    case Destination::Position: target = goal.point; break;
    case Destination::Waypoint:
        if (goal.index>=session.game().map().waypointCount()) return false;
        next = session.follow(slot,int(goal.index),target);
        if (next==-1) target = session.game().map().waypoint(goal.index).position;
        break;
    case Destination::Actor:
        if (holdAttackRange(slot,goal.index) || (a.holdPost && goal.index<local))
            target=actors[goal.index].feet;
        else next=session.followActor(slot,goal.index,target);
        break;
    case Destination::Item: next = session.followItem(slot,goal.index,target); break;
    case Destination::Base:
        if (goal.index>=session.game().defenseCount()) return false;
        if (a.holdPost) {
            target=session.game().defensePosition(goal.index);
            break;
        }
        next = session.follow(slot,int(session.game().defenseWaypoint(goal.index)),target);
        if (next==-1) target = session.game().defensePosition(goal.index);
        break;
    }
    if (next==-2) {
        if (a.nextWaypoint!=-2) ++a.blockedRoutes;
        target = a.feet;
    }
    a.nextWaypoint = next;
    const Point old = a.feet;
    if (a.zombie.clip) {
        if (!moveZombie(slot,target)) return false;
    } else if (!walk(slot,target,goal.run)) return false;
    const float x=a.feet.x-old.x, y=a.feet.y-old.y, z=a.feet.z-old.z;
    if (goal.kind!=Destination::Hold && x*x+y*y+z*z<0.0025f)
        a.stationaryTicks += time.elapsed;
    else a.stationaryTicks = 0;
    return true;
}

bool Roster::walk(unsigned slot, Point destination, bool run)
{
    if (slot<local || slot>=count || !actors[slot].active) return false;
    if (!time.elapsed) return true;
    auto &a = actors[slot];
    const float ticks = float(time.elapsed);
    const float dx = destination.x-a.feet.x, dz = destination.z-a.feet.z;
    const float remaining = std::sqrt(dx*dx+dz*dz);
    float turn = 0;
    if (remaining>0) turn = std::remainder(std::atan2(dx,dz)/radians-a.yaw,360.f);
    const float limit = a.settings.turnSpeed*ticks;
    a.yaw += std::clamp(turn,-limit,limit);
    const float speed = slot==objective.escort ? 1.4f :
                        run ? a.settings.runSpeed : a.settings.walkSpeed;
    const float goal = (a.holdPost || a.action.rangedTarget!=~0u) ? 0.f : std::min(speed,remaining*60/ticks);
    a.speed = approach(a.speed,goal,a.settings.acceleration*ticks);
    if (a.splitter(rules)) return walkSplitter(slot,turn);
    if (a.scriptedPose()) {
        // The pose drives the arms and muzzle while the root stays planted.
        animate(a,3,0,turn);
        return true;
    }
    const auto id=rules.mode==7 ? a.settings.post.character : a.settings.character;
    if (undeadAttackClass(id,rules.mode,rules.flags,stand.header.level) &&
        equipment(slot).selected && rules.gunAllowed(equipment(slot).bag)) {
        // setZombieAnimation uses armed idle and two equally likely walks.
        // Retain each choice until its root travel finishes.
        unsigned clip=519;
        if (a.speed>0) {
            const bool blending=a.pose.incoming.clip!=nullptr;
            const auto current=blending ? a.incomingClip : a.activeClip;
            const auto &layer=blending ? a.pose.incoming : a.pose.current;
            if ((current==516 || current==517) && (blending || layer.seconds<layer.clip->duration()))
                clip=current;
            else {
                clip=float(session.sequence().next())*0x1p-32f<.5f ? 516 : 517;
                if (current==clip && !blending) a.pose.current.seconds=0;
            }
        }
        const auto delta=animate(a,clip,a.speed,turn);
        return a.guarding() || applyTravel(slot,delta);
    }
    const bool crouch=a.cover==Character::Cover::Down ||
        (rules.mode==7 && a.settings.post.role==StoryPost::Crouch &&
         a.cover==Character::Cover::Idle && a.storyTarget>=local);
    const auto movement=crouch ? 113u : stride(a.speed,0,false);
    const auto delta=animate(a,locomotion(slot,movement),a.speed,turn);
    return a.guarding() || applyTravel(slot,delta);
}

// enemyTimeSplitterAttack chooses either low run after each shot, closes
// to nine metres, then finishes the stride, stands up and screams.
static_assert([] {
    using S=SplitterMotion;
    if (S::idle(.59f)!=S::Stand || S::idle(.6f)!=S::Scream || S::idle(.8f)!=S::ShortScream ||
        S::face(45)!=S::Stand || S::face(-45)!=S::Stand || S::face(46)!=S::TurnLeft ||
        S::face(-46)!=S::TurnRight) return false;
    for (auto run:{S::LowRun,S::Bound}) {
        S m{};
        m.pursuit=run;
        m.advance(true,false,false,8);
        if (m.clip!=S::Lower) return false;
        auto close=m;
        close.advance(true,false,true,0);
        if (close.clip!=S::Shoot || close.voiceDelay) return false;
        m.advance(true,true,false,8);
        if (m.clip!=run) return false;
        m.advance(true,true,false,8);
        m.advance(true,false,true,8);
        if (m.clip!=run) return false;
        m.advance(true,true,false,8);
        if (m.clip!=S::Rise) return false;
        m.advance(true,true,true,0);
        if (m.clip!=S::Scream || m.voiceDelay!=65) return false;
        auto lost=m;
        lost.advance(false,true,false,0);
        if (lost.clip!=S::Stand) return false;
        m.advance(true,true,true,0);
        if (m.clip!=S::Shoot) return false;
        m.advance(true,true,true,0);
        if (m.clip!=S::Lower) return false;
    }
    return true;
}());

bool Roster::walkSplitter(unsigned slot,float turn)
{
    using S=SplitterMotion;
    auto &a=actors[slot];
    auto &m=a.action.splitter;
    if (m.voiceDelay && !--m.voiceDelay) {
        session.effectAt(170,a.feet);
        ++actions.screams;
    }
    Point target{};
    const auto &goal=a.goal;
    const bool actor=goal.kind==Destination::Actor && goal.index<count && actors[goal.index].active &&
        (!(rules.flags&1) || actors[goal.index].settings.team!=a.settings.team);
    const bool base=goal.kind==Destination::Base && goal.index<session.game().defenseCount();
    if (actor) target=actors[goal.index].feet;
    else if (base) target=session.game().defensePosition(goal.index);
    const float x=target.x-a.feet.x,y=target.y-a.feet.y,z=target.z-a.feet.z;
    const bool near=x*x+y*y+z*z<81.f;
    const auto before=m.clip;
    auto &layer=a.pose.current;
    // A close target can interrupt Lower while the previous shot is
    // blending out. Only the requested layer owns the completion event.
    const auto &requested=a.pose.incoming.clip ? a.pose.incoming : layer;
    const bool complete=(a.pose.incoming.clip ? a.incomingId : a.movementId)==before &&
                        requested.seconds>=requested.clip->duration();
    const bool targetLocked=a.settings.autonomous && (actor || base);
    const bool resting=!targetLocked && !a.speed && !m.committed();
    if (resting) {
        m.closing=false;
        // Finish the current turn before requesting another.
        if (m.turning() && !complete) {
            animate(a,m.clip,0,turn);
            return applyTravel(slot,{});
        }
        if (S::face(turn)!=S::Stand) {
            m.clip=S::face(turn);
            if (m.clip==before) layer.seconds=0;
            m.idleVoice=false;
            ++actions.turns;
        } else if (m.turning() || (!m.idleVoice && before!=S::Stand)) {
            m.clip=S::Stand;
        } else if (complete) {
            m.clip=S::idle(float(session.sequence().next())*0x1p-32f);
            m.idleVoice=m.clip!=S::Stand;
            if (m.clip==before) layer.seconds=0;
            if (m.idleVoice) {
                m.voiceDelay=65;
                ++actions.idleVocals;
            }
        }
    } else {
        m.advance(targetLocked,complete,near,a.speed);
        m.idleVoice=false;
    }
    if (m.clip==S::Scream && (before!=m.clip || complete)) {
        m.radius=(session.sequence().next()&1)!=0;
        m.handTicks=m.handStreams[0]=m.handStreams[1]=0;
    }
    if (before!=m.clip) {
        if (m.clip==S::Lower) m.pursuit=session.sequence().next()>0x80000000u ? S::Bound : S::LowRun;
        if (m.clip==S::LowRun) ++actions.lowRuns;
        if (m.clip==S::Bound) ++actions.bounds;
        if (m.clip==S::Rise) ++actions.rises;
        if (m.clip==S::Shoot) ++actions.splitterCasts;
    } else if (complete && m.running()) layer.seconds=0;
    const bool moving=m.running() || m.clip==S::Walk || m.clip==S::Run;
    const auto delta=animate(a,m.clip,moving ? a.speed : 0,turn);
    if (!moving || a.holdPost || !a.speed) return applyTravel(slot,{});
    return applyTravel(slot,delta);
}

bool Roster::applyTravel(unsigned slot,Float4 move)
{
    auto &a=actors[slot];
    const float ticks=float(time.elapsed);
    const float c = std::cos(a.yaw*radians), s = std::sin(a.yaw*radians);
    auto &world = session.game().environment();
    SlidePath path;
    Point next = slide(world,a.feet,{move.x*c+move.z*s,move.z*c-move.x*s},ticks,
                       a.contacts,session.obstacles(slot),path);
    const auto ground = world.groundAt({next.x,a.feet.y+1.01f,next.z},0xffff);
    a.vertical = std::max(-0.2f,a.vertical-0.01f*ticks);
    next.y += a.vertical*ticks;
    if (ground.room && (ground.height>=next.y || (!a.falling && a.feet.y-ground.height<=0.85f))) {
        a.falling = false;
        a.vertical = 0;
        next.y = ground.height;
        a.room = uint16_t(ground.room);
    } else {
        a.falling = true;
        a.room = uint16_t(world.graph().follow(a.room,a.feet,
            {next.x-a.feet.x,next.y-a.feet.y,next.z-a.feet.z}));
    }
    if (rules.mode<=5 && !(rules.flags&32)) {
        const float dx=next.x-a.feet.x,dy=next.y-a.feet.y,dz=next.z-a.feet.z;
        a.stats.metres+=std::sqrt(dx*dx+dy*dy+dz*dz);
    }
    a.feet = next;
    session.moveBody(slot,next);
    if (path.count) crossGlass(slot,path);
    return a.room!=0;
}

void Roster::orient(unsigned slot)
{
    auto &a = actors[slot];
    const float c = std::cos(a.yaw*radians), s = std::sin(a.yaw*radians);
    const auto p = a.feet;
    a.pose.base = {{{c,0,-s,0},{0,1,0,0},{s,0,c,0},{p.x,p.y,p.z,1}}};
}

bool Roster::drawOverlay(Commands &out, const Camera &camera, unsigned slot, void *context)
{
    auto &r = *static_cast<Roster *>(context);
    return r.hudState.drawGlows(r,out,camera,slot) && r.drawForeground(out,camera,slot) &&
           r.hudState.draw(out,camera,slot,r.session.game().environment()) &&
           (!r.extraOverlay || r.extraOverlay(out,camera,slot,r.overlayContext));
}

constexpr bool checkMuzzlePulses()
{
    MuzzlePulse p{};
    p.fire(10,0,2);
    if (p.visible(10,1)!=1 || p.visible(10,0) || p.visible(11,2)) return false;
    p.fire(11,1,3);
    if (p.visible(11,2)!=2) return false;
    p.fire(11,0,2);
    if (p.visible(11,1)!=3) return false;
    p.hide(0);
    if (p.visible(11,1)!=2) return false;
    for (unsigned kind=14;kind<=19;++kind) p.fire(12,0,kind);
    return !p.visible(12,1);
}
static_assert(checkMuzzlePulses());

bool Roster::simulateTick()
{
    if (time.elapsed) {
        for (unsigned i=0;i<count;++i) {
            if (actors[i].active && !actors[i].spawnWait && objective.outcome==ObjectiveState::Playing)
                actors[i].stats.aliveTicks+=time.elapsed;
            auto &ticks=actors[i].pose.reactionTicks;
            ticks-=std::min(ticks,unsigned(time.elapsed));
        }
        effects.advance(time.elapsed);
        advanceSpawns();
        for (unsigned i=0;i<local;++i) {
            actors[i].scorePanel.advance(time.elapsed);
            auto &pain=actors[i].painTicks;
            pain-=std::min(pain,unsigned(time.elapsed));
            const auto &m=session.motion(i);
            if (m.landingStrength>0 && actors[i].active) {
                actors[i].impact=m.landingStrength;
                actors[i].impactDecay=.85f;
            }
            const float speed=std::sqrt(m.momentum.x*m.momentum.x+m.momentum.z*m.momentum.z);
            auto &phase=foreground.phase[i];
            phase=std::fmod(phase+speed*time.elapsed*.15f,1.f);
        }
        for (unsigned i=0;i<destroyed;++i) {
            auto &cue=destructions[i].cue;
            if (!cue) continue;
            cue-=std::min(cue,unsigned(time.elapsed));
            if (!cue) session.effect(25);
        }
    }
    const bool playing=time.elapsed && objective.outcome==ObjectiveState::Playing;
    const bool spawning=playing && storySpawnPending;
    if (spawning) spawnStoryPosts();
    if (playing) {
        if (!advanceLives()) return false;
        if (waveCount && !advanceWaves()) return false;
        updateObjectives();
        if (rules.mode==6 && objective.outcome==ObjectiveState::Playing && !advanceStand()) return false;
    }
    if (playing && objective.outcome==ObjectiveState::Playing) {
        if (rules.mode==7 && !spawning) selectStoryObservers();
        const unsigned first=spawning ? fixedCount : local;
        for (unsigned i=first; i<count; ++i) {
            if (actors[i].spawnWait) { ++waitTicks; continue; }
            decide(i);
        }
        for (unsigned i=first; i<count; ++i)
            if (!actors[i].spawnWait && !pursue(i)) return false;
    }
    auto &world=session.game().environment();
    world.beginSampling();
    contactRadius=1;
    fallingTargets={};
    const auto &graph=world.graph();
    for (unsigned i=0; i<count; ++i) {
        auto &a=actors[i];
        const auto *mesh=world.model(a.model);
        if (!mesh || !a.room) return false;
        if (a.contactMesh!=mesh) {
            a.contactMesh=mesh;
            const auto &b=mesh->bounds();
            const float x=std::max(std::abs(b.minX),std::abs(b.maxX));
            const float z=std::max(std::abs(b.minZ),std::abs(b.maxZ));
            a.contactWidth=std::sqrt(x*x+z*z);
        }
        a.sampled=nullptr;
        const auto p=a.feet;
        if (!a.active && a.deathClip) trackFalling(i);
        if (a.active) contactRadius=std::max(contactRadius,(p.x+a.contactWidth)-p.x);
        collectors[i].feet=p;
        collectors[i].active=a.active;
        graph.trackLights({p.x,p.y+1,p.z},a.lighting.sources,time.elapsed);
    }
    if (time.elapsed && objective.outcome==ObjectiveState::Playing && !updateActions()) return false;
    if (time.elapsed && objective.outcome==ObjectiveState::Playing) {
        for (unsigned i=local;i<count;++i) {
            auto &a=actors[i];
            auto &m=a.action.splitter;
            if (!a.active || a.movementId!=SplitterMotion::Scream || m.clip!=SplitterMotion::Scream) continue;
            const float t=a.pose.current.seconds;
            if (t<1.5f || t>=2.5f || (!m.handTicks && t>=2.f)) continue;
            if (!effects.emitHands(++m.handTicks,m.radius)) continue;
            const auto *mesh=a.contactMesh;
            if (!mesh || *mesh->rigCount()<=10) return false;
            const auto *joints=contactPose(i);
            if (!joints) return false;
            for (unsigned side=0;side<2;++side) {
                const auto &p=joints[mesh->rig()[side ? 10 : 6].output].world.rows[3];
                effects.handParticle(m.handStreams[side],{p.x,p.y,p.z},m.radius,session.sequence());
            }
        }
    }
    session.trackBodies();
    if (time.elapsed && objective.outcome==ObjectiveState::Playing) {
        if (!session.collect(collectors.get(),count)) return false;
        scoreRound();
    } else if (playing) rankRound();
    if (playing) for (unsigned i=0;i<count;++i)
        actors[i].protectionTicks-=std::min(actors[i].protectionTicks,unsigned(time.elapsed));
    if (time.elapsed) effects.tickVents(session);
    if (playing && scenario) evaluateChallenge();
    if (playing && objective.outcome!=ObjectiveState::Playing) {
        roundEndTick=time.level;
        session.freezePlayers((1u<<local)-1);
    }
    return true;
}

void Roster::endByPlayer()
{
    // Confirm End Game finishes the round without satisfying any objective.
    if (objective.outcome!=ObjectiveState::Playing) return;
    objective.outcome=ObjectiveState::EndedByPlayer;
    roundEndTick=time.level;
    session.freezePlayers((1u<<local)-1);
}

bool Roster::submit(const Placement *extra, unsigned extraCount, uint32_t clearColor,
                    Display::Overlay hud, void *context)
{
    if (!count || extraCount>extraCapacity || (extraCount && !extra)) return false;
    // Complete all interactions in tick order. Only the last state needs
    // camera visibility, ambient queries, GPU submission and HUD painting.
    foreground.previousHands=foreground.currentHands;
    foreground.currentHands=0;
    foreground.gunSample.choice=0;
    unsigned advanced=0;
    unsigned impacts[4]{},shots[4]{};
    for (;;) {
        if (!simulateTick()) return false;
        // Preserve a short pulse across catch-up ticks. Submit once per pad.
        if (time.elapsed) for (unsigned i=0;i<local;++i) {
            auto &a=actors[i];
            if (session.moreTicks()) {
                const unsigned pulse=a.action.muzzle.visible(time.level,time.elapsed);
                foreground.skippedMuzzles+=(pulse&1)+(pulse>>1);
            }
            if (!a.active || objective.outcome!=ObjectiveState::Playing || !session.input(i).attached) {
                impacts[i]=shots[i]=0;
                a.impact=0;
                for (auto &hand:a.action.recoil) hand.motor=0;
                continue;
            }
            impacts[i]=std::max(impacts[i],shockLevel(a.impact));
            a.impact*=a.impactDecay;
            const auto &hands=foreground.recoil[i];
            if (hands[0].motor>.1f && hands[1].motor>.1f) ++actions.pairedMotorTicks;
            shots[i]=std::max(shots[i],fireLevel(hands[0].motor,hands[1].motor));
        }
        advanced+=time.elapsed;
        if (!session.moreTicks()) break;
        time=session.nextTick();
        if (!time.elapsed) return false;
        animateLocals();
    }
    if (advanced) for (unsigned i=0;i<local;++i) session.feedback(i,impacts[i],shots[i]);
    time.elapsed=advanced;
    auto &world=session.game().environment();
    // chrPropTick uses a 6 rad/s pulse and square-root decay. Evaluate
    // once for all views, then blend only the ambient lighting term.
    const unsigned phase=unsigned(float(time.level)*32.59493f+.5f)&2047;
    const float pulse=.75f+.25f*std::sin(phase*(6.283185307f/2048));
    effects.beginHands();
    // Collection and switching can change the final choice after pose sampling.
    for (unsigned i=0;i<count;++i) {
        auto &a=actors[i];
        const auto *mesh=a.contactMesh;
        if (a.active && a.pose.strike.clip && !contactPose(i)) return false;
        if (!a.sampled || !a.active) orient(i);
        // An impact can change a pose already sampled for collision.
        // Refresh its reserved joints once, after all contacts for this tick.
        if (a.sampled && ((!a.active && a.deathClip) ||
                          (time.elapsed && a.pose.reactionTicks==MotionPose::reactionLength)) &&
            !a.pose.evaluate(*mesh,a.sampled,mesh->jointCount)) return false;
        const unsigned mask=!a.active && !a.deathClip ? 0 : i<local ? 15u^(1u<<i) : 15u;
        Instance instance{mesh,{},nullptr,nullptr,{},mesh->jointCount,uint8_t(mask),&a.pose};
        instance.appearance=uint16_t((rules.cheats&0x2007)|(a.detached ? 0x2000 : 0));
        instance.actor=&a.palette;
        a.lighting.spawnColor={};
        const unsigned shieldTeam=a.settings.team;
        if (a.active && a.protectionTicks && (rules.flags&1) && shieldTeam>=1 && shieldTeam<=4) {
            constexpr float low=64.f/255;
            constexpr Float4 colors[]={{1,low,low,0},{low,low,1,0},
                                       {1,1,low,0},{low,1,1,0}};
            auto &c=a.lighting.spawnColor;
            c=colors[shieldTeam-1];
            c.w=pulse*std::sqrt(a.protectionTicks/150.f);
        }
        // chrPropTickAfter ties both special effects to the long scream.
        // Keep the same sampled joints for collision, the body and the flares.
        const auto &motion=a.action.splitter;
        if (a.active && motion.clip==SplitterMotion::Scream && a.movementId==SplitterMotion::Scream) {
            const float t=a.pose.current.seconds;
            if (t>=1.3f && t<3.5f) {
                const float strength=.7f*Effects::wave(1.57079633f*(1+(t-1.3f)/2.2f));
                a.lighting.spawnColor=motion.radius ? Float4{1,220.f/255,196.f/255,strength} :
                                                      Float4{128.f/255,128.f/255,1,strength};
            }
            if (motion.radius && t>=.7f && t<3.3f) {
                effects.charge(a.palette,t,a.feet,nullptr);
                ++actions.radiusFrames;
            } else if (!motion.radius && t>=1.5f && t<2.3f) {
                const auto *joints=contactPose(i);
                if (!joints || *mesh->rigCount()<=10) return false;
                Point hands[2];
                for (unsigned side=0;side<2;++side) {
                    const auto &p=joints[mesh->rig()[side ? 10 : 6].output].world.rows[3];
                    hands[side]={p.x,p.y,p.z};
                }
                effects.charge(a.palette,t,a.feet,hands);
                ++actions.handFrames;
            }
        }
        instance.actorClips=a.actorClips;
        instance.sampled=a.sampled;
        objects[i]={instance,a.model,&a.room,1,&a.lighting};
        auto &body=objects[i].object;
        const auto &inv=equipment(i);
        const unsigned visible=i<local ? (a.action.selected ? a.action.selected : a.action.leftChoice) :
                               a.splitter(rules) ? 0 : inv.selected;
        if (i<local && a.active && (visible || a.pose.strike.clip)) {
            // A first-person model needs lighting even if no other player
            // sees the body. World preparation inherits this palette.
            world.shadeActor(body,a.lighting,a.room);
            objects[i].lighting=nullptr;
        }
        if (!a.active || !(body.playerMask&((1u<<local)-1))) continue;
        const auto &game=session.game();
        const bool bag=inv.bag<game.itemCount();
        if (!visible && !bag) continue;
        auto &item=a.carried;
        item.bag=bag;
        if (bag) {
            // Pickup immediately occupies the left socket even during a gun change.
            const bool armed=i<local ? a.action.selected!=0 : visible && rules.gunAllowed(inv.bag);
            item.first=armed ? 0 : 1;
            item.count=armed ? 2 : 1;
            ++foreground.carriedBags;
        } else {
            item.first=i<local && !a.action.selected ? 1 : 0;
            item.count=i<local ? unsigned(bool(a.action.selected))+unsigned(bool(a.action.leftChoice))
                               : inv.leftAvailable ? game.map().equipment(inv.selected).hands : 1;
        }
        for (unsigned h=0;h<item.count;++h) {
            const bool objective=bag && h+1==item.count;
            const unsigned choice=i<local ? a.action.weapon(h+item.first) : visible;
            const unsigned id=objective ? game.itemModel(inv.bag) : game.carriedModel(choice);
            item.mesh[h]=world.model(id);
            item.layers[h]=world.modelLayers(id);
            if (!item.mesh[h] || !item.layers[h] || *item.mesh[h]->shapeCount()) return false;
        }
        item.flashes=(i<local || a.action.selected==visible) ?
            a.action.muzzle.visible(time.level,time.elapsed)>>item.first : 0;
        body.carried=&item;
        ++foreground.carried;
        foreground.pairedActors+=!bag && item.count==2;
    }
    unsigned placements=count;
    placeBodies(placements);
    if (extraCount) std::copy_n(extra,extraCount,objects.get()+placements);
    placements+=extraCount;
    if (!placeFlights(placements)) return false;
    world.clearLights();
    for (unsigned i=0;i<flying && i<20;++i) {
        const auto &f=flights[i];
        Float4 color{};
        switch (f.kind) {
        case 2: case 3: case 4: color={1,1,.4f,0}; break;
        case 5: color={1,0,0,0}; break;
        case 6: color={0,1,0,0}; break;
        case 7: color={0,0,1,0}; break;
        case 8: color={1,1,.5f,0}; break;
        case 13: color={.2f,.2f,.2f,0}; break;
        case 10: case 11: case 17: case 18: color={.3f,.3f,.1f,0}; break;
        default: continue;
        }
        world.addLight({{f.origin.x,f.origin.y,f.origin.z,1},color});
    }
    auto prepare=[](const Camera *cameras,unsigned players,void *context) {
        auto &r=*static_cast<Roster *>(context);
        r.effects.prepare(cameras,r.session.game().local().views,players,r.time.elapsed!=0,
                          r.session.game().environment().graph(),r.session.game().environment().collision());
        r.effects.prepareStreaks(cameras,r.flights.get(),r.flying,r.time.level);
        r.hudState.prepare(r);
    };
    effects.light(world);
    extraOverlay = hud;
    overlayContext = context;
    auto drawEffects=[](Commands &out,const Camera *cameras,unsigned players,void *context) {
        auto &fx=static_cast<Roster *>(context)->effects;
        const auto smoke=fx.stats.smokeSubmitted,explosions=fx.stats.explosionViews;
        if (!fx.drawViews(out,cameras,players)) return false;
        if (out.owner) out.owner->recordParticles(fx.stats.smokeSubmitted-smoke,
                                                 fx.stats.explosionViews-explosions,
                                                 fx.spherePixels,fx.impactBounds,fx.sphereClips,
                                                 fx.ringPixels,fx.starPixels,fx.trailBounds,fx.explosionPixels);
        return true;
    };
    return session.submit(objects.get(),placements,clearColor,{prepare,drawOverlay,this,drawEffects});
}
}
