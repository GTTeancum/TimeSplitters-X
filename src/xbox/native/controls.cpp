#include "run_log.h"
#include "controls.h"
#include <SDL.h>
#include <cstdio>

namespace tsx {
namespace {
constexpr bool dashboardChord(unsigned held)
{
    constexpr unsigned reset=LeftTrigger|RightTrigger|BackButton|Black;
    return (held&reset)==reset;
}
// joyFixVal divides the signed byte around 128 by 128 or 127.
// Round each half of the Xbox axis separately. SDL complements the two
// Y axes, so physical zero can arrive as -1 instead of 0. Both must
// stay neutral even in manual aim, where the dead zone is disabled.
constexpr float stickSample(int v)
{
    if (v<0) return -float(((-v)*128+16384)/32768)/128.f;
    return float((v*127+16383)/32767)/127.f;
}
static_assert(stickSample(-32768)==-1 && stickSample(32767)==1 &&
              stickSample(-128)==-1.f/128 && stickSample(-127)==0 &&
              stickSample(-1)==0 && stickSample(0)==0 && stickSample(1)==0 &&
              stickSample(129)==0 && stickSample(130)==1.f/127);
static_assert([] {
    for (int sample=-128;sample<=127;++sample) {
        const int value=sample<0 ? sample*256 : (sample*32767+63)/127;
        if (stickSample(value)!=float(sample)/(sample<0 ? 128 : 127)) return false;
    }
    return true;
}());

template<class ButtonState,class AxisState>
constexpr unsigned readButtons(ButtonState button,AxisState axis)
{
    constexpr struct { SDL_GameControllerButton source; unsigned target; } map[]={
        {SDL_CONTROLLER_BUTTON_A,A},{SDL_CONTROLLER_BUTTON_B,B},
        {SDL_CONTROLLER_BUTTON_X,X},{SDL_CONTROLLER_BUTTON_Y,Y},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER,White},{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,Black},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK,LeftClick},{SDL_CONTROLLER_BUTTON_RIGHTSTICK,RightClick},
        {SDL_CONTROLLER_BUTTON_START,StartButton},{SDL_CONTROLLER_BUTTON_BACK,BackButton},
        {SDL_CONTROLLER_BUTTON_DPAD_UP,Up},{SDL_CONTROLLER_BUTTON_DPAD_DOWN,Down},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT,Left},{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,Right}
    };
    unsigned held=0;
    for (const auto &entry:map) if (button(entry.source)) held|=entry.target;
    if (axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT)>8000) held|=LeftTrigger;
    if (axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>8000) held|=RightTrigger;
    return held;
}

constexpr bool resetCheck()
{
    constexpr unsigned buttons[]={LeftTrigger,RightTrigger,BackButton,Black};
    for (unsigned set=0;set<16;++set) {
        unsigned held=White|A|StartButton;
        for (unsigned bit=0;bit<4;++bit) if (set&(1u<<bit)) held|=buttons[bit];
        if (dashboardChord(held)!=(set==15)) return false;
        const auto decoded=readButtons([set](SDL_GameControllerButton b) {
            return b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
                   (b==SDL_CONTROLLER_BUTTON_BACK && (set&4)) ||
                   (b==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER && (set&8));
        },[set](SDL_GameControllerAxis a) {
            return (set&(a==SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 1 : 2)) ? 8001 : 8000;
        });
        if (decoded!=(held&~(A|StartButton)) || dashboardChord(decoded)!=(set==15)) return false;
    }
    return true;
}
static_assert(resetCheck());

constexpr bool menuDirectionCheck()
{
    for (unsigned arrow=Up;arrow<=Right;arrow<<=1) {
        MenuInput first{},other{};
        Pad p{};
        if (first.read(p,0)) return false;
        p.attached=true;
        p.held=arrow;
        if (first.read(p,1) || first.read(p,14) || other.read(p,14)!=arrow) return false;
        p.held=0;
        p.lx=.3f;
        if (first.read(p,15) || !first.waiting) return false;
        p.lx=.25f;
        if (first.read(p,16) || first.waiting) return false;
        p.held=arrow;
        if (first.read(p,17)!=arrow || first.read(p,29) || first.read(p,30)!=arrow) return false;
        p.held=StartButton;
        p.pressed=StartButton;
        p.ly=-1;
        if (first.read(p,31,false)!=StartButton) return false;
        p.held=p.pressed=0;
        if (first.read(p,44)) return false;
        p.ly=0;
        if (first.read(p,45)) return false;
        p.ly=-1;
        if (first.read(p,46)!=Down) return false;
    }
    return true;
}
static_assert(menuDirectionCheck());

static_assert([] {
    // Exercise all quantized samples on each axis. Digital navigation
    // must still work while the stick is inside the filtered zone.
    for (int raw=-128;raw<=127;++raw) {
        MenuInput horizontal{},vertical{};
        Pad p{};
        p.attached=true;
        p.lx=p.ly=float(raw)/(raw<0 ? 128 : 127);
        const unsigned expected=raw>79 ? Up|Right : raw<-80 ? Down|Left : 0;
        if (horizontal.read(p,0)!=expected) return false;
        p.held=Down;
        if (vertical.read(p,0)!=(expected|Down)) return false;
    }
    return true;
}());

