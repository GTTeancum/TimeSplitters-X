#include "match.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>

namespace tsx {
bool Match::setDoor(unsigned id,bool open,bool locked)
{
    for (unsigned i=0;i<doorCount;++i) {
        auto &d=doors[i];
        if (unsigned(props[d.prop].source->extra)!=id) continue;
        d.opening=open;
        d.locked=locked;
        activeDoors|=1u<<i;
        return true;
    }
    return false;
}

void Match::route(unsigned a,unsigned b,bool enable)
{
    if (!routes.setLink(a,b,enable)) ++linkMisses;
}

bool Match::initDoors()
{
    doorCount=doorStage=doorMoves=linkMisses=0;
    activeDoors=doorTicks=doorVisits=0;
    auto &graph=world.graph();
    world.collision().clearPanels();
    for (unsigned i=0;i<propCount-pickupCount;++i) {
        const auto &p=*props[i].source;
        if (!p.doorRoom) continue;
        if (doorCount>=14 || p.doorRoom>graph.size()) return false;
        Door &d=doors[doorCount++];
        d={i,0,false,true,0,props[i].pose.root.world,items[i].object.bounds};
        if (number==27 && !story)
            d.opening=mode==4 || p.extra==3 || p.extra==4;
        if (number==8 && mode==6) d.opening=p.extra==6;
        if (number==14 && story) d.opening=p.extra==1 || p.extra==3;
        // Keep the authored volume's room in the visibility set even when
        // the door geometry is entirely on the other side of the boundary.
        auto &item=items[i];
        bool found=false;
        for (unsigned j=0;j<item.roomCount;++j) found|=item.rooms[j]==p.doorRoom;
        if (!found && item.roomCount<Placement::roomLimit)
            props[i].rooms[item.roomCount++]=uint16_t(p.doorRoom);
    }
    if (!doorCount) return true;
    using Pair=unsigned[2];
    if (number==8 && (story || mode==6)) {
        constexpr Pair connections[]={{92,93},{90,69},{71,95},{70,95},{3,18},
                                      {5,13},{13,14},{86,98},{37,31}};
        for (auto &c : connections) graph.connect(c[0],c[1],false);
        for (unsigned id=91;id<=93;++id) graph.setOpen(id,false);
        constexpr Pair shared[]={{1098,1102},{1081,1008},{1193,1194},{1185,1186},
                                 {1128,1388},{1152,1154}};
        for (auto &p : shared) route(p[0],p[1]);
        if (story) {
            graph.connect(78,69,false);
            route(1012,1037); route(1314,1037); route(1031,1037);
        } else {
            route(1092,1095); route(1036,1035); route(1265,1035); route(1040,1039);
            route(1040,1337); route(1360,1198); route(1194,1357);
        }
    }
    if (story) switch (number) {
    case 2:
        graph.connect(18,21,false);
        route(1324,1127);
        break;
    case 14:
        route(1141,1381); route(1237,1152);
        break;
    case 21:
        route(1042,1044); route(1143,1050);
        graph.connect(30,33,false); graph.connect(36,35,false);
        break;
    case 23: {
        constexpr Pair paths[]={{1029,1428},{1035,1238},{1112,1116},{1113,1236},
                                {1214,1218},{1169,1505}};
        for (unsigned i=0;i<doorCount;++i) {
            unsigned id=props[doors[i].prop].source->extra;
            if (id<=6) route(paths[id-1][0],paths[id-1][1]);
        }
        break;
    }
    case 24:
        graph.connect(71,15,false); graph.connect(48,12,false);
        graph.connect(37,75,false); graph.connect(72,31,false);
        route(1173,1101); route(1194,1182); route(1157,1118); route(1165,1088);
        route(1308,1428); route(1308,1156); route(1309,1428); route(1309,1155);
        route(1445,1248); route(1210,1245); route(1298,1245); route(1298,1246);
        break;
    case 27:
        route(1742,1018); route(1029,1030); route(1065,1067); route(1070,1570);
        break;
    }
    activeDoors=(1u<<doorCount)-1;
    positionDoors(0);
    return true;
}

void Match::positionDoors(unsigned ticks)
{
    auto &collision=world.collision();
    if (ticks) ++doorTicks;
    for (unsigned bits=activeDoors;bits;bits&=bits-1) {
        const unsigned i=__builtin_ctz(bits);
        if (ticks) ++doorVisits;
        auto &d=doors[i];
        auto &prop=props[d.prop];
        const auto &p=*prop.source;
        const float previous=d.fraction;
        d.fraction=std::clamp(previous+(d.opening ? .02f : -.02f)*ticks,0.f,1.f);
        if (d.fraction<1) d.held=0;
        else if (!d.locked && (d.held+=ticks)>180) d.opening=false;
        // An unlocked open door stays scheduled for its hold timer. A
        // command wakes a stationary door even if only its lock changes.
        if ((!d.opening && d.fraction==0) || (d.opening && d.locked && d.fraction==1))
            activeDoors&=~(1u<<i);
        if (ticks && previous==d.fraction) continue;
        if (ticks) ++doorMoves;
        const auto &axis=d.rest.rows[0];
        const Point delta{axis.x*p.slide*d.fraction,p.lift*d.fraction,axis.z*p.slide*d.fraction};
        const Point center{p.position.x+delta.x,p.position.y+delta.y,p.position.z+delta.z};
        auto &obj=items[d.prop].object;
        prop.pose.root.world.rows[3]={center.x,center.y,center.z,1};
        obj.bounds=d.bounds;
        for (auto *v : {&obj.bounds.lower,&obj.bounds.upper}) {
            v->x+=delta.x;
            v->y+=delta.y;
            v->z+=delta.z;
        }
        collision.positionPanel(i,center,p.extent,axis.x,-axis.z);
    }
}

bool Match::interact(unsigned player)
{
    if (!story || player>=players.count) return false;
    const auto &view=players.views[player];
    const Point facing=view.direction();
    auto nearby=[&](Point p) {
        float x=p.x-view.eye.x, y=p.y-view.eye.y, z=p.z-view.eye.z;
        return x*x+y*y+z*z<4 && x*facing.x+z*facing.z>0;
    };
    if (number==14 && !doorStage) {
        for (unsigned i=0;i<propCount-pickupCount;++i) {
            const auto &p=*props[i].source;
            if (p.model!=287 || !nearby(p.position)) continue;
            setDoor(1,false,true);
            setDoor(2,true,true);
            setDoor(4,true,true);
            route(1215,1216);
            route(1141,1381,true);
            route(1237,1152,true);
            doorStage=1;
            return true;
        }
    }
    for (unsigned i=0;i<doorCount;++i) {
        auto &d=doors[i];
        if (d.locked || !nearby(props[d.prop].source->position)) continue;
        d.opening=!d.opening;
        activeDoors|=1u<<i;
        break;
    }
    return false;
}

bool Match::mansionEncounter(unsigned active)
{
    if (!story || number!=8 || !difficulty || doorStage>=2) return false;
    if (active>=2) doorStage=1;
    else if (doorStage==1 && setDoor(14,true,true)) {
        doorStage=2;
        return true;
    }
    return false;
}

bool Match::advanceDoors(unsigned ticks)
{
    if (!ticks || !doorCount) return false;
    bool cue=false;
    if (story && number!=27) {
        bool carrying=false;
        for (unsigned i=0;i<players.count;++i) carrying|=inventory[i].bag!=~0u;
        if (carrying && !doorStage && number==2) {
            world.graph().connect(18,21,true);
            setDoor(1,true,true);
            route(1324,1127,true);
            doorStage=1;
        } else if (carrying && !doorStage && number==23) {
            if (difficulty==2) {
                setDoor(6,true,true);
                route(1169,1505,true);
            }
            setDoor(1,true,true);
            route(1029,1428,true);
            doorStage=1;
        } else if (carrying && !doorStage && number==21) {
            if (difficulty==0) {
                world.graph().connect(30,33,true);
                setDoor(1,false,false);
            } else if (difficulty==1) {
                world.graph().connect(36,35,true);
                setDoor(2,false,false);
            }
            doorStage=1;
        } else if (carrying && doorStage==1 && number==14) {
            setDoor(3,false,true);
            route(1075,1076);
            doorStage=2;
        }
    }
    if (story && number==27 && doorStage<4) {
        struct Trigger { unsigned pad,first,a,b; };
        constexpr Trigger steps[]={{1747,5,1742,1018},{1027,7,1029,1030},
                                   {1059,1,1065,1067},{1064,3,1070,1570}};
        const auto &step=steps[doorStage];
        int pad=level.lookup(step.pad);
        for (unsigned i=0;pad>=0 && i<players.count;++i) {
            if (players.occupied[i]!=pad) continue;
            setDoor(step.first,true,true);
            setDoor(step.first+1,true,true);
            route(step.a,step.b,true);
            ++doorStage;
            cue=true;
            break;
        }
    }
    positionDoors(ticks);
    return cue;
}

void Match::reportDoors() const
{
    if (!doorCount) return;
    char line[128];
    int n=std::snprintf(line,sizeof line,"[TS:doors] level=%u count=%u moves=%u stage=%u unresolvedLinks=%u\n",
                        number,doorCount,doorMoves,doorStage,linkMisses);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
    n=std::snprintf(line,sizeof line,"[TS:doorSchedule] ticks=%u scheduled=%u possible=%u\n",
                    doorTicks,doorVisits,doorTicks*doorCount);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,n);
}
}
