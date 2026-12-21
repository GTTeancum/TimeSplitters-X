#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <xmmintrin.h>

namespace tsx {
void packActor(ActorPalette &palette,const Mesh &mesh,const Joint *pose,
               const Matrix &lights,Float4 direction,bool dynamic)
{
    palette.packet={};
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

namespace {
// calMatrices applies scale after evaluating the skeleton. Modify only
// the palette basis, keeping the joint origin, weapon sockets and motion.
float headScale(unsigned bits)
{
    const float size=bits&1 ? 2.f : bits&2 ? .5f : 1.f;
    return bits&0x2000 ? .01f*size : size;
}
void applyAppearance(ActorPalette &palette,unsigned bits)
{
    auto scale=[&](unsigned index,float size) {
        for (unsigned i=0;i<3;++i) {
            auto &v=palette.columns[3*index+i];
            v.x*=size;
            v.y*=size;
            v.z*=size;
        }
    };
    if (bits&0x2003) scale(11,headScale(bits));
    if (bits&4) { scale(6,2); scale(10,2); }
}
// The authored hand socket rotates local X onto Z, reverses Y and
// rotates Z onto X. Both hands use the same axes with opposite Z offsets.
void placeCarried(Instance &body,Bounds &bounds)
{
    auto &item=*body.carried;
    for (unsigned i=0;i<item.count;++i) {
        const auto &b=item.mesh[i]->bounds();
        auto &pose=item.hands[i];
        pose.packet={};
        const auto &hand=body.sampled[body.mesh->rig()[(i+item.first) ? 6 : 10].output].world.rows;
        auto &r=pose.root.world.rows;
        const bool bag=item.bag && i+1==item.count;
        if (bag) {
            // propAttachUpdate type 0x40, ZXY rotation (X=90, Y=-74).
            constexpr float c=.27580516f,s=-.96121356f;
            auto rotated=[&](float x,float z) {
                return Float4{x*hand[0].x+z*hand[2].x,x*hand[0].y+z*hand[2].y,
                              x*hand[0].z+z*hand[2].z,0};
            };
            r[0]=rotated(c,-s);
            r[1]=rotated(s,c);
            r[2]={-hand[1].x,-hand[1].y,-hand[1].z,0};
        } else {
            r[0]=hand[2];
            r[1]={-hand[1].x,-hand[1].y,-hand[1].z,0};
            r[2]=hand[0];
        }
        const float side=(i+item.first) ? -.00251f : .00251f;
        auto origin=[&](float x,float y,float z,float w) {
            return bag ? w+.148f*x-.02415f*y-.026f*z : w+.115f*x-.0431f*y+side*z;
        };
        r[3]={origin(hand[0].x,hand[1].x,hand[2].x,hand[3].x),
              origin(hand[0].y,hand[1].y,hand[2].y,hand[3].y),
              origin(hand[0].z,hand[1].z,hand[2].z,hand[3].z),1};
        auto extend=[&](float x,float y,float z,float t,float &lo,float &hi) {
            lo=std::min(lo,t+std::min(x*b.minX,x*b.maxX)+std::min(y*b.minY,y*b.maxY)+
                        std::min(z*b.minZ,z*b.maxZ));
            hi=std::max(hi,t+std::max(x*b.minX,x*b.maxX)+std::max(y*b.minY,y*b.maxY)+
                        std::max(z*b.minZ,z*b.maxZ));
        };
        extend(r[0].x,r[1].x,r[2].x,r[3].x,bounds.lower.x,bounds.upper.x);
        extend(r[0].y,r[1].y,r[2].y,r[3].y,bounds.lower.y,bounds.upper.y);
        extend(r[0].z,r[1].z,r[2].z,r[3].z,bounds.lower.z,bounds.upper.z);
    }
}

// Horizontal root travel has already been applied by simulation. Character
// bases are yaw plus translation, so only vertical root displacement remains.
bool envelope(const MotionPose &pose,const Mesh &mesh,Bounds &box)
{
    if (!pose.consumeTravel || !(pose.blend>=0 && pose.blend<=1)) return false;
    float lo=FLT_MAX,hi=-FLT_MAX,reach=0;
    auto add=[&](const MotionLayer &layer) {
        if (!layer.clip || layer.clip->bones<18 || !(layer.scale>0)) return false;
        lo=std::min(lo,layer.clip->rootLow*layer.scale);
        hi=std::max(hi,layer.clip->rootHigh*layer.scale);
        reach=std::max(reach,layer.clip->reach*layer.scale);
        return true;
    };
    if (!add(pose.current) || (pose.blend>0 && !add(pose.incoming))) return false;
    // Endpoints bound linear translation blends even during a crossfade.
    // Allow for float rounding across the parent transforms and yaw.
    const auto &p=pose.base.rows[3];
    const float r=(reach+*mesh.shapeReach())*1.001f+.001f;
    box={{p.x-r,p.y+lo-r,p.z-r,1},{p.x+r,p.y+hi+r,p.z+r,1}};
    return true;
}
}

unsigned Scene::visibleViews(const Bounds &box,unsigned mask)
{
    if (!mask) return 0;
    if (!(mask&(mask-1))) {
        for (const auto &plane:cameras[__builtin_ctz(mask)].planes) {
            const float x=plane.x<0 ? box.lower.x : box.upper.x;
            const float y=plane.y<0 ? box.lower.y : box.upper.y;
            const float z=plane.z<0 ? box.lower.z : box.upper.z;
            if (plane.x*x+plane.y*y+plane.z*z+plane.w<0) return 0;
        }
        return mask;
    }
    ++stats.viewGroups;
    const auto zero=_mm_setzero_ps();
    auto support=[&](const float *axis,float low,float high) {
        const auto a=_mm_loadu_ps(axis);
        const auto negative=_mm_cmplt_ps(a,zero);
        return _mm_mul_ps(a,_mm_or_ps(_mm_and_ps(negative,_mm_set1_ps(low)),
                                     _mm_andnot_ps(negative,_mm_set1_ps(high))));
    };
    for (const auto &plane:frustum) {
        const auto x=support(plane.x,box.lower.x,box.upper.x);
        const auto y=support(plane.y,box.lower.y,box.upper.y);
        const auto z=support(plane.z,box.lower.z,box.upper.z);
        const auto distance=_mm_add_ps(_mm_add_ps(_mm_add_ps(x,y),z),_mm_loadu_ps(plane.w));
        mask&=~unsigned(_mm_movemask_ps(_mm_cmplt_ps(distance,zero)));
        if (!mask) break;
    }
    return mask;
}

unsigned Scene::selectRoom(const Mesh &mesh,MeshLayer &layer,const Clip *clips,unsigned views)
{
    if (!layer.whole.count) return 0;
    if (!layer.boundaries) return views;
    // In homogeneous coordinates each portal edge is a plane. Expand
    // by two pixels for raster rounding and leave near/far clipping to
    // NV2A. One SIMD lane per camera, including disjoint split screens.
    PlaneGroup edges[4]{};
    for (unsigned m=views;m;m&=m-1) {
        const unsigned v=__builtin_ctz(m);
        const auto &view=cameras[v].view;
        const auto c=clips[v];
        const float offset[]={view.bias.x-c.left+2,c.right-view.bias.x+2,
                              view.bias.y-c.top+2,c.bottom-view.bias.y+2};
        for (unsigned i=0;i<4;++i) {
            const float scale=(i<2 ? view.scale.x : view.scale.y)*(i&1 ? -1.f : 1.f);
            auto coefficient=[&](const Float4 &r) {
                return scale*(i<2 ? r.x : r.y)+offset[i]*r.w;
            };
            const auto *rows=view.projectionView.rows;
            edges[i].x[v]=coefficient(rows[0]);
            edges[i].y[v]=coefficient(rows[1]);
            edges[i].z[v]=coefficient(rows[2]);
            edges[i].w[v]=coefficient(rows[3]);
        }
    }
    const auto *boxes=mesh.roomBoxes();
    const unsigned limit=mesh.partCount-1;
    auto *head=layer.boundaries[limit].next;
    for (unsigned v=0;v<4;++v) head[v]=uint16_t(limit);
    unsigned following=0,visible=0;
    constexpr unsigned population[]={0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
    // Visit intervals back to front. A whole subtree can contribute a
    // single transition for each camera, even with different view masks.
    auto emit=[&](unsigned first,unsigned stop,unsigned keep) {
        visible|=keep;
        stats.sectionViews+=population[keep]*(stop-first);
        auto &after=layer.boundaries[stop];
        const unsigned skipped=population[views&~keep];
        stats.skippedSections+=skipped*(stop-first);
        stats.skippedTriangles+=skipped*(after.triangles-layer.boundaries[first].triangles);
        for (unsigned m=stop==limit ? 0 : (keep^following);m;m&=m-1) {
            const unsigned v=__builtin_ctz(m);
            after.next[v]=head[v];
            head[v]=uint16_t(stop);
        }
        following=keep;
    };
    const RoomTree tree(limit);
    struct Cursor { unsigned first,stop,partial,inside; };
    Cursor stack[6];
    unsigned level=tree.top;
    stack[level]={0,tree.levels[level].count,views,0};
    for (;;) {
        auto &cursor=stack[level];
        if (cursor.stop==cursor.first) {
            if (level==tree.top) break;
            ++level;
            continue;
        }
        const unsigned i=--cursor.stop;
        const auto &box=boxes[tree.levels[level].offset+i];
        unsigned keep=cursor.partial,inside=keep;
        // The far support point rejects the box. On internal nodes the
        // opposite point proves containment for the entire descendant set.
        for (const auto &plane:edges) {
            auto support=[level](const float *axis,float lo,float hi,__m128 &nearPoint) {
                const auto a=_mm_loadu_ps(axis);
                const auto l=_mm_mul_ps(a,_mm_set1_ps(lo)),h=_mm_mul_ps(a,_mm_set1_ps(hi));
                if (level) nearPoint=_mm_min_ps(l,h);
                return _mm_max_ps(l,h);
            };
            __m128 nx,ny,nz;
            const auto x=support(plane.x,box.minX,box.maxX,nx);
            const auto y=support(plane.y,box.minY,box.maxY,ny);
            const auto z=support(plane.z,box.minZ,box.maxZ,nz);
            auto outside=[&](__m128 a,__m128 b,__m128 c) {
                const auto d=_mm_add_ps(_mm_add_ps(a,b),_mm_add_ps(c,_mm_loadu_ps(plane.w)));
                return unsigned(_mm_movemask_ps(_mm_cmplt_ps(d,_mm_setzero_ps())));
            };
            keep&=~outside(x,y,z);
            if (!keep) break;
            if (level) inside&=~outside(nx,ny,nz);
        }
        if (!level) {
            ++stats.roomSections;
            emit(i,i+1,cursor.inside|keep);
            continue;
        }
        ++stats.roomBranches;
        inside&=keep;
        if (keep==inside) {
            const unsigned span=1u<<(3*level);
            const unsigned first=i*span,stop=std::min(limit,first+span);
            stats.resolvedSections+=stop-first;
            emit(first,stop,cursor.inside|inside);
            continue;
        }
        --level;
        stack[level]={i*8,std::min(tree.levels[level].count,i*8+8),
                      keep&~inside,cursor.inside|inside};
    }
    for (;following;following&=following-1) {
        const unsigned v=__builtin_ctz(following);
        layer.boundaries[0].next[v]=head[v];
        head[v]=0;
    }
    return visible;
}

bool Scene::nearestLight(Instance &object, Float4 &direction) const
{
    if (!movingCount || !object.mesh->lighting) return false;
    Float4 anchor=object.motion ? object.motion->base.rows[3] : object.rigid->root.world.rows[3];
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
    if (count>1) for (unsigned i=0;i<6;++i) {
        auto load=[&](unsigned v) { return _mm_loadu_ps(&views[v<count ? v : 0].planes[i].x); };
        auto a=load(0),b=load(1),c=load(2),d=load(3);
        _MM_TRANSPOSE4_PS(a,b,c,d);
        _mm_storeu_ps(frustum[i].x,a);
        _mm_storeu_ps(frustum[i].y,b);
        _mm_storeu_ps(frustum[i].z,c);
        _mm_storeu_ps(frustum[i].w,d);
    }
    objects = instances;
    objectCount = size;
    ready = scratch;
    poses = storage;
    capacity = slots;
    // World initializes only active rooms, dynamic placements and props
    // surviving the shared spatial query. Inactive slots stay untouched.
    return true;
}

bool Scene::boundDynamic(unsigned id,unsigned &views)
{
    if (id>=objectCount) return false;
    auto &object=objects[id];
    const auto &mesh=*object.mesh;
    if (object.rigid) {
        if (object.motion || !object.actorClips) return false;
        const unsigned visible=visibleViews(object.bounds,views);
        for (unsigned lost=views&~visible;lost;lost&=lost-1) ++stats.culled;
        views=visible;
        return true;
    }
    if (!object.motion || !object.actorClips || !*mesh.shapeCount() ||
        (object.carried && (!object.carried->mesh[0] || object.carried->count>2 ||
         (object.carried->count==2 && !object.carried->mesh[1]))) ||
        object.jointCount!=mesh.jointCount) return false;
    if (!object.sampled) {
        Bounds coarse;
        if (!object.appearance && envelope(*object.motion,mesh,coarse)) {
            if (object.carried) {
                float reach=0;
                for (unsigned i=0;i<object.carried->count;++i) {
                    const auto &b=object.carried->mesh[i]->bounds();
                    const float socket=object.carried->bag ? .16f : .13f;
                    reach=std::max(reach,socket+std::max(std::abs(b.minX),std::abs(b.maxX))+
                        std::max(std::abs(b.minY),std::abs(b.maxY))+std::max(std::abs(b.minZ),std::abs(b.maxZ)));
                }
                coarse.lower.x-=reach; coarse.lower.y-=reach; coarse.lower.z-=reach;
                coarse.upper.x+=reach; coarse.upper.y+=reach; coarse.upper.z+=reach;
            }
            ++stats.poseChecks;
            views=visibleViews(coarse,views);
            if (!views) {
                ++stats.posesSkipped;
                return true;
            }
        }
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
            const auto joint=part.palette[j];
            const auto *r=object.sampled[joint].world.rows;
            float x=s.x,y=s.y,z=s.z,radius=s.radius;
            if (object.appearance) {
                float scale=1;
                if (joint==mesh.rig()[11].output) scale=headScale(object.appearance);
                else if ((object.appearance&4) &&
                         (joint==mesh.rig()[6].output || joint==mesh.rig()[10].output)) scale=2;
                x*=scale; y*=scale; z*=scale; radius*=scale;
            }
            auto extend=[&](float a,float b,float c,float t,float &lo,float &hi) {
                const float v=a*x+b*y+c*z+t;
                lo=std::min(lo,v-radius);
                hi=std::max(hi,v+radius);
            };
            extend(r[0].x,r[1].x,r[2].x,r[3].x,box.lower.x,box.upper.x);
            extend(r[0].y,r[1].y,r[2].y,r[3].y,box.lower.y,box.upper.y);
            extend(r[0].z,r[1].z,r[2].z,r[3].z,box.lower.z,box.upper.z);
        }
    }
    if (box.lower.x>box.upper.x) return false;
    if (object.carried) placeCarried(object,box);
    object.bounds=box;
    ++stats.posedBounds;
    const unsigned visible=visibleViews(box,views);
    for (unsigned lost=views&~visible;lost;lost&=lost-1) ++stats.culled;
    views=visible;
    return true;
}

bool Scene::include(unsigned id, unsigned views, Animate animate, void *context, unsigned slot)
{
    if (id >= objectCount) return false;
    auto &object = objects[id];
    auto &entry = ready[id];
    const unsigned candidates=views & object.playerMask & ((1u << cameraCount) - 1u) & ~entry.views;
    // Dynamic objects with individual clips passed the frustum test before portal clipping.
    const unsigned mask=object.actorClips ? candidates : visibleViews(object.bounds,candidates);
    for (unsigned lost=candidates&~mask;lost;lost&=lost-1) ++stats.culled;
    if (!mask) return true;
    if (!object.jointCount) {
        if (!object.mesh || object.mesh->jointCount || object.motion || object.rigid) return false;
        entry.views|=mask;
        ++stats.visibleObjects;
        ++stats.visibleRooms;
        return true;
    }
    if (!entry.source.pose) {
        if (animate) {
            ++stats.visibleProps;
            if (animate(context,slot)) ++stats.animatedProps;
        }
        if (!object.mesh || bool(object.rigid)==bool(object.motion)) return false;
        Float4 direction{};
        const bool dynamic=nearestLight(object,direction);
        if (dynamic) ++stats.dynamicLit;
        if (object.motion) {
            if (!object.actor || !object.lightDirections || !*object.mesh->shapeCount() ||
                object.jointCount!=object.mesh->jointCount ||
                (!object.sampled && object.jointCount>capacity-stats.poseJoints)) return false;
            Joint *dst=object.sampled ? object.sampled : poses+stats.poseJoints;
            if (!object.sampled) {
                if (!object.motion->evaluate(*object.mesh,dst,object.jointCount)) return false;
                stats.poseJoints+=object.jointCount;
            }
            packActor(*object.actor,*object.mesh,dst,*object.lightDirections,direction,dynamic);
            if (object.appearance) applyAppearance(*object.actor,object.appearance);
            if (auto *item=object.carried) {
                const auto &l=object.actor->directions.rows;
                for (unsigned i=0;i<item->count;++i) {
                    auto &pose=item->hands[i];
                    pose.packet.shared=(mask&(mask-1))!=0;
                    auto &rows=pose.root.lightDirections.rows;
                    for (unsigned axis=0;axis<3;++axis) {
                        const auto &v=pose.root.world.rows[axis];
                        rows[axis]={v.x*l[0].x+v.y*l[1].x+v.z*l[2].x,
                                    v.x*l[0].y+v.y*l[1].y+v.z*l[2].y,
                                    v.x*l[0].z+v.y*l[1].z+v.z*l[2].z,0};
                    }
                    rows[3]=l[3];
                }
            }
            entry.source.pose=dst;
        } else {
            if (object.jointCount!=1 || *object.mesh->shapeCount()) return false;
            auto &root=object.rigid->root;
            object.rigid->packet={};
            entry.source.sceneryCall=object.sceneryCall;
            entry.source.movingLight=dynamic;
            // The first two columns belong to room lights. The third is
            // transient and must be cleared when a moving light disappears.
            if (object.mesh->lighting && (dynamic || !object.sceneryCall)) {
                for (unsigned axis=0;axis<3;++axis) {
                    const auto &v=root.world.rows[axis];
                    root.lightDirections.rows[axis].z=dynamic ?
                        v.x*direction.x+v.y*direction.y+v.z*direction.z : 0;
                }
            }
            entry.source.pose=&root;
        }
        ++stats.visibleObjects;
    }
    const unsigned before = entry.views;
    entry.views |= mask;
    if (!(before & (before - 1)) && (entry.views & (entry.views - 1))) {
        ++stats.sharedPoses;
        if (object.motion) object.actor->packet.shared=true;
        else object.rigid->packet.shared=true;
    }
    return true;
}

bool Scene::submit(Commands &commands,const MeshLayer &layer,const Visit &visit,
                   const MeshLayer::Range &sequence)
{
    const auto &d=visit.object->mesh->draws()[sequence.summary.first];
    const auto binding=sequence.summary.initial;
    const auto &object = *visit.object;
    const Mesh &mesh = *object.mesh;
    // Actor, model and camera registers are independent. A model joint
    // remains valid across changes of view, material and actor palette.
    if (object.actor || d.shader==Shader::Actor) return false;
    const bool model=d.shader!=Shader::Room;
    auto *packet=object.packet;
    const bool lit=sequence.lit ||
                   (mesh.lighting && (object.sceneryCall || (packet && packet->shared)));
    if (model && (!object.pose || !object.jointCount)) return false;
    const auto *joint=model ? object.pose : nullptr;
    const bool loadModel=joint && (currentJoint!=joint || (lit && !modelLit));
    // Reserve for a fresh packet even on reuse. A reserve can rewind PFIFO.
    const unsigned modelWords=object.sceneryCall ?
        1+(object.movingLight ? Geometry::movingLightWords+3 : 0) : Geometry::modelWords(lit)+3;
    const unsigned poseWords=loadModel ? modelWords : 0;
    const unsigned geometryWords=sequence.words;
    if (!commands.reserve(30+ResidentState::maxWords+poseWords+
                          (object.column ? Geometry::columnWords+3 : geometryWords))) return false;
    Commands pending = commands;
    ResidentState state = materials;
    if (currentCamera != visit.camera && !Geometry::setView(pending, cameras[visit.camera].view))
        return false;
    auto *beforeState=pending.cursor;
    unsigned calls=0;
    if (!state.bind(pending,*layer.bank,binding,layer.raster,visit.clip,calls)) return false;
    const unsigned stateWords=unsigned(pending.cursor-beforeState);
    if (loadModel && object.sceneryCall) {
        auto *start=pending.cursor;
        if (!Geometry::setScenery(pending,object.sceneryCall,*joint,
                                   object.movingLight ? object.colors : nullptr,packet)) return false;
        ++stats.sceneryCalls;
        if (object.movingLight) {
            if (pending.cursor-start==1) ++stats.sceneryLightReplays;
            else ++stats.sceneryLightUpdates;
        }
    } else if (loadModel) {
        auto *start=pending.cursor;
        if (!Geometry::setModel(pending,*joint,lit ? object.colors : nullptr,packet))
            return false;
        if (pending.cursor-start==1) ++stats.modelReplays;
        else {
            ++stats.modelLoads;
            if (packet && packet->call) ++stats.modelPackets;
        }
    }
    // The live command owner handles any rewind during a filtered draw.
    commands=pending;
    if (object.column) {
        object.column->packet.shared=packet && packet->shared;
        if (!Geometry::column(commands,mesh,d,*object.column)) return false;
    } else if (layer.panes) {
        if (!layer.panes->emit(commands,mesh,sequence,stats)) return false;
    } else {
        std::memcpy(commands.cursor,sequence.calls,geometryWords*sizeof(uint32_t));
        commands.cursor+=geometryWords;
    }
    calls+=geometryWords-sequence.count;
    stats.liveStateWords+=geometryWords-sequence.count;
    if (loadModel) {
        currentJoint=joint;
        modelLit=lit;
    } else if (joint) ++stats.modelReuses;
    currentCamera = visit.camera;
    materials = state;
    stats.liveStateWords+=stateWords;
    stats.materialCalls+=calls;
    // The caller accounts for the whole sequence, including hidden panes.
    return true;
}
}
