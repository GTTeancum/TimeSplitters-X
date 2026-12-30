#include "match.h"
#include "map_routes.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace tsx {
namespace {
Bounds rotatedBounds(const LocalBounds &b, const Matrix &m)
{
    Bounds result{m.rows[3],m.rows[3]};
    auto extend = [](float &lo, float &hi, float a, float b, float factor) {
        lo += (factor<0 ? b : a)*factor;
        hi += (factor<0 ? a : b)*factor;
    };
    auto axis = [&](float a, float b, Float4 r) {
        extend(result.lower.x,result.upper.x,a,b,r.x);
        extend(result.lower.y,result.upper.y,a,b,r.y);
        extend(result.lower.z,result.upper.z,a,b,r.z);
    };
    axis(b.minX,b.maxX,m.rows[0]);
    axis(b.minY,b.maxY,m.rows[1]);
    axis(b.minZ,b.maxZ,m.rows[2]);
    return result;
}

Matrix objectLights(const Matrix &directions, const Matrix &root)
{
    Matrix local = directions;
    const auto x = directions.rows[0], y = directions.rows[1], z = directions.rows[2];
    for (unsigned i=0; i<3; ++i) {
        const auto v = root.rows[i];
        local.rows[i] = {v.x*x.x+v.y*y.x+v.z*z.x,v.x*x.y+v.y*y.y+v.z*z.y,
                         v.x*x.z+v.y*y.z+v.z*z.z,v.x*x.w+v.y*y.w+v.z*z.w};
    }
    return local;
}

// The four-part crate models have an empty root and three alternative
// shells. crateDamage changes the visible child mask from 2 to 4 to 8
// (0x274a60 and 0x274b50). Model 194 is a single intact mesh.
// propNew (0x268d38 to 0x268e44) assigns the same damage callback to
// the cask and three wooden crates. Metal crates have an empty callback.
constexpr bool woodenShell(unsigned model)
{
    return model==195 || model==200 || model==288 || model==293;
}

constexpr unsigned shellStage(float damage)
{
    return damage>2.f ? 3 : damage>1.f ? 2 : 1;
}
static_assert(shellStage(1.f)==1 && shellStage(1.01f)==2 &&
              shellStage(2.f)==2 && shellStage(2.01f)==3 &&
              woodenShell(200) && !woodenShell(291) && !woodenShell(292));

constexpr bool crateShell(unsigned model)
{
    return woodenShell(model) || model==291 || model==292;
}
static_assert(!crateShell(194) && crateShell(195) && !crateShell(201) &&
              crateShell(288) && !crateShell(290) && crateShell(293) && !crateShell(294));

bool spins(const Pickup &p, bool story)
{
    return p.model!=325 && (!story || p.category==1);
}

bool bobs(const Pickup &p)
{
    return p.category==2 && p.model>=360 && p.model<390;
}
}

void World::shadeRigid(Instance &object,unsigned home)
{
    auto &root=object.rigid->root;
    const auto &position=root.world.rows[3];
    const Point p{position.x,position.y,position.z};
    LightPair pair{};
    graph().trackLights(p,pair,0);
    object.lightColors=graph().lightPalette(pair);
    root.lightDirections=objectLights(pair.directions,root.world);
    object.lightColors.rows[3]=ambient(p,home);
}

// Exterior models have no collision surface or floor room. The original
// spaceship2PropTick, spaceship3PropTick and bigshipPropTick translate
// from the authored origin using the same 2048-sample cycle as pickups.
static bool driftingShip(unsigned model)
{
    return model==266 || model==267 || model==269;
}

