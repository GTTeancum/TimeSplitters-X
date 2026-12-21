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
constexpr bool resetCheck()
{
    constexpr unsigned buttons[]={LeftTrigger,RightTrigger,BackButton,Black};
    for (unsigned set=0;set<16;++set) {
        unsigned held=White|A|StartButton;
        for (unsigned bit=0;bit<4;++bit) if (set&(1u<<bit)) held|=buttons[bit];
        if (dashboardChord(held)!=(set==15)) return false;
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

void Controllers::feedback(unsigned port,float hit,float fire)
{
    if (port>=4 || !devices[port] || failed[port]) return;
    // joySetShock rounds to seven bits and saturates after adding both hands.
    auto strength=[](float value) -> Uint16 {
        if (!(value>.1f)) return 0;
        const unsigned level=value>=1 ? 127 : unsigned(value*128+.5f);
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
    static constexpr SDL_GameControllerButton buttons[]{
        SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_B,SDL_CONTROLLER_BUTTON_X,
        SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
        SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,SDL_CONTROLLER_BUTTON_LEFTSTICK,
        SDL_CONTROLLER_BUTTON_RIGHTSTICK,SDL_CONTROLLER_BUTTON_START,SDL_CONTROLLER_BUTTON_BACK,
        SDL_CONTROLLER_BUTTON_DPAD_UP,SDL_CONTROLLER_BUTTON_DPAD_DOWN,
        SDL_CONTROLLER_BUTTON_DPAD_LEFT,SDL_CONTROLLER_BUTTON_DPAD_RIGHT
    };
    for (unsigned i=0; i<4; ++i) {
        auto *device = devices[i];
        auto &p = pads[i];
        const unsigned old = p.held;
        const bool previouslyAttached=p.attached;
        p = {};
        if (!device) { p.released = old; continue; }
        p.attached = true;
        for (unsigned j=0; j<14; ++j)
            if (SDL_GameControllerGetButton(device,buttons[j])) p.held |= 1u<<(j<6 ? j : j+2);
        if (SDL_GameControllerGetAxis(device,SDL_CONTROLLER_AXIS_TRIGGERLEFT)>8000) p.held |= LeftTrigger;
        if (SDL_GameControllerGetAxis(device,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>8000) p.held |= RightTrigger;
        // Check a single physical pad before player remapping or scripted
        // input. Latch across the initial poll when opening a new screen.
        if (dashboardChord(p.held)) {
            silence();
            resetRequested=true;
            logStage("IGR requested on physical controller");
            p={};
            return;
        }
        auto stick = [device](SDL_GameControllerAxis id) {
            const int v = SDL_GameControllerGetAxis(device,id);
            // Match the original input resolution and asymmetric centre.
            const float raw=float(v)/(v<0 ? 32768.f : 32767.f);
            const int sample=int((raw+1.f)*127.5f+.5f)-128;
            return float(sample)/(sample<0 ? 128.f : 127.f);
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
