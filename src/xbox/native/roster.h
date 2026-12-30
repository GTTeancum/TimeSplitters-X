#pragma once
#include "session.h"
#include "hud.h"
#include "effects.h"

namespace tsx {
struct Destination {
    enum Kind { Hold, Position, Waypoint, Actor, Item, Base } kind = Hold;
    unsigned index = 0;
    Point point{};
    bool run = true;
};

struct ObjectiveState {
    enum Outcome { Playing, EscortArrived, EscortLost, TimeExpired, BasesLost, PlayersLost,
                   ScoreReached, MissionComplete, ChallengePassed, ChallengeFailed, EndedByPlayer };
    Outcome outcome = Playing;
    unsigned escort = ~0u, routeIndex = 0, base = 0;
    unsigned deadline = 0, outsideUntil[4]{}, eliminated = 0;
};

struct Standing {
    unsigned id;
    int score;
};

// Only the four human seats can open the two opponent boards.
struct Opponents {
    static constexpr unsigned slots=18;
    using Rows=Standing[slots];
    int against[4][slots]{}, by[4][slots]{};
    constexpr void record(unsigned source,unsigned victim,unsigned local) {
        if (source>=slots || victim>=slots) return;
        if (source<local && source<4) ++against[source][victim];
        if (victim<local && victim<4) ++by[victim][source];
    }
    unsigned ranked(unsigned seat,bool kills,Rows &rows) const;
};

struct Standings {
    Opponents opponents{};
    Standing individuals[108]{}, teams[108]{};
    unsigned teamCount = 0, carrier = ~0u, firstPoint = ~0u;
    unsigned scoreLimit = 0, remainingTicks = 0, secondsNotice = 0, pointsNotice = 0;
    unsigned timeWarnings = 0, scoreWarnings = 0, revisions = 0;
};

// chrNew classifies the original Story character before costume changes.
constexpr bool undeadClass(unsigned id)
{
    return (id>=40 && id<=44) || id==60 || id==61 || id==64;
}
// chrNew class 1 is limited to undead NPCs in these encounters.
constexpr bool undeadAttackClass(unsigned id,unsigned mode,unsigned flags,unsigned level)
{
    return undeadClass(id) && (mode==7 || (flags&0x100) || (mode==6 && level==8));
}
constexpr bool splitterClass(unsigned id) { return id>=69 && id<=72; }
constexpr bool splitterAttackClass(unsigned id,unsigned mode,unsigned flags)
{
    return splitterClass(id) && (mode==7 || (flags&0x400));
}
constexpr bool storyAppearance(unsigned id)
{
    return undeadClass(id) || splitterClass(id);
}

struct StoryPost {
    enum Role : uint8_t { Pursue, Patrol, Right, Left, Crouch, Sentry, WallRight, WallLeft, Window, Pillar };
    uint16_t start, trigger;
    uint8_t character, choice, difficulties;
    Role role;
    uint8_t options, awake, length, ordinal;
    uint16_t route[8];
    bool ordinaryGuard() const { return character<79 && !storyAppearance(character); }
};

struct StoryWave {
    struct Record {
        uint16_t trigger, start, watch;
        uint8_t character, choice, difficulties;
        StoryPost::Role role;
        uint8_t options, simultaneous, total, nearDistance, farDistance, flags;
        float delay;
    } data;
    unsigned model=0, clipOffset=0, spawned=0, alive=0, headModel=~0u, original=0;
    float scale=1, remaining=0;
    bool activated=false;
};

struct LastStand {
    static constexpr unsigned limit=15;
    struct Site {
        uint16_t waypoint;
        uint8_t group,character,alternate,choice,sentry,pad;
    };
    struct Model { unsigned model,clipOffset; float scale; unsigned headModel=~0u; };
    struct Wave { float delay,reference; uint16_t first; uint8_t count,repeats; };
    struct Batch { uint8_t amount,group,target,pad; float spacing,pause; };
    struct Header {
        char magic[4];
        uint8_t level,sites,waves,batches;
        int32_t extra;
        float minimum,maximum;
    } header{};
    Site sites[36]{};
    Model models[36]{};
    Wave waves[7]{};
    Batch batches[30]{};
    unsigned index=0,number=1,batch=0,repetition=0,issued=0,spawns=0,extras=0;
    unsigned peak=0,occupiedStarts=0,bonus=0,bonusSeats=0;
    unsigned sentries=0,swipes=0,sweeps=0,swipeHits=0;
    float elapsed=0,delay=0,interval=0,extraDelay=-1;
    bool read(unsigned level,bool alternate);
};

struct Participant {
    unsigned character, team;
    int startReference = -1;
    float runSpeed = 8, walkSpeed = 4, turnSpeed = 8, acceleration = 0.25f;
    unsigned skill = 2;
    bool autonomous = true;
    unsigned startingChoice = 0;
    uint32_t hudColor = 0; // RGB, zero selects the match palette
    StoryPost post{};
    unsigned handicap=3;
};

constexpr unsigned spawnClass(unsigned id,unsigned mode,unsigned flags,unsigned level,bool npc)
{
    return id>=79 ? 3 : splitterAttackClass(id,mode,flags) ? 2 :
        npc && undeadAttackClass(id,mode,flags,level) ? 1 : 0;
}
static_assert(spawnClass(36,7,0,14,true)==0 && spawnClass(40,7,0,8,true)==1 &&
              spawnClass(69,7,0,14,true)==2 && spawnClass(79,7,0,14,true)==3);
bool loadStoryCast(MatchSetup &setup,Participant *members,unsigned &count);

struct Hit {
    unsigned source = ~0u;
    float amount = 0;
    int animationClass = 0;
    unsigned part = 0;
    bool blast = false, fromBehind = false;
    Point direction{},contact{};
    bool hasContact=false;
};

struct HandRecoil {
    // gunUpdateParts advances the mechanism separately from trigger
    // cooldown. A dry magazine parks it at -1 until the next real shot.
    int shotAge=-1;
    constexpr void advanceShot() {
        if (shotAge>=0 && shotAge<65535) ++shotAge;
    }
    constexpr bool guarded(unsigned delay) const {
        return shotAge>=0 && unsigned(shotAge)<=delay;
    }
    float kick=0, pitch=0, vibration=0, drift=0, motor=0, slide=0;
    float flashAngle=0;
    unsigned drum=0;
    // playerFireShots centers and doubles X and Y, but Z is a
    // one-way impulse. Consume the three random samples in axis order.
    constexpr void startDrift(float scale,Point sample) {
        displacement={};
        velocity={(2.f*sample.x-1.f)*scale,(2.f*sample.y-1.f)*scale,sample.z*.7f*scale};
        drift=1;
    }
    constexpr void recover(const ActionRule &mode) {
        kick*=mode.recovery*.9f;
        pitch*=mode.recovery*.9f;
        vibration*=mode.vibrationDecay*.9f;
        motor*=mode.motorDecay*.9f;
        drift*=mode.driftDecay*.9f;
        displacement.x+=velocity.x;
        displacement.y+=velocity.y;
        displacement.z+=velocity.z;
    }
    constexpr void fillDrum(unsigned rounds) {
        drum=rounds ? 1u<<2 : 0;
        for (unsigned i=1;i<rounds && i<8;++i) drum|=1u<<(10-i);
        spin=spinSpeed=0;
    }
    // resetPlayerGunReload clears the firing mechanism independently
    // of the trigger cooldown and the live recoil impulse.
    constexpr void resetReload(int weapon,unsigned rounds) {
        lever[0]=lever[1]=0;
        shotAge=-1;
        spent=0;
        pumpPending=false;
        if (weapon==11 || weapon==13) fillDrum(rounds);
    }
    float spin=0, spinSpeed=0, lever[2]{};
    unsigned stage=0, spent=0;
    Point displacement{}, velocity{};
    bool alternate=false, dry=false, pumpPending=false, pending=false;
};
// gunUpdate reads pitch before gunUpdateParts releases a delayed shot.
// Translation and motor strength are read after release, before recovery.
// Keep only the local hands' current samples, independent of render rate.
struct RecoilPose {
    Point drift{};
    float pitch=0, kick=0, shake=0, motor=0;
    float amplitude=0, roll=0;
    float slide=0, spin=0, lever[2]{};
    // gunUpdateParts builds part matrices after the mechanical update,
    // before an ordinary trigger can change the live hand again.
    constexpr void mechanism(const HandRecoil &r) {
        slide=r.slide;
        spin=r.spin;
        lever[0]=r.lever[0];
        lever[1]=r.lever[1];
    }
    constexpr void sway(float wave,unsigned hand) {
        roll=-2.f+(hand ? -1.f : 1.f)*(wave-.5f)*amplitude;
    }
    constexpr void translation(const HandRecoil &r,const ActionRule &mode) {
        drift={r.displacement.x*r.drift,r.displacement.y*r.drift,r.displacement.z*r.drift};
        kick=r.kick;
        shake=mode.vibration*r.vibration;
        motor=r.motor;
    }
    constexpr void sample(const HandRecoil &r,const ActionRule &mode) {
        pitch=r.pitch;
        translation(r,mode);
    }
};
struct ReloadMotion {
    // One simulation tick is 20 units. This retains the fractional stage
    // boundaries of the break-action sequence without frame-rate rounding.
    unsigned elapsed=0, duration=0;
    float drop=0, pitch=0, roll=0;
    // Test the upcoming transition. The ordinary reload resets at
    // the bottom of the stroke. The break action resets at both stops.
    constexpr bool resetsMechanism(int weapon) const {
        if (!duration) return false;
        if (weapon!=24) return elapsed+20==duration/2;
        return (elapsed<117 && elapsed+20>=117) || (elapsed<312 && elapsed+20>=312);
    }
    bool advance(int weapon);
};
// gunUpdate states 2/3 (lower and exchange) and 5/6 (draw and raise).
// Advance on the simulation clock even when several ticks share a display.
struct WeaponChange {
    enum Phase { Ready, Lower, Exchange, Draw, Stow, Raise } phase=Ready;
    unsigned tick=0;
    float depth=0;
    constexpr bool stowed() {
        depth=1;
        return ++tick==24;
    }
    bool busy() const { return phase!=Ready; }
    // gunUpdate installs the new sight at the end of the raise.
    // A weapon being lowered still owns the previous sight.
    constexpr unsigned sight(unsigned weapon) const {
        return phase==Draw || phase==Raise ? 0 : weapon;
    }
};
// gunUpdate states 15 through 19. Release is checked only after both
// ignition motions. The projectile clock includes time spent holding it.
struct TntFuse {
    enum Phase { Idle, Strike, Lift, Burning, Stow, Raise } phase=Idle;
    enum Event { None, Scratch, Ignite, Throw, Expire };
    float seconds=0;
    constexpr Event advance(ReloadMotion &pose,bool held,bool released,bool spare) {
        const float tick=1.f/60;
        pose={};
        if (phase==Strike || phase==Lift) {
            const float depth=phase==Strike ? seconds/.2f : 1-seconds/.2f;
            pose.drop=.1f*depth;
            pose.roll=-50*depth;
            seconds+=tick;
            if (seconds<.2f) return None;
            seconds=0;
            phase=phase==Strike ? Lift : Burning;
            return phase==Lift ? Scratch : Ignite;
        }
        if (phase==Burning) {
            seconds+=tick;
            if (seconds<1.7f && held && !released) return None;
            const auto event=seconds>=1.7f ? Expire : Throw;
            phase=Stow;
            seconds=.4f;
            return event;
        }
        if (phase==Stow) {
            pose.drop=.4f;
            pose.pitch=90;
            seconds-=tick;
            if (seconds<=0) { seconds=0; phase=spare ? Raise : Idle; }
        } else if (phase==Raise) {
            const float depth=1-seconds/.35f;
            pose.drop=.4f*depth;
            pose.pitch=90*depth;
            seconds+=tick;
            if (seconds>=.35f) *this={};
        }
        return None;
    }
};
// Both camera-space and carried weapons read the same release event.
// A presentation can cover multiple simulation ticks or none at all.
struct MuzzlePulse {
    unsigned tick=0, hands=0;
    constexpr void fire(unsigned now,unsigned side,unsigned kind) {
        if (ActionRule::thrown(kind) || ActionRule::attached(kind)) return;
        if (tick!=now) hands=0;
        tick=now;
        hands|=1u<<side;
    }
    constexpr void hide(unsigned side) { hands&=~(1u<<side); }
    constexpr unsigned visible(unsigned now,unsigned elapsed) const {
        return elapsed && tick==now ? hands : 0;
    }
};
// Clip IDs in the shared TimeSplitter bank are independent of costume.
struct SplitterMotion {
    enum Clip : uint16_t { Run=530, LowRun=533, Bound=534, Walk=538, Rise=549,
                           Scream=553, ShortScream=554, Shoot=555, Stand=556, Lower=559,
                           TurnLeft=560, TurnRight=561 };
    Clip clip=Stand, pursuit=LowRun;
    unsigned voiceDelay=0, handTicks=0, handStreams[2]{};
    bool closing=false, idleVoice=false, radius=false;
    constexpr bool turning() const { return clip==TurnLeft || clip==TurnRight; }
    static constexpr Clip idle(float draw) {
        return draw<.6f ? Stand : draw<.8f ? Scream : ShortScream;
    }
    static constexpr Clip face(float delta) {
        // anglediff uses current minus requested yaw, opposite to walk.
        return delta>45 ? TurnLeft : delta< -45 ? TurnRight : Stand;
    }
    constexpr bool running() const { return clip==LowRun || clip==Bound; }
    constexpr bool committed() const { return clip==Rise || (clip==Scream && !idleVoice) || clip==Shoot; }
    constexpr void advance(bool target,bool complete,bool close,float speed) {
        if (committed()) {
            if (!complete) return;
            if (clip==Rise) { clip=Scream; voiceDelay=65; return; }
            if (clip==Scream && target) { clip=Shoot; return; }
            clip=Stand;
        }
        if (!target) {
            closing=false;
            clip=speed>3 ? Run : speed>0 ? Walk : Stand;
        } else if (running()) {
            closing|=close;
            if (closing && complete) { clip=Rise; closing=false; }
        } else if (clip==Lower) {
            // An approach inside nine metres can skip the low run.
            // Once the run begins, state 1 waits for stride completion.
            if (close && !complete) clip=Shoot;
            else if (complete) { clip=pursuit; closing=close; }
        } else clip=Lower;
    }
};
// attack uses the first two fields at 0x380920 for pursuit and
// enemyGunUpdate uses the last one for the number of cover shots.
struct AttackRange {
    uint8_t inner, outer, burst;
    constexpr bool stop(float distance2,float height,bool settled) const {
        // State 2 brakes below the midpoint or across a height change
        // above 1.5. State 7 keeps the stance until outer + 1.
        const float limit=settled ? outer+1.f :
            (height>1.5f || height<-1.5f) ? float(outer) : (inner+outer)*.5f;
        return settled ? distance2<=limit*limit : distance2<limit*limit;
    }
};
inline constexpr AttackRange attackRanges[]={
    {8,18,2},{8,25,6},{10,25,6},{12,40,1},{8,25,6},{12,25,6},
    {8,25,15},{8,25,6},{12,40,1},{8,18,3},{8,25,15},{8,25,1},
    {12,25,1},{12,25,1},{6,12,1},{6,12,1},{6,12,1},{10,22,1},
    {10,22,1},{8,25,6},{12,35,2},{8,25,10},{8,18,1},{8,18,2},
    {12,25,2},{8,18,1}
};
constexpr const AttackRange *attackRange(int weapon) {
    return unsigned(weapon)<sizeof attackRanges/sizeof *attackRanges ? &attackRanges[weapon] : nullptr;
}
static_assert(attackRange(0)->stop(168,0,false) && !attackRange(0)->stop(169,0,false) &&
              attackRange(0)->stop(361,0,true) && !attackRange(0)->stop(362,0,true) &&
              !attackRange(0)->stop(225,1.5f,false) && attackRange(0)->stop(225,-1.6f,false) &&
              attackRange(3)->stop(625,0,false) && !attackRange(3)->stop(676,0,false));

struct ActionState {
    unsigned rangedTarget=~0u;
    int rangedWeapon=-1;
    WeaponChange change[2]{};
    ReloadMotion reload[2]{};
    unsigned leftChoice=0;
    unsigned weapon(unsigned side) const { return side ? leftChoice : selected; }
    bool armed() const { return selected || leftChoice; }
    bool needsCycle=false;
    unsigned selected = 0, target = ~0u, reactionTicks = 0;
    bool fireRequested=false;
    SplitterMotion splitter{};
    unsigned age[2]{}, hand = 0;
    HandRecoil recoil[2]{};
    MuzzlePulse muzzle{};
    bool aiming = false;
};

struct Flight {
    Point origin, velocity;
    unsigned source, kind, age;
    float power;
    unsigned rebounds=0, trailHandle=0, mount=~0u;
    float ricochet=0;
    uint16_t room=0;
    // One-based local hand. Consumed by the first advanceFlight in the
    // same tick, before the next round of weapon updates can reuse its hit.
    uint8_t blockedHand=0;
    Point observerOffset{};
    Point axis{};
    float angle=0, spin=0;
    Point rotation{}, angularVelocity{};
    unsigned fadeTicks=0;
    unsigned sparkHandle=0;
    float elapsedSeconds=0;
    bool settled=false;
    struct Attachment {
        unsigned host=~0u, generation=0, model=0, stage=0, sounds=0;
        unsigned vertices[3]{}; // Bits 0..15 select a point, bits 16..23 select its pose joint.
        Point weights{}, normal{0,1,0};
        float facing=1, floor=0;
        struct Piece { Point center{}, velocity{}, rotation{}; uint16_t room=0; } clip, core;
        bool triggered=false, linked=true;
    } attachment{};
};

struct ActionStats {
    unsigned playerAttempts[2]{}, pairedWaits=0;
    unsigned punches=0,punchHits=0;
    unsigned pressRefills=0, idleRefills=0, manualRefills=0, heldDry=0, reserveClicks=0;
    unsigned cycleInputs=0,bagChoices=0,restrictedChoices=0;
    unsigned bagLower=0,stows=0,redraws=0;
    unsigned lowered=0,raised=0,triggerDuringChange=0,staggeredTicks=0,mixedTicks=0;
    unsigned aimChecks, aimBlocks, aimCandidates, aimRejected, aimTicks, assistedShots, manualSightShots;
    unsigned sightRays, sightActors, sightBases, sightSurfaces, sightMisses;
    unsigned sightHands[4],sightTicks[4],sightBeyondCamera;
    unsigned sightDeaths,deathSightViews,lastSightDeath,lastDeathSightView;
    unsigned sightLeftShots,sightRightShots,localRespawns;
    unsigned bodyQueries, bodySlots, bodyCandidates;
    unsigned stances[10], muzzleShots, lowTargets, posedTargets, alignmentWait;
    unsigned hiddenVolleys, hiddenContacts, hiddenAccepted, hiddenStorySkips;
    unsigned storyHits, rawImpactChanges, easyUndeadFinishes, pairedMotorTicks;
    float storyRaw, storyScaled;
    unsigned obscuredUpdates, obscuredResets;
    unsigned rangeStops=0, rangeHolds=0, rangeLost=0, rangeDepartures=0;
    unsigned reactionSamples, reactionResets, objectWaits, plantedShots, chestShots;
    unsigned blendWait, bearingWait;
    unsigned poseWait, specialPoseWait, undeadStops, leftAttempts, pairedAttempts, splitterCasts, splitterReleases;
    unsigned lowRuns, bounds, rises, screams, idleVocals, turns, handFrames, radiusFrames;
    unsigned npcVolleys, npcPellets, splitterShots, npcProjectiles;
    unsigned emitted, peak, exhausted, stopped, expired, specialRequests, reloads;
    unsigned windups, windupShots[2], lateShots;
    unsigned cycles, breakActions, completedReloads, leftShots, leftReloads;
    unsigned mechanismResets[2], leverReturns;
    unsigned candidates, samples, reused, parts, triangles, contacts, reactions;
    unsigned contactBlocks, contactPoints;
    unsigned chainBursts, chainReleased, chainBlocked, sceneryPulses, gunsDestroyed;
    unsigned bursts, rebounds, pulses, affected, obstructed, outerContacts;
    unsigned reflectedLines=0,reflectedPulses=0,glassStops=0;
    unsigned flightPlacements, flightCrossings;
    unsigned throws, settled, faded, timedThrows, timedBursts;
    unsigned mounted, released, manual, proximity;
    unsigned heldDetonations, deathMines, emptyDetonators;
};

struct RoundStats {
    float metres=0;
    unsigned equipmentWeight=0, leadingTicks=0, ricochetHits=0;
    unsigned creditedKills=0;
    constexpr void holdWeapon(unsigned rank,unsigned ticks) {
        if (rank<100) equipmentWeight+=(100-rank)*ticks;
    }
    unsigned fired=0, connected=0, head=0, body=0, arms=0, legs=0;
    unsigned fallenHits=0;
    constexpr void shotContact(unsigned part,bool fallen) {
        if (connected<fired) ++connected;
        if (fallen) ++fallenHits;
        switch (part) {
        case 1: ++body; break;
        case 2: ++head; break;
        case 3: case 4: ++arms; break;
        case 5: case 6: ++legs; break;
        }
    }
    constexpr float fallenRatio() const { return connected ? float(fallenHits)/connected : 0; }
    constexpr bool maniac() const { return fired>30 && fallenRatio()>.1f; }
    unsigned punches=0, punched=0, suicides=0, secured=0;
    unsigned friendlyHits=0, healthPickups=0, armourPickups=0;
    unsigned life=0, bestLife=0, bestThree=0, spree=0, bestSpree=0;
    unsigned recent[20]{};
    void killed(unsigned tick);
    // StatsKillMade records only completed lives. Keep the current
    // interval separate from the kill streak for this life.
    unsigned aliveTicks=0, shortest=~0u, longest=0;
    constexpr void lost() {
        if (aliveTicks<shortest) shortest=aliveTicks;
        if (aliveTicks>longest) longest=aliveTicks;
        aliveTicks=life=spree=0;
    }
    float accuracy() const { return fired ? float(connected)/fired : 0; }
};

struct PlayerStats {
    unsigned held[33]{}, earned[2]{}, glass=0;
    unsigned heads=0, punchedOff=0, dispatched=0;
    unsigned cyclePresses=0, aimedKills=0, crouchTicks=0;
    unsigned weaponsTaken=0,seenTicks=0;
    constexpr bool dodger(unsigned ticks) const {
        return ticks && float(crouchTicks)/ticks*15.f>=1;
    }
    constexpr bool marksman(unsigned creditedKills) const {
        return aimedKills>4 && creditedKills && float(aimedKills)/creditedKills>.3f;
    }
    float forwardMetres=0,backMetres=0,sideMetres=0,airSeconds=0;
    constexpr void travel(float forward,float strafe,bool airborne) {
        if (forward>0) forwardMetres+=forward*(8.f/60);
        else backMetres-=forward*(8.f/60);
        sideMetres+=(strafe<0 ? -strafe : strafe)*(7.f/60);
        if (airborne) airSeconds+=1.f/60;
    }
    const char *awards[3]{};
    unsigned favorite() const {
        unsigned best=0;
        for (unsigned i=1;i<33;++i) if (held[i]>held[best]) best=i;
        return best;
    }
};

struct Character {
    RoundStats stats{};
    enum class Entrance { Waiting, Moving, Exposed, Returning, Mobile };
    Entrance entrance=Entrance::Waiting;
    enum class Cover { Idle, Down, Ready, Firing, Crate, Throw, Pursue };
    Cover cover=Cover::Idle;
    bool guarding() const { return cover!=Cover::Idle && cover!=Cover::Pursue; }
    bool scriptedPose() const { return action.splitter.committed() || cover==Cover::Crate || cover==Cover::Throw; }
    unsigned coverShots=0, postClip=0;
    bool grenadeReleased=false;
    float coverDelay=0, postYaw=0;
    Point postFeet{};
    Participant settings;
    bool splitter(const Rules &rules) const {
        return splitterAttackClass(rules.mode==7 ? settings.post.character : settings.character,
                                   rules.mode,rules.flags);
    }
    unsigned initialMotion(const Rules &rules,bool npc) {
        incomingClip=0;
        if (npc && splitter(rules)) return activeClip=movementId=SplitterMotion::Stand;
        movementId=3;
        return activeClip=clipOffset+3;
    }
    MotionPose pose{};
    const Mesh *contactMesh=nullptr;
    float contactWidth=0;
    Joint *sampled=nullptr;
    ActorPalette palette;
    Carried carried{};
    Clip actorClips[4]{};
    ActorLighting lighting{};
    Inventory inventory{};
    float alignment[4]{};
    unsigned seenBy=0, stance=0;
    uint16_t movementId=3, incomingId=0;
    // Motion data may be shared by clips with different firing permissions.
    uint16_t activeClip=0, incomingClip=0;
    float movementBlend=.1f;
    unsigned painTicks=0;
    float impact=0, impactDecay=0;
    ActionState action{};
    Destination goal{};
    Point feet{};
    float yaw = 0, speed = 0, vertical = 0, scale = 1;
    unsigned model = 0, clipOffset = 0, contacts = 0;
    unsigned droppedAmmo=0;
    unsigned blockedRoutes = 0, stationaryTicks = 0;
    unsigned kills = 0, deaths = 0, choices = 0, routeFailures = 0;
    // hudShowScore starts at one and mirrors the outgoing slide on refresh.
    struct ScorePanel {
        unsigned elapsed=0, duration=0;
        constexpr void show(unsigned ticks) {
            duration=ticks;
            if (!elapsed) elapsed=1;
            else if (elapsed>=ticks-32) elapsed=ticks-elapsed;
        }
        constexpr void advance(unsigned ticks) {
            if (elapsed && (elapsed+=ticks)>=duration) elapsed=0;
        }
        constexpr unsigned slide() const {
            const unsigned edge=elapsed<duration-elapsed ? elapsed : duration-elapsed;
            return edge<32 ? edge : 32;
        }
    } scorePanel;
    unsigned possessionTicks = 0, rank = 0, teamRank = 0;
    unsigned objectivePoints = 0, respawns = 0, deathClip = 0, lastSource = ~0u;
    unsigned hits = 0, absorbedHits = 0, blockedHits = 0, protectedHits = 0;
    static constexpr unsigned spawnTicks(unsigned mode) { return mode==6 || mode==7 ? 0 : 150; }
    unsigned protectionTicks=0;
    bool respawnPending = false;
    unsigned spawnWait=0;
    int score = 0;
    float recoveryThreshold = 0;
    int nextWaypoint = -1;
    uint16_t room = 0;
    bool active = true, falling = false, detached=false;
    unsigned headModel=~0u;
    unsigned patrolStep=0, storyTarget=~0u;
    unsigned quietTicks=0;
    bool attacking=false;
    bool dormant=false, returningToDuty=false;
    unsigned dutyTicks=0;
    void startPost() {
        dormant=!settings.post.awake;
        if (dormant) palette.visibleViews=0;
    }
    bool holdPost=false, patrolled=false, triggered=false, alerted=false;
    int wave=-1;
    unsigned defenseTarget=~0u;
    struct ZombieMotion {
        Point previous{};
        unsigned clip=0;
        bool tracking=false, connected=false;
    } zombie;
};

class Roster {
    friend struct Hud;
    Hud hudState{};
    Effects effects;
    struct Foreground {
        unsigned partialClears=0, nearBoxes=0;
        unsigned carried=0, pairedActors=0, carriedBags=0, clearPixels=0;
        unsigned alphaFlashes=0, opaqueFlashes=0, rotatedFlashes=0, drumHidden=0;
        unsigned zoomHidden[4]{}, zoomPulses=0;
        unsigned skippedMuzzles=0, previousHands=0, currentHands=0, repeatedHands=0;
        Display::GunSample gunSample{};
        unsigned flashes=0, hidden=0, slidingHands=0, rotatingHands=0, openBarrels=0;
        float phase[4]{}, wave=0;
        bool rising=false;
        Point shake{};
        unsigned swings[2]{}, deferredSlides[2]{};
        RecoilPose recoil[4][2]{};
        TntFuse fuse[4]{};
        unsigned primed=0, released=0, expired=0, quick=0;
        SegmentHit muzzleHit[4][2]{};
        unsigned launches[2]{}, obstructed=0;
        float peakKick[2]{}, peakLift[2]{}, peakDriftX[2]{}, peakDriftY[2]{};
        Matrix release[4][2]{};
        unsigned ejected=0, inserted=0, shellDraws=0, dryClicks=0;
        unsigned views=0, paired=0, draws=0, triangles=0, missing=0;
    } foreground;
    Point handPoint(unsigned slot,unsigned hand,Point marker) const;
    void sparkGun(unsigned slot,unsigned hand);
    void releaseShells(unsigned slot,unsigned hand);
    bool drawForeground(Commands &out,const Camera &camera,unsigned slot);
    struct GunPass;
    bool drawGuns(Commands &out,GunPass &pass,unsigned slot,unsigned first,unsigned hands,bool mixed);
    Display::Overlay extraOverlay = nullptr;
    void *overlayContext = nullptr;
    static bool drawOverlay(Commands &out, const Camera &camera, unsigned slot, void *context);
    struct Definition { char name[48]; uint32_t female; float scale; };
    MotionBank bank;
    Session &session;
    std::unique_ptr<Character[]> actors;
    // Type 5 shares the spawn effect limit with arrivals. Never retain a pointer
    // into a character slot after its owner respawns or a wave reuses it.
    static constexpr unsigned corpseLimit=14;
    struct Corpse {
        unsigned remaining=0, duration=0, model=0;
        unsigned arrival=~0u, style=0;
        uint16_t room=0, appearance=0;
        MotionPose pose{};
        Joint joints[32];
        ActorPalette palette{};
        ActorLighting lighting{};
        Clip clips[4]{};
    };
    std::unique_ptr<Corpse[]> corpses;
    unsigned bodiesCreated=0, shortFades=0, bodiesSkipped=0;
    unsigned arrivals[5]{}, spawnFull=0, waitTicks=0;
    bool openingSpawns=false;
    void pickupArrival(const ItemEvent &event);
    void appear(unsigned slot);
    void advanceSpawns();
    bool leaveBody(unsigned slot);
    void placeBodies(unsigned &placements);
    std::unique_ptr<Placement[]> objects;
    std::unique_ptr<Collector[]> collectors;
    unsigned local = 0, count = 0, extraCapacity = 0;
    unsigned botSkillTotal=0;
    float contactRadius=1;
    // Dying actors have left the movement grid. Only direct rays need them.
    BodyPool::Candidates fallingTargets{};
    void trackFalling(unsigned i) { fallingTargets.bits[i/32]|=1u<<(i%32); }
    BodyPool::Candidates contactCandidates(Point from,Point to,float radius);
    std::unique_ptr<StoryWave[]> waves;
    unsigned waveCount=0, fixedCount=0, wavePeak=0, missedSpawns=0;
    uint32_t inactiveSpeeds[4]{};
    bool storySpawnPending=false;
    unsigned storySpawnDraws=0;
    void spawnStoryPosts();
    LastStand stand{};
    bool advanceStand();
    bool spawnStand(unsigned group,unsigned target,bool extra);
    unsigned grenadeStarts=0, grenadeReleases=0, grenadeHidden=0;
    unsigned crateStarts=0,crateBursts=0;
    unsigned windowBursts=0,crouchBursts=0,coverAttempts=0,ducks=0;
    unsigned wallBursts=0, wallAttempts=0;
    unsigned entrances=0, returnsToCover=0, transformations=0;
    bool loadWaves(unsigned level,unsigned difficulty);
    int waveStart(const StoryWave::Record &data);
    bool advanceWaves();
    FrameTime time{};
    uint32_t roundEndTick=0;
    void animateLocals();
    bool simulateTick();
    Rules rules{};
    const Challenge *scenario=nullptr;
    int challengeValue=0;
    unsigned hurryTick=0;
    void evaluateChallenge();
    ObjectiveState objective{};
    Standings standings{};
    static constexpr unsigned flightLimit=Effects::flightLimit;
    static constexpr unsigned caseLimit=10;
    static constexpr unsigned headLimit=16;
    static constexpr unsigned spawnLimit=100;
    static constexpr unsigned flightPieces=flightLimit*ActionRule::pieces(16)+caseLimit+headLimit+spawnLimit;
    struct SpawnMesh {
        Point center;
        uint16_t room,model;
        int age;
        unsigned duration,initialAngle,gradient,delay;
        ColumnColors colors{};
    };
    SpawnMesh spawnMeshes[spawnLimit]{};
    unsigned columnNegative=0,columnLeaks=0;
    unsigned meshCount=0,meshDrops=0,meshDraws=0,turnFrames[3]{},columnFrames[3]{};
    void emitSpawn(unsigned slot,unsigned type);
    bool placeSpawns(unsigned &placements,unsigned &used);
    struct Detached {
        Matrix basis;
        Point center,velocity,rotation,spin;
        unsigned age,model;
        uint16_t room;
    };
    struct HeadPool {
        Detached items[headLimit]{};
        unsigned first=0,count=0,spawned=0,evicted=0,bounces=0,draws=0;
    } heads;
    void detach(unsigned slot,Point direction);
    void tickHeads();
    struct SpentCase {
        Matrix basis;
        Point center,velocity,rotation,spin;
        float floor;
        unsigned age,model;
        uint16_t room;
    };
    struct CasePool {
        SpentCase items[caseLimit]{};
        unsigned first=0, count=0, spawned=0, recycled=0, bounces=0, placements=0;
        Random variation{};
        Point movement[4]{}, lastPort[4][2]{};
        uint16_t lastRoom[4][2]{};
    } cases;
    void ejectCase(unsigned slot,unsigned hand,bool unloading=false);
    void advanceCase(SpentCase &piece);
    void tickCases();
    Point carriedBarrel[33]{};
    uint8_t stanceFlags[33]{};
    std::unique_ptr<Flight[]> flights;
    struct FlightPose { RigidPose pose; Clip windows[4]; };
    std::unique_ptr<FlightPose[]> flightPoses;
    bool placeFlights(unsigned &placements);
    struct Burst {
        Point center;
        unsigned source, kind;
    };
    // Each target breaks at most once. Keep destruction events in order
    // outside the flight pool, even when every projectile bursts at once.
    struct Destruction { Burst event; unsigned cue; };
    std::unique_ptr<Destruction[]> destructions;
    unsigned destroyed=0;
    struct BurstTick {
        Burst events[flightLimit];
        unsigned count, firstTarget, targets;
        const Burst &at(unsigned i,const Destruction *list) const {
            return i<count ? events[i] : list[firstTarget+(i-count)].event;
        }
    };
    static constexpr unsigned burstHistory=67;
    std::unique_ptr<BurstTick[]> bursts;
    unsigned burstCursor=0;
    bool advanceBurstFlight(Flight &f,const SegmentHit *obstruction);
    void burstAt(const Flight &f,Point center,unsigned style);
    bool advanceThrown(Flight &f,const SegmentHit *obstruction);
    bool advanceAttachment(Flight &f,const SegmentHit *obstruction);
    bool advanceProximity(Flight &f);
    void followFlight(Flight &f,Point before);
    void chainMines(Point center);
    void advanceBursts();
    void hitBase(unsigned base,float power,unsigned source,unsigned kind);
    unsigned flying = 0;
    ActionStats actions{};
    bool updateActions();
    bool sampleFailed = false;
    const Joint *contactPose(unsigned slot);
    float traceActor(unsigned slot, Point origin, Point delta, unsigned &region,
                     const Point *previous=nullptr,Point *normal=nullptr,
                     Flight::Attachment *mount=nullptr,Point *contact=nullptr);
    bool actorBlocksGlow(unsigned view,Point eye,Point end);
    bool followAttachment(Flight &f);
    bool moveZombie(unsigned slot,Point destination);
    struct Punch {
        Point previous{};
        unsigned last=~0u;
        bool tracking=false;
    } punches[4];
    void swipePlayer(unsigned slot);
    bool drawPunch(Commands &out,const Camera &camera,unsigned slot);
    void swipeZombie(unsigned slot);
    unsigned aimPair=0;
    // One playerTick eye contact feeds both hands before any gun fires.
    struct ManualSight {
        Point ray{},target{};
        bool hit=false;
    } sights[4];
    float sightReach=0;
    void prepareSights();
    unsigned coopCursor=0, coopPhase=0, coopObserver=~0u;
    unsigned coopChecks=0, coopSwitches=0, sentryRequests=0;
    unsigned sleeperCursor=0, sleeperObserver=~0u;
    unsigned wakeViews=0, wakeRays=0, sleepChecks=0, sleepReturns=0;
    void selectStoryObservers();
    bool wakePost(unsigned slot);
    enum class AimAnchor { Shooter, Visibility, Target };
    static constexpr Point aimAnchor(Point head,AimAnchor anchor) {
        if (anchor==AimAnchor::Visibility) head.y-=.15f;
        else if (anchor==AimAnchor::Target) head.y-=.2f;
        return head;
    }
    bool aimPoint(unsigned slot,Point &point,AimAnchor anchor);
    void checkAimVisibility();
    bool assist(unsigned slot,Point direction,Point &target);
    bool remoteReady(unsigned slot) const;
    unsigned detonateRemote(unsigned slot);
    bool canSelect(unsigned slot,unsigned choice);
    void cycleWeapon(unsigned slot,bool forward);
    unsigned nextLoaded(unsigned slot);
    bool changeWeapon(unsigned slot,unsigned side,unsigned target);
    void act(unsigned slot);
    void releaseGrenade(unsigned slot);
    void enemyFire(unsigned slot,const EquipmentRule &gear,unsigned hands);
    bool advanceFlight(Flight &flight);
    unsigned hitGlass(Point from,Point to,float power,unsigned source,unsigned kind,bool crossing=false,bool *touched=nullptr);
    void crossGlass(unsigned slot,const SlidePath &path);
    struct ShotContact { float fraction=2; unsigned target=~0u,region=0; };
    ShotContact shotContact(unsigned source,Point origin,Point delta,unsigned mount=~0u);
    bool carriedMuzzle(unsigned slot,unsigned hand,Point &origin,Point &forward);
    bool manualTarget(unsigned slot,Point ray,Point &target);
    void discharge(unsigned slot,unsigned hand,Point direction,const Point *target);
    void emit(unsigned slot,unsigned hand,Point origin, Point direction, const ActionRule &rule,bool alternate,bool converged,unsigned blockedHand=0);
    void scoreRound();
    void rankRound();
    void fall(unsigned victim, const Hit &hit);
    struct DeathView {
        Point direction{};
        unsigned target=~0u, candidate=~0u, lane=0;
        float best=-2;
        float eyeHeight=1.7f,inset=.1f,offset=0,stepOffset=0;
        bool searching=false;
    } deathViews[4]{};
    struct Message {
        char line[2][48]{};
        unsigned started=0, revision=0;
    } messages[4][2]{};
    unsigned notices[2]{}, weaponNotices=0, ammoSwitches=0;
    void notify(unsigned seat,const char *text,bool sliding=true,const char *second="");
    const char *actorName(unsigned slot) const;
    const char *playerNames[4]{}, *characterNames[80]{};
    unsigned deathTracks=0, deathSearches=0, deathLowTicks=0, deathNotices=0, respawnRequests=0;
    void beginDeathView(unsigned slot,unsigned source);
    void advanceDeathView(unsigned slot);
    bool advanceLives();
    bool respawn(unsigned slot);
    void setSpawnSpeeds(unsigned slot);
    void rollBotSkill(unsigned slot);
    void equipStart(unsigned slot);
    void updateObjectives();
    void escortDecision(unsigned slot);
    void lastStandDecision(unsigned slot);
    Destination choose(unsigned slot, Destination rejected);
    void decide(unsigned slot);
    void storyDecision(unsigned slot);
    void updateSentry(Character &a);
    void updateCover(unsigned slot,bool visible);
    void informOthers(unsigned slot);
    unsigned storySuggestion(unsigned slot,unsigned proposed);
    unsigned carrierPicks=0, nearestPicks=0, retargets=0, attackCalls=0;
    unsigned warnings=0, heardNear=0, heardRoom=0;
    struct StoryNoise {
        Point point{};
        unsigned fired=0,kind=0;
    } noise[4]{};
    unsigned heardShot=0, sensedClose=0, sawPlayer=0;
    void recordNoise(unsigned source,unsigned kind,Point point);
    bool storyEntrance(unsigned slot);
    bool specialMovement(const Character &a) const;
    unsigned locomotion(unsigned slot,unsigned clip);
    Float4 animate(Character &actor, unsigned clip, float speed, float turn);
    bool holdAttackRange(unsigned slot,unsigned target);
    bool walk(unsigned slot, Point destination, bool run);
    bool walkSplitter(unsigned slot,float turn);
    bool applyTravel(unsigned slot,Float4 move);
    bool pursue(unsigned slot);
    void orient(unsigned slot);
public:
    explicit Roster(Session &s) : session(s) {}
    ~Roster() { end(); }
    void end();
    bool start(const MatchSetup &setup, const SessionSound &sound, uint32_t seed,
               ItemNotify listener, void *context, const ControlProfile *profiles,
               const Participant *members, unsigned size, unsigned motionBudget);
    void itemNotice(const ItemEvent &event,const char (*weaponNames)[24]);
    void namePlayer(unsigned i,const char *name) { if (i<4) playerNames[i]=name; }
    void nameCharacter(unsigned id,const char *name) { if (id<80) characterNames[id]=name; }
    FrameTime begin(unsigned waiting=0);
    uint32_t levelTicks() const { return time.level; }
    uint32_t completionTick() const { return roundEndTick; }
    int challengeScore() const { return challengeValue; }
    unsigned challengeWarning() const { return hurryTick; }
    const char *challengeCounter(char (&value)[32]) const;
    void challengeFailure(char (&line)[40]) const;
    PlayerStats playerStats[4]{};
    void endByPlayer();
    void assignAwards();
    void report() const;
    bool submit(const Placement *extra, unsigned extraCount, uint32_t clearColor,
                Display::Overlay hud, void *context);
    bool lastHadPanels() const { return hudState.gameplay->visiblePanels!=0; }
    void livePanels(unsigned seats) { hudState.gameplay->livePanels=seats; }
    Menu::Panel &pausePanel(unsigned i) { return hudState.gameplay->pause[i]; }
    Character &actor(unsigned i) { return actors[i]; }
    const ObjectiveState &objectives() const { return objective; }
    bool finishingEffects() const { return effects.pending(); }
    const Standings &scores() const { return standings; }
    unsigned flightCount() const { return flying; }
    const Flight &flight(unsigned i) const { return flights[i]; }
    void recordLoss(unsigned victim, unsigned source);
    bool damage(unsigned victim, const Hit &hit);
    Inventory &equipment(unsigned i) {
        return i<local ? session.game().equipment(i) : actors[i].inventory;
    }
    unsigned size() const { return count; }
    void observeFlash(Display &video) const {
        if (time.elapsed) video.observeFlash(foreground.currentHands,time.level,
                                            foreground.gunSample);
    }
    unsigned playerCount() const { return local; }
    bool cheatsActive() const { return rules.cheats!=0; }
    unsigned motionBytes() const { return bank.residentBytes(); }
};
}