constexpr bool menuHandoff(unsigned confirm,unsigned other)
{
    Pad pad{};
    unsigned mask=confirm;
    pad.held=confirm|other;
    pad.pressed=other;
    pad.consumeMenuHold(mask);
    if (pad.held!=other || pad.pressed!=other || mask!=confirm) return false;
    pad={};
    pad.released=confirm|other;
    pad.consumeMenuHold(mask);
    if (pad.released!=other || mask) return false;
    pad={};
    pad.held=pad.pressed=confirm;
    pad.consumeMenuHold(mask);
    return pad.pressed==confirm && pad.held==confirm;
}
static_assert(menuHandoff(A,RightTrigger) && menuHandoff(StartButton|BackButton,LeftTrigger)
              && menuHandoff(A|RightTrigger,LeftClick));
}
Controllers::~Controllers()
{
    silence();
    logStage("closing controllers");
    for (auto *pad : devices) if (pad) SDL_GameControllerClose(pad);
    if (initialized) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    logStage("controllers closed");
}

bool Controllers::open()
{
    if (initialized) return true;
    initialized = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)==0;
    return initialized;
}

void Controllers::feedback(unsigned port,unsigned hit,unsigned fire)
{
    if (port>=4 || !devices[port] || failed[port]) return;
    auto strength=[](unsigned level) -> Uint16 {
        return Uint16((level>=127 ? 127 : level)*65535/127);
    };
    const auto low=strength(hit), high=strength(fire);
    if (!running[port] && !low && !high) return;
    // A short lease also stops the pad if a scene stalls between polls.
    if (SDL_GameControllerRumble(devices[port],low,high,50)<0) {
        logStage("controller rumble unavailable");
        failed[port]=true;
    }
    running[port]=low || high;
}

void Controllers::silence()
{
    for (unsigned i=0;i<4;++i) feedback(i,0,0);
}

void Controllers::poll()
{
    if (!initialized || resetRequested) return;
    SDL_PumpEvents();
    SDL_GameControllerUpdate();
    SDL_FlushEvents(SDL_JOYAXISMOTION,SDL_CONTROLLERDEVICEREMAPPED);
    unsigned detached=0,opened=0;
    for (unsigned i=0;i<4;++i) {
        auto &pad=devices[i];
        if (!pad || SDL_GameControllerGetAttached(pad)) continue;
        detached|=1u<<i;
        SDL_GameControllerClose(pad);
        pad = nullptr;
    }
    const int count = SDL_NumJoysticks();
    for (int i=0; i<count; ++i) {
        if (!SDL_IsGameController(i)) continue;
        const auto id = SDL_JoystickGetDeviceInstanceID(i);
        if (id<0 || SDL_GameControllerFromInstanceID(id)) continue;
        auto *pad = SDL_GameControllerOpen(i);
        if (!pad) continue;
        int port = SDL_GameControllerGetPlayerIndex(pad);
        if (port<0 || port>=4 || devices[port]) {
            port = 0;
            while (port<4 && devices[port]) ++port;
        }
        if (port<4) {
            devices[port] = pad;
            opened|=1u<<port;
            running[port]=failed[port]=false;
        }
        else SDL_GameControllerClose(pad);
    }
    if (opened) SDL_GameControllerUpdate();
    if (opened || detached) {
        char line[96];
        const int n=std::snprintf(line,sizeof line,
            "[TS:ports] opened=%x detached=%x replaced=%x\n",opened,detached,opened&detached);
        if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    }
    for (unsigned i=0; i<4; ++i) {
        auto *device = devices[i];
        auto &p = pads[i];
        const unsigned old = p.held;
        const bool previouslyAttached=p.attached;
        p = {};
        if (!device) { p.released = old; continue; }
        p.attached = true;
        p.held=readButtons(
            [device](SDL_GameControllerButton b){ return SDL_GameControllerGetButton(device,b); },
            [device](SDL_GameControllerAxis a){ return SDL_GameControllerGetAxis(device,a); });
        // Check a single physical pad before player remapping or scripted
        // input. Latch across the initial poll when opening a new screen.
        if (dashboardChord(p.held)) {
            silence();
            resetRequested=true;
            char line[80];
            const int n=std::snprintf(line,sizeof line,
                "[TS:reset] port=%u held=%x beforeRemap=1\n",i+1,p.held);
            if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
            logStage("IGR requested on physical controller");
            p={};
            return;
        }
        auto stick = [device](SDL_GameControllerAxis id) {
            return stickSample(SDL_GameControllerGetAxis(device,id));
        };
        p.lx = stick(SDL_CONTROLLER_AXIS_LEFTX);
        p.ly = -stick(SDL_CONTROLLER_AXIS_LEFTY);
        p.rx = stick(SDL_CONTROLLER_AXIS_RIGHTX);
        p.ry = -stick(SDL_CONTROLLER_AXIS_RIGHTY);
        // Even a replacement detected within one poll must pass through
        // the missing-seat pause. The raw dashboard chord above still wins.
        if (detached&(1u<<i)) { p={}; p.released=old; continue; }
        if (!(opened&(1u<<i)) && previouslyAttached) {
            p.pressed = p.held & ~old;
            p.released = old & ~p.held;
        }
    }
}
}
