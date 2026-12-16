#include "roster.h"
#include <algorithm>
#include <cfloat>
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

float triangle(Point origin, Point delta, Point a, Point b, Point c)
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
    return t>=0 && t<=1 ? t : 2;
}

bool overlaps(const PartShape &shape, const Part &part, const Joint *joints,
              Point origin, Point delta, float limit)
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

float Roster::traceActor(unsigned slot, Point origin, Point delta, unsigned &region)
{
    auto &object = objects[slot].object;
    const auto &mesh = *object.mesh;
    ++actions.candidates;
    if (!object.sampled) {
        object.sampled = session.game().environment().sample(*object.motion,mesh);
        if (!object.sampled) { sampleFailed = true; return 2; }
        ++actions.samples;
    } else ++actions.reused;
    float nearest = 2;
    for (unsigned i=0; i<mesh.partCount; ++i) {
        const auto &part = mesh.parts()[i];
        if (!part.count || !overlaps(mesh.shapes()[i],part,object.sampled,origin,delta,
                                     std::min(1.f,nearest))) continue;
        ++actions.parts;
        for (unsigned j=0; j<part.count; ++j) {
            const auto &draw = mesh.draws()[part.first+j];
            const auto *indices = mesh.indices(draw);
            const auto *data = mesh.vertices(draw);
            // Adjacent triangles commonly share two indices. Only materialize
            // the positions touched by the current segment and candidate part.
            Point cache[16];
            uint16_t tags[16];
            std::memset(tags,0xff,sizeof tags);
            auto vertex = [&](unsigned id) {
                const unsigned key = id&15;
                if (tags[key]!=id) {
                    const auto *v = data+id*draw.stride();
                    Point p;
                    std::memcpy(&p,v,sizeof p);
                    unsigned joint=part.palette[0];
                    if (draw.shader==Shader::Actor) {
                        float address;
                        std::memcpy(&address,v+40,4);
                        joint=mesh.rig()[(unsigned(address)-35)/3].output;
                    }
                    cache[key] = transform(object.sampled[joint].world,p);
                    tags[key] = uint16_t(id);
                }
                return cache[key];
            };
            actions.triangles += draw.indexCount/3;
            for (unsigned k=0; k<draw.indexCount; k+=3) {
                const Point a = vertex(indices[k]), b = vertex(indices[k+1]);
                const float t = triangle(origin,delta,a,b,vertex(indices[k+2]));
                if (t<nearest) { nearest=t; region=part.region; }
            }
        }
    }
    return nearest;
}
}
