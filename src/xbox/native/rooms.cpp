#include "rooms.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
bool Rooms::load(MeshArchive &archive, const char *asset)
{
    MeshLocation loc;
    if (!archive.find(asset, 0, loc) || loc.size < sizeof(Header) || loc.size > 1024*1024) return false;
    std::unique_ptr<uint8_t[]> block(new (std::nothrow) uint8_t[loc.size]);
    if (!block || !archive.read(loc, block.get(), loc.size)) return false;
    auto *h = reinterpret_cast<Header *>(block.get());
    static_assert(sizeof(Header)==48 && sizeof(Light)==28);
    if (std::memcmp(h->magic, "XRG3", 4) || !h->rooms || h->rooms > 4096 || h->lights>300)
        return false;
    const unsigned words=(h->lights+31)/32;
    uint64_t maskBytes=0;
    for (const auto &axis:h->axes) {
        if (bool(axis.count)!=bool(h->lights)) return false;
        maskBytes+=uint64_t(axis.count)*words*4;
    }
    if (sizeof(Header) + uint64_t(h->rooms)*sizeof(Room) + uint64_t(h->links)*4 +
        uint64_t(h->portals)*sizeof(Portal) + uint64_t(h->points)*sizeof(Point) +
        uint64_t(h->lights)*sizeof(Light) + maskBytes != loc.size)
        return false;
    auto *r = reinterpret_cast<Room *>(h+1);
    auto *edge = reinterpret_cast<uint32_t *>(r+h->rooms);
    auto *faces = reinterpret_cast<Portal *>(edge+h->links);
    for (unsigned i = 0; i < h->portals; ++i) {
        const Portal &p = faces[i];
        auto valid = [&](int id) { return id == -1 || (id > 0 && unsigned(id) <= h->rooms); };
        if (!valid(p.from) || !valid(p.to) || p.count < 3 || p.count > 64 ||
            !(p.lower.x<=p.upper.x && p.lower.y<=p.upper.y && p.lower.z<=p.upper.z) ||
            p.first > h->points || p.count > h->points-p.first) return false;
    }
    for (unsigned i = 0; i < h->rooms; ++i) {
        if (r[i].first > h->links || r[i].links > h->links-r[i].first) return false;
        for (unsigned j = 0; j < r[i].links; ++j) {
            unsigned id = edge[r[i].first+j];
            if (!id || id > h->portals) return false;
            const Portal &p = faces[id-1];
            if (p.from != int(i+1) && p.to != int(i+1)) return false;
        }
    }
    const unsigned n = h->rooms;
    std::unique_ptr<Step[]> stack(new (std::nothrow) Step[n]);
    std::unique_ptr<RoomView[]> clips(new (std::nothrow) RoomView[4*n]);
    std::unique_ptr<unsigned[]> sorted(new (std::nothrow) unsigned[4*n]);
    std::unique_ptr<uint8_t[]> seen(new (std::nothrow) uint8_t[n]{});
    if (!stack || !clips || !sorted || !seen) return false;
    path.swap(stack);
    visible.swap(clips);
    order.swap(sorted);
    visiting.swap(seen);
    storage.swap(block);
    room = r;
    links = edge;
    portal = faces;
    points = reinterpret_cast<const Point *>(faces+h->portals);
    lights = reinterpret_cast<const Light *>(points+h->points);
    lightCount = h->lights;
    lightWords=words;
    axes=h->axes;
    auto *rows=reinterpret_cast<const uint32_t *>(lights+lightCount);
    for (unsigned axis=0;axis<3;++axis) {
        masks[axis]=rows;
        rows+=axes[axis].count*words;
    }
    lighting={};
    lighting.indexBytes=sizeof(h->axes)+unsigned(maskBytes);
    count = n;
    portals = h->portals;
    views = 0;
    return true;
}

