#include "world.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <xmmintrin.h>

namespace tsx {
namespace {
XZ sub(XZ a, XZ b) { return {a.x-b.x,a.z-b.z}; }
XZ mul(XZ a, float k) { return {a.x*k,a.z*k}; }
float dot(XZ a, XZ b) { return a.x*b.x+a.z*b.z; }
XZ right(XZ v) { return {v.z,-v.x}; }

struct SweepBounds {
    Point low,high;
    explicit SweepBounds(const Sweep &q)
    {
        const auto p=q.feet;
        low={p.x+std::min(q.delta.x,0.f)-q.radius,p.y,p.z+std::min(q.delta.z,0.f)-q.radius};
        high={p.x+std::max(q.delta.x,0.f)+q.radius,p.y+q.height,p.z+std::max(q.delta.z,0.f)+q.radius};
    }
};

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
    MeshLocation loc;
    if (!rooms || rooms>4096 || !archive.find(level,~0u,loc) ||
        loc.size<sizeof(Header) || loc.size>budget) return false;
    std::unique_ptr<uint8_t[]> block(new(std::nothrow) uint8_t[loc.size]);
    if (!block || !archive.read(loc,block.get(),loc.size)) return false;
    return install(block,loc.size,rooms);
}

bool Collision::install(std::unique_ptr<uint8_t[]> &block,unsigned size,unsigned rooms)
{
    static_assert(sizeof(Node)==36 && sizeof(Floor)==28 && sizeof(Barrier)==28 && sizeof(XZ)==8);
    storage.reset();
    allocateScenery(0);
    ground = barriers = {};
    bytes = queries = candidates = peak = 0;
    clearPanels();
    playerStats={};
    auto *h = reinterpret_cast<const Header *>(block.get());
    if (std::memcmp(h->magic,"XCL2",4) || h->rooms!=rooms ||
        sizeof(Header)+(uint64_t(h->groundNodes)+h->wallNodes)*sizeof(Node)+
        uint64_t(h->floors)*sizeof(Floor)+uint64_t(h->walls)*sizeof(Barrier)+
        uint64_t(h->points)*sizeof(XZ)!=size) return false;
    const auto *g = reinterpret_cast<const Node *>(h+1);
    const auto *w = g+h->groundNodes;
    auto valid = [rooms](const Node *nodes, unsigned size, unsigned total) {
        unsigned first=0, room=0;
        if (size && nodes[0].escape!=size) return false;
        for (unsigned i=0; i<size; ++i) {
            const Node &n=nodes[i];
            if (n.escape<=i || n.escape>size || !(n.low.x<=n.high.x &&
                n.low.y<=n.high.y && n.low.z<=n.high.z)) return false;
            if (!n.size) {
                if (n.escape-i<3) return false;
                unsigned right=nodes[i+1].escape;
                if (right<=i+1 || right>=n.escape || nodes[right].escape!=n.escape) return false;
                continue;
            }
            if (n.escape!=i+1 || n.first!=first || n.size>8 || n.size>total-first ||
                !n.room || n.room<room || n.room>rooms) return false;
            first+=n.size;
            room=n.room;
        }
        return first==total;
    };
    if (!valid(g,h->groundNodes,h->floors) || !valid(w,h->wallNodes,h->walls)) return false;
    auto *f = reinterpret_cast<const Floor *>(w+h->wallNodes);
    for (unsigned i=0; i<h->floors; ++i)
        if (f[i].count<3 || f[i].first>h->points || f[i].count>h->points-f[i].first ||
            !f[i].normal.y) return false;
    storage.swap(block);
    ground = {g,h->groundNodes};
    barriers = {w,h->wallNodes};
    floors = f;
    walls = reinterpret_cast<const Barrier *>(f+h->floors);
    points = reinterpret_cast<const XZ *>(walls+h->walls);
    bytes = size;
    return true;
}

bool Collision::allocateScenery(unsigned count)
{
    scenery={};
    solidVisits=solidCount=0;
    solidCapacity=0;
    solids.reset(count ? new(std::nothrow) Solid[count] : nullptr);
    solidNodes.reset(count ? new(std::nothrow) Node[2*count-1] : nullptr);
    if (count && (!solids || !solidNodes)) return false;
    solidCapacity=count;
    return true;
}

bool Collision::addSolid(unsigned prop,unsigned room,const LocalBounds &b,
                         const Matrix &pose,bool defense)
{
    if (solidCount>=solidCapacity || !room || room>65535) return false;
    const auto *m=pose.rows;
    auto corner=[&](float x,float z) {
        return XZ{m[3].x+x*m[0].x+z*m[2].x,m[3].z+x*m[0].z+z*m[2].z};
    };
    solids[solidCount++]={{corner(b.minX,b.minZ),corner(b.maxX,b.minZ),
                           corner(b.maxX,b.maxZ),corner(b.minX,b.maxZ)},
                          m[3].y+b.minY,m[3].y+b.maxY,prop,uint16_t(room),true,defense};
    return true;
}

// A pre-order tree with one oriented footprint per leaf. Keep the original
// placement order for ties and share the structure across all query types.
void Collision::branch(unsigned index,unsigned first,unsigned count)
{
    Node &node=solidNodes[index];
    node.escape=index+2*count-1;
    node.first=first;
    if (count==1) {
        const auto &s=solids[first];
        node.room=s.room;
        node.size=1;
        node.low={FLT_MAX,s.bottom,FLT_MAX};
        node.high={-FLT_MAX,s.top,-FLT_MAX};
        for (auto p:s.corners) {
            node.low.x=std::min(node.low.x,p.x);
            node.low.z=std::min(node.low.z,p.z);
            node.high.x=std::max(node.high.x,p.x);
            node.high.z=std::max(node.high.z,p.z);
        }
        return;
    }
    const unsigned half=count/2, right=index+2*half;
    branch(index+1,first,half);
    branch(right,first+half,count-half);
    const auto &a=solidNodes[index+1], &b=solidNodes[right];
    node.room=node.size=0;
    node.low={std::min(a.low.x,b.low.x),std::min(a.low.y,b.low.y),std::min(a.low.z,b.low.z)};
    node.high={std::max(a.high.x,b.high.x),std::max(a.high.y,b.high.y),std::max(a.high.z,b.high.z)};
}

void Collision::finishScenery()
{
    if (!solidCount) return;
    branch(0,0,solidCount);
    scenery={solidNodes.get(),2*solidCount-1};
}

void Collision::removeSolid(unsigned prop)
{
    for (unsigned i=0;i<solidCount;++i)
        if (solids[i].prop==prop) solids[i].active=false;
}

// Leaves retain authored order so equal-height floors and simultaneous
// impacts keep the same winner. Rejected subtrees need one forward jump.
template<class Visit>
bool Collision::walk(Tree tree, Point low, Point high, Visit visit) const
{
    ++queries;
    unsigned seen=0;
    for (unsigned i=0; i<tree.size;) {
        const Node &n=tree.nodes[i];
        if (low.x>n.high.x || high.x<n.low.x || low.z>n.high.z || high.z<n.low.z ||
            low.y>n.high.y || high.y<n.low.y) {
            i=n.escape;
            continue;
        }
        ++i;
        for (unsigned j=n.first; j<n.first+n.size; ++j) {
            ++seen;
            if (visit(n.room,j)) {
                candidates+=seen;
                peak=std::max(peak,seen);
                return true;
            }
        }
    }
    candidates+=seen;
    peak=std::max(peak,seen);
    return false;
}

void Collision::considerFloor(Point p,uint16_t mask,unsigned room,unsigned i,Ground &best) const
{
    const auto &f=floors[i];
    if (f.mask && !(f.mask&mask)) return;
    if ((f.flags&16) && f.constant>=p.y) return;
    if (!inside(points+f.first,f.count,p)) return;
    const Point n=f.normal;
    const float y=f.flags&16 ? f.constant : (f.constant-n.x*p.x-n.z*p.z)/n.y;
    if (best.height<y && y<p.y)
        best={y,room,i,f.flags,(f.flags&16) ? Point{0,1,0} : n};
}

void Collision::considerSolid(Point p,unsigned room,unsigned i,Ground &best) const
{
    ++solidVisits;
    const auto &s=solids[i];
    if (s.active && best.height<s.top && s.top<p.y && inside(s.corners,4,p))
        best={s.top,room,0x80000000u|s.prop,16,{0,1,0}};
}

void Collision::floorAt(Point p, uint16_t mask, Ground &best) const
{
    walk(ground,{p.x,-FLT_MAX,p.z},{p.x,FLT_MAX,p.z},[&](unsigned room,unsigned i) {
        considerFloor(p,mask,room,i,best);
        return false;
    });
    if (scenery.size) walk(scenery,{p.x,best.height,p.z},p,[&](unsigned room,unsigned i) {
        considerSolid(p,room,i,best);
        return false;
    });
}

void Collision::positionPanel(unsigned slot,Point center,Point extent,float c,float s)
{
    if (slot>=14) return;
    panelCount=std::max(panelCount,slot+1);
    auto corner=[&](float x,float z) {
        return XZ{center.x+c*x+s*z,center.z-s*x+c*z};
    };
    const float w=extent.x*.5f, d=extent.z*.5f, h=extent.y*.5f;
    auto &panel=panels[slot];
    panel={{corner(-w,-d),corner(w,-d),corner(w,d),corner(-w,d)},
           center.y-h,center.y+h,slot,0,true,false};
    auto &b=panelBlocks[slot/4];
    const unsigned lane=slot%4;
    b.ly[lane]=panel.bottom;
    b.hy[lane]=panel.top;
    b.lx[lane]=b.lz[lane]=FLT_MAX;
    b.hx[lane]=b.hz[lane]=-FLT_MAX;
    for (auto p:panel.corners) {
        b.lx[lane]=std::min(b.lx[lane],p.x);
        b.lz[lane]=std::min(b.lz[lane],p.z);
        b.hx[lane]=std::max(b.hx[lane],p.x);
        b.hz[lane]=std::max(b.hz[lane],p.z);
    }
}

unsigned Collision::panelCandidates(Point low,Point high) const
{
    if (!panelCount) return 0;
    ++panelQueries;
    auto apart=[](const float *lo,const float *hi,float a,float b) {
        return _mm_or_ps(_mm_cmpgt_ps(_mm_loadu_ps(lo),_mm_set1_ps(b)),
                         _mm_cmplt_ps(_mm_loadu_ps(hi),_mm_set1_ps(a)));
    };
    unsigned excluded=0;
    for (unsigned i=0;i<panelCount;i+=4) {
        const auto &b=panelBlocks[i/4];
        auto reject=_mm_or_ps(apart(b.lx,b.hx,low.x,high.x),apart(b.lz,b.hz,low.z,high.z));
        reject=_mm_or_ps(reject,apart(b.ly,b.hy,low.y,high.y));
        excluded|=unsigned(_mm_movemask_ps(reject))<<i;
    }
    return ((1u<<panelCount)-1)&~excluded;
}

void Collision::sweepPanel(unsigned slot,const Sweep &q,Contact &best) const
{
    for (unsigned j=0;j<4;++j) collide(panels[slot].edge(j),~0u,slot*4+j,q,best);
}

void Collision::sweepPanels(const Sweep &q, Contact &best) const
{
    if (!panelCount) return;
    const SweepBounds box(q);
    for (unsigned bits=panelCandidates(box.low,box.high);bits;bits&=bits-1) {
        ++panelVisits;
        sweepPanel(__builtin_ctz(bits),q,best);
    }
}

bool Collision::blocked(Point a, Point b, uint16_t mask, SegmentHit *closest) const
{
    const Point d{b.x-a.x,b.y-a.y,b.z-a.z};
    if (closest) *closest={};
    bool found=false;
    // A visibility ray can end on a surface. A moving object must also
    // register a contact exactly at the end of its current tick.
    auto inRange=[&](float t) { return t>0 && (closest ? t<=1 : t<1); };
    bool roomSurface=false;
    auto record=[&](float t,Point normal) {
        if (!closest) return true;
        if (!found || t<closest->fraction) {
            found=true;
            const float side=d.x*normal.x+d.y*normal.y+d.z*normal.z;
            const float k=(side>0 ? -1.f : 1.f)/std::sqrt(
                normal.x*normal.x+normal.y*normal.y+normal.z*normal.z);
            *closest={t,{normal.x*k,normal.y*k,normal.z*k},roomSurface};
        }
        return false;
    };
    const Point low{std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};
    const Point high{std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};
    auto crosses = [&](const Barrier &w) {
        if ((w.mask && !(w.mask&mask)) || high.y<w.low || low.y>w.high) return false;
        const XZ edge=sub(w.b,w.a), offset{w.a.x-a.x,w.a.z-a.z};
        const float det=d.x*edge.z-d.z*edge.x;
        if (!det) return false;
        const float t=(offset.x*edge.z-offset.z*edge.x)/det;
        if (!inRange(t)) return false;
        const float u=(offset.x*d.z-offset.z*d.x)/det;
        const float y=a.y+t*d.y;
        return u>=0 && u<=1 && y>=w.low && y<=w.high && record(t,{edge.z,0,-edge.x});
    };
    for (unsigned bits=panelCandidates(low,high);bits;bits&=bits-1) {
        ++panelVisits;
        const auto &panel=panels[__builtin_ctz(bits)];
        for (unsigned j=0;j<4;++j) if (crosses(panel.edge(j))) return true;
    }
    if (scenery.size && walk(scenery,low,high,[&](unsigned,unsigned i) {
        ++solidVisits;
        const auto &s=solids[i];
        // Defense goals have their own target and damage resolution.
        if (!s.active || s.defense) return false;
        for (unsigned j=0;j<4;++j) if (crosses(s.edge(j))) return true;
        if (!d.y) return false;
        const float t=(s.top-a.y)/d.y;
        return inRange(t) && inside(s.corners,4,{a.x+t*d.x,0,a.z+t*d.z}) &&
               record(t,{0,1,0});
    })) return true;
    roomSurface=true;
    if (walk(barriers,low,high,[&](unsigned,unsigned i) { return crosses(walls[i]); }))
        return true;
    return walk(ground,low,high,[&](unsigned,unsigned i) {
        const auto &f = floors[i];
        if (f.mask && !(f.mask&mask)) return false;
        const Point n = f.flags&16 ? Point{0,1,0} : f.normal;
        const float det = n.x*d.x+n.y*d.y+n.z*d.z;
        if (!det) return false;
        const float t = (f.constant-(n.x*a.x+n.y*a.y+n.z*a.z))/det;
        return inRange(t) && inside(points+f.first,f.count,{a.x+t*d.x,0,a.z+t*d.z}) &&
               record(t,n);
    }) || found;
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

unsigned SpatialBlock::cell(float coordinate)
{
    return unsigned(int(std::floor(coordinate*.25f)))&(strips-1);
}

void BodyPool::remove(unsigned slot)
{
    auto &body=slots[slot];
    if (!body.solid) return;
    const uint32_t keep=~(1u<<(slot%32));
    index[slot/32].horizontal[body.xCell]&=keep;
    index[slot/32].vertical[body.zCell]&=keep;
    body.solid=false;
}

void BodyPool::activate(unsigned slot,Point feet,bool local)
{
    remove(slot);
    const unsigned x=SpatialBlock::cell(feet.x),z=SpatialBlock::cell(feet.z);
    slots[slot]={feet,true,local,uint8_t(x),uint8_t(z)};
    const uint32_t bit=1u<<(slot%32);
    index[slot/32].horizontal[x]|=bit;
    index[slot/32].vertical[z]|=bit;
}

void BodyPool::move(unsigned slot,Point feet)
{
    auto &body=slots[slot];
    if (body.solid && (body.xCell!=SpatialBlock::cell(feet.x) || body.zCell!=SpatialBlock::cell(feet.z))) {
        activate(slot,feet,body.local);
        ++counters.relocations;
    } else body.feet=feet;
}

SpatialBlock::Region::Region(Point from,Point to,float radius)
{
    // Work in unfolded cells until the span is known. An interval that
    // crosses the wrap boundary must include both ends, even on negative
    // coordinates. Long intervals can alias but never omit a live slot.
    const auto axis=[&](float a,float b) {
        const float low=std::min(a,b)-radius,high=std::max(a,b)+radius;
        const int first=int(std::floor(low*.25f));
        const int last=int(std::floor(high*.25f));
        return Range{unsigned(first),std::min(strips,unsigned(last-first)+1)};
    };
    x=axis(from.x,to.x);
    z=axis(from.z,to.z);
}

void SpatialBlock::insert(const Region &region,uint32_t bit)
{
    for (unsigned i=0;i<region.x.length;++i)
        horizontal[(region.x.first+i)&(strips-1)]|=bit;
    for (unsigned i=0;i<region.z.length;++i)
        vertical[(region.z.first+i)&(strips-1)]|=bit;
}

uint32_t SpatialBlock::query(const Region &region) const
{
    uint32_t mask=0,other=0;
    for (unsigned i=0;i<region.x.length;++i)
        mask|=horizontal[(region.x.first+i)&(strips-1)];
    if (!mask) return 0;
    for (unsigned i=0;i<region.z.length;++i)
        other|=vertical[(region.z.first+i)&(strips-1)];
    return mask&other;
}

BodyPool::Candidates BodyPool::query(Point from,Point to,float radius,unsigned count) const
{
    const SpatialBlock::Region region(from,to,radius);
    Candidates result;
    for (unsigned w=0;w<(count+31)/32;++w) result.bits[w]=index[w].query(region);
    return result;
}

BodyPool::Candidates Actors::candidates(const Sweep &q,float travel) const
{
    if (self>=count || !bodies[self].solid) return {};
    auto nearby=bodies.query(q.feet,q.feet,q.radius+Body::radius+travel+.001f,count);
    nearby.bits[self/32]&=~(1u<<(self%32));
    return nearby;
}

void Actors::collide(const Sweep &q,Contact &best,float travel,BodyPool::Candidates nearby) const
{
    if (self>=count || !bodies[self].solid) return;
    const XZ direction = travel>0 ? mul(q.delta,1/travel) : XZ{};
    auto &stats=bodies.counters;
    ++stats.queries;
    unsigned seen=0;
    // Resolve in original slot order, including ties at zero distance.
    for (unsigned i=nearby.next();i<count;i=nearby.next()) {
        ++seen;
        const auto &body = bodies[i];
        if (q.feet.y>=body.feet.y+body.height ||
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
    stats.candidates+=seen;
    stats.peak=std::max(stats.peak,seen);
}

float Collision::spawnClearance(Point p,unsigned room) const
{
    float best=4.f;
    walk(barriers,{p.x-2,-FLT_MAX,p.z-2},{p.x+2,FLT_MAX,p.z+2},[&](unsigned owner,unsigned i) {
        if (owner!=room) return false;
        const auto &w=walls[i];
        const XZ edge=sub(w.b,w.a), delta{p.x-w.a.x,p.z-w.a.z};
        if (edge.z*delta.x-edge.x*delta.z<0) return false;
        const float length=dot(edge,edge);
        const float t=length>0 ? std::clamp(dot(delta,edge)/length,0.f,1.f) : 0.f;
        const XZ d=sub(delta,mul(edge,t));
        best=std::min(best,dot(d,d));
        return best==0;
    });
    return best;
}

void Collision::sweepWalls(const Sweep &q, Contact &best) const
{
    const SweepBounds box(q);
    const auto low=box.low, high=box.high;
    walk(barriers,low,high,[&](unsigned room,unsigned i) {
        collide(walls[i],room,i,q,best);
        return false;
    });
    if (scenery.size) walk(scenery,low,high,[&](unsigned room,unsigned i) {
        ++solidVisits;
        const auto &s=solids[i];
        if (s.active) for (unsigned j=0;j<4;++j)
            collide(s.edge(j),room,0x80000000u|(s.prop*4+j),q,best);
        return false;
    });
}

// Keep leaf order for every player, including equal-height floors and
// simultaneous contacts. Only skip a branch when all active lanes miss.
template<class Overlap,class Visit>
void Collision::walkPlayers(Tree tree,Overlap overlap,Visit visit,unsigned &nodes,unsigned &shared) const
{
    if (!tree.size) return;
    ++queries;
    unsigned seen=0;
    for (unsigned i=0;i<tree.size;) {
        const Node &n=tree.nodes[i];
        const unsigned lanes=overlap(n.low,n.high);
        ++nodes;
        if (!lanes) { i=n.escape; continue; }
        ++i;
        shared+=(lanes&(lanes-1))!=0;
        seen+=n.size;
        for (unsigned j=n.first;j<n.first+n.size;++j)
            for (unsigned bits=lanes;bits;bits&=bits-1)
                visit(n.room,j,unsigned(__builtin_ctz(bits)));
    }
    candidates+=seen;
    peak=std::max(peak,seen);
}

void Collision::playerFloors(const Point (&p)[4],Ground (&hits)[4],unsigned mask,bool barrier) const
{
    if (!mask) return;
    const auto start=__builtin_ia32_rdtsc();
    auto &stats=playerStats;
    ++stats.floorGroups;
    stats.floorBarriers+=barrier;
    for (unsigned bits=mask;bits;bits&=bits-1) {
        hits[__builtin_ctz(bits)]={};
        ++stats.floorPlayers;
    }
    if (!(mask&(mask-1))) {
        const unsigned v=__builtin_ctz(mask);
        floorAt(p[v],0xffff,hits[v]);
    } else {
        ++stats.sharedFloors;
        const auto x=_mm_setr_ps(p[0].x,p[1].x,p[2].x,p[3].x);
        const auto z=_mm_setr_ps(p[0].z,p[1].z,p[2].z,p[3].z);
        auto horizontal=[&](Point lo,Point hi) {
            auto outside=[](__m128 coord,float a,float b) {
                return _mm_or_ps(_mm_cmplt_ps(coord,_mm_set1_ps(a)),_mm_cmpgt_ps(coord,_mm_set1_ps(b)));
            };
            return _mm_or_ps(outside(x,lo.x,hi.x),outside(z,lo.z,hi.z));
        };
        // Slopes require the exact polygon plane at each probe. Only
        // scenery has a vertical search interval bounded by that result.
        walkPlayers(ground,[&](Point lo,Point hi) {
            return mask&~unsigned(_mm_movemask_ps(horizontal(lo,hi)));
        },[&](unsigned room,unsigned i,unsigned v) {
            considerFloor(p[v],0xffff,room,i,hits[v]);
        },stats.floorNodes,stats.sharedFloorNodes);
        const auto bottom=_mm_setr_ps(hits[0].height,hits[1].height,hits[2].height,hits[3].height);
        const auto top=_mm_setr_ps(p[0].y,p[1].y,p[2].y,p[3].y);
        walkPlayers(scenery,[&](Point lo,Point hi) {
            const auto vertical=_mm_or_ps(_mm_cmpgt_ps(bottom,_mm_set1_ps(hi.y)),
                                          _mm_cmplt_ps(top,_mm_set1_ps(lo.y)));
            return mask&~unsigned(_mm_movemask_ps(_mm_or_ps(horizontal(lo,hi),vertical)));
        },[&](unsigned room,unsigned i,unsigned v) {
            considerSolid(p[v],room,i,hits[v]);
        },stats.floorNodes,stats.sharedFloorNodes);
    }
    const uint64_t elapsed=__builtin_ia32_rdtsc()-start;
    stats.floorCycles+=elapsed;
    stats.peakFloorCycles=std::max(stats.peakFloorCycles,elapsed);
}

void Collision::sweepPlayers(const Sweep (&q)[4],Contact (&hits)[4],unsigned mask) const
{
    mask&=15;
    if (!mask) return;
    const auto start=__builtin_ia32_rdtsc();
    auto &stats=playerStats;
    ++stats.ticks;
    for (unsigned bits=mask;bits;bits&=bits-1) {
        const unsigned v=__builtin_ctz(bits);
        hits[v]={};
        hits[v].distanceSquared=q[v].radius*q[v].radius;
        ++stats.players;
    }
    if (!(mask&(mask-1))) {
        const unsigned v=__builtin_ctz(mask);
        sweepWalls(q[v],hits[v]);
        sweepPanels(q[v],hits[v]);
    } else {
        ++stats.sharedTicks;
        // The session supplies four slots, including zeroed inactive ones.
        // Keep exact world bounds per slot so distant players do not turn
        // into a single large box covering the empty space between them.
        const SweepBounds boxes[]={SweepBounds(q[0]),SweepBounds(q[1]),SweepBounds(q[2]),SweepBounds(q[3])};
        auto pack=[&](Point SweepBounds::*end,float Point::*axis) {
            auto value=[&](unsigned v){ return (boxes[v].*end).*axis; };
            return _mm_setr_ps(value(0),value(1),value(2),value(3));
        };
        const auto lx=pack(&SweepBounds::low,&Point::x),hx=pack(&SweepBounds::high,&Point::x);
        const auto ly=pack(&SweepBounds::low,&Point::y),hy=pack(&SweepBounds::high,&Point::y);
        const auto lz=pack(&SweepBounds::low,&Point::z),hz=pack(&SweepBounds::high,&Point::z);
        auto overlap=[&](Point lo,Point hi) {
            auto apart=[](__m128 low,__m128 high,float a,float b) {
                return _mm_or_ps(_mm_cmpgt_ps(low,_mm_set1_ps(b)),_mm_cmplt_ps(high,_mm_set1_ps(a)));
            };
            auto reject=_mm_or_ps(apart(lx,hx,lo.x,hi.x),apart(lz,hz,lo.z,hi.z));
            reject=_mm_or_ps(reject,apart(ly,hy,lo.y,hi.y));
            return mask&~unsigned(_mm_movemask_ps(reject));
        };
        walkPlayers(barriers,overlap,[&](unsigned room,unsigned i,unsigned v) {
            collide(walls[i],room,i,q[v],hits[v]);
        },stats.nodes,stats.sharedNodes);
        walkPlayers(scenery,overlap,[&](unsigned room,unsigned i,unsigned v) {
            ++solidVisits;
            const auto &s=solids[i];
            if (s.active) for (unsigned j=0;j<4;++j)
                collide(s.edge(j),room,0x80000000u|(s.prop*4+j),q[v],hits[v]);
        },stats.nodes,stats.sharedNodes);
        for (unsigned i=0;i<panelCount;++i) {
            ++stats.panelGroups;
            const auto &b=panelBlocks[i/4];
            const unsigned k=i%4;
            const Point low{b.lx[k],b.ly[k],b.lz[k]},high{b.hx[k],b.hy[k],b.hz[k]};
            for (unsigned lanes=overlap(low,high);lanes;lanes&=lanes-1) {
                ++stats.panelHits;
                const unsigned v=__builtin_ctz(lanes);
                sweepPanel(i,q[v],hits[v]);
            }
        }
    }
    const uint64_t elapsed=__builtin_ia32_rdtsc()-start;
    stats.cycles+=elapsed;
    stats.peakCycles=std::max(stats.peakCycles,elapsed);
}

Ground World::groundAt(Point p, uint16_t mask) const
{
    Ground result;
    if (loaded) surfaces.floorAt(p,mask,result);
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
        surfaces.sweepWalls(query,result);
        surfaces.sweepPanels(query,result);
    }
    return result;
}
}
