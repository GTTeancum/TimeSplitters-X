#include "world.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
namespace {
XZ sub(XZ a, XZ b) { return {a.x-b.x,a.z-b.z}; }
XZ mul(XZ a, float k) { return {a.x*k,a.z*k}; }
float dot(XZ a, XZ b) { return a.x*b.x+a.z*b.z; }
XZ right(XZ v) { return {v.z,-v.x}; }

bool inside(const XZ *p, unsigned n, Point at)
{
    bool odd = false;
    XZ prev = p[n-1];
    for (unsigned i=0; i<n; ++i) {
        XZ v = p[i];
        const bool above = at.z <= v.z;
        if (above != (at.z <= prev.z)) {
            const bool side = (v.x-at.x)*(prev.z-v.z) <= (prev.x-v.x)*(v.z-at.z);
            if (side == above) odd = !odd;
        }
        prev = v;
    }
    return odd;
}

// Endpoint contact uses the chord along the direction of travel. Preserve
// the original tolerance for a character already touching the corner.
float corner(XZ toPoint, XZ direction, float radius, XZ &normal)
{
    const float side = dot(right(toPoint),direction);
    if (std::fabs(side)>radius) return FLT_MAX;
    const float chord = std::sqrt((radius+side)*(radius-side));
    const float t = dot(toPoint,direction)-chord;
    if (t <= -0.00001f) {
        normal = mul(direction,-1);
        return t*t+side*side < radius*radius-0.00001f ? 0.f : FLT_MAX;
    }
    normal = sub(mul(right(direction),side),mul(direction,chord));
    const float len = std::sqrt(dot(normal,normal));
    if (len>0) normal = mul(normal,1.f/len);
    return std::max(0.f,t);
}
}

bool Collision::load(MeshArchive &archive, const char *level, unsigned rooms, unsigned budget)
{
    struct Header { char magic[4]; uint32_t rooms, floors, walls, points; };
    static_assert(sizeof(Range)==56 && sizeof(Floor)==28 && sizeof(Barrier)==28 && sizeof(XZ)==8);
    storage.reset();
    bytes = count = 0;
    MeshLocation loc;
    if (!rooms || rooms>4096 || !archive.find(level,~0u,loc) ||
        loc.size<sizeof(Header) || loc.size>budget) return false;
    std::unique_ptr<uint8_t[]> block(new(std::nothrow) uint8_t[loc.size]);
    if (!block || !archive.read(loc,block.get(),loc.size)) return false;
    auto *h = reinterpret_cast<const Header *>(block.get());
    if (std::memcmp(h->magic,"XCL1",4) || h->rooms!=rooms ||
        sizeof(Header)+(rooms+1)*sizeof(Range)+uint64_t(h->floors)*sizeof(Floor)+
        uint64_t(h->walls)*sizeof(Barrier)+uint64_t(h->points)*sizeof(XZ)!=loc.size) return false;
    auto *r = reinterpret_cast<const Range *>(h+1);
    if (r->floor || r->wall || r[rooms].floor!=h->floors || r[rooms].wall!=h->walls) return false;
    for (unsigned i=0; i<rooms; ++i)
        if (r[i].floor>r[i+1].floor || r[i].wall>r[i+1].wall) return false;
    auto *f = reinterpret_cast<const Floor *>(r+rooms+1);
    for (unsigned i=0; i<h->floors; ++i)
        if (f[i].count<3 || f[i].first>h->points || f[i].count>h->points-f[i].first ||
            !f[i].normal.y) return false;
    storage.swap(block);
    ranges = r;
    floors = f;
    walls = reinterpret_cast<const Barrier *>(f+h->floors);
    points = reinterpret_cast<const XZ *>(walls+h->walls);
    count = rooms;
    bytes = loc.size;
    return true;
}

void Collision::floorIn(unsigned room, Point p, uint16_t mask, Ground &best) const
{
    if (!room || room>count) return;
    const Range &r = ranges[room-1];
    if (p.x<r.floorMin.x || p.x>r.floorMax.x || p.z<r.floorMin.z || p.z>r.floorMax.z) return;
    for (unsigned i=r.floor; i<ranges[room].floor; ++i) {
        const auto &f = floors[i];
        if (f.mask && !(f.mask & mask)) continue;
        if ((f.flags & 16) && f.constant>=p.y) continue;
        if (!inside(points+f.first,f.count,p)) continue;
        const Point n = f.normal;
        const float y = f.flags & 16 ? f.constant : (f.constant-n.x*p.x-n.z*p.z)/n.y;
        if (best.height<y && y<p.y)
            best = {y,room,i,f.flags,(f.flags&16) ? Point{0,1,0} : n};
    }
}