bool Match::place(unsigned index, const Point *drop, const PickupLocation *pad)
{
    auto &entry = props[index];
    const Pickup *pickup = entry.pickup;
    auto &item = items[index];
    const Mesh *mesh = world.model(item.model);
    if (!mesh || !mesh->jointCount || *mesh->shapeCount()) return false;
    if (pickup && !pad) pad=pickup->location;
    Point p = drop ? *drop : pickup ? level.waypoint(pad->waypoint).position : entry.source->position;
    const Point anchor = p;
    if (pickup) p.y += pickup->height;
    const float angle = (pickup ? (pad ? pad->transform[0] : 0.f) : entry.source->yaw)*0.017453292519943295f;
    const float c = std::cos(angle), s = std::sin(angle);
    const float roll = pickup ? pickup->roll*0.017453292519943295f : 0;
    const float a = std::cos(roll), bRoll = std::sin(roll);
    Matrix root{{{a*c,bRoll,-a*s,0},{-bRoll*c,a,bRoll*s,0},{s,0,c,0},{p.x,p.y,p.z,1}}};
    LightPair pair{};
    Matrix colors{}, light{};
    if (mesh->lighting) {
        world.graph().trackLights(p,pair,0);
        colors=world.graph().lightPalette(pair);
        entry.directions=pair.directions;
        light=objectLights(entry.directions,root);
    }
    if (pickup) for (unsigned i=0; i<3; ++i) {
        auto &v = root.rows[i];
        v.x *= pickup->scale;
        v.y *= pickup->scale;
        v.z *= pickup->scale;
    }
    entry.pose={{root,light},{}};
    Bounds b = rotatedBounds(mesh->bounds(),root);
    if (pickup) {
        // Collection uses the authored floor anchor, independent of hover,
        // display scale and the extra visual height applied to a model.
        const auto &box = mesh->bounds();
        auto &state = states[index-(propCount-pickupCount)];
        const float y = anchor.y;
        state = {y+box.minY-0.4f,y+box.maxY+0.4f,0,anchor,
                 drop ? unsigned(level.nearest(anchor)) : pad->waypoint,false,drop!=nullptr};
    }
    if (pickup && spins(*pickup,story)) {
        // Keep every orientation in the original room list throughout the cycle.
        const float dx = std::max(p.x-b.lower.x,b.upper.x-p.x);
        const float dz = std::max(p.z-b.lower.z,b.upper.z-p.z);
        const float radius = std::sqrt(dx*dx+dz*dz);
        b.lower.x = p.x-radius;
        b.upper.x = p.x+radius;
        b.lower.z = p.z-radius;
        b.upper.z = p.z+radius;
        if (bobs(*pickup)) {
            b.lower.y -= 0.075f;
            b.upper.y += 0.075f;
        }
    }
    item.object = {mesh,b,&entry.pose,nullptr,colors,1,15};
    if (pickup && pickup->category==2 && mesh->partCount==2 &&
        carriedModel(pickup->value)==item.model) item.object.part=Instance::rootOnly;
    item.rooms = entry.rooms;
    item.roomCount = 0;
    const bool exterior=!pickup && entry.source->kind==128 && entry.source->flags==17 &&
                        !entry.source->doorRoom && !mesh->lighting && mesh->jointCount==1;
    if (exterior && driftingShip(entry.source->model)) return true;
    const Rooms &rooms = world.graph();
    // Room membership uses the yaw-rotated local center and the original
    // mesh extents. Keep the larger animated bounds above for culling only.
    const auto &box=mesh->bounds();
    const float x=(box.minX+box.maxX)*.5f, z=(box.minZ+box.maxZ)*.5f;
    const Point center{p.x+c*x+s*z,p.y+(box.minY+box.maxY)*.5f,p.z-s*x+c*z};
    const bool volume=!pickup && (entry.source->kind==4 || entry.source->kind==256);
    const unsigned home=volume ? 0 : world.roomAt(center,.1f,0xffff);
    if (home) {
        entry.rooms[item.roomCount++]=uint16_t(home);
    } else {
        const auto model=pickup ? pickup->model : entry.source->model;
        const float radius=std::max(box.maxX-box.minX,box.maxZ-box.minZ)*(model==310 ? 1.f : .5f);
        const float halfHeight=(box.maxY-box.minY)*.5f;
        for (unsigned id=1; id<=rooms.size() && item.roomCount<Placement::roomLimit; ++id) {
            const auto &r=rooms.get(id);
            if (center.x+radius<r.lower.x || center.y+halfHeight<r.lower.y || center.z+radius<r.lower.z ||
                center.x-radius>r.upper.x || center.y-halfHeight>r.upper.y || center.z-radius>r.upper.z)
                continue;
            entry.rooms[item.roomCount++]=uint16_t(id);
        }
    }
    if (!item.roomCount) {
        const unsigned room = world.roomAt(p,0.1f,0xffff);
        if (!room) return exterior;
        entry.rooms[item.roomCount++] = uint16_t(room);
    }
    if (mesh->lighting) {
        const unsigned id=item.roomCount==1 ? entry.rooms[0] : world.roomAt(p,.1f,0xffff);
        item.object.lightColors.rows[3]=world.ambient(p,id ? id : entry.rooms[0]);
    }
    return true;
}

namespace {
constexpr const char *spawnAssets[]={
    "ob/spawnfx/planetspawn.raw",nullptr, // 295 is an empty particle anchor.
    "ob/spawnfx/rotatespawnred.raw","ob/spawnfx/rotatespawnyellow.raw",
    "ob/spawnfx/rotatespawnblue.raw","ob/spawnfx/rotatespawngreen.raw",
    "ob/spawnfx/blastspawnred.raw","ob/spawnfx/blastspawnyellow.raw",
    "ob/spawnfx/blastspawnblue.raw","ob/spawnfx/blastspawngreen.raw",
    "ob/spawnfx/ringspawnred.raw","ob/spawnfx/ringspawnyellow.raw",
    "ob/spawnfx/ringspawnblue.raw","ob/spawnfx/ringspawngreen.raw"
};
constexpr const char *flightAssets[]={
    "ob/rocket1/rocket1.raw","ob/grenade1/grenade1.raw","ob/grenade2/grenade2.raw",
    "ob/brick/brick.raw","ob/tnt/tnt.raw","ob/remotemine/remotemine.raw",
    "ob/timedmine/timedmine.raw","ob/proximitymine/proximityminebase.raw",
    "ob/proximitymine/proximitymineclip.raw","ob/proximitymine/proximityminemine.raw"
};
unsigned flightAsset(unsigned kind,unsigned piece)
{
    if (ActionRule::attached(kind)) return 5+(kind-14)+(kind==16 ? piece : 0);
    if (ActionRule::timedThrow(kind)) return 4;
    return kind==19 ? 3 : kind<10 ? 0 : (kind==10 || kind==13) ? 1 : 2;
}
}

bool Match::placeCase(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                      unsigned model,const Matrix &root)
{
    if (!room || !model || model>4) return false;
    return placeRigid(item,pose,windows,room,caseModels[model-1],root);
}

bool Match::placeRigid(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                       unsigned id,const Matrix &root)
{
    if (!room) return false;
    const auto *mesh=world.model(id);
    if (!mesh || mesh->jointCount!=1 || mesh->partCount!=1 || *mesh->shapeCount()) return false;
    pose={};
    pose.root.world=root;
    item={{mesh,rotatedBounds(mesh->bounds(),root),&pose,nullptr,{},1,15},id,&room,1};
    item.object.actorClips=windows;
    return true;
}

bool Match::placeSpawn(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                       unsigned model,const Matrix &root)
{
    if (!room || model<294 || model>307) return false;
    const auto id=spawnModels[model-294];
    const auto *mesh=world.model(id);
    if (!mesh || *mesh->shapeCount() || mesh->lighting) return false;
    // Empty parent nodes and all visible children use one scale and yaw.
    pose={};
    pose.root.world=root;
    item={{mesh,rotatedBounds(mesh->bounds(),root),&pose,nullptr,{},1,15},id,&room,1};
    item.object.actorClips=windows;
    return true;
}

