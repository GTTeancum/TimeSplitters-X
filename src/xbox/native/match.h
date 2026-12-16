#pragma once
#include "display.h"
#include "level.h"

namespace tsx {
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
    Matrix lightDirections, lightColors;
};

class Match {
    struct Prop {
        const PropLocation *source;
        const Pickup *pickup;
        Matrix *pose;
        uint16_t rooms[10];
    };
    World world;
    Level level;
    LocalPlayers players{};
    std::unique_ptr<Prop[]> props;
    std::unique_ptr<Pickup[]> pickups;
    std::unique_ptr<Placement[]> items;
    std::unique_ptr<Matrix[]> transforms;
    Matrix lightDirections{};
    float spin = 0;
    bool story = false;
    unsigned propCount = 0, pickupCount = 0, capacity = 0;
    bool place(unsigned index, Matrix *pose, const MatchSetup &setup);
public:
    bool load(Display &display, const MatchSetup &setup, Random &rng);
    void advanceItems(float gameTicks, uint32_t levelTicks);
    LocalPlayers &local() { return players; }
    const Level &map() const { return level; }
    unsigned itemCount() const { return pickupCount; }
    const Pickup &item(unsigned i) const { return pickups[i]; }
    World &environment() { return world; }
    bool render(Display &display, const Placement *dynamic, unsigned count,
                const Pass &solid, const Pass &transparent, uint32_t clearColor,
                uint32_t gameFrame, uint32_t tick, Display::Overlay overlay, void *context);
};
}
