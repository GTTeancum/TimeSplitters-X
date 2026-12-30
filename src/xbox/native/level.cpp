#include "level.h"
#include "../xbox_log.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace tsx {
namespace {
static_assert([] {
    for (unsigned mode=1;mode<=8;++mode) {
        for (unsigned flags:{0u,64u,128u,192u}) {
            const Rules r{mode,0,0,0,flags};
            if (r.weaponChoice(0)) return false;
            for (unsigned choice=1;choice<=32;++choice) {
                const auto expected=mode!=7 || !flags ? choice : flags==128 ? 32u : 11u;
                if (r.weaponChoice(choice)!=expected) return false;
            }
        }
    }
    return true;
}());

float signedAngle(float degrees)
{
    return degrees>=180 ? degrees-360 : degrees;
}
}

void Vehicle::enter(unsigned next)
{
    index=next;
    traveled=0;
    const auto &s=spans[index];
    if ((s.flags&1) && (!laps || next!=route->loop || route->repeatPlacement)) {
        ticks=0;
        attitude=s.initial;
        position=s.origin;
        yaw=s.heading+signedAngle(attitude.offset)*.01745329252f;
    }
}

void Vehicle::advance()
{
    // Speed changes during a segment. Carry the unused distance through
    // boundaries in this same 60 Hz tick, including the lap link.
    ++ticks;
    float distance=(attitude.speed ? attitude.speed : 1.f)*.9f/60.f;
    while (distance>0) {
        const auto &s=spans[index];
        const float left=s.length-traveled;
        const bool finish=distance>left;
        const float fraction=finish ? 1.f : distance/left;
        traveled+=finish ? left : distance;
        distance=finish ? distance-left : 0;
        const float t=finish ? 1.f : traveled/s.length;
        const float heading=s.heading+t*s.turn;
        if (!(s.flags&2)) {
            attitude.speed+=fraction*(s.target.speed-attitude.speed);
            auto angle=[fraction](float a,float b) {
                a=signedAngle(a);
                return a+fraction*(signedAngle(b)-a);
            };
            attitude.pitch=angle(attitude.pitch,s.target.pitch);
            attitude.roll=angle(attitude.roll,s.target.roll);
            attitude.offset=angle(attitude.offset,s.target.offset);
        }
        yaw=heading+signedAngle(attitude.offset)*.01745329252f;
        if (s.turn && !finish) {
            position={s.origin.x+s.radius*(std::cos(s.heading)-std::cos(heading)),
                      s.origin.y,
                      s.origin.z+s.radius*(std::sin(heading)-std::sin(s.heading))};
        } else {
            position={s.origin.x+t*s.delta.x,s.origin.y+t*s.delta.y,s.origin.z+t*s.delta.z};
        }
        if (finish) {
            if (index+1==route->end) { ++laps; enter(route->loop); }
            else enter(index+1);
        }
    }
    if (route->model==311)
        position.y+=std::sin(ticks*.05f)*(30-attitude.speed)/30*.08f;
}

uint32_t Random::next()
{
    // The game rotates a 33-bit state, including carry from the seed.
    uint64_t rotated = (state>>1) | ((state&1)<<32);
    rotated ^= uint32_t(state)<<12;
    state = rotated ^ ((rotated>>20)&4095);
    ++calls;
    return uint32_t(state);
}

uint32_t Rules::creationMask() const
{
    if (mode==7) return difficulty<3 ? 64u<<difficulty : 0;
    return mode && mode<=6 ? 1u<<(mode-1) : 0;
}
uint32_t Rules::spawnMask() const
{
    return (flags&32) && challenge<2 ? 512 : creationMask();
}