bool Match::placeFlight(Placement &item,RigidPose &pose,Clip *windows,const uint16_t &room,
                        unsigned kind,const Matrix &root,unsigned piece)
{
    if (!room || !ActionRule::movingModel(kind) || piece>=ActionRule::pieces(kind)) return false;
    const unsigned id=flightModels[flightAsset(kind,piece)];
    const auto *mesh=world.model(id);
    const unsigned joints=kind==15 ? 3 : kind==16 && piece!=1 ? 2 : 1;
    if (!mesh || mesh->jointCount!=joints || mesh->partCount!=joints ||
        bool(mesh->lighting)!=(ActionRule::thrown(kind) || ActionRule::attached(kind)) ||
        *mesh->shapeCount()) return false;
    pose={};
    pose.root.world=root;
    item={{mesh,rotatedBounds(mesh->bounds(),root),&pose,nullptr,{},1,15},id,&room,1};
    item.object.actorClips=windows;
    // These models have an empty parent and one rigid draw group per child.
    if (joints>1) item.object.part=kind==15 ? piece+1 : 1;
    return true;
}

bool Match::load(Display &display, const MatchSetup &setup, Random &rng)
{
    if (!setup.players || setup.players>4 || setup.modelCount>65535 ||
        (setup.modelCount && !setup.models)) return false;
    display.drain();
    spin = 0;
    placementFailed=false;
    spinStarted=false;
    mode = setup.rules.mode;
    difficulty = setup.rules.difficulty;
    number = setup.number;
    story = mode==7;
    for (auto &inv : inventory) inv = {};
    players = {};
    props.reset();
    routes = {};
    pickups.reset();
    states.reset();
    pickupIndex={};
    items.reset();
    bases.reset();
    intactBarrels = targetCount = gunEnd = baseCount = propCount = pickupCount = capacity = 0;
    bagCount = bagDelay = padCount = 0;
    std::unique_ptr<MapRoutes> layout;
    if (setup.map) {
        layout.reset(new(std::nothrow) MapRoutes);
        if (!layout || !layout->build(*setup.map)) return false;
    }
    if (!level.open(setup.number,setup.rules,setup.levelBudget,setup.map,layout.get())) return false;
    if (layout) {
        layout->nodes.reset();
        layout->arcs.reset();
    }
    if (mode==5) {
        for (unsigned i=0;i<level.pickupCount() && padCount<20;++i) {
            const auto *pad=level.pickup(i);
            if (pad && pad->category==1) bagPads[padCount++]=pad;
        }
    }
    Random sequence = rng;
    // Size the array before selectItems resolves the five allowed choices.
    // Only eligible releases get room links and GPU model reservations.
    gunsDropped=gunsCollected=dropsMissed=inFlight=0;
    fallingGuns.reset();
    unsigned maxItems = level.pickupCount()*2;
    Pickup gun{};
    for (unsigned count:setup.storyDrops) maxItems+=count;
    pickups.reset(new(std::nothrow) Pickup[maxItems]);
    if (!level.selectItems(setup.selection,pickups.get(),maxItems,pickupCount,sequence)) return false;
    authoredItems=pickupCount;
    for (unsigned id=1;id<=32;++id) if (setup.storyDrops[id] && level.storyGun(id,gun)) {
        if (setup.storyDrops[id]>maxItems-pickupCount) return false;
        gun.amount=0;
        for (unsigned n=0;n<setup.storyDrops[id];++n) pickups[pickupCount++]=gun;
    }
    if (pickupCount>authoredItems) {
        fallingGuns.reset(new(std::nothrow) FallingGun[pickupCount-authoredItems]);
        if (!fallingGuns) return false;
    }
    states.reset(new(std::nothrow) ItemState[pickupCount]{});
    if (pickupCount && !states) return false;
    acquired=tracking=aligned=returns=discharges=0;
    propCount = pickupCount;
    for (unsigned i=0;i<level.gunSites();++i)
        if (level.gunSite(i).placement.model!=425) propCount+=2;
    for (unsigned i=0; i<level.propCount(); ++i) if (level.prop(i)) ++propCount;
    World::Limits limits = setup.dynamic;
    if (propCount>65535/Placement::roomLimit || limits.instances>65535-propCount ||
        limits.links>65535-Placement::roomLimit*propCount) return false;
    capacity = limits.instances;
    limits.instances += propCount;
    limits.links += Placement::roomLimit*propCount;
    props.reset(new(std::nothrow) Prop[propCount]);
    items.reset(new(std::nothrow) Placement[propCount]);
    constexpr unsigned flightCount=sizeof(flightAssets)/sizeof(*flightAssets);
    static_assert(sizeof(flightModels)/sizeof(*flightModels)==flightCount);
    constexpr unsigned spawnCount=sizeof(spawnAssets)/sizeof(*spawnAssets);
    static_assert(sizeof(spawnModels)/sizeof(*spawnModels)==spawnCount);
    std::unique_ptr<ModelRequest[]> list(new(std::nothrow) ModelRequest[setup.modelCount+propCount+71+flightCount+spawnCount]);
    if ((propCount && (!props || !items)) || !list) return false;
    // Preserve roster model indices. Reuse the same GPU allocation for every
    // repeated placement, including models already selected by the roster.
    unsigned models = setup.modelCount;
    for (unsigned i=0; i<models; ++i) {
        if (!setup.models[i].name) return false;
        list[i] = setup.models[i];
    }
    auto modelIndex = [&](const char *asset) {
        unsigned id = 0;
        while (id<models && (list[id].room || std::strcmp(list[id].name,asset))) ++id;
        if (id==models) list[models++] = {asset,0};
        return id;
    };
    for (unsigned i=0;i<spawnCount;++i)
        spawnModels[i]=spawnAssets[i] && (setup.players<3 || i>=10) ? modelIndex(spawnAssets[i]) : ~0u;
    unsigned slot = 0;
    auto destructible=[&](const PropLocation *p) {
        return p && ((mode==6 && (p->model==201 || p->model==202)) ||
                     p->modes==PropLocation::barrelPlacement);
    };
    unsigned targets=0, guns=0, crates=0;
    unsigned wrecks[2]={~0u,~0u};
    for (unsigned i=0;i<level.gunSites();++i) {
        const auto model=level.gunSite(i).placement.model;
        if (model==425) continue;
        ++guns;
        wrecks[model==423]=modelIndex(model==423 ? "ob/autogun/autodeerdam.raw" :
                                                  "ob/autogun/autogundam.raw");
    }
    auto append = [&](const char *asset, const PropLocation *p, const Pickup *pickup) {
        const unsigned id=modelIndex(asset);
        // Include objective meshes in World::reserveActors hand capacity.
        if ((pickup && pickup->category==1) || (p && crateShell(p->model)))
            list[id].separateParts=true;
        if (p && woodenShell(p->model)) ++crates;
        if (destructible(p)) {
            list[id].separateParts=true;
            ++targets;
        }
        props[slot].source = p;
        props[slot].pickup = pickup;
        items[slot++].model = id;
    };
    for (unsigned i=0; i<level.propCount(); ++i)
        if (const auto *p = level.prop(i)) {
            if (p->kind==512 && (p->model==420 || p->model==423)) {
                if (unsigned(p->extra)>=level.gunSites() || p!=&level.gunSite(p->extra).placement)
                    return false;
                append(p->asset,p,nullptr);
                append(p->asset,p,nullptr);
                list[items[slot-1].model].separateParts=true;
            }
            append(p->asset,p,nullptr);
        }
    for (unsigned i=0; i<pickupCount; ++i) append(pickups[i].asset,nullptr,pickups.get()+i);
    if (mode==6 && targets>10) return false;
    if (targets || guns || crates) {
        bases.reset(new(std::nothrow) Base[targets+guns+crates]);
        if (!bases) return false;
    }
    // Resolve all selectable foreground models before the first frame. No
    // file access or GPU allocation on collection or hand changes.
    playerChoices=setup.playerStarts;
    if (level.startingChoice()) playerChoices|=1u<<(level.startingChoice()-1);
    for (unsigned i=0;i<pickupCount;++i) {
        const auto &p=pickups[i];
        if (p.category==2 && p.value && p.value<=32) playerChoices|=1u<<(p.value-1);
    }
    shellModel=~0u;
    std::fill_n(caseModels,4,~0u);
    std::fill_n(viewModels,33,~0u);
    std::fill_n(carriedModels,33,~0u);
    std::fill_n(flightModels,flightCount,~0u);
    if (setup.guardGrenades) flightModels[1]=modelIndex(flightAssets[1]);
    for (unsigned i=1;i<=32;++i) {
        if (playerChoices&(1u<<(i-1))) {
            const auto &view=level.viewModel(i);
            viewModels[i]=modelIndex(view.asset);
            for (unsigned key:level.cartridge(i).model)
                if (key && caseModels[key-1]==~0u)
                    caseModels[key-1]=modelIndex(level.cartridgeAsset(key-1));
            if (level.equipment(i).primary==24 && shellModel==~0u)
                shellModel=modelIndex(level.shotgunShell().asset);
            if (view.slidePart>=0 || view.articulated()) list[viewModels[i]].separateParts=true;
        }
        if ((playerChoices|setup.npcStarts)&(1u<<(i-1))) {
            carriedModels[i]=modelIndex(level.viewModel(i).carried);
            list[carriedModels[i]].separateParts=true;
            for (const auto &rule:level.equipment(i).actions) {
                if (!ActionRule::movingModel(rule.kind)) continue;
                for (unsigned piece=0;piece<ActionRule::pieces(rule.kind);++piece) {
                    const unsigned asset=flightAsset(rule.kind,piece);
                    const unsigned id=modelIndex(flightAssets[asset]);
                    flightModels[asset]=id;
                    if (ActionRule::attached(rule.kind)) list[id].separateParts=true;
                }
            }
        }
    }
    // The model flags select authored wall and floor generation. Moving
    // door leaves belong to the separate panel set.
    auto solid=[](const PropLocation *p) {
        return p && !p->doorRoom && (p->flags&6) && (p->kind==1 || p->kind==128);
    };
    unsigned solids=0;
    for (unsigned i=0;i<propCount-pickupCount;++i) solids+=solid(props[i].source);
    const auto solidBytes=Collision::sceneryBytes(solids);
    if (solidBytes>=limits.geometryAndTextures) return false;
    limits.geometryAndTextures-=solidBytes;
    constexpr char loadWorld[]="[TS:load] stage=world\n";
    xboxLogWrite(loadWorld,sizeof loadWorld-1);
    auto art=setup.effects;
    unsigned artCount=setup.effectCount;
    std::unique_ptr<const char *[]> withIcon;
    if (const char *icon=level.bagIcon()) {
        if (artCount>=65535 || (artCount && !art)) return false;
        withIcon.reset(new(std::nothrow) const char *[artCount+1]);
        if (!withIcon) return false;
        if (artCount) std::copy_n(art,artCount,withIcon.get());
        withIcon[artCount++]=icon;
        art=withIcon.get();
    }
    if (!world.loadAfterFence(display,level.background(),list.get(),models,art,
                              artCount,limits,level.sky(),setup.players,setup.rules.cheats&Rules::Paintball,
                              setup.map,layout.get())) return false;
    if (!display.loadingWheel()) return false;
    layout.reset();
    withIcon.reset();
    list.reset();
    constexpr char loadObjects[]="[TS:load] stage=placements\n";
    xboxLogWrite(loadObjects,sizeof loadObjects-1);
    if (level.gunSites()) {
        char line[96];
        const int n=std::snprintf(line,sizeof line,"[TS:gunSites] level=%u mode=%u selected=%u\n",
                                  level.number(),mode,level.gunSites());
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    if (shellModel!=~0u) {
        const auto *mesh=shellMesh();
        if (!mesh || mesh->jointCount!=1 || mesh->partCount!=1 || *mesh->shapeCount()) return false;
    }
    // The flash rotates independently and is absent between shots.
    // Partition the resident vertex pools once for all cameras. Include
    // unused vertices in shared pools to keep the bounds conservative.
    for (unsigned choice=1;choice<=32;++choice) if (viewModels[choice]!=~0u) {
        const auto *mesh=viewMesh(choice);
        if (!mesh || !mesh->jointCount || mesh->jointCount>16) return false;
        const unsigned flash=level.viewModel(choice).flashPart;
        if (flash>=mesh->partCount || (flash && mesh->parts()[flash].count!=1)) return false;
        bool seen[2]{};
        for (unsigned i=0;i<mesh->drawCount;++i) {
            const auto &draw=mesh->draws()[i];
            const bool burst=flash && i==mesh->parts()[flash].first;
            auto &box=burst ? gunFlashes[choice] : gunBodies[choice];
            const auto *v=mesh->vertices(draw);
            for (unsigned j=0;j<draw.vertexCount;++j,v+=draw.stride()) {
                Point p;
                std::memcpy(&p,v,sizeof p);
                if (!seen[burst]) {
                    box={p.x,p.y,p.z,p.x,p.y,p.z};
                    seen[burst]=true;
                } else {
                    box.minX=std::min(box.minX,p.x);
                    box.minY=std::min(box.minY,p.y);
                    box.minZ=std::min(box.minZ,p.z);
                    box.maxX=std::max(box.maxX,p.x);
                    box.maxY=std::max(box.maxY,p.y);
                    box.maxZ=std::max(box.maxZ,p.z);
                }
            }
        }
        if (!seen[0] || (flash && !seen[1])) return false;
    }
    auto &collision=world.collision();
    if (!collision.allocateScenery(solids)) return false;
    if (!level.locate(world) || !routes.open(level,setup.levelBudget-level.residentBytes()))
        return false;
    // Objectives, turrets and ordinary scenery occupy disjoint ranges.
    // Preserve turret indices used by live projectiles.
    gunEnd=targets+guns;
    targetCount=gunEnd;
    unsigned nextGun=targets;
    for (unsigned i=0; i<propCount; ++i) {
        if (i>=propCount-(pickupCount-authoredItems)) {
            items[i].object={};
            items[i].object.playerMask=0;
            items[i].roomCount=0;
            items[i].rooms=props[i].rooms;
            continue;
        }
        if (!place(i)) return false;
        if ((mode==1 || mode==5) && props[i].pickup && props[i].pickup->category==1) {
            if (bagCount>=20) return false;
            bagItems[bagCount++] = i-(propCount-pickupCount);
            if (mode==5) items[i].object.playerMask = 0;
        }
        const auto *p = props[i].source;
        if (p && crateShell(p->model)) {
            if (items[i].object.mesh->partCount!=4) return false;
            items[i].object.part=1;
            if (woodenShell(p->model)) bases[targetCount++]={i,0,0};
        }
        const bool defense=destructible(p);
        if (defense) {
            const int spot=p->modes==PropLocation::barrelPlacement ? p->extra : level.nearest(p->position);
            auto &object=items[i].object;
            if (spot<0 || baseCount>=targets || object.mesh->partCount!=6) return false;
            object.part=1;
            if (p->model==202) ++intactBarrels;
            bases[baseCount++] = {i,unsigned(spot),0};
        }
        // A damage state can select another draw range without changing
        // the transform. Doors and collectible items can actually move.
        auto &obj = items[i].object;
        // Gun meshes can change during play. Keep them out of the immutable
        // scenery command list and reuse the placement's resident room links.
        if (p && p->kind==512 && (p->model==420 || p->model==423)) {
            if (i>=2 && props[i-2].source==p) {
                obj.part=2;
                obj.playerMask=0;
                continue;
            }
            if (i && props[i-1].source==p) {
                obj.part=1;
                poseTurret(i-1,turrets[p->extra]);
                continue;
            }
            obj.part=Instance::rootOnly;
            auto &gun=turrets[p->extra];
            const auto &site=level.gunSite(p->extra);
            const auto &m=props[i].pose.root.world.rows;
            const auto q=site.pivot;
            gun={};
            for (unsigned n=1;n<=32;++n) {
                const auto &entry=level.equipment(n);
                if (entry.primary==int(site.weapon)) { gun.rule=&entry.actions[0]; break; }
            }
            if (!gun.rule || !gun.rule->pressTicks || obj.mesh->partCount!=3) return false;
            gun.pivot={p->position.x+m[0].x*q.x+m[2].x*q.z,p->position.y+q.y,
                       p->position.z+m[0].z*q.x+m[2].z*q.z};
            const float x=gun.pivot.x-site.target.x,z=gun.pivot.z-site.target.z;
            gun.homePitch=gun.pitch=std::atan2(gun.pivot.y-site.target.y,std::sqrt(x*x+z*z))*57.2957795f;
            gun.homeYaw=gun.yaw=site.parameters[3];
            gun.rate=site.parameters[4];
            gun.target=~0u;
            const unsigned wreck=wrecks[p->model==423];
            if (nextGun>=gunEnd || wreck==~0u) return false;
            const auto *mesh=world.model(wreck);
            if (!mesh || mesh->partCount!=2 || *mesh->shapeCount()) return false;
            bases[nextGun++]={i,0,0,wreck};
        } else if (p && !p->doorRoom && items[i].roomCount && !world.linkScenery(obj)) return false;
        if (p && !items[i].roomCount) {
            char line[96];
            const int len=std::snprintf(line,sizeof line,"[TS:exterior] level=%u model=%u moving=%u\n",
                                        number,p->model,unsigned(driftingShip(p->model)));
            if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,len);
        }
        if (solid(p)) {
            const unsigned room=world.roomAt(p->position,.1f,0xffff);
            if (!collision.addSolid(i,room ? room : props[i].rooms[0],
                                    obj.mesh->bounds(),props[i].pose.root.world,defense || woodenShell(p->model))) return false;
        }
    }
    // Door setup can append an authored room. Freeze membership only
    // after that addition so all owner slots belong to the same object.
    if (nextGun!=gunEnd || targetCount!=gunEnd+crates || baseCount!=targets) return false;
    collision.finishScenery();
    if (!initDoors() || !world.linkPlacements(items.get(),propCount-pickupCount)) return false;
    // Prepend in reverse so destination queries preserve authored ties.
    if (!pickupIndex.open(pickupCount)) return false;
    for (unsigned i=authoredItems;i--;) pickupIndex.add(i,pickups[i],states[i].anchor);
    if (!level.startLocal(world,setup.local,setup.players,sequence,players)) return false;
    auto animate=[](void *ctx,unsigned i) { return static_cast<Match *>(ctx)->animateProp(i); };
    if (!world.bindProps(items.get(),propCount,animate,this)) return false;
    rng = sequence;
    return true;
}

