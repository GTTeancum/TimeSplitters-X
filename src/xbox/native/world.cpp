#include "world.h"
#include <xboxkrnl/xboxkrnl.h>
#include <algorithm>
#include <new>

namespace tsx {
namespace {
constexpr Matrix identity{{{1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}}};
constexpr unsigned end = ~0u;
}
World::Resident::~Resident()
{
    if (allocation) MmFreeContiguousMemory(allocation);
}

bool World::loadMeshes(const char *level, const ModelRequest *models, unsigned count,
                       const char *skyName, unsigned budget)
{
    const unsigned n=rooms.size(), total=n+count+(skyName ? 1 : 0);
    struct Entry { MeshLocation loc; unsigned slot, offset; };
    std::unique_ptr<Entry[]> plan(new(std::nothrow) Entry[total]);
    assets.reset(new(std::nothrow) Resident[total]);
    if (!plan || !assets) return false;
    meshGroups=meshSavings=meshSplits=0;
    for (unsigned i=0;i<total;++i) {
        const ModelRequest request=i<n ? ModelRequest{level,i+1} :
                                   i==n+count ? ModelRequest{skyName,0} : models[i-n];
        auto &entry=plan[i];
        entry.slot=i;
        entry.offset=0;
        if (!archive.find(request.name,request.room,entry.loc) ||
            !entry.loc.size || entry.loc.size>0x04000000u) return false;
    }
    std::sort(plan.get(),plan.get()+total,[](const Entry &a,const Entry &b) {
        return a.loc.offset<b.loc.offset;
    });
    // Read in archive order. Never split an individual GPU packet or vertex
    // array across physical allocations. Keep large meshes on their own.
    for (unsigned first=0;first<total;) {
        unsigned last=first, used=0;
        while (last<total) {
            auto &entry=plan[last];
            const unsigned bytes=(entry.loc.size+63u)&~63u;
            if (used && used+bytes>128u*1024) break;
            entry.offset=used;
            used+=bytes;
            ++last;
        }
        auto &owner=assets[plan[first].slot];
        unsigned groupBytes=0;
        for (;;) {
            const auto &tail=plan[last-1];
            unsigned bytes=(tail.offset+tail.loc.size+4095u)&~4095u;
            if (bytes>budget-geometryBytes) return false;
            owner.allocation=MmAllocateContiguousMemoryEx(bytes,0,0x03ffafffu,4096,PAGE_READWRITE);
            if (owner.allocation) {
                geometryBytes+=bytes;
                groupBytes=bytes;
                ++meshGroups;
                break;
            }
            if (last-first==1) return false;
            last=first+(last-first)/2;
            ++meshSplits;
        }
        for (;first<last;++first) {
            const auto &entry=plan[first];
            auto *data=static_cast<uint8_t *>(owner.allocation)+entry.offset;
            auto &slot=assets[entry.slot];
            slot.mesh=archive.load(entry.loc,data,entry.loc.size,entry.slot<n);
            if (!slot.mesh || !Geometry::linkDraws(*reinterpret_cast<Mesh *>(data)) ||
                !textures.select(*slot.mesh)) return false;
            meshSavings+=(entry.loc.size+4095u)&~4095u;
            packetBytes+=slot.mesh->indexBytes;
            for (unsigned j=0;j<slot.mesh->drawCount;++j)
                indexPayload+=2u*slot.mesh->draws()[j].indexCount;
        }
        meshSavings-=groupBytes;
    }
    return true;
}

bool World::loadAfterFence(const char *level, const ModelRequest *models, unsigned count,
                           const char *const *effects, unsigned effectCount, Limits limits,
                           const char *skyName)
{
    loaded = frameReady = false;
    sky = nullptr;
    ambientStats = {};
    scene.clearLights();
    sampled = 0;
    if ((count && !models) || (effectCount && !effects) || !archive.open() ||
        !textures.open() || !rooms.load(archive, level)) return false;
    const unsigned n = rooms.size();
    if (count > 65535 || limits.instances > 65535 || limits.joints > 65535 ||
        limits.links > 65535 || !limits.geometryAndTextures) return false;
    assets.reset();
    layers.reset();
    objects.reset();
    prepared.reset();
    poses.reset();
    members.reset();
    draws.reset();
    lists.reset();
    residentProps=nullptr;
    propCount=propLinks=0;
    geometryBytes = packetBytes = indexPayload = 0;
    if (!surfaces.load(archive,level,n,limits.geometryAndTextures)) return false;
    geometryBytes = surfaces.residentBytes();
    modelCount = count;
    objectLimit = n + limits.instances;
    poseLimit = limits.joints;
    linkLimit = n + limits.links;
    textures.beginSelection();
    if (!textures.loadAfterFence(0)) return false;
    if (!loadMeshes(level,models,count,skyName,limits.geometryAndTextures)) return false;
    if (skyName) {
        sky=assets[n+count].mesh;
        if (!sky->jointCount || sky->jointCount>2 || sky->lighting) return false;
    }
    for (unsigned i=0;i<count;++i) {
        const auto &request=models[i];
        const auto &slot=assets[n+i];
        if (request.placed) {
            if (!slot.mesh->jointCount || slot.mesh->jointCount>128 ||
                request.placed > (65535-poseLimit)/slot.mesh->jointCount) return false;
            poseLimit += request.placed*slot.mesh->jointCount;
        }
    }
    for (unsigned i = 0; i < effectCount; ++i)
        if (!textures.select(textures.find(effects[i]))) return false;
    if (!textures.loadAfterFence(limits.geometryAndTextures - geometryBytes)) return false;
    unsigned available=limits.geometryAndTextures-geometryBytes-textures.residentBytes();
    // Link the two material passes for every mesh once. Each membership
    // contributes at most one draw-list entry per pass across all views.
    const unsigned total=n+count+unsigned(sky!=nullptr);
    const unsigned layerCount=2*total;
    const unsigned bytes=layerCount*sizeof(MeshLayer)+2*linkLimit*sizeof(uint32_t)+
                         n*sizeof(RoomList);
    if (bytes>available || objectLimit>objectMask) return false;
    layers.reset(new (std::nothrow) MeshLayer[layerCount]);
    draws.reset(new (std::nothrow) uint32_t[2*linkLimit]);
    lists.reset(new (std::nothrow) RoomList[n]);
    if (!layers || !draws || !lists) return false;
    available-=bytes;
    for (unsigned i=0;i<total;++i) {
        for (unsigned layer=0;layer<2;++layer)
            if (!layers[2*i+layer].link(*assets[i].mesh,textures,layer,available,i==n+count)) return false;
    }
    geometryBytes=limits.geometryAndTextures-textures.residentBytes()-available;
    objects.reset(new (std::nothrow) Instance[objectLimit]);
    prepared.reset(new (std::nothrow) Prepared[objectLimit]);
    poses.reset(new (std::nothrow) Joint[std::max(1u,poseLimit)]);
    members.reset(new (std::nothrow) Member[linkLimit]);
    if (!objects || !prepared || !poses || !members) return false;
    for (unsigned i = 0; i < n; ++i) {
        lists[i]={i,end};
        members[i]={i,end};
        const auto &r = rooms.get(i+1);
        Bounds box{{r.lower.x,r.lower.y,r.lower.z,1}, {r.upper.x,r.upper.y,r.upper.z,1}};
        objects[i] = {assets[i].mesh, box, nullptr, nullptr, {}, 0, 15};
    }
    loaded = true;
    return true;
}

Joint *World::sample(const MotionPose &pose, const Mesh &mesh)
{
    if (!loaded || mesh.jointCount>poseLimit-sampled) return nullptr;
    Joint *out = poses.get()+sampled;
    if (!pose.evaluate(mesh,out,mesh.jointCount)) return nullptr;
    sampled += mesh.jointCount;
    return out;
}

// Keep authored placements ahead of dynamic actors and the room mesh.
// Only a relocation (such as dropping a bag) changes these memberships.
bool World::bindProps(const Placement *items,unsigned count,Scene::Animate animate,void *context)
{
    const unsigned n=rooms.size();
    if (!loaded || count>objectLimit-n || (count && (!items || !animate))) return false;
    for (unsigned i=0;i<n;++i) lists[i]={i,end};
    unsigned used=n;
    for (unsigned i=count;i--;) {
        const auto &p=items[i];
        if (p.model>=modelCount || (p.roomCount && !p.rooms)) return false;
        for (unsigned j=0;j<p.roomCount;++j) {
            const unsigned room=p.rooms[j]-1u;
            if (room>=n || used==linkLimit) return false;
            auto &list=lists[room];
            if (list.tail==end) list.tail=used;
            members[used]={n+i,list.head};
            list.head=used++;
        }
    }
    residentProps=items;
    propCount=count;
    propLinks=used-n;
    animateProp=animate;
    propContext=context;
    return true;
}

bool World::prepare(const Camera *cameras, const RoomCamera *origins, unsigned players,
                    const Placement *items, unsigned count)
{
    frameReady = false;
    const unsigned n = rooms.size();
    const unsigned base=n+propCount;
    if (!loaded || (count && !items) || count > objectLimit-base ||
        !rooms.update(cameras, origins, players)) return false;
    if (!scene.prepare(cameras, players, objects.get(), base+count, prepared.get(), poses.get(), poseLimit))
        return false;
    viewCount = players;
    for (unsigned i=0;i<players;++i) {
        eyes[i] = origins[i].eye;
        windows[i] = cameras[i].viewport;
    }
    // Collision has already populated the first part of the same frame arena.
    scene.stats.poseJoints = sampled;
    scene.stats.residentProps=propCount;
    sampled = 0;
    for (unsigned i=0;i<n;++i) dynamicHead(i)=i;
    // Prepend in reverse so room lists keep the game's instance order.
    unsigned used = n+propLinks;
    for (unsigned i = count; i--;) {
        const Placement &item = items[i];
        if (item.model >= modelCount || (item.roomCount && !item.rooms)) return false;
        unsigned mask = 0;
        objects[base+i] = item.object;
        objects[base+i].mesh = assets[n+item.model].mesh;
        prepared[base+i].layers=modelLayers(item.model);
        auto &object=objects[base+i];
        if (object.actorClips) {
            if (item.roomCount!=1 || !item.rooms[0] || item.rooms[0]>n) return false;
            const unsigned home=item.rooms[0];
            mask=rooms.actorCandidates(home)&object.playerMask;
            if (!mask) continue;
            if (!scene.boundActor(base+i)) return false;
            unsigned owner[4]{};
            mask=rooms.actorWindows(home,object.bounds,mask,owner,object.actorClips);
            if (!scene.include(base+i,mask)) return false;
            mask=prepared[base+i].views;
            for (unsigned v=0;v<players;++v) {
                if (!(mask&(1u<<v))) continue;
                unsigned group=0;
                for (unsigned j=v;j<players;++j)
                    if ((mask&(1u<<j)) && owner[j]==owner[v]) {
                        group|=1u<<j;
                        if (owner[j]!=home) ++scene.stats.adjacentViews;
                    }
                if (used==linkLimit) return false;
                auto &head=dynamicHead(owner[v]-1);
                members[used]={base+i,head,group};
                head=used++;
                mask&=~group;
            }
            continue;
        }
        for (unsigned j = 0; j < item.roomCount; ++j) {
            const unsigned id = item.rooms[j];
            if (!id || id > n) return false;
            const unsigned views = rooms.viewMask(id);
            if (!views) continue;
            mask |= views;
            if (used == linkLimit) return false;
            auto &head=dynamicHead(id-1);
            members[used] = {base+i, head};
            head = used++;
        }
        if (!scene.include(base+i, mask)) return false;
    }
    frameReady=prepareLists();
    return frameReady;
}

bool World::prepareLists()
{
    const unsigned n=rooms.size();
    unsigned cursor[2]={0,linkLimit};
    for (unsigned i=0;i<n;++i) {
        const unsigned views=rooms.viewMask(i+1);
        if (!views) continue;
        auto &list=lists[i];
        list.first[0]=cursor[0];
        list.first[1]=cursor[1];
        prepared[i].layers=layers.get()+2*i;
        if (!scene.include(i,views)) return false;
        // Keep authored props, dynamic actors and room geometry in their
        // original order. A prop spanning rooms keeps each portal's clip.
        for (unsigned k=list.head;k!=end;k=members[k].next) {
            ++scene.stats.memberships;
            const auto &member=members[k];
            const unsigned id=member.object;
            auto &item=prepared[id];
            if (id>=n && id<n+propCount && !item.considered) {
                item.considered=true;
                const auto &p=residentProps[id-n];
                if (!p.object.playerMask) continue;
                unsigned mask=views;
                for (unsigned j=0;j<p.roomCount;++j)
                    if (p.rooms[j]!=i+1) mask|=rooms.viewMask(p.rooms[j]);
                objects[id]=p.object;
                objects[id].mesh=assets[n+p.model].mesh;
                item.layers=modelLayers(p.model);
                if (!scene.include(id,mask,animateProp,propContext,id-n)) return false;
            }
            const unsigned mask=views&member.views&item.views;
            if (!mask) continue;
            for (unsigned layer=0;layer<2;++layer) {
                if (!item.layers[layer].count) continue;
                if (cursor[layer]>=(layer+1)*linkLimit) return false;
                draws[cursor[layer]++]=id|(mask<<24);
            }
        }
        for (unsigned layer=0;layer<2;++layer)
            list.count[layer]=cursor[layer]-list.first[layer];
    }
    scene.stats.passEntries=cursor[0]+cursor[1]-linkLimit;
    return true;
}

bool World::drawSky(Commands &out, unsigned camera)
{
    // Sky geometry follows the eye. It fills the entire player viewport,
    // independent of portal membership and without occluding the level.
    Joint pose[2]{};
    const Point eye = eyes[camera];
    pose[0].world = identity;
    pose[0].world.rows[3] = {eye.x,eye.y,eye.z,1};
    pose[1] = pose[0];
    Instance object{};
    object.mesh = sky;
    object.jointCount = sky->jointCount;
    const Visit visit{&object,pose,windows[camera],camera};
    for (unsigned layer=0;layer<2;++layer)
        if (!scene.replay(out,textures,visit,layers[2*(rooms.size()+modelCount)+layer])) return false;
    scene.invalidateState();
    return true;
}

bool World::draw(Commands &out, unsigned camera)
{
    if (!frameReady || camera>=viewCount) return false;
    const unsigned n = rooms.visibleCount(camera);
    if (!n) return false;
    scene.invalidateState();
    if (sky && !drawSky(out,camera)) return false;
    const unsigned bit=1u<<(24+camera);
    for (unsigned i = 0; i < n; ++i) {
        const unsigned id = rooms.at(camera, i);
        const auto &list=lists[id-1];
        // Rooms::walk starts at the viewport and only intersects or unions
        // clips within it. Actor windows inherit that same invariant.
        const Clip portal=rooms.visibility(camera,id).clip;
        for (unsigned layer=0;layer<2;++layer) {
            const uint32_t *span=draws.get()+list.first[layer];
            for (unsigned j=0;j<list.count[layer];++j) {
                if (!(span[j]&bit)) continue;
                const unsigned index=span[j]&objectMask;
                const auto &item=prepared[index];
                const auto &object=objects[index];
                const Clip clip=object.actorClips ? object.actorClips[camera] : portal;
                const Visit visit{&object,item.pose,clip,camera};
                ++scene.stats.roomVisits;
                if (!scene.replay(out,textures,visit,item.layers[layer])) return false;
            }
        }
    }
    return true;
}
}