bool Level::open(unsigned number, Rules settings, unsigned budget,
                 const MapMaker *map,const MapRoutes *routes)
{
    static_assert(sizeof(Header)==132 && sizeof(VehicleRoute)==72 && sizeof(VehicleSpan)==76 &&
                  sizeof(Waypoint)==40 && sizeof(Connection)==8 &&
                  sizeof(Start)==12 && sizeof(PropLocation)==108 && sizeof(PickupLocation)==44);
    if (!number || !settings.creationMask() || bool(map)!=bool(routes) ||
        (map ? number!=100 : number>28)) return false;
    const bool story = settings.mode==7 && number!=1;
    gunCount=0;
    if (!map) {
        struct Record {
            uint16_t level,story;
            uint32_t modes,model,controls,weapon;
            Point position;
            float yaw;
            Point target;
            float parameters[5];
            Point sockets[3];
            char asset[48];
        } r;
        static_assert(sizeof(Record)==152);
        std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
            std::fopen("D:\\levels\\guns.xgs","rb"),std::fclose);
        char magic[4];
        if (!file || std::fread(magic,4,1,file.get())!=1 || std::memcmp(magic,"XGS2",4)) return false;
        for (unsigned i=0;i<29;++i) {
            if (std::fread(&r,sizeof r,1,file.get())!=1) return false;
            if (r.level!=number || r.story!=story || !(r.modes&settings.creationMask())) continue;
            if (gunCount>=9 || (r.model!=420 && r.model!=423 && r.model!=425) ||
                r.controls!=(r.model==425 ? 32u : 2u) || !r.weapon || r.weapon>32 ||
                !r.asset[0] || r.asset[47]) return false;
            for (float v:{r.position.x,r.position.y,r.position.z,r.yaw,r.target.x,r.target.y,r.target.z})
                if (!std::isfinite(v)) return false;
            auto &gun=guns[gunCount];
            auto &p=gun.placement;
            p={};
            p.modes=r.modes;
            p.model=r.model;
            p.kind=512;
            p.position=r.position;
            p.yaw=r.yaw;
            p.extra=int(gunCount++);
            std::memcpy(p.asset,r.asset,sizeof p.asset);
            gun.controls=r.controls;
            gun.weapon=r.weapon;
            gun.target=r.target;
            if (r.model!=425 && (!(r.parameters[0]>0) || !(r.parameters[4]>0) ||
                r.parameters[1]>r.parameters[3] || r.parameters[3]>r.parameters[2])) return false;
            for (auto p:r.sockets)
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
            gun.pivot=r.sockets[0];
            gun.muzzle[0]=r.sockets[1];
            gun.muzzle[1]=r.sockets[2];
            for (unsigned j=0;j<5;++j) {
                if (!std::isfinite(r.parameters[j])) return false;
                gun.parameters[j]=r.parameters[j];
            }
        }
        if (std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
    }
    ventCount=0;
    if (!map) {
        struct Site { uint16_t level,story; Point position; };
        struct CatalogFX { char magic[4]; Site sites[4]; } fx;
        static_assert(sizeof(fx)==68);
        std::unique_ptr<std::FILE,decltype(&std::fclose)> file(
            std::fopen("D:\\levels\\vents.xfx","rb"),std::fclose);
        if (!file || std::fread(&fx,sizeof fx,1,file.get())!=1 || std::memcmp(fx.magic,"XFX1",4) ||
            std::fgetc(file.get())!=EOF || std::ferror(file.get())) return false;
        for (const auto &site:fx.sites) {
            if (site.level!=number || site.story!=story) continue;
            const auto p=site.position;
            if (ventCount>=2 || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
            vents[ventCount++]=p;
        }
    }
    memory.reset();
    header = nullptr;
    located = false;
    bytes = 0;
    unsigned size=0;
    std::unique_ptr<uint8_t[]> data;
    if (map) {
        if (!assemble(*map,*routes,settings,budget,data,size)) return false;
    } else {
        char path[64];
        std::snprintf(path,sizeof path,"D:\\levels\\%c%u.xlv",story?'s':'a',number);
        std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
        if (!f || std::fseek(f.get(),0,SEEK_END)) return false;
        long length=std::ftell(f.get());
        if (length<long(sizeof(Header)) || unsigned(length)>budget || std::fseek(f.get(),0,SEEK_SET))
            return false;
        size=unsigned(length);
        data.reset(new(std::nothrow) uint8_t[size]);
        if (!data || std::fread(data.get(),1,size,f.get())!=size) return false;
    }
    auto *h = reinterpret_cast<Header *>(data.get());
    static_assert(sizeof(EquipmentRule)==144 && sizeof(ViewModel)==236 && sizeof(ShotgunShell)==80 && sizeof(CartridgeRule)==40 && sizeof(Catalog)==18200);
    if (std::memcmp(h->magic,"XLVN",4) || h->level!=number || h->story!=story || h->sky[47] ||
        h->routes>2 || h->spans>128 ||
        h->escortCount>65535 || (settings.mode==4 && !h->escortCount) ||
        !(h->zone.radius>=0 && h->zone.graceSeconds>=0 && h->zone.graceSeconds<=60) ||
        h->nodes>65535 || h->starts>256 || h->set>=18 || h->pickups>32767 ||
        sizeof(Header)+sizeof(Catalog)+uint64_t(h->nodes)*sizeof(Waypoint)+uint64_t(h->arcs)*sizeof(Connection)+
        uint64_t(h->starts)*sizeof(Start)+uint64_t(h->props)*sizeof(PropLocation)+
        uint64_t(h->pickups)*sizeof(PickupLocation)+4u*h->escortCount+
        h->routes*sizeof(VehicleRoute)+h->spans*sizeof(VehicleSpan)!=unsigned(size)) return false;
    auto *points = reinterpret_cast<Waypoint *>(h+1);
    auto *links = reinterpret_cast<Connection *>(points+h->nodes);
    auto *places = reinterpret_cast<Start *>(links+h->arcs);
    auto *objects = reinterpret_cast<PropLocation *>(places+h->starts);
    auto *items = reinterpret_cast<PickupLocation *>(objects+h->props);
    const auto *route = reinterpret_cast<const uint32_t *>(items+h->pickups);
    for (unsigned i=0; i<h->escortCount; ++i) if (route[i]>=h->nodes) return false;
    const auto *paths=reinterpret_cast<const VehicleRoute *>(route+h->escortCount);
    const auto *spans=reinterpret_cast<const VehicleSpan *>(paths+h->routes);
    const auto *table = reinterpret_cast<const Catalog *>(spans+h->spans);
    unsigned first=0;
    for (unsigned i=0;i<h->routes;++i) {
        const auto &r=paths[i];
        if (r.first!=first || r.loop<first || r.loop>=r.end || r.end>h->spans || r.repeatPlacement>1 ||
            (r.model!=311 && r.model!=312) || !r.asset[0] || r.asset[47] ||
            !(spans[first].flags&1)) return false;
        for (;first<r.end;++first) {
            const auto &s=spans[first];
            if (!(s.length>=.001f && s.length<10000 && s.initial.speed>0 &&
                  s.initial.speed<=100 && s.target.speed>0 && s.target.speed<=100) ||
                s.flags>3) return false;
        }
    }
    if (first!=h->spans) return false;
    for (const auto &name : table->names) if (!name[0] || name[47]) return false;
    for (const auto &c : table->choices) if (c.group>=15) return false;
    for (const auto &asset:table->cartridgeAssets) if (!asset[0] || asset[47]) return false;
    for (const auto &rule:table->cartridges) {
        if (rule.model[0]>4 || rule.model[1]>4) return false;
        for (auto p:{rule.origin,rule.velocity})
            for (float c:{p.x,p.y,p.z}) if (!(c>=-2 && c<=2)) return false;
        for (float c:{rule.spread.x,rule.spread.y,rule.spread.z}) if (!(c>=0 && c<=1)) return false;
    }
    const auto &shell=table->shell;
    if (!shell.asset[0] || shell.asset[47] || !(shell.velocityY<0 && shell.velocityY>-1 &&
        shell.velocityZ>0 && shell.velocityZ<1)) return false;
    for (const auto &p:shell.seats)
        for (float c:{p.x,p.y,p.z}) if (!(c>=-2 && c<=2)) return false;
    bool seen[33]{};
    for (unsigned i=0;i<33;++i) {
        const unsigned choice=table->weaponOrder[i];
        if (choice>=33 || seen[choice]) return false;
        seen[choice]=true;
        const auto &e=table->equipment[i];
        if (!(e.minFov>0 && e.minFov<=e.zoom && e.zoom<=60)) return false;
        if (e.primary<0) continue;
        const auto &v=table->views[i];
        if (e.primary==18 && (v.articulated() || v.pivots[0].origin.y<=v.pivots[1].origin.y ||
            e.hands!=1 || e.actions[0].kind!=17 || e.actions[1].kind!=18)) return false;
        if (v.flashPart>=16 || v.windup>60 || v.reloadGuard>60 || v.stages>2) return false;
        for (auto point:{v.muzzle,v.shotOrigin})
            for (float c:{point.x,point.y,point.z}) if (!(c>=-2 && c<=2)) return false;
        if (v.slidePart!=-1 && (v.slidePart<1 || v.slidePart>=16 ||
            !(v.travel>=-1 && v.travel<0 && v.decay>=0 && v.decay<=1))) return false;
        for (const auto &p:v.pivots) {
            if (p.part>=16) return false;
            for (float c:{p.origin.x,p.origin.y,p.origin.z}) if (!(c>=-2 && c<=2)) return false;
        }
        for (const auto &s:v.spin)
            if (!(s.speed>=0 && s.speed<=360 && s.decay>=0 && s.decay<=1)) return false;
        for (const auto &l:v.lever)
            if (!(l.speed>=-360 && l.speed<=360 && l.limit>=-360 && l.limit<=360 &&
                  l.decay>=0 && l.decay<=1)) return false;
        if (!v.carried[0] || v.carried[47]) return false;
        if (!v.asset[0] || v.asset[47] || !(v.offset.x>=0 && v.offset.x<2 &&
            v.offset.y>-2 && v.offset.y<2 && v.offset.z<0 && v.offset.z>-2)) return false;
        if (e.group>=15 || !e.hands || e.hands>2 || e.capacity < -1) return false;
        for (const auto &a : e.actions) {
            if (!a.cost || !a.pressTicks || !a.repeatTicks || a.cue>=1215 || !a.alternateCue ||
                !(a.speed>0 && a.speed<=32 && a.power>=0 && a.scatter>=0 && a.ricochet>=0 && a.ricochet<=1)) return false;
            for (float c : {a.kick,a.lift,a.recovery,a.vibration,a.vibrationDecay,a.drift,a.driftDecay,a.motor,a.motorDecay})
                if (!(c>=0 && c<=1)) return false;
        }
    }
    for (unsigned i=0; i<h->arcs; ++i)
        if (links[i].from>=h->nodes || links[i].to>=h->nodes || links[i].link>=h->arcs)
            return false;
    for (unsigned i=0; i<h->nodes; ++i) {
        const auto &p = points[i];
        if (p.first>h->arcs || p.neighbors>h->arcs-p.first ||
            p.firstExit>h->arcs || p.exits>h->arcs-p.firstExit) return false;
        for (unsigned j=0; j<p.neighbors; ++j)
            if (links[p.first+j].from!=i) return false;
        for (unsigned j=0; j<p.exits; ++j) {
            const auto &exit = links[p.firstExit+j];
            if (points[exit.from].group!=p.group || points[exit.to].group==p.group) return false;
        }
    }
    for (unsigned i=0; i<h->starts; ++i) if (places[i].waypoint>=h->nodes) return false;
    unsigned barrelCount=0;
    for (unsigned i=0; i<h->props; ++i) {
        const auto &p=objects[i];
        if (p.modes==PropLocation::barrelPlacement) {
            if (h->level!=5 || story || p.model!=202 || p.doorRoom || unsigned(p.extra)>=h->nodes)
                return false;
            ++barrelCount;
        }
        if (p.asset[47] || (p.doorRoom && (p.extra<=0 || p.extra>14 ||
            !(p.extent.x>0 && p.extent.y>0 && p.extent.z>0)))) return false;
    }
    if (settings.barrelBlast() && barrelCount!=72) return false;
    for (unsigned i=0; i<h->pickups; ++i) if (items[i].waypoint>=h->nodes) return false;
    std::snprintf(geometry,sizeof geometry,"bg/level%u/level%u.raw",number,number);
    memory.swap(data);
    header=h;
    nodes=points;
    arcs=links;
    starts=places;
    props=objects;
    pickups=items;
    escort=route;
    catalog=table;
    moving=0;
    for (unsigned i=0;i<h->routes;++i) if (paths[i].modes&settings.creationMask()) {
        auto &v=vehicles[moving++];
        v={};
        v.route=paths+i;
        v.spans=spans;
        v.enter(paths[i].first);
    }
    rules=settings;
    bytes=unsigned(size);
    return true;
}

bool Level::locate(const World &world)
{
    if (!header || !world.graph().size()) return false;
    if (located) return true;
    for (unsigned i=0; i<header->nodes; ++i) {
        Waypoint &w = nodes[i];
        if (!(w.flags&1)) continue;
        const auto surface = world.groundAt({w.position.x,w.position.y+1.25f,w.position.z},0xffff);
        if (header->level==100 && (w.flags&16) &&
            (!surface.room || std::fabs(w.position.y-surface.height)>1.25f)) {
            for (unsigned j=0;j<header->starts;++j) if (starts[j].waypoint==i) {
                char line[144];
                int n=std::snprintf(line,sizeof line,
                    "[TS:mapspawn] start=%u pad=%u room=%u dropCm=%d\n",
                    j,w.reference,surface.room,surface.room ? int((w.position.y-surface.height)*100) : 0);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
                break;
            }
        }
        if (surface.room) w.position.y = surface.height+0.01f;
    }
    if (rules.barrelBlast()) for (unsigned i=0;i<header->props;++i) {
        auto &p=props[i];
        if (p.modes!=PropLocation::barrelPlacement) continue;
        const auto &pad=nodes[p.extra].position;
        p.position={pad.x,pad.y+p.position.y,pad.z};
    }
    located = true;
    return true;
}

int Level::lookup(unsigned reference) const
{
    for (unsigned i=0; i<waypointCount(); ++i)
        if (nodes[i].reference==reference) return int(i);
    return -1;
}

int Level::nearest(Point point, float exclusionRadius) const
{
    const float minimum = exclusionRadius>0 ? exclusionRadius*exclusionRadius+0.01f : 0;
    float best = FLT_MAX;
    int index = -1;
    for (unsigned i=0; i<waypointCount(); ++i) {
        const Point p = nodes[i].position;
        const float x=p.x-point.x, y=p.y-point.y, z=p.z-point.z;
        const float distance = x*x+y*y+z*z;
        if (distance>=minimum && distance<best) {
            best = distance;
            index = int(i);
        }
    }
    return index;
}

int Level::choose(const SpawnRequest &request, const int *occupied, unsigned count, Random &rng) const
{
    if (!located || !header->nodes || (count && !occupied)) return -1;
    if (!request.ai && rules.mode==7) {
        unsigned order = request.slot;
        for (unsigned i=0; i<header->starts; ++i)
            if ((starts[i].modes & rules.creationMask()) && order--==0)
                return int(starts[i].waypoint);
        return -1;
    }
    if (!request.ai && (rules.flags&32) && request.challengeRef>=0) {
        const int index = lookup(unsigned(request.challengeRef));
        if (index>=0) return index;
    }
    if (!header->starts) {
        const unsigned index = unsigned(float(header->nodes)*(float(rng.next())*0x1p-32f));
        return int(index<header->nodes ? index : header->nodes-1);
    }
    unsigned required = request.ai ? 1 : 2;
    if ((rules.flags&0x20001)==1) required |= 1u<<((request.team+1)&31);
    unsigned available = 0;
    uint16_t candidate[256];
    for (unsigned i=0; i<header->starts; ++i) {
        const Start &s = starts[i];
        if ((s.modes & rules.spawnMask()) && (s.roles & required)==required)
            candidate[available++] = uint16_t(s.waypoint);
    }
    if (!available) return int(rng.next()%header->nodes);
    const unsigned first = rng.next()%available;
    unsigned index = first;
    do {
        int spot = candidate[index];
        bool free = true;
        for (unsigned i=0; i<count; ++i)
            if (occupied[i]==spot) { free=false; break; }
        if (free) return spot;
        if (++index==available) index=0;
    } while (index!=first);
    return candidate[rng.next()%available];
}

bool Level::playerStart(const World &world, int index, float height, float eyeInset,
                        PlayerStart &out) const
{
    if (!located || unsigned(index)>=header->nodes || !(height>eyeInset)) return false;
    const Waypoint &w = nodes[index];
    PlayerView view{};
    view.feet = view.eye = w.position;
    view.eye.y += height-eyeInset;
    view.yaw = w.yaw;
    view.room = world.roomAt(view.feet,height,0xffff);
    if (!view.room) return false;
    out = {view,nearest(view.feet)};
    return true;
}

bool Level::startLocal(const World &world, const SpawnRequest *requests, unsigned number,
                       Random &rng, LocalPlayers &players)
{
    if (!requests || !number || number>4 || (rules.mode==7 && number>2) || !locate(world))
        return false;
    LocalPlayers result{};
    Random sequence = rng;
    for (unsigned slot=0; slot<number; ++slot) {
        const auto &request = requests[slot];
        if (request.slot!=slot || request.ai) return false;
        const int index = choose(request,result.occupied,slot,sequence);
        PlayerStart start;
        // All 80 character definitions have this standing height and eye inset.
        if (!playerStart(world,index,1.8f,0.1f,start)) return false;
        result.views[slot] = start.view;
        result.occupied[slot] = start.waypoint;
    }
    result.count = number;
    players = result;
    rng = sequence;
    return true;
}

const PropLocation *Level::prop(unsigned i) const
{
    if (i>=propCount()) return nullptr;
    if (i>=header->props) return &guns[i-header->props].placement;
    if (props[i].modes==PropLocation::barrelPlacement)
        return rules.barrelBlast() ? props+i : nullptr;
    return (props[i].modes&rules.creationMask()) ? props+i : nullptr;
}
const PickupLocation *Level::pickup(unsigned i) const
{
    return i<pickupCount() && (pickups[i].modes&rules.creationMask()) ? pickups+i : nullptr;
}

const char *Level::bagIcon() const
{
    // hudPreload chooses one image per match. Story uses the mission
    // number even when its pickup shares a model with another objective.
    constexpr const char *icons[]={
        "textures/misc/bag_icon.qpm", "textures/misc/bag_artifact.qpm",
        "textures/misc/bag_cashbag.qpm", "textures/misc/bag_bones.qpm",
        "textures/misc/bag_eyeofra.qpm", "textures/misc/bag_lobster.qpm",
        "textures/misc/bag_spaceways.qpm", "textures/misc/bag_minidisc.qpm",
        "textures/misc/bag_cyberbrain.qpm"
    };
    if (mode()==7) {
        switch (number()) {
        case 2: return icons[1];
        case 8: return icons[3];
        case 9: return icons[8];
        case 14: return icons[7];
        case 23: return icons[4];
        case 27: return icons[6];
        default: return icons[0];
        }
    }
    if (mode()!=1 && mode()!=2 && mode()!=5) return nullptr;
    unsigned index=0;
    for (unsigned i=0;i<pickupCount();++i) {
        const auto *p=pickup(i);
        if (!p || p->category!=1) continue;
        switch (p->model) {
        case 324: index=0; break;
        case 325: index=5; break;
        case 326: index=4; break;
        case 327: index=2; break;
        case 331: index=7; break;
        case 334: index=8; break;
        case 335: index=3; break;
        case 337: index=6; break;
        }
    }
    return icons[index];
}

// propDrop 0x26ef80..0x26f054 tests the combination against the
// five resolved level slots, then filters the individual gun number.
bool Level::storyGun(unsigned choice,Pickup &item) const
{
    if (!choice || choice>32 || !(validDrops&(1u<<(choice-1)))) return false;
    const auto &row=catalog->choices[choice];
    const int gun=equipment(choice).primary;
    if (gun<0 || (gun>=14 && gun<=16) || gun==18 || gun==25 || row.model<320 ||
        row.model>384 || row.group>=15 || !row.single) return false;
    // A released gun has no authored waypoint. Its anchor comes from the actor.
    item={nullptr,catalog->names[row.model-320],row.model,2,choice,row.group,row.single,.15f,90,0,1};
    return true;
}

bool Level::selectItems(const ItemSelection &selection, Pickup *out, unsigned capacity,
                        unsigned &count, Random &rng)
{
    count = 0;
    if (!header || (capacity && !out)) return false;
    unsigned preset = selection.preset==~0u ? header->set : selection.preset;
    if (rules.mode==6) {
        switch (header->level) {
        case 5: preset=4; break;
        case 8: preset=2; break;
        case 9: case 12: preset=7; break;
        default: preset=12; break;
        }
    }
    if (preset>=18) return false;
    const auto *source = selection.custom && rules.mode!=6 ? selection.custom : catalog->sets[preset];
    unsigned set[5];
    validDrops=0;
    for (unsigned i=0;i<5;++i) {
        if (source[i]>=33) return false;
        set[i]=rules.weaponChoice(source[i]);
        if (rules.mode==7 && set[i]) validDrops|=1u<<(set[i]-1);
    }
    startChoice = 0;
    if ((rules.flags&0x220)==0x200) {
        startChoice = set[0] ? set[0] : 1;
    }
    Random sequence = rng;
    bool allocatedBags=false;
    for (unsigned i=0; i<pickupCount(); ++i) {
        const auto *p = pickup(i);
        if (!p) continue;
        if (rules.mode==5 && p->category==1) {
            // The two active objects share the first pad's model. Even a
            // single pad can supply both when the first bag is carried.
            if (allocatedBags) continue;
            const unsigned bagModel=unsigned(p->model);
            if (bagModel<320 || bagModel>384 || capacity-count<2) return false;
            allocatedBags=true;
            for (unsigned i=0;i<2;++i)
                out[count++] = {p,catalog->names[bagModel-320],bagModel,1,0,5,0,
                                bagModel==325 ? 0.17f : 0.47f,0,0,1};
            continue;
        }
        const int code = p->model;
        unsigned id = 0, value = 0, group = p->settings[1], amount = 0;
        bool paired = false;
        if (code>=0) {
            id = (rules.flags&32) && rules.challenge==7 && code==324 ? 334 : code;
            value = code;
        } else if ((code>=-5) || (code<=-21 && code>=-25)) {
            const bool box = code<=-21;
            const unsigned choice = set[(box ? -21 : -1)-code];
            const auto &row = catalog->choices[choice];
            if (!row.model) continue;
            id = box ? row.box : row.model;
            value = box ? row.single : choice;
            group = row.group;
            amount = box ? 0 : row.amount;
        } else if (code>=-9) {
            const unsigned team = -5-code;
            if (!(selection.teamMask & (1u<<team))) continue;
            id = 337+team;
            paired = rules.mode==2;
        } else if (code==-30 || code==-31) id=353;
        else if (code==-32 || code==-33) id=catalog->armour+unsigned(code==-33);
        else return false;
        const bool virtualArmour=header->level==100 && p->category==8 && (id==240 || id==241);
        if ((!virtualArmour && (id<320 || id>384)) || count>=capacity || (paired && capacity-count<2)) return false;
        const bool small = id>=342 && id<=352;
        float height = p->transform[3], scale = 1;
        if (rules.mode==7 && small) height -= 0.15f;
        else if (p->category==8) height += 0.12f;
        else if (rules.mode!=7 && p->category==2 && !small)
            height += id==360 || id==381 || id==364 ? 0.3f : 0.2f;
        if (rules.mode!=7 && p->category!=16) {
            switch (id) {
            case 360: case 369: case 383: scale=2; break;
            case 365: scale=1.3f; break;
            case 378: scale=1.4f; break;
            case 364: case 381: scale=1.6f; break;
            }
        }
        const float roll = (rules.mode==7 || p->category==16) && !small ? p->transform[2] : 0;
        auto phase = [&]() { return float(sequence.next()) * (1.f/4294967296.f); };
        const char *asset=virtualArmour ? mapArmour[id-240] : catalog->names[id-320];
        out[count++] = {p,asset,id,p->category,value,group,amount,
                        height,roll,phase(),scale};
        if (paired) {
            const unsigned bag = 314-code;
            out[count++] = {p,catalog->names[bag-320],bag,1,0,p->settings[1],0,0.5f,0,phase(),1};
        }
    }
    if (rules.mode==7) {
        unsigned guns=0,boxes=0,choices=0,groups=0;
        for (unsigned i=0;i<count;++i) {
            const auto &item=out[i];
            if (item.category==2 && item.value && item.value<=32) {
                ++guns;
                choices|=1u<<(item.value-1);
            } else if (item.category==32 && item.group<15) {
                ++boxes;
                groups|=1u<<item.group;
            }
        }
        char line[160];
        const int n=std::snprintf(line,sizeof line,
            "[TS:story-items] level=%u preset=%u slots=%u,%u,%u,%u,%u guns=%u choices=%x boxes=%u groups=%x\n",
            header->level,preset,set[0],set[1],set[2],set[3],set[4],guns,choices,boxes,groups);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    // lvLevelSetup creates authored effects after pickups and before
    // choosing player starts. Type zero uses one initial probability draw.
    for (unsigned i=0;i<ventCount;++i) ventPhase[i]=float(sequence.next())*0x1p-32f;
    rng = sequence;
    return true;
}
}
