#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cfloat>

namespace tsx {
namespace {
void packActor(ActorPalette &palette,const Mesh &mesh,const Joint *pose,
               const Matrix &lights,Float4 direction,bool dynamic)
{
    palette.call=0;
    palette.shared=false;
    palette.directions=lights;
    if (dynamic) {
        palette.directions.rows[0].z=direction.x;
        palette.directions.rows[1].z=direction.y;
        palette.directions.rows[2].z=direction.z;
    }
    for (unsigned i=0;i<18;++i) {
        const auto *r=pose[mesh.rig()[i].output].world.rows;
        auto *columns=palette.columns+3*i;
        columns[0]={r[0].x,r[1].x,r[2].x,r[3].x};
        columns[1]={r[0].y,r[1].y,r[2].y,r[3].y};
        columns[2]={r[0].z,r[1].z,r[2].z,r[3].z};
    }
}

bool visible(const Camera &camera, const Bounds &bounds)
{
    for (const auto &plane : camera.planes) {
        const float x = plane.x < 0 ? bounds.lower.x : bounds.upper.x;
        const float y = plane.y < 0 ? bounds.lower.y : bounds.upper.y;
        const float z = plane.z < 0 ? bounds.lower.z : bounds.upper.z;
        if (plane.x*x + plane.y*y + plane.z*z + plane.w < 0) return false;
    }
    return true;
}
}

bool Scene::nearestLight(Instance &object, Float4 &direction) const
{
    if (!movingCount || !object.mesh->lighting) return false;
    Float4 anchor=object.motion ? object.motion->base.rows[3] : object.world->rows[3];
    if (object.motion) anchor.y+=1;
    unsigned best=0;
    float burstGain=0;
    unsigned burst=0;
    float minimum=FLT_MAX;
    for (unsigned i=0;i<movingCount;++i) {
        auto p=moving[i].position;
        float x=p.x-anchor.x, y=p.y-anchor.y, z=p.z-anchor.z;
        float d=x*x+y*y+z*z;
        if (moving[i].burst) {
            if (d<=1e-10f) continue;
            float gain=d<=16 ? 1 : 1/(.5f*std::sqrt(d)-1);
            const auto &c=moving[i].color;
            gain*=std::max(c.x,std::max(c.y,c.z));
            if (gain>burstGain) { burstGain=gain; burst=i; }
            continue;
        }
        if (d>=minimum) continue;
        minimum=d;
        direction={x,y,z,0};
        best=i;
    }
    float distance=std::sqrt(minimum);
    float gain=minimum<=1e-10f || minimum==FLT_MAX ? 0 : distance<=3 ? 1 : 1/(distance-2);
    if (burstGain>gain) {
        best=burst;
        auto p=moving[best].position;
        direction={p.x-anchor.x,p.y-anchor.y,p.z-anchor.z,0};
        distance=std::sqrt(direction.x*direction.x+direction.y*direction.y+direction.z*direction.z);
        gain=distance<=4 ? 1 : 1/(.5f*distance-1);
    }
    if (!gain) return false;
    float scale=1/distance;
    direction.x*=scale;
    direction.y*=scale;
    direction.z*=scale;
    auto c=moving[best].color;
    object.lightColors.rows[2]={c.x*gain,c.y*gain,c.z*gain,0};
    return true;
}

bool Scene::prepare(const Camera *views, unsigned count, Instance *instances, unsigned size,
                    Prepared *scratch, Joint *storage, unsigned slots)
{
    if (!views || !count || count > 4 || (size && (!instances || !scratch || !storage))) return false;
    stats = {};
    invalidateState();
    cameras = views;
    cameraCount = count;
    objects = instances;
    objectCount = size;
    ready = scratch;
    poses = storage;
    capacity = slots;
    for (unsigned i = 0; i < size; ++i) ready[i] = {};
    return true;
}

bool Scene::boundActor(unsigned id)
{
    if (id>=objectCount) return false;
    auto &object=objects[id];
    const auto &mesh=*object.mesh;
    if (!object.motion || !object.actorClips || !*mesh.shapeCount() ||
        object.jointCount!=mesh.jointCount) return false;
    if (!object.sampled) {
        if (object.jointCount>capacity-stats.poseJoints) return false;
        object.sampled=poses+stats.poseJoints;
        if (!object.motion->evaluate(mesh,object.sampled,object.jointCount)) return false;
        stats.poseJoints+=object.jointCount;
    }
    // Rigid bone transforms preserve sphere radii. The union also encloses
    // triangles joining different bones, including during clip transitions.
    Bounds box{{FLT_MAX,FLT_MAX,FLT_MAX,1},{-FLT_MAX,-FLT_MAX,-FLT_MAX,1}};
    for (unsigned i=0;i<mesh.partCount;++i) {
        const auto &part=mesh.parts()[i];
        for (unsigned j=0;j<3;++j) {
            const auto &s=mesh.shapes()[i].slots[j];
            if (!(s.radius>=0)) continue;
            const auto *r=object.sampled[part.palette[j]].world.rows;
            auto extend=[&](float a,float b,float c,float t,float &lo,float &hi) {
                const float v=a*s.x+b*s.y+c*s.z+t;
                lo=std::min(lo,v-s.radius);
                hi=std::max(hi,v+s.radius);
            };
            extend(r[0].x,r[1].x,r[2].x,r[3].x,box.lower.x,box.upper.x);
            extend(r[0].y,r[1].y,r[2].y,r[3].y,box.lower.y,box.upper.y);
            extend(r[0].z,r[1].z,r[2].z,r[3].z,box.lower.z,box.upper.z);
        }
    }
    if (box.lower.x>box.upper.x) return false;
    object.bounds=box;
    ++stats.posedBounds;
    return true;
}

bool Scene::include(unsigned id, unsigned views, Animate animate, void *context, unsigned slot)
{
    if (id >= objectCount) return false;
    auto &object = objects[id];
    auto &entry = ready[id];
    unsigned mask = views & object.playerMask & ((1u << cameraCount) - 1u) & ~entry.views;
    for (unsigned i = 0; i < cameraCount; ++i) {
        if ((mask & (1u << i)) && !visible(cameras[i], object.bounds)) {
            ++stats.culled;
            mask &= ~(1u << i);
        }
    }
    if (!mask) return true;
    if (!object.jointCount) {
        if (!object.mesh || object.mesh->jointCount || object.motion || object.world) return false;
        entry.views|=mask;
        ++stats.visibleObjects;
        ++stats.visibleRooms;
        return true;
    }
    if (!entry.pose) {
        if (animate) {
            ++stats.visibleProps;
            if (animate(context,slot)) ++stats.animatedProps;
        }
        if (!object.mesh || (!object.world && !object.motion) || !object.jointCount ||
            (!object.sampled && object.jointCount > capacity - stats.poseJoints) ||
            (object.mesh->lighting && !object.lightDirections)) return false;
        Joint *dst = object.sampled ? object.sampled : poses + stats.poseJoints;
        if (!object.sampled && object.motion &&
            !object.motion->evaluate(*object.mesh,dst,object.jointCount)) return false;
        Float4 direction{};
        const bool dynamic=nearestLight(object,direction);
        if (dynamic) ++stats.dynamicLit;
        if (object.motion) {
            if (!object.actor || !object.lightDirections || !*object.mesh->shapeCount()) return false;
            packActor(*object.actor,*object.mesh,dst,*object.lightDirections,direction,dynamic);
        } else for (unsigned i = 0; i < object.jointCount; ++i) {
            dst[i].world = object.world[i];
            if (!object.lightDirections) dst[i].lightDirections = {};
            else dst[i].lightDirections = object.lightDirections[i];
            if (dynamic) {
                for (unsigned axis=0;axis<3;++axis) {
                    const auto &v=dst[i].world.rows[axis];
                    dst[i].lightDirections.rows[axis].z=v.x*direction.x+v.y*direction.y+v.z*direction.z;
                }
            }
        }
        entry.pose = dst;
        if (!object.sampled) stats.poseJoints += object.jointCount;
        ++stats.visibleObjects;
    }
    const unsigned before = entry.views;
    entry.views |= mask;
    if (!(before & (before - 1)) && (entry.views & (entry.views - 1))) {
        ++stats.sharedPoses;
        if (object.motion) object.actor->shared=true;
    }
    return true;
}

bool Scene::visit(unsigned camera, unsigned id, Clip portal, Visit &out)
{
    if (camera >= cameraCount || id >= objectCount || !(ready[id].views & (1u << camera))) return false;
    if (objects[id].actorClips) portal=objects[id].actorClips[camera];
    const auto &viewport = cameras[camera].viewport;
    const Clip clip{std::max(viewport.left, portal.left), std::max(viewport.top, portal.top),
                    std::min(viewport.right, portal.right), std::min(viewport.bottom, portal.bottom)};
    if (clip.left >= clip.right || clip.top >= clip.bottom) return false;
    ++stats.roomVisits;
    out = {objects + id, ready[id].pose, clip, camera};
    return true;
}

bool Scene::submit(Commands &commands, const Textures &textures, const Pass &pass,
                   const Visit &visit, unsigned part, unsigned batch)
{
    const auto &object = *visit.object;
    const Mesh &mesh = *object.mesh;
    if (part >= mesh.partCount || visit.camera >= cameraCount) return false;
    const Part &p = mesh.parts()[part];
    if (batch >= p.count) return false;
    const Draw &d = mesh.draws()[p.first + batch];
    // Actor world constants survive all rigid unlit and reflection draws.
    const bool actor=d.shader==Shader::Actor;
    if (actor && !object.actor) return false;
    const bool loadActor=actor && currentActor!=object.actor;
    const bool loadRigid=!actor && d.shader!=Shader::Room &&
                                   (currentCamera!=visit.camera || currentPose!=visit.pose ||
                                    currentPart!=&p || currentShader!=d.shader);
    // Reserve for a fresh packet even on reuse. A reserve can rewind PFIFO.
    const unsigned poseWords=loadActor ? Geometry::actorWords+3 : loadRigid ? 148 : 0;
    if (!commands.reserve(30+128+poseWords+1)) return false;
    Commands pending = commands;
    MaterialState state = materials;
    if (currentCamera != visit.camera && !Geometry::setView(pending, cameras[visit.camera].view))
        return false;
    if (!state.bind(pending, textures, d, pass, visit.clip)) return false;
    if (loadActor) {
        auto *start=pending.cursor;
        if (!Geometry::setActor(pending,*object.actor,object.lightColors)) return false;
        if (pending.cursor-start==1) ++stats.paletteReplays;
        else if (object.actor->call) ++stats.palettePackets;
    }
    if (loadRigid &&
        !Geometry::setPose(pending, d.shader, cameras[visit.camera].view, visit.pose, object.jointCount,
                           p, object.lightColors)) return false;
    if (!Geometry::draw(pending, mesh, d)) return false;
    commands = pending;
    if (actor) {
        currentActor=object.actor;
        ++stats.actorDraws;
        if (loadActor) ++stats.paletteLoads;
    } else if (d.shader==Shader::Lit || d.shader==Shader::Skin) currentActor=nullptr;
    currentShader=d.shader;
    currentCamera = visit.camera;
    currentPose = visit.pose;
    currentPart = &p;
    materials = state;
    ++stats.draws;
    stats.residentWords+=d.packetWords();
    stats.triangles += d.indexCount / 3;
    return true;
}
}