// enemyDie 0x2c6f54..0x2c6fb0 uses 5 + rand % int(0.3 * ammo).
// The catalog single field is gun[primary]+0x18, before dual wield doubling.
unsigned Match::dropAmmo(unsigned choice,Random &rng) const
{
    Pickup gun{};
    if (!story || !level.storyGun(choice,gun)) return 0;
    const unsigned range=unsigned(.3f*gun.amount);
    return range ? 5+rng.next()%range : 0;
}

bool Match::dropGun(unsigned choice,unsigned amount,Point hand,Point feet,float yaw,int waypoint)
{
    if (!amount) return true;
    // propDrop 0x26f0f8..0x26f378. Prefer the closest unoccupied
    // forward pad, then fall back to the nearest candidate in any direction.
    if (unsigned(waypoint)>=level.waypointCount()) waypoint=level.nearest(feet);
    if (waypoint<0) return false;
    const auto &node=level.waypoint(waypoint);
    const unsigned neighbors=std::min(19u,unsigned(node.neighbors));
    const float angle=yaw*.017453292519943295f;
    const float sx=std::sin(angle),sz=std::cos(angle);
    float best=14,nearest=10000;
    int target=-1,fallback=waypoint;
    for (unsigned j=0;j<=neighbors;++j) {
        const unsigned id=j==neighbors ? unsigned(waypoint) : level.connections(waypoint)[j].to;
        const Point p=level.waypoint(id).position;
        const float x=p.x-hand.x,y=p.y-hand.y,z=p.z-hand.z;
        const float distance=x*x+y*y+z*z;
        if (distance<nearest) { nearest=distance; fallback=id; }
        if (y>.2f || distance>=best || (p.x-feet.x)*sx+(p.z-feet.z)*sz<=0) continue;
        bool occupied=false;
        for (unsigned k=0;k<pickupCount;++k)
            if (available(k) && states[k].waypoint==id) { occupied=true; break; }
        if (!occupied) { best=distance; target=id; }
    }
    if (target<0) target=fallback;
    const Point at=level.waypoint(target).position;
    for (unsigned i=authoredItems;i<pickupCount;++i) {
        auto &gun=pickups[i];
        if (gun.value!=choice || gun.amount) continue;
        const unsigned slot=propCount-pickupCount+i;
        if (!place(slot,&at)) {
            items[slot].object.playerMask=0;
            items[slot].roomCount=0;
            ++dropsMissed;
            return true;
        }
        if (!world.relocatePickup(slot,items[slot].rooms,0)) return false;
        gun.amount=amount;
        states[i].waypoint=target;
        const Point delta{at.x-hand.x,at.y+gun.height-hand.y,at.z-hand.z};
        fallingGuns[inFlight++]={hand,delta,i,0};
        auto &root=props[slot].pose.root.world;
        root.rows[3]={hand.x,hand.y,hand.z,1};
        // Include both ends of the flight in the visibility bounds.
        auto &bounds=items[slot].object.bounds;
        bounds.lower.x=std::min(bounds.lower.x,hand.x);
        bounds.lower.y=std::min(bounds.lower.y,hand.y);
        bounds.lower.z=std::min(bounds.lower.z,hand.z);
        bounds.upper.x=std::max(bounds.upper.x,hand.x);
        bounds.upper.y=std::max(bounds.upper.y,hand.y);
        bounds.upper.z=std::max(bounds.upper.z,hand.z);
        ++gunsDropped;
        return true;
    }
    ++dropsMissed;
    return true;
}

