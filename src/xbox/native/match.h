#pragma once
#include "display.h"
#include "level.h"
#include "pickup_index.h"
#include "navigation.h"
#include "challenge.h"

namespace tsx {
struct Inventory {
    float health = 1, armour = 0;
    unsigned reserve[15]{}, loaded[15]{};
    // The left gun shares the reserve, but has its own magazine. Only
    // one pair can be equipped and both guns always use the same group.
    unsigned leftRounds=0, leftGroup=0;
    unsigned rounds(unsigned group) const {
        return loaded[group]+(leftGroup==group ? leftRounds : 0);
    }
    void holsterLeft() {
        reserve[leftGroup]+=leftRounds;
        leftRounds=leftGroup=0;
    }
    bool owned[33]{true};
    unsigned selected = 0, autoSwitch = 0;
    unsigned drawn = 0; // Active gun for sight and zoom during a pending switch.
    unsigned bag = ~0u, captures = 0;
    bool leftAvailable = true, keepEmpty = false;
};

struct Collector {
    Point feet;
    Inventory *inventory;
    bool active, excluded;
    unsigned team = 0;
    bool blockBag = false, useFeetHeight = false;
};

struct ItemEvent {
    enum Kind { Taken, Landed, Returned, BagTaken, BagDelivered, BagSecured } kind;
    unsigned item, actor, sound, variant;
    Point position;
    bool first;
};
using ItemNotify = void (*)(const ItemEvent &, void *);

struct MatchSetup {
    unsigned number;
    Rules rules;
    ItemSelection selection;
    SpawnRequest local[4];
    unsigned players;
    const ModelRequest *models;
    unsigned modelCount;
    const char *const *effects;
    unsigned effectCount;
    unsigned levelBudget;
    World::Limits dynamic;
    unsigned timeLimitTicks = 0;
    unsigned scoreLimit = 0;
    uint32_t playerStarts = 0, npcStarts = 0;
    bool guardGrenades=false, splitterAttacks=false;
    const Challenge *scenario = nullptr;
    const MapMaker *map = nullptr;
    // Original placement indices for difficulty-filtered Story characters
    // whose movement limits use random draws. No bodies or meshes needed.
    uint32_t inactiveSpeeds[4]{};
    unsigned storyDrops[33]{};
};

class Match {
    struct Prop {
        const PropLocation *source;
        const Pickup *pickup;
        RigidPose pose;
        Matrix directions;
        uint16_t rooms[Placement::roomLimit];
    };
    struct ItemState {
        float low, high;
        uint32_t takenAt;
        Point anchor;
        unsigned waypoint;
        bool carried, dropped;
    };
    World world;
    Level level;
    Navigation routes;
    LocalPlayers players{};
    std::unique_ptr<Prop[]> props;
    std::unique_ptr<Pickup[]> pickups;
    std::unique_ptr<ItemState[]> states;
    PickupIndex pickupIndex;
    Inventory inventory[4]{};
    unsigned shellModel=~0u, caseModels[4]{};
    unsigned viewModels[33]{};
    LocalBounds gunBodies[33]{}, gunFlashes[33]{};
    unsigned carriedModels[33]{};
    unsigned flightModels[10]{};
    unsigned spawnModels[14]{};
    uint32_t playerChoices = 0;
    std::unique_ptr<Placement[]> items;
    float spin = 0;
    float spinCos=1, spinSin=0, bobTime=0;
    bool placementFailed=false, spinStarted=false;
    bool animateProp(unsigned index);
    unsigned mode = 0, number = 0;
    bool story = false;
    struct FallingGun {
        Point start,delta;
        unsigned item,age;
    };
    std::unique_ptr<FallingGun[]> fallingGuns;
    unsigned inFlight=0;
    void poseDrop(const FallingGun &flight);
    void advanceDrops(unsigned ticks,ItemNotify notify,void *context);
    unsigned authoredItems=0, gunsDropped=0, gunsCollected=0, dropsMissed=0;
    unsigned propCount = 0, pickupCount = 0, capacity = 0;
    struct Base { unsigned prop, waypoint; float damage; unsigned wreck=~0u; };
    std::unique_ptr<Base[]> bases;
    unsigned baseCount = 0, gunEnd=0, targetCount=0, intactBarrels=0;
    struct Turret {
        Point pivot;
        float pitch,yaw,homePitch,homeYaw,rate;
        unsigned target,age,sinceShot;
        const ActionRule *rule;
        bool returning;
    };
    Turret turrets[9]{};
    unsigned acquired=0,tracking=0,aligned=0,returns=0,discharges=0;
    void poseTurret(unsigned prop,const Turret &gun);
    struct Door {
        unsigned prop, held;
        bool opening, locked;
        float fraction;
        Matrix rest;
        Bounds bounds;
    };
    Door doors[14]{};
    unsigned activeDoors=0,doorTicks=0,doorVisits=0;
    unsigned doorCount=0, doorStage=0, doorMoves=0, linkMisses=0, difficulty=0;
    bool initDoors();
    void positionDoors(unsigned ticks);
    void route(unsigned a,unsigned b,bool enable=false);
    unsigned bagItems[20]{}, bagCount = 0, bagDelay = 0;
    const PickupLocation *bagPads[20]{};
    unsigned padCount = 0;
    void spawnBag(Random &rng, ItemNotify notify, void *context);
    bool place(unsigned index, const Point *drop = nullptr, const PickupLocation *pad = nullptr);
    void moveBag(unsigned i, const Point *drop = nullptr, const PickupLocation *pad = nullptr);
public:
    bool load(Display &display, const MatchSetup &setup, Random &rng);
    bool advanceDoors(unsigned ticks);
    struct TurretShot {
        Point origin,direction;
        const ActionRule *rule;
        unsigned mount;
        uint16_t room;
    };
    unsigned tickTurrets(const Collector *players,unsigned count,Random &sequence,TurretShot (&shots)[9]);
    void reportTurrets() const;
    void advanceVehicles() { level.advanceVehicles(); }
    bool mansionEncounter(unsigned active);
    bool interact(unsigned player);
    bool setDoor(unsigned id,bool open,bool locked);
    void reportDoors() const;
    void advanceItems(float gameTicks, uint32_t levelTicks);
    bool tickItems(float gameTicks, uint32_t levelTicks, const Collector *actors, unsigned count,
                   Random &rng, ItemNotify notify, void *context);
    Inventory &equipment(unsigned slot) { return inventory[slot]; }
    const Mesh *shellMesh() const { return world.model(shellModel); }
    const MeshLayer *shellLayers() const { return world.modelLayers(shellModel); }
    const Mesh *viewMesh(unsigned choice) const {
        return choice<33 ? world.model(viewModels[choice]) : nullptr;
    }
    const LocalBounds &gunBounds(unsigned choice,bool flash) const {
        return flash ? gunFlashes[choice] : gunBodies[choice];
    }
    const MeshLayer *viewLayers(unsigned choice) const {
        return choice<33 ? world.modelLayers(viewModels[choice]) : nullptr;
    }
    void pickupOpacity(unsigned i,float opacity) {
        props[propCount-pickupCount+i].pose.root.world.rows[3].w=opacity;
    }
    bool available(unsigned i) const {
        return players.count && i<pickupCount && items[propCount-pickupCount+i].object.playerMask;
    }
    LocalPlayers &local() { return players; }
    const LocalPlayers &local() const { return players; }
    const Level &map() const { return level; }
    Navigation &navigation() { return routes; }
    unsigned objectiveCue() const;
    unsigned itemCount() const { return pickupCount; }
    unsigned radarBagCount() const { return bagCount; }
    unsigned radarBag(unsigned i) const { return bagItems[i]; }
    const PickupIndex &itemIndex() const { return pickupIndex; }
    uint32_t foregroundChoices() const { return playerChoices; }
    unsigned carriedModel(unsigned choice) const { return choice<33 ? carriedModels[choice] : ~0u; }
    bool placeRigid(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                    unsigned id,const Matrix &root);
    bool placeCase(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                   unsigned model,const Matrix &root);
    bool placeSpawn(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                    unsigned model,const Matrix &root);
    bool placeFlight(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                     unsigned kind,const Matrix &root,unsigned piece=0);
    unsigned itemModel(unsigned i) const { return items[propCount-pickupCount+i].model; }
    const Pickup &item(unsigned i) const { return pickups[i]; }
    bool canSecure(unsigned i,unsigned team) const {
        return mode==2 && available(i) && pickups[i].category==1 &&
               pickups[i].group==team && states[i].dropped;
    }
    Point itemPosition(unsigned i) const { return states[i].anchor; }
    unsigned itemWaypoint(unsigned i) const { return states[i].waypoint; }
    unsigned dropAmmo(unsigned choice,Random &rng) const;
    bool dropGun(unsigned choice,unsigned amount,Point hand,Point feet,float yaw,int waypoint);
    void reportDrops() const;
    void dropBag(Inventory &inventory, Point feet);
    unsigned defenseCount() const { return baseCount; }
    unsigned damageTargets() const { return targetCount; }
    bool gunTarget(unsigned i) const { return i>=baseCount && i<gunEnd; }
    bool crateTarget(unsigned i) const { return i>=gunEnd && i<targetCount; }
    unsigned crateStage(unsigned i) const {
        return items[bases[i].prop].object.part;
    }
    bool targetBroken(unsigned i) const {
        if (crateTarget(i)) return crateStage(i)==3;
        return gunTarget(i) ? bases[i].damage>1.f : bases[i].damage>=1.f;
    }
    Point destructionOrigin(unsigned i) const;
    unsigned barrelsLeft() const { return intactBarrels; }
    unsigned defenseWaypoint(unsigned i) const { return bases[i].waypoint; }
    float defenseDamage(unsigned i) const { return bases[i].damage; }
    Point defensePosition(unsigned i) const { return props[bases[i].prop].source->position; }
    unsigned defenseModel(unsigned i) const { return props[bases[i].prop].source->model; }
    Point defenseCenter(unsigned i) const {
        const auto &b=items[bases[i].prop].object.bounds;
        return {.5f*(b.lower.x+b.upper.x),.5f*(b.lower.y+b.upper.y),.5f*(b.lower.z+b.upper.z)};
    }
    float defenseContact(unsigned i, Point origin, Point delta) const;
    void damageDefense(unsigned i, float damage);
    World &environment() { return world; }
    bool render(Display &display, const Placement *dynamic, unsigned count,
                uint32_t clearColor,
                uint32_t gameFrame, uint32_t tick, Display::GameOverlay overlay);
};
}
