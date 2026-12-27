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

constexpr Point cross(Point a, Point b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
constexpr Point difference(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
constexpr float dot(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }

constexpr float triangle(Point origin, Point delta, Point a, Point b, Point c,float *reach=nullptr)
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
constexpr float sweptContact(Point origin,Point delta,Point previous,Point a,Point b,Point c,Point &point)
{
    const Point tip{origin.x+delta.x,origin.y+delta.y,origin.z+delta.z};
    float best=2;
    auto record=[&](Point p,Point d,float t,float reach) {
        if (reach>=best) return;
        best=reach;
        point={p.x+t*d.x,p.y+t*d.y,p.z+t*d.z};
    };
    const auto old=difference(previous,origin), arc=difference(tip,previous);
    const float now=triangle(origin,delta,a,b,c), before=triangle(origin,old,a,b,c);
    record(origin,delta,now,now);
    record(origin,old,before,before);
    const float across=triangle(previous,arc,a,b,c);
    if (across<=1) record(previous,arc,across,1);
    auto edge=[&](Point p,Point q) {
        float reach;
        const auto d=difference(q,p);
        const float t=triangle(p,d,origin,previous,tip,&reach);
        if (t<=1) record(p,d,t,reach);
    };
    edge(a,b);
    edge(b,c);
    edge(c,a);
    return best;
}

// The target crosses the interior of the sweep. Neither sampled arm
// segment hits it, so the contact cannot be reconstructed along the arm.
static_assert([] {
    Point hit{};
    const Point a{.25f,.25f,-1}, b{.25f,.25f,1}, c{.25f,.5f,1};
    const float t=sweptContact({},{1,0,0},{0,1,0},a,b,c,hit);
    return t==.5f && hit.x==.25f && hit.y==.25f && hit.z==0 &&
           sweptContact({},{1,0,0},{0,-1,0},a,b,c,hit)==2;
}());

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

static Point posedVertex(const Character &object,unsigned reference,const Joint *pose=nullptr)
{
    const auto &mesh=*object.contactMesh;
    const auto *v=reinterpret_cast<const uint8_t *>(&mesh)+mesh.vertexStart+44*(reference&65535u);
    Point p;
    std::memcpy(&p,v,sizeof p);
    return transform((pose ? pose : object.sampled)[reference>>16].world,p);
}

// The renderer owns the frame's joint arena here. Read the same poses
// that were submitted for this camera without allocating gameplay contacts.
bool Roster::actorBlocksGlow(unsigned view,Point eye,Point end)
{
    const auto delta=difference(end,eye);
    const auto &world=session.game().environment();
    auto nearby=session.bodiesNear(eye,end,contactRadius+.001f);
    for (unsigned w=0;w<BodyPool::words;++w) nearby.bits[w]|=fallingTargets.bits[w];
    for (unsigned i=nearby.next();i<count;i=nearby.next()) {
        const auto &a=actors[i];
        if (i==view || !(a.palette.visibleViews&(1u<<view))) continue;
        const auto *pose=world.actorPose(i);
        if (!pose) continue;
        const auto &mesh=*a.contactMesh;
        const auto *ranges=mesh.contacts();
        for (unsigned j=0;j<mesh.partCount;++j) {
            const auto &part=mesh.parts()[j];
            if (!part.count || (a.detached && part.region==2) ||
                !overlaps(mesh.shapes()[j],part,pose,eye,delta,1,nullptr)) continue;
            for (unsigned k=0;k<part.count;++k) {
                const auto &range=ranges[part.first+k];
                const auto *data=range.data(ranges);
                const auto *corners=data+3*range.points;
                Point points[ActorRange::capacity];
                for (unsigned p=0;p<range.points;++p)
                    points[p]=posedVertex(a,ActorRange::reference(data,p),pose);
                for (unsigned t=0;t<range.count;t+=3)
                    if (triangle(eye,delta,points[corners[t]],points[corners[t+1]],
                                 points[corners[t+2]])<1) return true;
            }
        }
    }
    return false;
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
                         const Point *previous,Point *normal,Flight::Attachment *mount,Point *contact)
{
    auto &object = actors[slot];
    const auto &mesh = *object.contactMesh;
    ++actions.candidates;
    if (!contactPose(slot)) return 2;
    // Only intersected parts need posed points. Keep one block on the
    // stack regardless of model size or how many actors share this mesh.
    Point posed[ActorRange::capacity];
    const auto *ranges=mesh.contacts();
    float nearest = 2;
    for (unsigned i=0; i<mesh.partCount; ++i) {
        const auto &part = mesh.parts()[i];
        if (object.detached && part.region==2) continue;
        if (!part.count || !overlaps(mesh.shapes()[i],part,object.sampled,origin,delta,
                                     std::min(1.f,nearest),previous)) continue;
        ++actions.parts;
        for (unsigned j=0; j<part.count; ++j) {
            const auto &range=ranges[part.first+j];
            const auto *data=range.data(ranges);
            const auto *corners=data+3*range.points;
            for (unsigned k=0;k<range.points;++k)
                posed[k]=posedVertex(object,ActorRange::reference(data,k));
            ++actions.contactBlocks;
            actions.contactPoints+=range.points;
            actions.triangles+=range.count/3;
            for (unsigned k=0;k<range.count;k+=3) {
                const Point a=posed[corners[k]],b=posed[corners[k+1]],c=posed[corners[k+2]];
                Point point{};
                const float t = previous ? sweptContact(origin,delta,*previous,a,b,c,point)
                                         : triangle(origin,delta,a,b,c);
                if (!(t<nearest)) continue;
                nearest=t;
                region=part.region;
                if (contact && previous) *contact=point;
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
                        for (unsigned v=0;v<3;++v)
                            mount->vertices[v]=ActorRange::reference(data,corners[k+v]);
                    }
                }
            }
        }
    }
    return nearest;
}

