#pragma once
#include "camera.h"
#include "world.h"

namespace tsx {
class Random {
    uint64_t state = 558189139;
    unsigned calls = 0;
public:
    void seed(uint32_t value) { state = uint64_t(value)+1; calls = 0; }
    uint32_t next();
    unsigned draws() const { return calls; }
    bool syncRecording(uint64_t checkpoint) {
        const bool drift=state!=checkpoint;
        state=checkpoint;
        return drift;
    }
};

struct Rules {
    unsigned mode, difficulty, challenge;
    uint32_t flags;
    uint32_t cheats=0;
    enum { InfiniteAmmo=8, Paintball=16, GunSounds=32, EnemyRockets=64, EnemyBricks=128, Detachable=0x4000 };
    // lvGetGunComboNums supplies the same five slots to character spawns,
    // gun pickups and ammo boxes. Zero denotes an unarmed placement.
    constexpr unsigned weaponChoice(unsigned choice) const {
        if (mode!=7 || !choice) return choice;
        return cheats&EnemyRockets ? 11 : cheats&EnemyBricks ? 32 : choice;
    }
    unsigned enemyCharacter(unsigned id) const {
        constexpr unsigned replacements[]={21,23,22,20,24};
        for (unsigned i=0;i<5;++i) if (cheats&(256u<<i)) return replacements[i];
        return id;
    }
    uint32_t creationMask() const;
    uint32_t spawnMask() const;
    bool gunAllowed(unsigned bag) const { return !(flags&0x800) || bag==~0u; }
    bool barrelBlast() const { return (flags&32) && challenge==15; }
    bool glassChallenge() const { return (flags&32) && challenge>=9 && challenge<=11; }
};
struct Waypoint {
    uint32_t reference, flags;
    int16_t group;
    uint16_t neighbors;
    Point position;
    float yaw;
    uint32_t first, firstExit;
    uint16_t exits, reserved;
};
struct Connection { uint16_t from, to, link, flags; };
struct Start { uint32_t modes, waypoint, roles; };
struct DefendZone { float x, z, radius, graceSeconds; };
struct VehicleRoute {
    uint32_t modes, model, first, end, loop, repeatPlacement;
    char asset[48];
};
struct VehicleSpan {
    Point origin, delta;
    float heading, turn, radius, length;
    struct Attitude { float speed, pitch, roll, offset; } target, initial;
    uint32_t flags;
};
struct Vehicle {
    const VehicleRoute *route;
    const VehicleSpan *spans;
    unsigned index, ticks, laps;
    float traveled;
    VehicleSpan::Attitude attitude;
    Point position;
    float yaw;
    void enter(unsigned next);
    void advance();
};
struct PropLocation {
    static constexpr uint32_t barrelPlacement=0x80000000u;
    uint32_t modes, model, kind, flags;
    Point position;
    float yaw;
    int32_t extra;
    char asset[48];
    uint32_t doorRoom;
    Point extent;
    float slide, lift;
};
struct GunSite {
    PropLocation placement;
    unsigned controls, weapon;
    Point target;
    float parameters[5];
    Point pivot, muzzle[2];
};
struct PickupLocation {
    uint32_t modes;
    int32_t model;
    uint32_t category;
    float restore;
    uint32_t settings[2], waypoint;
    float transform[4];
};
struct ItemSelection {
    unsigned preset = ~0u; // Use the level set unless a preset or custom set was selected.
    const uint8_t *custom = nullptr;
    unsigned teamMask = 0;
};
struct Pickup {
    const PickupLocation *location;
    const char *asset;
    unsigned model, category, value, group, amount;
    float height, roll, phase, scale;
};
struct ActionRule {
    uint16_t kind, pressTicks, repeatTicks, cost;
    float power, speed, scatter, ricochet;
    uint16_t cue;
    uint8_t poseFlags, alternateCue;
    unsigned sound(const Rules &rules) const {
        return rules.cheats&Rules::GunSounds ? alternateCue : cue;
    }
    float kick, lift, recovery, vibration, vibrationDecay, drift, driftDecay, motor, motorDecay;
    static constexpr bool attached(unsigned type) { return type>=14 && type<=16; }
    static constexpr unsigned pieces(unsigned type) { return type==16 ? 3 : type==15 ? 2 : 1; }
    static constexpr bool timedThrow(unsigned type) { return type==17 || type==18; }
    static constexpr bool thrown(unsigned type) { return timedThrow(type) || type==19; }
    static constexpr bool movingModel(unsigned type) {
        return (type>=8 && type<=13) || attached(type) || thrown(type);
    }
    bool supported() const { return (kind>=2 && kind<=7) || movingModel(kind); }
};
// chrRespawn assigns weapon record 26 directly. It has no inventory
// choice and no carried model. Its attack emits from the animated hand.
inline constexpr ActionRule splitterPulse{
    .kind=6, .pressTicks=8, .repeatTicks=8, .cost=1,
    .power=.5f, .speed=.1f, .scatter=.01f, .ricochet=.25f,
    .cue=173, .alternateCue=236
};
struct CartridgeRule {
    Point origin,velocity,spread;
    uint16_t model[2]; // 0 for no case, otherwise one-based catalog slot.
};
struct ShotgunShell {
    char asset[48];
    Point seats[2];
    float velocityY,velocityZ;
};
struct ViewModel {
    char asset[48]; Point offset; char carried[48];
    int slidePart;
    float travel, decay;
    struct Pivot { unsigned part; Point origin; } pivots[3];
    struct Spin { float speed, decay; } spin[2];
    struct Lever { float speed, limit, decay; } lever[2];
    uint8_t flashPart, windup, stages, reloadGuard;
    Point muzzle, shotOrigin;
    bool articulated() const { return pivots[0].part || pivots[1].part || pivots[2].part; }
};
struct EquipmentRule {
    uint16_t rank;
    int16_t primary;
    uint8_t group, hands;
    int16_t capacity;
    float zoom,minFov;
    ActionRule actions[2];
};
struct SpawnRequest {
    unsigned slot, team;
    bool ai;
    int challengeRef = -1;
};
struct PlayerStart {
    PlayerView view;
    int waypoint;
};
struct LocalPlayers {
    PlayerView views[4];
    int occupied[4];
    unsigned count = 0;
};

class Level {
    struct Catalog {
        struct Choice { uint32_t model, box, group, amount, single; };
        uint32_t armour;
        uint8_t sets[18][5], padding[2];
        Choice choices[33];
        char names[65][48];
        uint32_t capacity[15];
        uint32_t weaponOrder[33];
        EquipmentRule equipment[33];
        char cartridgeAssets[4][48];
        CartridgeRule cartridges[33];
        ShotgunShell shell;
        ViewModel views[33];
    };
    struct Header {
        char magic[4];
        uint32_t level, story, title, track, color;
        uint32_t glow, flags, set, nodes, arcs, starts, props, pickups;
        uint32_t escortCount;
        DefendZone zone;
        char sky[48];
        uint32_t routes, spans;
    };
    std::unique_ptr<uint8_t[]> memory;
    const Header *header = nullptr;
    Waypoint *nodes = nullptr;
    const Connection *arcs = nullptr;
    const Start *starts = nullptr;
    PropLocation *props = nullptr;
    const PickupLocation *pickups = nullptr;
    const uint32_t *escort = nullptr;
    const Catalog *catalog = nullptr;
    Vehicle vehicles[2]{};
    unsigned moving=0;
    Rules rules{};
    char geometry[48]{};
    bool located = false;
    unsigned bytes = 0;
    unsigned startChoice = 0;
    uint32_t validDrops=0;
    GunSite guns[9]{};
    unsigned gunCount=0;
    unsigned ventCount=0;
    Point vents[2]{};
    float ventPhase[2]{};
    char mapArmour[2][48]{};
    bool assemble(const MapMaker &map,const MapRoutes &routes,Rules settings,
                  unsigned budget,std::unique_ptr<uint8_t[]> &data,unsigned &size);
public:
    bool open(unsigned number, Rules settings, unsigned budget,
              const MapMaker *map=nullptr,const MapRoutes *routes=nullptr);
    bool locate(const World &world);
    unsigned residentBytes() const { return bytes; }
    unsigned gunSites() const { return gunCount; }
    const GunSite &gunSite(unsigned i) const { return guns[i]; }
    unsigned smokeVents() const { return ventCount; }
    Point smokeVent(unsigned i) const { return vents[i]; }
    float smokePhase(unsigned i) const { return ventPhase[i]; }
    unsigned vehicleCount() const { return moving; }
    const Vehicle &vehicle(unsigned i) const { return vehicles[i]; }
    void advanceVehicles() { for (unsigned i=0;i<moving;++i) vehicles[i].advance(); }
    const char *background() const { return geometry; }
    const char *sky() const { return header && header->sky[0] ? header->sky : nullptr; }
    uint32_t clearColor() const { return header->color; }
    unsigned tune() const { return header && header->track ? 1000+header->track : 0; }
    unsigned title() const { return header ? header->title : 0; }
    unsigned number() const { return header ? header->level : 0; }
    unsigned mode() const { return rules.mode; }
    unsigned escortCount() const { return header ? header->escortCount : 0; }
    unsigned escortPoint(unsigned i) const { return escort[i]; }
    const DefendZone &zone() const { return header->zone; }
    unsigned waypointCount() const { return header ? header->nodes : 0; }
    const Waypoint &waypoint(unsigned id) const { return nodes[id]; }
    const Connection *connections(unsigned id) const { return arcs+nodes[id].first; }
    const Connection *exits(unsigned id) const { return arcs+nodes[id].firstExit; }
    int lookup(unsigned reference) const;
    int nearest(Point point, float exclusionRadius = 0) const;
    int choose(const SpawnRequest &request, const int *occupied, unsigned count, Random &rng) const;
    bool playerStart(const World &world, int index, float height, float eyeInset, PlayerStart &out) const;
    bool startLocal(const World &world, const SpawnRequest *requests, unsigned number,
                    Random &rng, LocalPlayers &players);
    unsigned propCount() const { return header ? header->props+gunCount : 0; }
    const PropLocation *prop(unsigned i) const;
    unsigned pickupCount() const { return header ? header->pickups : 0; }
    const PickupLocation *pickup(unsigned i) const;
    const char *bagIcon() const;
    bool storyGun(unsigned choice,Pickup &item) const;
    unsigned limit(unsigned group) const { return catalog->capacity[group]; }
    unsigned startingChoice() const { return startChoice; }
    unsigned weaponAt(unsigned position) const { return catalog->weaponOrder[position]; }
    const EquipmentRule &equipment(unsigned id) const { return catalog->equipment[id]; }
    const CartridgeRule &cartridge(unsigned choice) const { return catalog->cartridges[choice]; }
    const char *cartridgeAsset(unsigned index) const { return catalog->cartridgeAssets[index]; }
    const ShotgunShell &shotgunShell() const { return catalog->shell; }
    const ViewModel &viewModel(unsigned id) const { return catalog->views[id]; }
    bool selectItems(const ItemSelection &selection, Pickup *out, unsigned capacity,
                     unsigned &count, Random &rng);
};
}
