#include "session.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <new>
#include <pbkit/pbkit.h>

extern "C" unsigned int pb_vbl_count(void);

namespace tsx {
bool Session::start(const MatchSetup &setup, const SessionSound &sound, uint32_t seed,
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
    counters = {};
    random.seed(seed);
    if (!display.open() || !audio.open() || !pads.open()) return false;
    display.resetMeasurements();
    // Drop the old sample pool before reserving the next level's GPU pages.
    if (!audio.preload(nullptr,0,0) || !match.load(display,setup,random)) return false;
    frozen = 0;
    bodyCount = setup.players;
    for (unsigned i=0; i<setup.players; ++i) {
        profiles[i] = controls ? controls[i] : ControlProfile{i};
        disconnected[i] = 0;
        resetMovement(i);
    }
    constexpr uint16_t pickupCues[]{133,134,135,183,184,185,223,224,225,226,227,
                                    228,229,230,231,232,233};
    constexpr unsigned n = sizeof(pickupCues)/sizeof(*pickupCues);
    std::unique_ptr<uint16_t[]> cues(new(std::nothrow) uint16_t[sound.count+n]);
    if (!cues) return false;
    std::copy_n(pickupCues,n,cues.get());
    if (sound.count) std::copy_n(sound.cues,sound.count,cues.get()+n);
    if (!audio.preload(cues.get(),sound.count+n,sound.budget)) return false;
    const unsigned tune = match.map().tune();
    if (tune && !audio.music(tune,sound.music)) return false;
    gain = sound.effects;
    listener = notify;
    recipient = context;
    pads.poll();
    time = {};
    measuringPause = false;
    active = resume = true;
    lastBlank = pb_vbl_count();
    return true;
}

void Session::resetMovement(unsigned slot)
{
    if (slot<match.local().count) {
        bodies[slot] = {match.local().views[slot].feet,0.5f,1.8f,true,true};
        movement[slot].start(match.environment(),match.local().views[slot]);
    }
}

bool Session::setOtherBodies(const Body *others, unsigned count)
{
    const unsigned local = match.local().count;
    if (!active || count>108-local || (count && !others)) return false;
    for (unsigned i=0; i<count; ++i) {
        bodies[local+i] = others[i];
        bodies[local+i].local = false;
    }
    bodyCount = local+count;
    return true;
}

void Session::pause(bool enabled)
{
    if (!active || paused==enabled) return;
    paused = enabled;
    resume = !enabled;
    audio.pause(enabled);
}

void Session::closeSegment()
{
    char line[384];
    const auto a = audio.service();
    const int n = std::snprintf(line,sizeof line,
        "[TS:session] level=%u mode=%u players=%u segment=%s levelTicks=%u "
        "updates=%u over2ticks=%u longest=%u droppedTicks=%u items=%u taken=%u "
        "returned=%u carried=%u delivered=%u missedCues=%u activeVoices=%u "
        "starved=%u audioErrors=%u samplesBytes=%u worldBytes=%u levelBytes=%u\n",
        match.map().number(),match.map().mode(),match.local().count,measuringPause?"paused":"game",
        time.level,counters.updates,counters.lateUpdates,counters.longestUpdate,
        counters.skippedTicks,match.itemCount(),counters.taken,counters.returned,
        counters.carried,counters.delivered,counters.missedCues,a.active,a.starved,
        a.deviceErrors+a.streamErrors,a.sampleBytes,match.environment().residentBytes(),
        match.map().residentBytes());
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    const auto &r = match.navigation().stats();
    const int nav = std::snprintf(line,sizeof line,
        "[TS:routes] requests=%u searches=%u expanded=%u failures=%u changes=%u "
        "peakFrontier=%u bytes=%u\n",r.requests,r.searches,r.expanded,r.failures,
        r.changes,r.peakFrontier,match.navigation().residentBytes());
    if (nav>0 && unsigned(nav)<sizeof line) xboxLogWrite(line,unsigned(nav));
    for (unsigned i=0; i<match.local().count; ++i) {
        const auto &m = movement[i];
        const int bytes = std::snprintf(line,sizeof line,
            "[TS:player] slot=%u port=%u disconnectedUpdates=%u contacts=%u landings=%u "
            "room=%u falling=%u\n",i,profiles[i].port,disconnected[i],m.contacts,
            m.landings,match.local().views[i].room,unsigned(m.falling));
        if (bytes>0 && unsigned(bytes)<sizeof line) xboxLogWrite(line,unsigned(bytes));
    }
    display.resetMeasurements();
}

void Session::end()
{
    if (active) {
        closeSegment();
        audio.stopMusic();
        audio.preload(nullptr,0,0);
        audio.pause(false);
        counters.audio = audio.service();
    }
    active = pending = paused = resume = false;
}

FrameTime Session::begin()
{
    if (!active || pending) return {};
    if (measuringPause!=paused) {
        closeSegment();
        measuringPause = paused;
    }
    uint32_t blank = pb_vbl_count();
    while (!resume && blank==lastBlank) {
        pb_wait_for_vbl();
        blank = pb_vbl_count();
    }
    const uint32_t elapsed = resume ? 1u : blank-lastBlank;
    lastBlank = blank;
    resume = false;
    time.interfaceTicks = std::min<uint32_t>(elapsed,5);
    time.elapsed = paused ? 0 : time.interfaceTicks;
    time.level += time.elapsed;
    pads.poll();
    if (!paused) {
        ++counters.updates;
        counters.lateUpdates += elapsed>2;
        counters.longestUpdate = std::max<unsigned>(counters.longestUpdate,elapsed);
        counters.skippedTicks += elapsed-time.elapsed;
        auto &players = match.local();
        for (unsigned i=0; i<players.count; ++i) bodies[i].feet = players.views[i].feet;
        for (unsigned i=0; i<players.count; ++i) {
            const auto &pad = input(i);
            if (!pad.attached) ++disconnected[i];
            if (frozen & (1u<<i)) continue;
            players.views[i].advanceZoom(float(time.elapsed));
            movement[i].update(match.environment(),players.views[i],pad,profiles[i],
                               float(time.elapsed),obstacles(i));
            bodies[i].feet = players.views[i].feet;
        }
    }
    pending = true;
    return time;
}

void Session::event(const ItemEvent &item, void *context)
{
    auto &s = *static_cast<Session *>(context);
    switch (item.kind) {
    case ItemEvent::Taken: ++s.counters.taken; break;
    case ItemEvent::Returned: ++s.counters.returned; break;
    case ItemEvent::BagTaken: ++s.counters.carried; break;
    case ItemEvent::BagDelivered: ++s.counters.delivered; break;
    }
    if (item.sound && !s.audio.play(item.sound,{s.gain,s.gain,1},1)) ++s.counters.missedCues;
    s.listener(item,s.recipient);
}

bool Session::submit(const Collector *actors, unsigned actorCount, const Placement *objects,
                     unsigned count, const Pass &solid, const Pass &transparent,
                     uint32_t clearColor, Display::Overlay hud, void *context)
{
    if (!active || !pending) return false;
    pending = false;
    if (time.elapsed) {
        if (!match.tickItems(float(time.elapsed),time.level,actors,actorCount,random,event,this))
            return false;
    }
    counters.audio = audio.service();
    return match.render(display,objects,count,solid,transparent,clearColor,display.nextFrame(),
                        time.level,hud,context);
}
}
