#pragma once
#include "audio.h"
#include "match.h"
#include "movement.h"

namespace tsx {
struct FrameTime {
    uint32_t level, elapsed, interfaceTicks;
};
struct DemoSample {
    uint16_t buttons;
    // XDM2 stores the two vertical samples before the horizontal pair.
    uint8_t ly,ry,lx,rx;
    uint16_t carry;
    uint32_t low;
    constexpr uint64_t checkpoint() const { return (uint64_t(carry-1u)<<32)|low; }
    constexpr Pad input(unsigned old) const {
        auto axis=[](int x) { return float(x-128)/(x<128 ? 128.f : 127.f); };
        return {axis(lx),-axis(ly),axis(rx),-axis(ry),
                buttons,buttons&~old,old&~buttons,true};
    }
};
static_assert(sizeof(DemoSample)==12);
// Only the first expanded tick owns events sampled once per recorded update.
constexpr unsigned recordedSpan(const DemoSample *track,unsigned ticks,unsigned index) {
    if (index>=ticks || !track[index].carry) return 0;
    unsigned end=index+1;
    while (end<ticks && !track[end].carry) ++end;
    return end-index;
}
static_assert([] {
    DemoSample samples[7]{};
    samples[0].carry=1;
    samples[5].carry=2;
    samples[6].carry=1;
    return recordedSpan(samples,7,0)==5 && !recordedSpan(samples,7,4) &&
           recordedSpan(samples,7,5)==1 && recordedSpan(samples,7,6)==1 &&
           !recordedSpan(samples,7,7);
}());
static_assert([] {
    const Pad p=DemoSample{RightTrigger,0,255,128,64}.input(LeftTrigger);
    return p.attached && p.lx==0 && p.ly==1 && p.rx==-.5f && p.ry==-1 &&
           p.pressed==RightTrigger && p.released==LeftTrigger;
}());
// A Start edge inside a personal page belongs to that page. Only a
// participant still in gameplay can start a global pause.
constexpr unsigned pauseInitiator(unsigned players,unsigned occupied,const unsigned *keys)
{
    for (unsigned i=0;i<players;++i)
        if (!(occupied&(1u<<i)) && (keys[i]&StartButton)) return i;
    return players;
}

struct SessionStats {
    unsigned updates, catchupTicks, lateUpdates, longestUpdate, peakDebt;
    unsigned taken, returned, carried, delivered, secured, missedCues;
    uint64_t collectionCycles, peakCollectionCycles;
    AudioStats audio;
};
struct SessionSound {
    const uint16_t *cues;
    unsigned count, budget;
    float effects, music;
};

// One simulation clock and audio mix for every viewport. Player positions
// are current when begin returns, before bot decisions and item contacts.
class Session {
    Display &display;
    Audio &audio;
    Match match;
    Controllers &pads;
    // A button used to confirm launch, retry or resume belongs to the
    // menu until released, even when the profile binds it to fire.
    unsigned menuHeld[4]{}, missingOnLoad=0;
    void captureMenuButtons();
    Pad sampled[4]{}, navigation[4]{};
    unsigned personalMenus=0, startOwner=4;
    unsigned measurementRead=0;
    const DemoSample *recording=nullptr;
    unsigned duration=0, demoPlans=0, demoDrift=0, firstDrift=0;
    unsigned demoExitPorts=0;
    ControlProfile profiles[4]{};
    Movement movement[4]{};
    BodyPool bodies;
    bool arriving[BodyPool::capacity]{};
    unsigned bodyCount = 0;
    std::unique_ptr<Pursuit[]> pursuits;
    unsigned pursuitCapacity = 0;
    unsigned waypointFrame = 0, waypointSlot = 0;
    unsigned disconnected[4]{};
    struct LookStats { unsigned aimEntries, sightTicks, splitTurnTicks, manualTicks, returnTicks, idleCrouch, movingCrouch; } look[4]{};
    unsigned frozen = 0;
    Random random;
    struct Impact {
        Point position;
        unsigned cue, ticks;
        constexpr bool due() { return ticks && !--ticks; }
    };
    struct {
        Impact pending[10];
        unsigned immediate, queued, dispatched, dropped, tagged;
    } impacts{};
    struct VoiceSet { uint16_t pain[18],death[6]; };
    VoiceSet lines[80]{};
    uint32_t lastPain=0;
    SessionStats counters{};
    FrameTime time{};
    uint32_t lastBlank = 0;
    uint32_t debt = 0, remaining = 0;
    uint32_t frameStartTick = 0;
    uint64_t frameStartCycles = 0;
    bool active = false, paused = false, resume = false, pending = false;
    bool playingFrame = false;
    float gain = 1;
    ItemNotify listener = nullptr;
    void *recipient = nullptr;
    static void event(const ItemEvent &item, void *context);
    void reportSession();
    FrameTime step();
public:
    Session(Display &video, Audio &mixer,Controllers &input) : display(video), audio(mixer), pads(input) {}
    ~Session() { end(); }
    bool start(const MatchSetup &setup, const SessionSound &sound,
               ItemNotify notify, void *context, const ControlProfile *controls = nullptr);
    void pause(bool enabled,bool click=true);
    bool isPaused() const { return paused; }
    unsigned beginResults(unsigned cue);
    void resultSound(unsigned cue,unsigned elapsed);
    void menuSound(unsigned cue) {
        if (gain>0 && !audio.menuCue(cue,gain)) ++counters.missedCues;
    }
    void changeControls(unsigned i,ControlProfile settings) {
        settings.port=profiles[i].port;
        profiles[i]=settings;
        match.equipment(i).autoSwitch=settings.autoSwitch;
    }
    void feedback(unsigned slot,unsigned hit,unsigned fire) {
        const auto &p=profiles[slot];
        const unsigned mode=!recording && p.motors && !paused ? p.vibration : 0;
        pads.feedback(p.port,mode&2 ? hit : 0,mode&1 ? fire : 0);
    }
    // Roster diagnostics can occupy the disk longer than the music queue.
    void retireMusic() { if (active) audio.stopMusic(); }
    void end();
    FrameTime begin(bool playing,unsigned waiting);
    unsigned pauseStarter() const { return startOwner; }
    void playback(const DemoSample *track,unsigned ticks) {
        recording=track;
        duration=ticks;
        demoPlans=demoDrift=firstDrift=0;
    }
    // Roster actions and effects run after step advances the level clock.
    unsigned updateSpan() const {
        if (!recording) return time.elapsed;
        return time.elapsed && time.level ? recordedSpan(recording,duration,time.level-1) : 0;
    }
    unsigned plannedInputs() const { return demoPlans; }
    unsigned driftCount() const { return demoDrift; }
    unsigned driftStart() const { return firstDrift; }
    bool demo() const { return recording!=nullptr; }
    // begin returns an empty presentation on dismissal. The session
    // clock still owns the number of recording samples already consumed.
    unsigned demoTicks() const { return time.level; }
    unsigned demoInputPorts() const { return demoExitPorts; }
    bool demoDone() const { return recording && (demoExitPorts || time.level>=duration); }
    void measureFourPlayers() { measurementRead=1; }
    bool dashboardRequested() const { return pads.dashboardRequested(); }
    bool moreTicks() const { return remaining!=0; }
    FrameTime nextTick();
    const Pad &input(unsigned slot) const { return sampled[slot]; }
    const Pad &menuInput(unsigned slot) const { return navigation[slot]; }
    void setPersonalMenus(unsigned mask);
    const ControlProfile &profile(unsigned slot) const { return profiles[slot]; }
    void effect(unsigned cue);
    void guardCall(unsigned character,bool ordinary,Point position);
    void actorImpact(Point position);
    void surfaceImpact(unsigned kind,Point position,unsigned family,unsigned draw);
    void damageSound(unsigned character,bool fatal,int kind,Point position);
    void effectAt(unsigned cue,Point position,float range=50);
    void assistSight(unsigned slot,float x,float y) {
        // Replace the stick contribution to this tick's smoothing exactly once.
        auto &m=movement[slot];
        m.reticleX+=(x-m.desiredX)*.2f;
        m.reticleY+=(y-m.desiredY)*.2f;
    }
    const Movement &motion(unsigned slot) const { return movement[slot]; }
    bool reserveRoster(unsigned capacity);
    bool spawnBody(unsigned slot,Point feet);
    void trackBodies();
    void removeBody(unsigned slot) { if (slot<bodyCount) bodies.remove(slot); }
    void moveBody(unsigned slot,Point feet) { if (slot<bodyCount) bodies.move(slot,feet); }
    int waypoint(unsigned slot) const;
    int follow(unsigned slot, int target, Point &destination);
    int followActor(unsigned slot, unsigned actor, Point &destination);
    int followItem(unsigned slot, unsigned item, Point &destination);
    Actors obstacles(unsigned slot) const { return {bodies,bodyCount,slot}; }
    BodyPool::Candidates bodiesNear(Point from,Point to,float radius) const {
        return bodies.query(from,to,radius,bodyCount);
    }
    void freezePlayers(unsigned mask) { frozen = mask; }
    void countdownCue(unsigned cue = 200);
    void resetMovement(unsigned slot);
    bool collect(const Collector *actors, unsigned actorCount);
    bool submit(const Placement *objects,
                unsigned count,
                uint32_t clearColor, Display::GameOverlay overlay);
    Match &game() { return match; }
    Random &sequence() { return random; }
    const SessionStats &stats() const { return counters; }
};
}