void Match::advanceDrops(unsigned ticks,ItemNotify notify,void *context)
{
    // 0x26f3b0 and droppingPickupPropTick. A gun travels for 20 game
    // ticks, turning 50 degrees per unit travelled along each axis.
    for (unsigned j=0;j<inFlight;) {
        auto &flight=fallingGuns[j];
        const unsigned i=flight.item,slot=propCount-pickupCount+i;
        const auto &state=states[i];
        flight.age+=ticks;
        auto &prop=props[slot];
        auto &root=prop.pose.root.world;
        const auto d=flight.delta;
        const float t=std::min(1.f,flight.age/20.f);
        const float k=50.f*.017453292519943295f*t;
        const float pitch=t<1 ? d.x*k : 0,roll=t<1 ? d.z*k : 1.57079632679f;
        const float c=std::cos(d.y*k),s=std::sin(d.y*k);
        const float a=std::cos(roll),b=std::sin(roll),u=std::cos(pitch),v=std::sin(pitch);
        const auto p=flight.start;
        root={{{a*c+b*v*s,b*u,b*v*c-a*s,0},{a*v*s-b*c,a*u,b*s+a*v*c,0},
               {s*u,-v,c*u,0},{p.x+t*d.x,p.y+t*d.y,p.z+t*d.z,1}}};
        if (items[slot].object.mesh->lighting)
            prop.pose.root.lightDirections=objectLights(prop.directions,root);
        if (flight.age<20) { ++j; continue; }
        pickupIndex.add(i,pickups[i],state.anchor);
        notify({ItemEvent::Landed,i,~0u,196,0,state.anchor,false},context);
        flight=fallingGuns[--inFlight];
    }
}

