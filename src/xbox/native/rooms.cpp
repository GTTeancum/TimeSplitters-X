#include "rooms.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <xmmintrin.h>

namespace tsx {
bool Rooms::load(MeshArchive &archive, const char *asset)
{
    MeshLocation loc;
    if (!archive.find(asset, 0, loc) || loc.size < sizeof(Header) || loc.size > 1024*1024) return false;
    std::unique_ptr<uint8_t[]> block(new (std::nothrow) uint8_t[loc.size]);
    if (!block || !archive.read(loc, block.get(), loc.size)) return false;
    return install(block,loc.size);
}

bool Rooms::install(std::unique_ptr<uint8_t[]> &block,unsigned bytes)
{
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
        uint64_t(h->lights)*sizeof(Light) + maskBytes != bytes)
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
    // Four independently sorted room lists followed by their union.
    std::unique_ptr<uint16_t[]> sorted(new (std::nothrow) uint16_t[5*n]);
    std::unique_ptr<RoomState[]> seen(new (std::nothrow) RoomState[n]{});
    std::unique_ptr<Opening[]> windows(new (std::nothrow) Opening[h->portals]);
    if (!stack || !clips || !sorted || !seen || (h->portals && !windows)) return false;
    path.swap(stack);
    visible.swap(clips);
    order.swap(sorted);
    state.swap(seen);
    openings.swap(windows);
    tileStarts.reset();
    tiles=changing=0;
    variableLight=false;
    pulses.reset();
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
    views=activeCount=0;
    visibilityStats={};
    visibilityStats.bytes=n*(sizeof(Step)+4*sizeof(RoomView)+5*sizeof(uint16_t)+sizeof(RoomState))
                          +portals*sizeof(Opening);
    return true;
}

void Rooms::trackLights(Point position, LightPair &pair, unsigned ticks) const
{
    ++lighting.updates;
    auto advance=[&](unsigned i,unsigned source) {
        if (source==~0u) { pair.index[i]=~0u; return; }
        const auto &l=lights[source];
        Point rgb{float(l.red),float(l.green),float(l.blue)};
        auto &center=pair.center[i];
        auto &color=pair.color[i];
        if (pair.index[i]==~0u) {
            center=l.center;
            color=rgb;
        } else {
            auto approach=[](Point &p,Point target) {
                p.x+=.05f*(target.x-p.x);
                p.y+=.05f*(target.y-p.y);
                p.z+=.05f*(target.z-p.z);
            };
            for (unsigned t=0;t<ticks;++t) {
                approach(center,l.center);
                approach(color,rgb);
            }
        }
        pair.index[i]=source;
    };
    // Background sources are immutable for the lifetime of this level.
    // A stationary actor can still be fading between two source pairs.
    if (pair.located && position.x==pair.position.x && position.y==pair.position.y &&
        position.z==pair.position.z) {
        ++lighting.stationary;
        for (unsigned i=0;i<2;++i) advance(i,pair.index[i]);
        return;
    }
    pair.position=position;
    pair.located=true;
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
            pair.index[0]=pair.index[1]=~0u;
            return;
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
    for (unsigned i=0;i<2;++i) {
        pair.distanceSquared[i]=distance[i];
        advance(i,chosen[i]);
    }
}