void Collision::panel(Point center, Point extent, float c, float s)
{
    if (panelCount+4>14*4) return;
    auto corner=[&](float x,float z) {
        return XZ{center.x+c*x+s*z,center.z-s*x+c*z};
    };
    const float w=extent.x*.5f, d=extent.z*.5f, h=extent.y*.5f;
    XZ points[4]={corner(-w,-d),corner(w,-d),corner(w,d),corner(-w,d)};
    for (unsigned i=0;i<4;++i)
        panels[panelCount++]={0,0,points[i],points[(i+1)%4],center.y-h,center.y+h};
}

void Collision::sweepPanels(const Sweep &q, Contact &best) const
{
    for (unsigned i=0;i<panelCount;++i) collide(panels[i],~0u,i,q,best);
}

bool Collision::blocked(Point a, Point b, uint16_t mask) const
{
    const Point d{b.x-a.x,b.y-a.y,b.z-a.z};
    const Point low{std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};
    const Point high{std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};
    auto intersects = [&](Point l, Point h) {
        return low.x<=h.x && low.y<=h.y && low.z<=h.z &&
               high.x>=l.x && high.y>=l.y && high.z>=l.z;
    };
    for (unsigned i=0;i<panelCount;++i) {
        const auto &w=panels[i];
        if (high.y<w.low || low.y>w.high) continue;
        XZ edge=sub(w.b,w.a), offset{w.a.x-a.x,w.a.z-a.z};
        float det=d.x*edge.z-d.z*edge.x;
        if (!det) continue;
        float t=(offset.x*edge.z-offset.z*edge.x)/det;
        float u=(offset.x*d.z-offset.z*d.x)/det;
        float y=a.y+t*d.y;
        if (t>0 && t<1 && u>=0 && u<=1 && y>=w.low && y<=w.high) return true;
    }
    for (unsigned room=0; room<count; ++room) {
        const auto &r = ranges[room];
        if (intersects(r.wallMin,r.wallMax)) {
            for (unsigned i=r.wall; i<ranges[room+1].wall; ++i) {
                const auto &w = walls[i];
                if ((w.mask && !(w.mask&mask)) || high.y<w.low || low.y>w.high) continue;
                const XZ edge = sub(w.b,w.a), offset{w.a.x-a.x,w.a.z-a.z};
                const float det = d.x*edge.z-d.z*edge.x;
                if (!det) continue;
                const float t = (offset.x*edge.z-offset.z*edge.x)/det;
                if (t<=0 || t>=1) continue;
                const float u = (offset.x*d.z-offset.z*d.x)/det;
                const float y = a.y+t*d.y;
                if (u>=0 && u<=1 && y>=w.low && y<=w.high) return true;
            }
        }
        if (!intersects(r.floorMin,r.floorMax)) continue;
        for (unsigned i=r.floor; i<ranges[room+1].floor; ++i) {
            const auto &f = floors[i];
            if (f.mask && !(f.mask&mask)) continue;
            const Point n = f.flags&16 ? Point{0,1,0} : f.normal;
            const float det = n.x*d.x+n.y*d.y+n.z*d.z;
            if (!det) continue;
            const float t = (f.constant-(n.x*a.x+n.y*a.y+n.z*a.z))/det;
            if (t>0 && t<1 && inside(points+f.first,f.count,{a.x+t*d.x,0,a.z+t*d.z}))
                return true;
        }
    }
    return false;
}