void Match::reportDrops() const
{
    if (!story) return;
    char line[128];
    const int n=std::snprintf(line,sizeof line,
        "[TS:story-guns] slots=%u dropped=%u collected=%u missed=%u\n",
        pickupCount-authoredItems,gunsDropped,gunsCollected,dropsMissed);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
}

namespace {
constexpr float stepAngle(float value,float goal,float rate)
{
    return goal>value ? std::min(value+rate,goal) : std::max(value-rate,goal);
}
static_assert(stepAngle(88,90,4)==90 && stepAngle(86,100,4)==90 && stepAngle(95,90,2)==93);
constexpr float gunRadians=.017453292519943295f;
}

void Match::poseTurret(unsigned prop,const Turret &gun)
{
    const auto &site=level.gunSite(props[prop].source->extra);
    const auto pivot=site.pivot;
    const float yaw=(site.placement.yaw+gun.yaw)*gunRadians,pitch=gun.pitch*gunRadians;
    const float c=std::cos(yaw),s=std::sin(yaw),u=std::cos(pitch),v=std::sin(pitch);
    Matrix head{{{c,0,-s,0},{s*v,u,c*v,0},{s*u,-v,c*u,0},{gun.pivot.x,gun.pivot.y,gun.pivot.z,1}}};
    const float q[]={pivot.x,pivot.y,pivot.z};
    for (unsigned i=0;i<3;++i) {
        head.rows[3].x-=q[i]*head.rows[i].x;
        head.rows[3].y-=q[i]*head.rows[i].y;
        head.rows[3].z-=q[i]*head.rows[i].z;
    }
    props[prop+1].pose.root.world=head;
    auto &obj=items[prop+1].object;
    obj.bounds=rotatedBounds(obj.mesh->bounds(),head);
}