Matrix Rooms::illuminate(Point position, LightPair &pair, unsigned ticks) const
{
    // The two nearest eligible background sources share a palette across
    // every camera. Keep source identity stable when distances cross.
    float distance[2]{400,400};
    unsigned chosen[2]{~0u,~0u};
    ++lighting.queries;
    const float coords[]={position.x,position.y,position.z};
    const uint32_t *rows[3];
    unsigned candidates=0;
    for (unsigned axis=0;axis<3;++axis) {
        const auto cell=unsigned(int(std::floor(coords[axis]*.25f)))-unsigned(axes[axis].first);
        if (cell>=axes[axis].count) {
            ++lighting.empty;
            pair={};
            pair.directions.rows[3].w=1;
            return {};
        }
        rows[axis]=masks[axis]+cell*lightWords;
    }
    // Intersect all three strips. Pop low bits first to retain original
    // source priority for coincident or equally distant lights.
    for (unsigned word=0;word<lightWords;++word) {
        uint32_t bits=rows[0][word]&rows[1][word]&rows[2][word];
        while (bits) {
            const unsigned i=word*32+__builtin_ctz(bits);
            if (i>=lightCount) break;
            bits&=bits-1;
            ++candidates;
            const auto &l=lights[i];
            const float x=position.x-l.center.x, y=position.y-l.center.y, z=position.z-l.center.z;
            const float d=x*x+y*y+z*z;
            if (d>=distance[1] || (l.directional && x*l.normal.x+y*l.normal.y+z*l.normal.z<=0)) continue;
            unsigned slot=1;
            if (d<distance[0]) {
                distance[1]=distance[0];
                chosen[1]=chosen[0];
                slot=0;
            }
            distance[slot]=d;
            chosen[slot]=i;
        }
    }
    lighting.candidates+=candidates;
    lighting.peak=std::max(lighting.peak,candidates);
    lighting.empty+=!candidates;
    if ((chosen[0]!=~0u && chosen[0]==pair.index[1]) ||
        (chosen[1]!=~0u && chosen[1]==pair.index[0])) {
        std::swap(chosen[0],chosen[1]);
        std::swap(distance[0],distance[1]);
    }
    Matrix colors{};
    Point direction[2]{};
    for (unsigned i=0;i<2;++i) {
        if (chosen[i]==~0u) { pair.index[i]=~0u; continue; }
        const auto &l=lights[chosen[i]];
        Point rgb{float(l.red),float(l.green),float(l.blue)};
        auto &center=pair.center[i];
        auto &color=pair.color[i];
        if (pair.index[i]==~0u) {
            center=l.center;
            color=rgb;
        } else {
            for (unsigned t=0;t<ticks;++t) {
                auto approach=[](Point &p,Point target) {
                    p.x+=.05f*(target.x-p.x);
                    p.y+=.05f*(target.y-p.y);
                    p.z+=.05f*(target.z-p.z);
                };
                approach(center,l.center);
                approach(color,rgb);
            }
        }
        pair.index[i]=chosen[i];
        float x=center.x-position.x, y=center.y-position.y, z=center.z-position.z;
        const float d2=x*x+y*y+z*z;
        if (d2>1e-10f) {
            float inv=1/std::sqrt(d2);
            direction[i]={x*inv,y*inv,z*inv};
        }
        float fade=distance[i]<=9 ? 1 : (20-std::sqrt(distance[i]))/17;
        float scale=fade*(255.f/65536.f);
        colors.rows[i]={color.x*scale,color.y*scale,color.z*scale,0};
    }
    auto a=direction[0], b=direction[1];
    pair.directions={{{a.x,b.x,0,0},{a.y,b.y,0,0},{a.z,b.z,0,0},{0,0,0,1}}};
    return colors;
}

bool Rooms::connect(unsigned a, unsigned b, bool open)
{
    if (!a || !b || a>count || b>count) return false;
    const Room &r=get(a);
    for (unsigned i=0;i<r.links;++i) {
        unsigned id=links[r.first+i];
        const auto &p=portal[id-1];
        if (p.from==int(b) || p.to==int(b)) return setOpen(id,open);
    }
    return false;
}

bool Rooms::setOpen(unsigned id, bool open)
{
    if (!id || id > portals) return false;
    auto &flags = portal[id-1].flags;
    flags = (flags & ~1u) | unsigned(!open);
    return true;
}

