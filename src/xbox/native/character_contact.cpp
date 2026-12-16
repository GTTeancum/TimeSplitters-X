#include "roster.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace tsx {
namespace {
Point transform(const Matrix &m, Point p)
{
    const auto *r = m.rows;
    return {r[0].x*p.x+r[1].x*p.y+r[2].x*p.z+r[3].x,
            r[0].y*p.x+r[1].y*p.y+r[2].y*p.z+r[3].y,
            r[0].z*p.x+r[1].z*p.y+r[2].z*p.z+r[3].z};
}

Point cross(Point a, Point b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
Point difference(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
float dot(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }

float triangle(Point origin, Point delta, Point a, Point b, Point c,float *reach=nullptr)
{
    const Point e = difference(b,a), f = difference(c,a), p = cross(delta,f);
    const float det = dot(e,p);
    if (det==0) return 2;
    const Point offset = difference(origin,a);
    const float inv = 1.f/det, u = dot(offset,p)*inv;
    if (u<0 || u>1) return 2;
    const Point q = cross(offset,e);
    const float v = dot(delta,q)*inv;
    if (v<0 || u+v>1) return 2;
    const float t = dot(f,q)*inv;
    if (reach) *reach=u+v;
    return t>=0 && t<=1 ? t : 2;
}

// The previous and current hand tips form a triangle with the upper body.
// Measure contact along the reach so an intervening surface wins even if
// neither sampled arm segment alone crosses it.
float sweptContact(Point origin,Point delta,Point previous,Point a,Point b,Point c)
{
    const Point tip{origin.x+delta.x,origin.y+delta.y,origin.z+delta.z};
    float best=std::min(triangle(origin,delta,a,b,c),
                        triangle(origin,difference(previous,origin),a,b,c));
    if (triangle(previous,difference(tip,previous),a,b,c)<=1) best=std::min(best,1.f);
    auto edge=[&](Point p,Point q) {
        float reach;
        if (triangle(p,difference(q,p),origin,previous,tip,&reach)<=1)
            best=std::min(best,reach);
    };
    edge(a,b);
    edge(b,c);
    edge(c,a);
    return best;
}

bool overlaps(const PartShape &shape, const Part &part, const Joint *joints,
              Point origin, Point delta, float limit,const Point *previous)
{
    Point lo{FLT_MAX,FLT_MAX,FLT_MAX}, hi{-FLT_MAX,-FLT_MAX,-FLT_MAX};
    for (unsigned i=0; i<3; ++i) {
        const auto &s = shape.slots[i];
        if (!(s.radius>=0)) continue;
        const Point p = transform(joints[part.palette[i]].world,{s.x,s.y,s.z});
        lo.x = std::min(lo.x,p.x-s.radius); hi.x = std::max(hi.x,p.x+s.radius);
        lo.y = std::min(lo.y,p.y-s.radius); hi.y = std::max(hi.y,p.y+s.radius);
        lo.z = std::min(lo.z,p.z-s.radius); hi.z = std::max(hi.z,p.z+s.radius);
    }
    if (previous) {
        auto axis=[](float a,float b,float c,float low,float high) {
            return std::min(a,std::min(b,c))<=high && std::max(a,std::max(b,c))>=low;
        };
        return lo.x<=hi.x && axis(origin.x,origin.x+delta.x,previous->x,lo.x,hi.x) &&
               axis(origin.y,origin.y+delta.y,previous->y,lo.y,hi.y) &&
               axis(origin.z,origin.z+delta.z,previous->z,lo.z,hi.z);
    }
    float start = 0;
    auto clip = [&](float p, float d, float l, float h) {
        if (!d) return p>=l && p<=h;
        const float a = (l-p)/d, b = (h-p)/d;
        start = std::max(start,std::min(a,b));
        limit = std::min(limit,std::max(a,b));
        return start<=limit;
    };
    return lo.x<=hi.x && clip(origin.x,delta.x,lo.x,hi.x) &&
           clip(origin.y,delta.y,lo.y,hi.y) && clip(origin.z,delta.z,lo.z,hi.z);
}
}

const Joint *Roster::contactPose(unsigned slot)
{
    auto &object = actors[slot];
    if (!object.sampled) {
        orient(slot);
        object.sampled = session.game().environment().sample(object.pose,*object.contactMesh);
        if (!object.sampled) { sampleFailed = true; return nullptr; }
        ++actions.samples;
    } else ++actions.reused;
    return object.sampled;
}

static Point posedVertex(const Character &object,unsigned id)
{
    const auto &mesh=*object.contactMesh;
    const auto *v=mesh.vertices(mesh.draws()[0])+44*id;
    Point p;
    float address;
    std::memcpy(&p,v,sizeof p);
    std::memcpy(&address,v+40,4);
    const unsigned joint=mesh.rig()[(unsigned(address)-35)/3].output;
    return transform(object.sampled[joint].world,p);
}

bool Roster::followAttachment(Flight &f)
{
    auto &m=f.attachment;
    const auto &a=actors[m.host];
    if (!a.active || a.respawns!=m.generation || a.model!=m.model || !contactPose(m.host))
        return false;
    const auto p=posedVertex(a,m.vertices[0]);
    const auto q=posedVertex(a,m.vertices[1]);
    const auto r=posedVertex(a,m.vertices[2]);
    const auto w=m.weights;
    f.origin={w.x*p.x+w.y*q.x+w.z*r.x,w.x*p.y+w.y*q.y+w.z*r.y,w.x*p.z+w.y*q.z+w.z*r.z};
    const auto n=cross(difference(q,p),difference(r,p));
    const auto square=dot(n,n);
    if (square>1e-16f) {
        const float scale=m.facing/std::sqrt(square);
        m.normal={n.x*scale,n.y*scale,n.z*scale};
    }
    f.room=a.room;
    return true;
}

float Roster::traceActor(unsigned slot, Point origin, Point delta, unsigned &region,
                         const Point *previous,Point *normal,Flight::Attachment *mount)
{
    auto &object = actors[slot];
    const auto &mesh = *object.contactMesh;
    ++actions.candidates;
    if (!contactPose(slot)) return 2;
    // All materials share the character's vertex pool. A contact query
    // follows the original part order independently of GPU material order.
    Point cache[16];
    uint16_t tags[16];
    std::memset(tags,0xff,sizeof tags);
    auto vertex = [&](unsigned id) {
        const unsigned key=id&15;
        if (tags[key]!=id) {
            cache[key]=posedVertex(object,id);
            tags[key]=uint16_t(id);
        }
        return cache[key];
    };
    float nearest = 2;
    for (unsigned i=0; i<mesh.partCount; ++i) {
        const auto &part = mesh.parts()[i];
        if (!part.count || !overlaps(mesh.shapes()[i],part,object.sampled,origin,delta,
                                     std::min(1.f,nearest),previous)) continue;
        ++actions.parts;
        for (unsigned j=0; j<part.count; ++j) {
            const auto &range=mesh.contacts()[part.first+j];
            const auto &draw=mesh.draws()[range.draw];
            actions.triangles+=range.count/3;
            for (unsigned k=range.first; k<range.first+range.count; k+=3) {
                const Point a = vertex(mesh.index(draw,k)), b = vertex(mesh.index(draw,k+1));
                const Point c=vertex(mesh.index(draw,k+2));
                const float t = previous ? sweptContact(origin,delta,*previous,a,b,c)
                                         : triangle(origin,delta,a,b,c);
                if (!(t<nearest)) continue;
                nearest=t;
                region=part.region;
                if (normal) {
                    const Point n=cross(difference(b,a),difference(c,a));
                    const float scale=(dot(delta,n)>0 ? -1.f : 1.f)/std::sqrt(dot(n,n));
                    *normal={n.x*scale,n.y*scale,n.z*scale};
                    if (mount) {
                        // Retain the hit triangle across animation, even when
                        // its three corners use different skeletal channels.
                        const Point hit{origin.x+t*delta.x,origin.y+t*delta.y,origin.z+t*delta.z};
                        const auto local=difference(hit,a);
                        const float u=dot(cross(local,difference(c,a)),n)/dot(n,n);
                        const float v=dot(cross(difference(b,a),local),n)/dot(n,n);
                        mount->weights={1-u-v,u,v};
                        mount->facing=scale<0 ? -1.f : 1.f;
                        for (unsigned j=0;j<3;++j) mount->vertices[j]=mesh.index(draw,k+j);
                    }
                }
            }
        }
    }
    return nearest;
}

void Roster::swipeZombie(unsigned slot)
{
    auto &z=actors[slot].zombie;
    const auto *pose=contactPose(slot);
    if (!pose) return;
    const auto *rig=actors[slot].contactMesh->rig();
    auto joint=[&](unsigned channel) {
        const auto &p=pose[rig[channel].output].world.rows[3];
        return Point{p.x,p.y,p.z};
    };
    const auto origin=joint(11);
    Point delta=difference(joint(z.clip==527 ? 6 : 10),origin);
    delta={delta.x*1.5f,delta.y*1.5f,delta.z*1.5f};
    const Point tip{origin.x+delta.x,origin.y+delta.y,origin.z+delta.z};
    if (z.tracking) {
        ++stand.sweeps;
        unsigned victim=local,region=0;
        float nearest=2;
        for (unsigned i=0;i<local;++i) {
            if (!actors[i].active) continue;
            unsigned part=0;
            const float t=traceActor(i,origin,delta,part,&z.previous);
            if (t<nearest) { nearest=t; victim=i; region=part; }
        }
        if (victim<local) {
            const Point p=actors[victim].feet;
            if (!session.game().environment().collision().blocked(origin,{p.x,p.y+1,p.z},56) &&
                damage(victim,{slot,.3f,1,region})) {
                z.connected=true;
                ++stand.swipeHits;
            }
        }
    }
    z.previous=tip;
    z.tracking=true;
}
}