unsigned Match::tickTurrets(const Collector *seats,unsigned count,Random &sequence,TurretShot (&shots)[9])
{
    unsigned fired=0;
    for (unsigned i=baseCount;i<gunEnd;++i) {
        if (targetBroken(i)) continue;
        const auto prop=bases[i].prop;
        const auto index=props[prop].source->extra;
        const auto &site=level.gunSite(index);
        const auto *limits=site.parameters;
        auto &g=turrets[index];
        auto &flash=items[prop+2].object;
        flash.playerMask=0;
        if (g.sinceShot<g.rule->pressTicks) ++g.sinceShot;
        bool trigger=false;
        const auto p=g.pivot;
        auto visible=[&](unsigned j) {
            auto at=seats[j].feet;
            at.y+=1;
            return seats[j].active && !world.collision().blocked(p,at,0xfffd);
        };
        if (g.returning) {
            if (g.yaw==g.homeYaw) g.pitch=stepAngle(g.pitch,g.homePitch,2);
            g.yaw=stepAngle(g.yaw,g.homeYaw,2);
            g.returning=g.yaw!=g.homeYaw || g.pitch!=g.homePitch;
        } else if (g.target==~0u) {
            g.yaw+=g.rate;
            if (g.yaw<limits[1] || g.yaw>limits[2]) {
                g.yaw=std::clamp(g.yaw,limits[1],limits[2]);
                g.rate=-g.rate;
            }
            g.homeYaw=g.yaw;
            // The search sphere follows the intersection of the barrel
            // direction with the authored target plane. Last clear seat wins.
            const float yaw=(site.placement.yaw+g.yaw)*gunRadians;
            const float slope=std::tan(g.pitch*gunRadians);
            if (slope!=0) {
                const float reach=(p.y-site.target.y)/slope;
                const Point center{p.x+std::sin(yaw)*reach,site.target.y,p.z+std::cos(yaw)*reach};
                for (unsigned j=0;j<count;++j) {
                    const auto feet=seats[j].feet;
                    const float x=center.x-feet.x,y=center.y-feet.y,z=center.z-feet.z;
                    if (x*x+y*y+z*z<limits[0]*limits[0] && visible(j)) g.target=j;
                }
                if (g.target!=~0u) { ++acquired; g.age=0; }
            }
        } else {
            ++tracking;
            const auto feet=seats[g.target].feet;
            const float x=feet.x-p.x,y=feet.y+1-p.y,z=feet.z-p.z;
            const auto &r=props[prop].pose.root.world.rows;
            float yaw=std::atan2(x*r[0].x+z*r[0].z,x*r[2].x+z*r[2].z)/gunRadians;
            if (yaw< -90) yaw+=360;
            const float goal=std::clamp(yaw,limits[1],limits[2]);
            float pitch=-std::atan2(y,std::sqrt(x*x+z*z))/gunRadians;
            if (pitch<0) pitch+=360;
            if (std::abs(goal-g.yaw)<5.f) g.pitch=stepAngle(g.pitch,pitch,4);
            g.yaw=stepAngle(g.yaw,goal,4);
            if (yaw==goal && g.age%100>=31 && g.yaw==goal && g.pitch==pitch) {
                ++aligned;
                trigger=g.sinceShot>=g.rule->pressTicks;
            }
            if (++g.age>=300) {
                g.age=0;
                if (!visible(g.target)) { g.target=~0u; g.returning=true; ++returns; }
            }
        }
        poseTurret(prop,g);
        // The original rolls the flash socket each tick even when hidden.
        const float roll=float(sequence.next())*0x1p-32f*360.f*gunRadians;
        if (!trigger) continue;
        g.sinceShot=0;
        ++discharges;
        const auto &h=props[prop+1].pose.root.world.rows;
        const auto q=site.muzzle[0];
        const Point tip{h[3].x+h[0].x*q.x+h[1].x*q.y+h[2].x*q.z,
                        h[3].y+h[0].y*q.x+h[1].y*q.y+h[2].y*q.z,
                        h[3].z+h[0].z*q.x+h[1].z*q.y+h[2].z*q.z};
        // Class 3 passes the head axis directly to gunFire.
        shots[fired++]={tip,{h[2].x,h[2].y,h[2].z},g.rule,i,items[prop].rooms[0]};
        auto &pose=props[prop+2].pose.root.world;
        const float c=std::cos(roll),s=std::sin(roll);
        auto &r=pose.rows;
        r[0]={c*h[0].x+s*h[1].x,c*h[0].y+s*h[1].y,c*h[0].z+s*h[1].z,0};
        r[1]={c*h[1].x-s*h[0].x,c*h[1].y-s*h[0].y,c*h[1].z-s*h[0].z,0};
        r[2]=h[2];
        r[3]={tip.x-r[0].x*q.x-r[1].x*q.y-r[2].x*q.z,
              tip.y-r[0].y*q.x-r[1].y*q.y-r[2].y*q.z,
              tip.z-r[0].z*q.x-r[1].z*q.y-r[2].z*q.z,1};
        flash.bounds=rotatedBounds(flash.mesh->bounds(),pose);
        flash.playerMask=15;
    }
    return fired;
}