Matrix Rooms::lightPalette(LightPair &pair) const
{
    ++lighting.palettes;
    Matrix colors{};
    Point direction[2]{};
    const auto position=pair.position;
    for (unsigned i=0;i<2;++i) {
        if (pair.index[i]==~0u) continue;
        const auto center=pair.center[i], color=pair.color[i];
        float x=center.x-position.x, y=center.y-position.y, z=center.z-position.z;
        const float d2=x*x+y*y+z*z;
        if (d2>1e-10f) {
            float inv=1/std::sqrt(d2);
            direction[i]={x*inv,y*inv,z*inv};
        }
        const float d=pair.distanceSquared[i];
        float fade=d<=9 ? 1 : (20-std::sqrt(d))/17;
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
    auto &p = portal[id-1];
    p.flags = (p.flags & ~1u) | unsigned(!open);
    if (p.from>0) state[p.from-1].candidates=0xff;
    if (p.to>0) state[p.to-1].candidates=0xff;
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
}

// Each SSE lane is one player's camera. A portal first encountered by any
// room path produces four independent windows, even for different origins.
struct Rooms::Projection {
    const Camera *cameras;
    unsigned players;
    struct LanePoint { __m128 x,y,z; };
    LanePoint eye;
    __m128 x[4],y[4],w[4],scaleX,scaleY,biasX,biasY;
    Projection(const Camera *source,const RoomCamera *origins,unsigned count)
        : cameras(source),players(count)
    {
        // Fill unused lanes from the first camera without reading past
        // the supplied arrays. Only live lanes participate in traversal.
        auto lanes=[&](auto component) {
            return _mm_setr_ps(component(0),component(count>1 ? 1 : 0),
                               component(count>2 ? 2 : 0),component(count>3 ? 3 : 0));
        };
        eye.x=lanes([&](unsigned i){ return origins[i].eye.x; });
        eye.y=lanes([&](unsigned i){ return origins[i].eye.y; });
        eye.z=lanes([&](unsigned i){ return origins[i].eye.z; });
        for (unsigned r=0;r<4;++r) {
            x[r]=lanes([&](unsigned i){ return source[i].view.projectionView.rows[r].x; });
            y[r]=lanes([&](unsigned i){ return source[i].view.projectionView.rows[r].y; });
            w[r]=lanes([&](unsigned i){ return source[i].view.projectionView.rows[r].w; });
        }
        scaleX=lanes([&](unsigned i){ return source[i].view.scale.x; });
        scaleY=lanes([&](unsigned i){ return source[i].view.scale.y; });
        biasX=lanes([&](unsigned i){ return source[i].view.bias.x; });
        biasY=lanes([&](unsigned i){ return source[i].view.bias.y; });
    }

    void face(Opening &out,Point a,Point n) const
    {
        auto term=[](__m128 eye,float origin,float normal) {
            return _mm_mul_ps(_mm_sub_ps(eye,_mm_set1_ps(origin)),_mm_set1_ps(normal));
        };
        const auto side=_mm_add_ps(_mm_add_ps(term(eye.x,a.x,n.x),term(eye.y,a.y,n.y)),
                                   term(eye.z,a.z,n.z));
        out.forward=uint8_t(_mm_movemask_ps(_mm_cmple_ps(side,_mm_setzero_ps())));
        out.backward=uint8_t(_mm_movemask_ps(_mm_cmpge_ps(side,_mm_setzero_ps())));
        out.faced=true;
    }

    void project(Opening &out,const Point *vertices,unsigned count) const
    {
        auto left=_mm_set1_ps(640.f), top=_mm_set1_ps(480.f);
        auto right=_mm_setzero_ps(), bottom=_mm_setzero_ps();
        unsigned any=0,all=(1u<<players)-1;
        for (unsigned i=0;i<count;++i) {
            const Point p=vertices[i];
            const auto px=_mm_set1_ps(p.x),py=_mm_set1_ps(p.y),pz=_mm_set1_ps(p.z);
            auto dot=[&](const __m128 *column) {
                auto v=_mm_add_ps(_mm_mul_ps(px,column[0]),_mm_mul_ps(py,column[1]));
                return _mm_add_ps(_mm_add_ps(v,_mm_mul_ps(pz,column[2])),column[3]);
            };
            auto depth=dot(w);
            const auto positive=_mm_cmpgt_ps(depth,_mm_setzero_ps());
            const unsigned front=unsigned(_mm_movemask_ps(positive));
            any|=front;
            all&=front;
            // Lanes crossing the eye plane use the entire viewport below.
            // Keep their divisions finite even for a vertex on the eye.
            depth=_mm_or_ps(_mm_and_ps(positive,depth),_mm_andnot_ps(positive,_mm_set1_ps(1.f)));
            const auto sx=_mm_add_ps(_mm_mul_ps(_mm_div_ps(dot(x),depth),scaleX),biasX);
            const auto sy=_mm_add_ps(_mm_mul_ps(_mm_div_ps(dot(y),depth),scaleY),biasY);
            left=_mm_min_ps(left,sx);
            right=_mm_max_ps(right,sx);
            top=_mm_min_ps(top,sy);
            bottom=_mm_max_ps(bottom,sy);
        }
        float loX[4],loY[4],hiX[4],hiY[4];
        _mm_storeu_ps(loX,left);
        _mm_storeu_ps(loY,top);
        _mm_storeu_ps(hiX,right);
        _mm_storeu_ps(hiY,bottom);
        for (unsigned v=0;v<players;++v) {
            const unsigned bit=1u<<v;
            Clip c=cameras[v].viewport;
            if (!(any&bit)) c={};
            else if (all&bit) {
                c.left=int(std::max(float(c.left),loX[v]));
                c.top=int(std::max(float(c.top),loY[v]));
                c.right=int(std::ceil(std::min(float(c.right),hiX[v])));
                c.bottom=int(std::ceil(std::min(float(c.bottom),hiY[v])));
            }
            out.bounds[v]={uint16_t(c.left),uint16_t(c.top),uint16_t(c.right),uint16_t(c.bottom)};
        }
        out.crossing=out.pending=uint8_t(any&~all);
        out.projected=true;
    }

    // At the eye plane a projected edge can run to infinity along one
    // axis while still ruling out most or all of the opposite side.
    // Start with the finite front vertices. A proposed lower bound L
    // holds for the whole polygon if X-L*W >= 0 at every vertex, even
    // behind the eye. Test the four bounds independently in homogeneous
    // space so there is no near-plane cutoff on a doorway.
    Window crossingWindow(unsigned v,const Point *vertices,unsigned count) const
    {
        const auto &view=cameras[v].view;
        const auto *m=view.projectionView.rows;
        const Clip full=cameras[v].viewport;
        float left=full.right+2.f,right=full.left-2.f;
        float top=full.bottom+2.f,bottom=full.top-2.f;
        Point behind[64]; // Rooms::install checks the portal vertex limit.
        unsigned n=0;
        for (unsigned i=0;i<count;++i) {
            const auto p=vertices[i];
            const float w=p.x*m[0].w+p.y*m[1].w+p.z*m[2].w+m[3].w;
            const float x=(p.x*m[0].x+p.y*m[1].x+p.z*m[2].x+m[3].x)*view.scale.x;
            const float y=(p.x*m[0].y+p.y*m[1].y+p.z*m[2].y+m[3].y)*view.scale.y;
            if (w<=0) {
                behind[n++]={x,y,w};
                continue;
            }
            const float sx=x/w+view.bias.x,sy=y/w+view.bias.y;
            left=std::min(left,sx);
            right=std::max(right,sx);
            top=std::min(top,sy);
            bottom=std::max(bottom,sy);
        }
        if (n==count) return {};
        // Expand before testing. A nearly coplanar edge must err on the
        // side of retaining the adjacent room, including at a doorway.
        left=std::max(float(full.left),left-2);
        top=std::max(float(full.top),top-2);
        right=std::min(float(full.right),right+2);
        bottom=std::min(float(full.bottom),bottom+2);
        for (unsigned i=0;i<n;++i) {
            const auto p=behind[i];
            constexpr float tolerance=.05f;
            if (p.x-(left-view.bias.x)*p.z<tolerance) left=full.left;
            if ((right-view.bias.x)*p.z-p.x<tolerance) right=full.right;
            if (p.y-(top-view.bias.y)*p.z<tolerance) top=full.top;
            if ((bottom-view.bias.y)*p.z-p.y<tolerance) bottom=full.bottom;
        }
        return {uint16_t(left),uint16_t(top),uint16_t(std::ceil(right)),uint16_t(std::ceil(bottom))};
    }
};

void Rooms::include(unsigned id,unsigned view,Clip clip,int depth)
{
    auto &s=state[id-1];
    const unsigned bit=1u<<view;
    if (!s.visible) order[4*count+activeCount++]=uint16_t(id);
    if (!(s.visible&bit)) order[view*count+lengths[view]++]=uint16_t(id);
    s.visible|=bit;
    visible[view*count+id-1]={clip,depth};
}

void Rooms::walk(const Projection &projection,unsigned origin,unsigned mask)
{
    ++visibilityStats.roots;
    for (unsigned v=0;v<views;++v)
        if (mask&(1u<<v)) include(origin,v,projection.cameras[v].viewport,0);
    path[0]={origin,0,mask};
    state[origin-1].visiting=uint8_t(mask);
    unsigned depth=1;
    while (depth) {
        auto &step=path[depth-1];
        const Room &r=get(step.room);
        if (step.next==r.links) {
            state[step.room-1].visiting=0;
            --depth;
            continue;
        }
        ++visibilityStats.linkSteps;
        visibilityStats.sharedSteps+=(step.mask&(step.mask-1))!=0;
        const unsigned index=links[r.first+step.next++]-1;
        const auto &p=portal[index];
        const bool forward=p.from==int(step.room);
        const int target=forward ? p.to : p.from;
        if ((p.flags&1) || target<1) continue;
        auto &s=state[target-1];
        unsigned lanes=step.mask&~unsigned(s.visiting);
        if (!lanes) continue;
        auto &window=openings[index];
        if (!window.faced) projection.face(window,points[p.first],p.normal);
        lanes&=(forward ? window.forward : window.backward);
        if (!lanes) continue;
        if (!window.projected) {
            projection.project(window,points+p.first,p.count);
            ++visibilityStats.projections;
        }
        unsigned child=0;
        while (lanes) {
            const unsigned v=__builtin_ctz(lanes),bit=1u<<v;
            lanes&=lanes-1;
            ++visibilityStats.apertureUses;
            const Clip parent=visibility(v,step.room).clip;
            if (window.pending&bit) {
                window.pending&=~bit;
                ++visibilityStats.crossings;
                window.bounds[v]=projection.crossingWindow(v,points+p.first,p.count);
            }
            const Window &w=window.bounds[v];
            Clip c{std::max(parent.left,int(w.left)),std::max(parent.top,int(w.top)),
                   std::min(parent.right,int(w.right)),std::min(parent.bottom,int(w.bottom))};
            if (window.crossing&bit) {
                if (empty(c)) ++visibilityStats.rejected;
                else if (c.left!=parent.left || c.top!=parent.top ||
                         c.right!=parent.right || c.bottom!=parent.bottom) ++visibilityStats.narrowed;
            }
            if (empty(c)) continue;
            int nextDepth=int(depth);
            if (s.visible&bit) {
                const auto &dest=visibility(v,unsigned(target));
                const Clip old=dest.clip;
                c={std::min(old.left,c.left),std::min(old.top,c.top),
                   std::max(old.right,c.right),std::max(old.bottom,c.bottom)};
                if (dest.depth>=nextDepth && old.left==c.left && old.right==c.right &&
                    old.top==c.top && old.bottom==c.bottom) continue;
                nextDepth=std::max(dest.depth,nextDepth);
            }
            include(unsigned(target),v,c,nextDepth);
            child|=bit;
        }
        if (!child) continue;
        // A child only contains cameras that entered every ancestor.
        // Paused lanes resume at the parent's next authored link.
        s.visiting=uint8_t(child);
        path[depth++]={unsigned(target),0,child};
    }
}

bool Rooms::update(const Camera *cameras,const RoomCamera *origins,unsigned players)
{
    views=activeCount=0;
    if (!cameras || !origins || !players || players>4) return false;
    const auto start=__builtin_ia32_rdtsc();
    for (unsigned v=0;v<players;++v) {
        const Clip c=cameras[v].viewport;
        if (!origins[v].room || origins[v].room>count || empty(c) ||
            c.left<0 || c.top<0 || c.right>640 || c.bottom>480) return false;
        lengths[v]=0;
    }
    views=players;
    for (unsigned i=0;i<count;++i) state[i]={0,0,0xff};
    for (unsigned i=0;i<portals;++i) openings[i].faced=openings[i].projected=false;
    const unsigned before=visibilityStats.projections;
    const Projection projection(cameras,origins,players);
    unsigned remaining=(1u<<players)-1;
    while (remaining) {
        const unsigned origin=origins[__builtin_ctz(remaining)].room;
        unsigned mask=0;
        for (unsigned v=0;v<players;++v)
            if (origins[v].room==origin) mask|=1u<<v;
        walk(projection,origin,mask);
        remaining&=~mask;
    }
    for (unsigned v=0;v<views;++v) {
        auto *list=order.get()+v*count;
        std::sort(list,list+lengths[v],[this,v](unsigned a,unsigned b) {
            const int x=visibility(v,a).depth, y=visibility(v,b).depth;
            return x!=y ? x>y : a<b;
        });
    }
    ++visibilityStats.frames;
    visibilityStats.peakProjections=std::max(visibilityStats.peakProjections,
                                             visibilityStats.projections-before);
    visibilityStats.cycles+=__builtin_ia32_rdtsc()-start;
    return true;
}

unsigned Rooms::viewMask(unsigned id) const
{
    return views && id && id<=count ? state[id-1].visible : 0;
}

unsigned Rooms::actorCandidates(unsigned home) const
{
    if (!views || !home || home>count) return 0;
    auto &result=state[home-1].candidates;
    if (result!=0xff) return result;
    unsigned mask=viewMask(home);
    const Room &r=get(home);
    for (unsigned i=0;i<r.links && mask!=(1u<<views)-1;++i) {
        const auto &p=portal[links[r.first+i]-1];
        const int other=p.from==int(home) ? p.to : p.from;
        if (!(p.flags&1) && other>0) mask|=viewMask(unsigned(other));
    }
    result=uint8_t(mask);
    return result;
}

unsigned Rooms::actorWindows(unsigned home,const Bounds &box,unsigned mask,
                             unsigned *owners,Clip *clips) const
{
    unsigned result=0;
    auto include=[&](unsigned id) {
        const unsigned available=viewMask(id)&mask;
        for (unsigned v=0;v<views;++v) {
            const unsigned bit=1u<<v;
            if (!(available&bit)) continue;
            const auto &area=visibility(v,id);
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