void Collision::collide(const Barrier &w, unsigned room, unsigned id,
                        const Sweep &q, Contact &best)
{
    if (w.mask && !(w.mask & q.mask)) return;
    const XZ pos{q.feet.x,q.feet.z}, end{pos.x+q.delta.x,pos.z+q.delta.z};
    if (q.feet.y>=w.high || q.feet.y+q.height<=w.low ||
        std::max(pos.x,end.x)+q.radius<=std::min(w.a.x,w.b.x) ||
        std::min(pos.x,end.x)-q.radius>=std::max(w.a.x,w.b.x) ||
        std::max(pos.z,end.z)+q.radius<=std::min(w.a.z,w.b.z) ||
        std::min(pos.z,end.z)-q.radius>=std::max(w.a.z,w.b.z)) return;
    const XZ edge = sub(w.b,w.a), rel = sub(pos,w.a);
    const float lengthSq = dot(edge,edge), side = dot(right(edge),rel);
    if (side<0) return;
    const float projection = dot(rel,edge);
    const XZ normal = lengthSq>0 ? mul(right(edge),1.f/std::sqrt(lengthSq)) : XZ{};
    const float travelSq = dot(q.delta,q.delta);
    if (travelSq>0 && (lengthSq==0 || dot(right(edge),q.delta)<0)) {
        const float travel = std::sqrt(travelSq);
        XZ hit = normal;
        float distance;
        if (projection<0 || projection>lengthSq || !lengthSq) {
            XZ target = projection>lengthSq ? w.b : w.a;
            distance = corner(sub(target,pos),mul(q.delta,1.f/travel),q.radius,hit);
        } else {
            const float start = dot(normal,rel), finish = dot(normal,sub(end,w.a));
            distance = start>=q.radius && finish<q.radius ? start-q.radius : FLT_MAX;
        }
        if (distance<travel) {
            const float fraction = distance/travel;
            if (fraction>=best.fraction) return;
            best.fraction = fraction;
            best.impactNormal = hit;
            best.impactRoom = room;
            best.impactWall = id;
        }
    }
    XZ offset = rel;
    if (projection>0)
        offset = projection>=lengthSq ? sub(rel,edge) : sub(rel,mul(edge,projection/lengthSq));
    const float squared = dot(offset,offset);
    if (squared<q.radius*q.radius && squared<best.distanceSquared) {
        best.distanceSquared = squared;
        best.nearestNormal = normal;
        best.nearestRoom = room;
        best.nearestWall = id;
    }
}

void Actors::collide(const Sweep &q, Contact &best) const
{
    if (self>=count || !bodies[self].solid) return;
    const float travelSq = dot(q.delta,q.delta);
    const float travel = std::sqrt(travelSq);
    const XZ direction = travel>0 ? mul(q.delta,1/travel) : XZ{};
    for (unsigned i=0; i<count; ++i) {
        const auto &body = bodies[i];
        if (i==self || !body.solid || q.feet.y>=body.feet.y+body.height ||
            q.feet.y+q.height<=body.feet.y) continue;
        const float scale = (body.local || bodies[self].local) ? 1.f : 0.5f;
        const float sum = (body.radius+q.radius)*scale;
        const XZ offset{body.feet.x-q.feet.x,body.feet.z-q.feet.z};
        const float d2 = dot(offset,offset);
        if (d2<sum*sum) {
            const float distance = std::sqrt(d2);
            const float depth = std::max(0.f,distance/scale-body.radius);
            if (depth*depth<best.distanceSquared) {
                best.distanceSquared = depth*depth;
                best.nearestRoom = 0;
                best.nearestActor = i;
                best.nearestNormal = distance>0 ? mul(offset,-1/distance)
                    : XZ{self<i ? -1.f : 1.f,0};
            }
        } else if (travel>0 && dot(offset,q.delta)>0 && d2<(sum+travel)*(sum+travel)) {
            XZ normal{};
            const float distance = corner(offset,direction,sum,normal);
            if (distance<best.fraction*travel) {
                best.fraction = distance/travel;
                best.impactRoom = 0;
                best.impactActor = i;
                best.impactNormal = normal;
            }
        }
    }
}

void Collision::wallsIn(unsigned room, const Sweep &q, Contact &best) const
{
    if (!room || room>count) return;
    const Range &r = ranges[room-1];
    const Point p = q.feet;
    if (p.y>=r.wallMax.y || p.y+q.height<=r.wallMin.y ||
        p.x+std::max(q.delta.x,0.f)+q.radius<=r.wallMin.x ||
        p.x+std::min(q.delta.x,0.f)-q.radius>=r.wallMax.x ||
        p.z+std::max(q.delta.z,0.f)+q.radius<=r.wallMin.z ||
        p.z+std::min(q.delta.z,0.f)-q.radius>=r.wallMax.z) return;
    for (unsigned i=r.wall; i<ranges[room].wall; ++i) collide(walls[i],room,i,q,best);
}

Ground World::groundAt(Point p, uint16_t mask) const
{
    Ground result;
    if (loaded)
        for (unsigned i=1; i<=rooms.size(); ++i) surfaces.floorIn(i,p,mask,result);
    return result;
}

unsigned World::roomAt(Point feet, float height, uint16_t mask) const
{
    const auto ground = groundAt({feet.x,feet.y+height,feet.z},mask);
    if (!ground.room) return 0;
    return rooms.follow(ground.room,{feet.x,ground.height,feet.z},{0,feet.y-ground.height,0});
}

Contact World::sweep(const Sweep &query) const
{
    Contact result;
    result.distanceSquared = query.radius*query.radius;
    if (loaded) {
        for (unsigned i=1; i<=rooms.size(); ++i) surfaces.wallsIn(i,query,result);
        surfaces.sweepPanels(query,result);
    }
    return result;
}
}