void Match::reportTurrets() const
{
    if (gunEnd==baseCount) return;
    char line[144];
    const int n=std::snprintf(line,sizeof line,
        "[TS:turrets] activeSites=%u acquired=%u trackingTicks=%u alignedTicks=%u returns=%u shots=%u\n",
        gunEnd-baseCount,acquired,tracking,aligned,returns,discharges);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
}

float Match::defenseContact(unsigned i, Point origin, Point delta) const
{
    const auto &b = items[bases[i].prop].object.bounds;
    float start = 0, end = 1;
    auto clip = [&](float x, float dx, float lower, float upper) {
        if (!dx) return x>=lower && x<=upper;
        const float a = (lower-x)/dx, c = (upper-x)/dx;
        start = std::max(start,std::min(a,c));
        end = std::min(end,std::max(a,c));
        return start<=end;
    };
    if (!clip(origin.x,delta.x,b.lower.x,b.upper.x) ||
        !clip(origin.y,delta.y,b.lower.y,b.upper.y) ||
        !clip(origin.z,delta.z,b.lower.z,b.upper.z)) return 2;
    return start;
}

Point Match::destructionOrigin(unsigned i) const
{
    if (!gunTarget(i)) return defenseCenter(i);
    const auto &m=props[bases[i].prop].pose.root.world.rows;
    const auto p=defensePosition(i);
    const bool deer=defenseModel(i)==423;
    const float x=deer ? .7f : 1.f;
    return {p.x+x*m[0].x,p.y-(deer ? 0.f : .5f),p.z+x*m[0].z};
}

void Match::damageDefense(unsigned i, float damage)
{
    if (i>=targetCount || !(damage>0) || targetBroken(i)) return;
    auto &base = bases[i];
    if (crateTarget(i)) {
        base.damage+=damage;
        const unsigned stage=shellStage(base.damage);
        items[base.prop].object.part=stage;
        if (stage==3) world.collision().removeSolid(base.prop);
        return;
    }
    if (gunTarget(i)) {
        base.damage+=damage;
        if (targetBroken(i)) {
            auto &item=items[base.prop];
            items[base.prop+1].object.playerMask=0;
            items[base.prop+2].object.playerMask=0;
            item.object.part=0;
            item.model=base.wreck;
            item.object.mesh=world.model(item.model);
            item.object.bounds=rotatedBounds(item.object.mesh->bounds(),props[base.prop].pose.root.world);
        }
        return;
    }
    // propDamage applies this scale only to models 201 and 202.
    base.damage = std::min(1.f,base.damage+.055f*damage);
    // Children 1..5 are mutually exclusive damage meshes. The destroyed
    // child remains visible after its solid footprint leaves the world.
    items[base.prop].object.part=base.damage>=1 ? 5 : base.damage>.7f ? 4 :
                                 base.damage>.5f ? 3 : base.damage>.2f ? 2 : 1;
    if (base.damage>=1) {
        if (defenseModel(i)==202) --intactBarrels;
        world.collision().removeSolid(base.prop);
    }
}

void Match::advanceItems(float gameTicks, uint32_t levelTicks)
{
    if (!players.count || !(gameTicks>0)) return;
    auto wave=[levelTicks](float rate) {
        const unsigned phase=unsigned(float(levelTicks)*rate*325.9493103027344f+.5f)&2047;
        return std::sin(float(phase)*.0030679615757712823f);
    };
    for (unsigned i=0;i<propCount-pickupCount;++i) {
        if (items[i].roomCount) continue;
        const auto &source=*props[i].source;
        auto &offset=props[i].pose.root.world.rows[3];
        const auto p=source.position;
        if (source.model==266) {
            offset.x=p.x+3.f*wave(.005f);
            offset.y=p.y+wave(.003f);
            offset.z=p.z+10.f*wave(.01f);
        } else if (source.model==267 || source.model==269)
            offset.y=p.y+.15f*wave(source.model==267 ? .15f : .008f);
    }
    spin = std::fmod(spin+2.f*gameTicks,360.f);
    const float angle = spin*0.017453292519943295f;
    spinCos=std::cos(angle);
    spinSin=std::sin(angle);
    bobTime=float(levelTicks)*0.035f;
    spinStarted=true;
}

bool Match::animateProp(unsigned i)
{
    auto &entry=props[i];
    if (!spinStarted || !entry.pickup || !spins(*entry.pickup,story)) return false;
    const auto &pickup=*entry.pickup;
    const auto &obj=items[i].object;
    const float c=spinCos,s=spinSin;
    const Matrix rotation{{{c,0,-s,0},{0,1,0,0},{s,0,c,0},{0,0,0,1}}};
    Point p=itemPosition(i-(propCount-pickupCount));
    p.y+=pickup.height;
    if (bobs(pickup)) {
        const unsigned sample=unsigned((bobTime+pickup.phase*6.283185307179586)*
                                        325.9493103027344+0.5) & 2047;
        p.y+=0.075f*std::sin(sample*0.0030679615757712823f);
    }
    const float k=pickup.scale;
    const Matrix root{{{c*k,0,-s*k,0},{0,k,0,0},{s*k,0,c*k,0},{p.x,p.y,p.z,entry.pose.root.world.rows[3].w}}};
    entry.pose.root.world=root;
    if (obj.mesh->lighting) entry.pose.root.lightDirections=objectLights(entry.directions,rotation);
    return true;
}

bool Match::render(Display &display, const Placement *dynamic, unsigned count,
                   uint32_t clearColor,
                   uint32_t gameFrame, uint32_t tick, Display::GameOverlay overlay)
{
    if (!players.count || count>capacity || (count && !dynamic)) return false;
    if (placementFailed) return false;
    return display.renderPlayers(world,players.views,players.count,dynamic,count,
                                 clearColor,gameFrame,tick,overlay);
}
}