namespace {
Point difference(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
float scalar(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Point cross(Point a, Point b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}

bool contains(const Point *vertices, unsigned count, Point p)
{
    Point last = difference(vertices[count-1],p), previous{};
    for (unsigned i=0; i<count; ++i) {
        const Point next = difference(vertices[i],p);
        const Point axis = cross(last,next);
        if (i && scalar(previous,axis)<0) return false;
        previous = axis;
        last = next;
    }
    return true;
}
}

unsigned Rooms::follow(unsigned start, Point origin, Point delta) const
{
    if (!start || start>count) return 0;
    unsigned current = start, previous = 0;
    // Movement follows the authored link order. Door visibility is separate
    // from physical collision with its moving surface.
    for (unsigned hop=0; hop<count; ++hop) {
        const Room &r = room[current-1];
        unsigned next = current;
        for (unsigned j=0; j<r.links; ++j) {
            const Portal &p = portal[links[r.first+j]-1];
            const bool forward = p.from==int(current);
            const int target = forward ? p.to : p.from;
            if (target<=0 || unsigned(target)==previous) continue;
            const float side = scalar(difference(origin,points[p.first]),p.normal);
            if (forward ? side>0 : side<0) continue;
            const float denominator = scalar(delta,p.normal);
            if (!denominator) continue;
            const float t = -side/denominator;
            if (!(t>0 && t<=1)) continue;
            Point hit{origin.x+t*delta.x,origin.y+t*delta.y,origin.z+t*delta.z};
            if (!contains(points+p.first,p.count,hit)) continue;
            next = unsigned(target);
            break;
        }
        if (next==current) break;
        previous = current;
        current = next;
    }
    return current;
}

namespace {
bool empty(Clip c) { return c.left >= c.right || c.top >= c.bottom; }
Clip aperture(const Camera &camera, Clip parent, const Point *vertices, unsigned count)
{
    const auto &v = camera.view;
    const auto *m = v.projectionView.rows;
    float left = parent.right, right = parent.left, top = parent.bottom, bottom = parent.top;
    unsigned behind = 0;
    for (unsigned i = 0; i < count; ++i) {
        const Point p = vertices[i];
        float w = p.x*m[0].w + p.y*m[1].w + p.z*m[2].w + m[3].w;
        if (w <= 0) { ++behind; continue; }
        float x = (p.x*m[0].x + p.y*m[1].x + p.z*m[2].x + m[3].x) / w * v.scale.x + v.bias.x;
        float y = (p.x*m[0].y + p.y*m[1].y + p.z*m[2].y + m[3].y) / w * v.scale.y + v.bias.y;
        left = std::min(left,x);
        right = std::max(right,x);
        top = std::min(top,y);
        bottom = std::max(bottom,y);
    }
    // An edge crossing the eye plane cannot be bounded by projected
    // endpoints. Retain the parent clip and let hardware clip its triangles.
    if (behind) return behind == count ? Clip{} : parent;
    return {int(std::floor(std::max(float(parent.left),left))),
            int(std::floor(std::max(float(parent.top),top))),
            int(std::ceil(std::min(float(parent.right),right))),
            int(std::ceil(std::min(float(parent.bottom),bottom)))};
}
}

void Rooms::walk(const Camera &camera, RoomCamera origin, RoomView *results, unsigned *sorted, unsigned &n)
{
    for (unsigned i = 0; i < count; ++i) results[i] = {{}, -1};
    results[origin.room-1] = {camera.viewport, 0};
    path[0] = {origin.room, 0};
    visiting[origin.room-1] = 1;
    unsigned depth = 1;
    while (depth) {
        auto &step = path[depth-1];
        const Room &r = room[step.room-1];
        if (step.next == r.links) {
            visiting[step.room-1] = 0;
            --depth;
            continue;
        }
        const Portal &p = portal[links[r.first + step.next++]-1];
        const bool forward = p.from == int(step.room);
        const int target = forward ? p.to : p.from;
        if ((p.flags & 1) || target < 1 || visiting[target-1]) continue;
        const Point a = points[p.first];
        const float side = (origin.eye.x-a.x)*p.normal.x + (origin.eye.y-a.y)*p.normal.y +
                           (origin.eye.z-a.z)*p.normal.z;
        if (forward ? side > 0 : side < 0) continue;
        Clip c = aperture(camera, results[step.room-1].clip, points+p.first, p.count);
        if (empty(c)) continue;
        RoomView &dest = results[target-1];
        if (dest.depth >= 0) {
            const Clip old = dest.clip;
            c = {std::min(old.left,c.left), std::min(old.top,c.top),
                 std::max(old.right,c.right), std::max(old.bottom,c.bottom)};
            if (dest.depth >= int(depth) && old.left == c.left && old.right == c.right &&
                old.top == c.top && old.bottom == c.bottom) continue;
        }
        dest = {c, std::max(int(depth), dest.depth)};
        visiting[target-1] = 1;
        path[depth++] = {unsigned(target), 0};
    }
    n = 0;
    for (unsigned i = 0; i < count; ++i)
        if (results[i].depth >= 0) sorted[n++] = i+1;
    std::sort(sorted, sorted+n, [results](unsigned a, unsigned b) {
        const int x = results[a-1].depth, y = results[b-1].depth;
        return x != y ? x > y : a < b;
    });
}

bool Rooms::update(const Camera *cameras, const RoomCamera *origins, unsigned players)
{
    views = 0;
    if (!cameras || !origins || !players || players > 4) return false;
    for (unsigned i = 0; i < players; ++i) {
        if (!origins[i].room || origins[i].room > count || empty(cameras[i].viewport)) return false;
        walk(cameras[i], origins[i], visible.get()+i*count, order.get()+i*count, lengths[i]);
    }
    views = players;
    return true;
}
unsigned Rooms::viewMask(unsigned id) const
{
    if (!id || id > count) return 0;
    unsigned mask = 0;
    for (unsigned i = 0; i < views; ++i)
        if (visibility(i,id).depth >= 0) mask |= 1u << i;
    return mask;
}

unsigned Rooms::actorCandidates(unsigned home) const
{
    if (!home || home>count) return 0;
    unsigned mask=viewMask(home);
    const Room &r=get(home);
    for (unsigned i=0;i<r.links && mask!=(1u<<views)-1;++i) {
        const auto &p=portal[links[r.first+i]-1];
        const int other=p.from==int(home) ? p.to : p.from;
        if (!(p.flags&1) && other>0) mask|=viewMask(unsigned(other));
    }
    return mask;
}

unsigned Rooms::actorWindows(unsigned home,const Bounds &box,unsigned mask,
                             unsigned *owners,Clip *clips) const
{
    unsigned result=0;
    auto include=[&](unsigned id) {
        for (unsigned v=0;v<views;++v) {
            const unsigned bit=1u<<v;
            if (!(mask&bit)) continue;
            const auto &area=visibility(v,id);
            if (area.depth<0) continue;
            const Clip c=area.clip;
            if (!(result&bit)) {
                result|=bit;
                owners[v]=id;
                clips[v]=c;
                continue;
            }
            // Use the nearer room's draw order and the same conservative
            // aperture union used when several portals lead into one room.
            if (area.depth<visibility(v,owners[v]).depth) owners[v]=id;
            Clip &a=clips[v];
            a={std::min(a.left,c.left),std::min(a.top,c.top),
               std::max(a.right,c.right),std::max(a.bottom,c.bottom)};
        }
    };
    include(home);
    const auto &a=box.lower, &b=box.upper;
    const Point center{(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};
    const Room &r=get(home);
    for (unsigned i=0;i<r.links;++i) {
        const auto &p=portal[links[r.first+i]-1];
        const int other=p.from==int(home) ? p.to : p.from;
        if (other<=0 || (p.flags&1) || !(viewMask(unsigned(other))&mask)) continue;
        const auto &n=p.normal;
        const Point *v=points+p.first;
        const float radius=std::fabs(n.x)*(b.x-a.x)+std::fabs(n.y)*(b.y-a.y)+
                           std::fabs(n.z)*(b.z-a.z);
        if (2*std::fabs(scalar(difference(center,v[0]),n))>radius) continue;
        const Point &lo=p.lower, &hi=p.upper;
        if (a.x>hi.x || b.x<lo.x || a.y>hi.y || b.y<lo.y || a.z>hi.z || b.z<lo.z) continue;
        include(unsigned(other));
    }
    return result;
}
}