void Roster::swipePlayer(unsigned slot)
{
    const auto &a=actors[slot];
    const auto *pose=contactPose(slot);
    if (!pose) return;
    auto joint=[&](unsigned channel) {
        const auto &p=pose[a.contactMesh->rig()[channel].output].world.rows[3];
        return Point{p.x,p.y,p.z};
    };
    const Point origin=joint(11);
    const auto hand=difference(joint(10),origin);
    const Point delta{hand.x*2.5f,hand.y*2.5f,hand.z*2.5f};
    auto &swing=punches[slot];
    const auto &strike=a.pose.strike;
    const float phase=strike.seconds/strike.clip->duration();
    if (swing.tracking && phase>.2f && phase<.5f) {
        unsigned victim=~0u,region=0;
        auto &game=session.game();
        Point impact{};
        float nearest=2;
        const auto old=difference(swing.previous,origin);
        const float reach=std::sqrt(std::max(dot(delta,delta),dot(old,old)));
        auto nearby=contactCandidates(origin,origin,reach+contactRadius);
        for (unsigned i=nearby.next();i<count;i=nearby.next()) {
            ++actions.bodyCandidates;
            if (i==slot || !actors[i].active) continue;
            unsigned part=0;
            Point point{};
            const float t=traceActor(i,origin,delta,part,&swing.previous,nullptr,nullptr,&point);
            if (t<nearest) { nearest=t; victim=i; region=part; impact=point; }
        }
        for (unsigned i=0;i<game.damageTargets();++i) {
            if (game.targetBroken(i)) continue;
            const float t=game.defenseContact(i,origin,delta);
            if (t>=nearest) continue;
            nearest=t;
            victim=count+i;
            impact={origin.x+t*delta.x,origin.y+t*delta.y,origin.z+t*delta.z};
        }
        if (victim!=~0u && victim!=swing.last &&
            !game.environment().collision().blocked(origin,impact,56)) {
            swing.last=victim;
            for (unsigned i=0;i<flying;++i) {
                auto &f=flights[i];
                if (!ActionRule::attached(f.kind)) continue;
                const auto offset=difference(f.origin,impact);
                if (dot(offset,offset)<=.25f*.25f) f.attachment.triggered=true;
            }
            if (victim>=count) hitBase(victim-count,.4f,slot,1);
            else {
                const bool rear=std::cos((actors[victim].yaw-a.yaw)*.01745329252f)>.5f;
                if (damage(victim,{slot,rear ? .8f : .5f,1,region,false,rear,{},impact,true}))
                    ++actions.punchHits;
            }
        }
    }
    swing.previous={origin.x+delta.x,origin.y+delta.y,origin.z+delta.z};
    swing.tracking=true;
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
        Point contact{};
        float nearest=2;
        for (unsigned i=0;i<local;++i) {
            if (!actors[i].active) continue;
            unsigned part=0;
            Point point{};
            const float t=traceActor(i,origin,delta,part,&z.previous,nullptr,nullptr,&point);
            if (t<nearest) { nearest=t; victim=i; region=part; contact=point; }
        }
        if (victim<local) {
            // Use the swept contact for cover, damage and positional audio.
            if (!session.game().environment().collision().blocked(origin,contact,56) &&
                damage(victim,{slot,.3f,1,region,false,false,{},contact,true})) {
                z.connected=true;
                ++stand.swipeHits;
            }
        }
    }
    z.previous=tip;
    z.tracking=true;
}
}
