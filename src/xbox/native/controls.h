#pragma once
#include <cstdint>

struct _SDL_GameController;
namespace tsx {
enum Button : uint32_t {
    A=1, B=2, X=4, Y=8, White=16, Black=32, LeftTrigger=64, RightTrigger=128,
    LeftClick=256, RightClick=512, StartButton=1024, BackButton=2048,
    Up=4096, Down=8192, Left=16384, Right=32768
};
// gunUpdateParts converts each active hand before joySetShock adds
// and saturates the two impulses. Keep levels in seven-bit units.
constexpr unsigned shockLevel(float value)
{
    return !(value>.1f) ? 0 : value>=127.f/128 ? 127 : unsigned(value*128+.5f);
}
constexpr unsigned fireLevel(float right,float left)
{
    const unsigned sum=shockLevel(right)+shockLevel(left);
    return sum>127 ? 127 : sum;
}
static_assert(shockLevel(.1f)==0 && shockLevel(1)==127 && shockLevel(5)==127 &&
              fireLevel(.1f,.1f)==0 && fireLevel(.25f,.5f)==96 &&
              fireLevel(.3f,.3f)==76 && fireLevel(.75f,.5f)==127);
struct Pad {
    float lx, ly, rx, ry;
    uint32_t held, pressed, released;
    bool attached;
    // Only a continuous hold belongs to the menu. Do not suppress other
    // actions or the next press after the player releases this button.
    constexpr void consumeMenuHold(unsigned &mask) {
        released&=~mask;
        mask&=held;
        held&=~mask;
        pressed&=~mask;
    }
};
// joyFixVal scales the part beyond the centre zone back to full travel.
// Manual sight temporarily uses the unfiltered sample instead.
constexpr float stickAxis(float v,float zone=.25f)
{
    if (v>zone) return (v-zone)/(1-zone);
    if (v<-zone) return (v+zone)/(1-zone);
    return 0;
}
// frontControlsTick tests the filtered left stick against half travel.
// Keep navigation repeat independent of the gameplay button edges.
struct MenuInput {
    unsigned next[4]{}, active=0;
    bool waiting=false;
    static constexpr unsigned arrows=Up|Down|Left|Right;
    static constexpr bool centered(const Pad &pad) {
        return !(pad.held&arrows) && pad.lx>=-.25f && pad.lx<=.25f &&
               pad.ly>=-.25f && pad.ly<=.25f;
    }
    // A disconnected port and a seat outside the menu have no repeat
    // history. Keep Start, Back and other fresh button edges independent.
    constexpr unsigned read(const Pad &pad,unsigned tick,bool navigating=true)
    {
        const unsigned buttons=pad.pressed&~arrows;
        if (!pad.attached || !navigating || waiting) {
            active=0;
            waiting=!pad.attached || !centered(pad);
            return pad.attached ? buttons : 0;
        }
        unsigned directions=pad.held&arrows;
        const float x=stickAxis(pad.lx), y=stickAxis(pad.ly);
        if (y>.5f) directions|=Up;
        if (y<-.5f) directions|=Down;
        if (x<-.5f) directions|=Left;
        if (x>.5f) directions|=Right;
        unsigned result=buttons;
        for (unsigned i=0;i<4;++i) {
            const unsigned bit=Up<<i;
            if ((directions&bit) && (!(active&bit) || int(tick-next[i])>=0)) {
                result|=bit;
                next[i]=tick+13;
            }
        }
        active=directions;
        return result;
    }
};
namespace TextKeys {
// stringeditStart / stringeditTick. The bottom row has four wide keys.
constexpr char keys[][45]={"ABCDEFGHIJKLMNOPQRSTUVWXYZ+-.()&?1234567890!",
                           "abcdefghijklmnopqrstuvwxyz+-.()&?1234567890!"};
constexpr unsigned command(unsigned key)
{
    return key<44 ? key : key<47 ? 44 : key<51 ? 47 : key<53 ? 51 : 53;
}
constexpr bool move(unsigned &key,unsigned buttons)
{
    if (buttons&(Left|Right)) {
        const unsigned selected=command(key), row=key/11*11;
        do { key=row+(key+(buttons&Left ? 10 : 1))%11; }
        while (command(key)==selected);
    } else if (buttons&(Up|Down)) key=(key+(buttons&Up ? 44 : 11))%55;
    else return false;
    return true;
}
// stringeditTick moves before reading the action edge. Finish on an
// empty field cancels the draft, including a field containing only spaces.
constexpr unsigned trim(char *text,unsigned length)
{
    while (length && text[length-1]==' ') text[--length]=0;
    return length;
}
constexpr unsigned feedback(unsigned key,unsigned buttons,unsigned length,bool rejected)
{
    if (!buttons) return 0; // A visible error can persist across idle ticks.
    const unsigned movement=buttons&(Up|Down|Left|Right) ? 141 : 0;
    if (rejected || (buttons&(Y|B|BackButton))) return 142;
    const unsigned selected=command(key);
    if ((buttons&X) || ((buttons&A) && selected==51)) return length ? 142 : movement;
    if (!(buttons&A)) return movement;
    return selected==53 ? 143 : selected==44 ? 141 : 140;
}
static_assert([] {
    char spaces[]="   ", name[]=" A  ";
    if (trim(spaces,3) || spaces[0] || trim(name,4)!=2 || name[2] || name[0]!=' ') return false;
    for (unsigned i=0;i<55;++i) {
        if (feedback(i,0,1,true) || feedback(i,A,1,false)!=(i<44 ? 140u : i<47 ? 141u : i<51 ? 140u : i<53 ? 142u : 143u) ||
            feedback(i,X,0,false) || feedback(i,X,1,false)!=142 || feedback(i,Right,0,false)!=141 ||
            feedback(i,A,1,true)!=142 || feedback(i,StartButton,1,false)) return false;
        unsigned key=i;
        move(key,Left);
        if (command(key)==command(i) || key/11!=i/11) return false;
        move(key,Right);
        if (command(key)!=command(i)) return false;
        key=i;
        move(key,Down);
        move(key,Up);
        if (key!=i) return false;
    }
    return true;
}());
}

// The original preferences store movement and sight axes independently.
enum class StickAxis : uint8_t { LeftX, LeftY, RightX, RightY };
struct StickLayout {
    StickAxis forward=StickAxis::LeftY, strafe=StickAxis::LeftX;
    StickAxis pitch=StickAxis::RightY, yaw=StickAxis::RightX;
};
struct LookOptions {
    // Indices select quarter steps. 3 preserves the original playerTick rates.
    uint8_t normal=2, aim=2, crosshair=1;
    constexpr bool valid() const { return normal<4 && aim<4 && crosshair<2; }
    constexpr float gain(bool sight) const { return ((sight ? aim : normal)+1)*.25f; }
};
struct ControlProfile {
    static constexpr StickLayout presetB() {
        return {StickAxis::RightY,StickAxis::LeftX,StickAxis::LeftY,StickAxis::RightX};
    }
    unsigned port;
    uint32_t crouch = White, aim = LeftTrigger;
    bool invert = true, toggleAim = false, toggleCrouch = true;
    bool centre = true;
    uint8_t autoSwitch=2, vibration=3;
    bool motors=true, autoAim=true;
    StickLayout normal{}, sight{};
    uint32_t zoomIn=Up, zoomOut=Down;
    uint32_t primary = RightTrigger, secondary = Black, reload = Y;
    uint32_t previous = Left, next = Right;
    uint32_t interact = A;
    LookOptions look{};
};

class Controllers {
    _SDL_GameController *devices[4]{};
    Pad pads[4]{};
    bool running[4]{}, failed[4]{};
    bool initialized = false;
    bool resetRequested = false;
public:
    Controllers() = default;
    Controllers(const Controllers &) = delete;
    Controllers &operator=(const Controllers &) = delete;
    ~Controllers();
    bool open();
    void poll();
    void feedback(unsigned port,unsigned hit,unsigned fire);
    void silence();
    bool dashboardRequested() const { return resetRequested; }
    // joyUpdatePorts compacts connected controllers in port order.
    // joyBut(0) tests held buttons on the first one, ignoring the sticks.
    static constexpr unsigned firstHeld(const Pad (&ports)[4],unsigned buttons) {
        for (unsigned i=0;i<4;++i)
            if (ports[i].attached) return (ports[i].held&buttons) ? 1u<<i : 0;
        return 0;
    }
    constexpr bool titleActive() const { return firstHeld(pads,~0u)!=0; }
    static constexpr unsigned demoExitMask(const Pad (&ports)[4]) {
        return firstHeld(ports,StartButton|BackButton|A|Y);
    }
    constexpr unsigned demoExitMask() const { return demoExitMask(pads); }
    constexpr unsigned missingPorts(unsigned assigned) const {
        return missingPorts(pads,assigned);
    }
    static constexpr unsigned missingPorts(const Pad (&ports)[4],unsigned assigned) {
        unsigned missing=0;
        for (unsigned i=0;i<4;++i)
            if (!ports[i].attached) missing|=1u<<i;
        return missing&assigned;
    }
    const Pad &get(unsigned port) const { return pads[port]; }
};
}
