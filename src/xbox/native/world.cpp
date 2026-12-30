#include "world.h"
#include "display.h"
#include "map_routes.h"
#include "../xbox_log.h"
#include "level.h"
#include <cstring>
#include <xboxkrnl/xboxkrnl.h>
#include <algorithm>
#include <cmath>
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

bool World::loadMeshes(Display &display,const char *level, const ModelRequest *models, unsigned count,
                       const char *skyName, unsigned budget,const MapMaker *map,const MapRoutes *routes)
{
    const unsigned n=rooms.size(), total=n+count+(skyName ? 1 : 0);
    struct Entry { MeshLocation loc; unsigned slot, offset, tile; };
    std::unique_ptr<Entry[]> plan(new(std::nothrow) Entry[total]);
    assets.reset(new(std::nothrow) Resident[total]);
    if (!plan || !assets) return false;
    meshGroups=meshSavings=meshSplits=0;
    unsigned tile=0,hidden=0;
    for (unsigned i=0;i<total;++i) {
        ModelRequest request=i<n ? ModelRequest{level,i+1} :
                                   i==n+count ? ModelRequest{skyName,0} : models[i-n];
        auto &entry=plan[i];
        char name[48];
        if (map && i<n) {
            while (tile<rooms.tileCount() && i>=rooms.tileStart(tile+1)) ++tile;
            if (tile==rooms.tileCount()) return false;
            const unsigned a=map->active.info.theme+1,b=map->active.tiles[tile].type+1;
            std::snprintf(name,sizeof name,"ob/tile%u_%u/tile%u_%u.raw",a,b,a,b);
            request={name,i-rooms.tileStart(tile)+1};
        }
        entry.tile=tile;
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
        if (!display.loadingWheel()) return false;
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
            if (!slot.mesh) return false;
            if (map && entry.slot<n && !TileTransform(*map,entry.tile).place(
                    *slot.mesh,routes->seals[entry.tile])) return false;
            if (!Geometry::linkDraws(*slot.mesh) ||
                !textures.select(*slot.mesh)) return false;
            meshSavings+=(entry.loc.size+4095u)&~4095u;
            packetBytes+=slot.mesh->indexBytes;
            for (unsigned j=0;j<slot.mesh->drawCount;++j) {
                const auto &d=slot.mesh->draws()[j];
                if (d.layer==Draw::hidden) ++hidden;
                if (entry.slot<n && !d.layer) {
                    if (d.impactFamily()>34) return false;
                    impactMask|=uint64_t(1)<<d.impactFamily();
                }
                indexPayload+=2u*d.indexCount;
                if (d.glassGroup()) {
                    ++glassGroups;
                    paneCount+=d.vertexCount/4;
                }
            }
        }
        meshSavings-=groupBytes;
    }
    if (map) {
        char line[128];
        int len=std::snprintf(line,sizeof line,
            "[TS:mapmesh] rooms=%u skipped=%u geometryBytes=%u panes=%u\n",
            n,hidden,geometryBytes,paneCount);
        if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
    }
    return true;
}

bool World::loadAfterFence(Display &display,const char *level, const ModelRequest *models, unsigned count,
                           const char *const *effects, unsigned effectCount, Limits limits,
                           const char *skyName,unsigned players,bool paint,
                           const MapMaker *map,const MapRoutes *routes)
{
    paintball=paint;
    loaded = frameReady = false;
    sky = nullptr;
    ambientStats = {};
    decals.reset();
    decalGroups.reset();
    decalHeads.reset();
    scene.clearLights();
    sampled = 0;
    if ((count && !models) || (effectCount && !effects) || !archive.open() ||
        !textures.open() || bool(map)!=bool(routes)) return false;
    if (map ? !rooms.assemble(archive,*map,*routes) : !rooms.load(archive,level)) return false;
    const unsigned n = rooms.size();
    if (count > 65535 || limits.instances > 65535 || limits.joints > 65535 ||
        limits.links > 65535 || !limits.geometryAndTextures) return false;
    assets.reset();
    panes.reset();
    paneBlocks.reset();
    paneQueries=paneCandidates=0;
    glass.reset();
    impactMask=0;
    glassGroups=paneCount=intact=shattered=crossings=0;
    actorPasses.reset();
    actorCalls.reset();
    actorSlots=0;
    scenery.reset();
    sceneryCalls.reset();
    sceneryCount=0;
    propNodes.reset();
    propGroups.reset();
    authoredCount=authoredLinks=exteriorCount=0;
    propFrame=0;
    layers.reset();
    objects.reset();
    prepared.reset();
    poses.reset();
    members.reset();
    blocks.reset();
    draws.reset();
    lists.reset();
    residentProps=nullptr;
    propCount=propLinks=0;
    geometryBytes = packetBytes = indexPayload = 0;
    unsigned remaining=limits.geometryAndTextures;
    if (!materialBank.beginAfterFence(remaining)) return false;
    if (map ? !surfaces.assemble(archive,*map,*routes,rooms,remaining)
            : !surfaces.load(archive,level,n,remaining)) return false;
    geometryBytes = surfaces.residentBytes()+(limits.geometryAndTextures-remaining);
    modelCount = count;
    objectLimit = n + limits.instances;
    poseLimit = limits.joints;
    linkLimit = n + limits.links;
    // Reserve the shared scene arena before committing memory to GPU assets.
    // Bodies and their pass selections have one slot regardless of view count.
    const uint64_t arena=uint64_t(objectLimit)*(sizeof(Instance)+sizeof(Prepared))+
                         uint64_t(std::max(1u,poseLimit))*sizeof(Joint)+
                         uint64_t(linkLimit)*sizeof(Member);
    if (geometryBytes+arena>limits.geometryAndTextures) return false;
    geometryBytes+=unsigned(arena);
    textures.beginSelection();
    if (!textures.loadAfterFence(0)) return false;
    if (!loadMeshes(display,level,models,count,skyName,limits.geometryAndTextures,map,routes)) return false;
    if (skyName) {
        sky=assets[n+count].mesh;
        if (!sky->jointCount || sky->jointCount>2 || sky->lighting) return false;
    }
    for (unsigned i = 0; i < effectCount; ++i)
        if (!textures.select(textures.find(effects[i]))) return false;
    // Bind only the active effect family within the shared level budget.
    const unsigned firstMark=paintball ? paintArt : 0;
    const unsigned marks=paintball ? decalTypes : paneCount ? paintArt : glassArt;
    for (unsigned i=firstMark;i<marks;++i)
        if (!textures.select(textures.find(decalArt[i]))) return false;
    if (!display.loadingWheel()) return false;
    if (!textures.loadAfterFence(limits.geometryAndTextures - geometryBytes)) return false;
    unsigned available=limits.geometryAndTextures-geometryBytes-textures.residentBytes();
    if (!materialBank.linkOverlays(textures,effects,effectCount,available)) return false;
    if (!materialBank.linkOverlays(textures,decalArt+firstMark,marks-firstMark,available)) return false;
    for (unsigned i=firstMark;i<marks;++i)
        decalMaterials[i]=materialBank.overlay(textures.find(decalArt[i]));
    // Each nonempty room starts one block. Each further block requires
    // another 32 memberships beyond that room's first entry.
    const unsigned total=n+count+unsigned(sky!=nullptr);
    const unsigned layerCount=2*total;
    blockLimit=n+limits.links/32;
    const unsigned bytes=layerCount*sizeof(MeshLayer)+linkLimit*sizeof(uint32_t)+
                         n*sizeof(RoomList)+blockLimit*sizeof(DrawBlock);
    if (bytes>available) return false;
    layers.reset(new (std::nothrow) MeshLayer[layerCount]);
    draws.reset(new (std::nothrow) uint32_t[linkLimit]);
    blocks.reset(new (std::nothrow) DrawBlock[blockLimit]);
    lists.reset(new (std::nothrow) RoomList[n]);
    if (!layers || !draws || !blocks || !lists) return false;
    available-=bytes;
    if (!loadGlass(available) || !loadDecals(players,available)) return false;
    streamStats={};
    {
        MaterialIndex materialIndex;
        for (unsigned i=0;i<total;++i) {
            const bool separate=i>=n && i<n+count && models[i-n].separateParts;
            for (unsigned layer=0;layer<2;++layer) {
                using Partition=MeshLayer::Partition;
                const auto partition=i<n && !layer ? Partition::RoomSections :
                                     separate ? Partition::ModelParts : Partition::Whole;
                if (!layers[2*i+layer].link(*assets[i].mesh,textures,layer,available,
                                           i==n+count,partition,
                                           streamStats,materialBank,materialIndex))
                    return false;
            }
        }
        available+=materialIndex.bytes;
    }
    geometryBytes=limits.geometryAndTextures-textures.residentBytes()-available;
    linkBudget=available;
    objects.reset(new (std::nothrow) Instance[objectLimit]);
    prepared.reset(new (std::nothrow) Prepared[objectLimit]);
    poses.reset(new (std::nothrow) Joint[std::max(1u,poseLimit)]);
    members.reset(new (std::nothrow) Member[linkLimit]);
    if (!objects || !prepared || !poses || !members) return false;
    for (unsigned i = 0; i < n; ++i) {
        lists[i]={end,i};
        members[i]={i,end};
        const auto &r = rooms.get(i+1);
        Bounds box{{r.lower.x,r.lower.y,r.lower.z,1}, {r.upper.x,r.upper.y,r.upper.z,1}};
        objects[i] = {assets[i].mesh, box, nullptr, nullptr, {}, 0, 15};
    }
    loaded = true;
    return true;
}

bool World::reserveActors(unsigned count)
{
    if (!loaded || !count || count>objectLimit || actorSlots) return false;
    // Each layer can reference a body and two copies of a carried model.
    // Root-only ranges are slices of the whole model's flat call list.
    unsigned capacity[2]{};
    for (unsigned pass=0;pass<2;++pass) {
        unsigned body=0,hand=0;
        for (unsigned i=0;i<modelCount;++i) {
            const auto &layer=modelLayers(i)[pass];
            if (*model(i)->shapeCount()) body=std::max(body,layer.whole.words);
            else if (layer.parts) hand=std::max(hand,layer.whole.words);
        }
        // At most three poses and two material changes of two calls each.
        capacity[pass]=body+2*hand+7;
    }
    const uint64_t words=uint64_t(count)*(capacity[0]+capacity[1]);
    const uint64_t bytes=words*sizeof(uint32_t)+2*count*sizeof(ActorStream);
    if (bytes>linkBudget) return false;
    actorPasses.reset(new(std::nothrow) ActorStream[2*count]{});
    actorCalls.reset(new(std::nothrow) uint32_t[unsigned(words)]);
    if (!actorPasses || !actorCalls) return false;
    auto *next=actorCalls.get();
    for (unsigned i=0;i<2*count;++i) {
        auto &stream=actorPasses[i];
        stream.calls=next;
        stream.capacity=capacity[i&1];
        next+=stream.capacity;
    }
    actorSlots=count;
    linkBudget-=unsigned(bytes);
    geometryBytes+=unsigned(bytes);
    return true;
}

bool World::linkScenery(Instance &object)
{
    if (!loaded || !object.mesh || !object.rigid || object.motion || object.sceneryCall ||
        object.jointCount!=1 || *object.mesh->shapeCount()) return false;
    const unsigned before=linkBudget;
    if (!materialBank.linkScenery(object.rigid->root,object.mesh->lighting ? &object.lightColors : nullptr,
                                  linkBudget,object.sceneryCall)) return false;
    geometryBytes+=before-linkBudget;
    return true;
}

bool World::indexPlacements(const Placement *items,unsigned count)
{
    const unsigned n=rooms.size();
    if (authoredCount || count>objectLimit-n) return false;
    unsigned used=n;
    for (unsigned i=count;i--;) {
        const auto &p=items[i];
        if (p.model>=modelCount || (p.roomCount && !p.rooms)) return false;
        if (!p.roomCount) {
            if (!p.object.rigid || p.object.jointCount!=1 || p.object.mesh->lighting) return false;
            ++exteriorCount;
        }
        for (unsigned j=0;j<p.roomCount;++j) {
            const unsigned room=p.rooms[j]-1u;
            if (room>=n || used==linkLimit) return false;
            auto &head=lists[room].head;
            members[used]={n+i,head,0,uint16_t(j)};
            head=used++;
        }
    }
    authoredCount=count;
    authoredLinks=used-n;
    if (!authoredLinks) return true;

    // Flatten room chains in the unused draw arena. The object and slot
    // fields remain consecutive per prop for multi-room owner selection.
    unsigned order=n,groups=0,nodes=0;
    auto nodeCount=[](auto self,unsigned size)->unsigned {
        return size<=4 ? 1 : 1+self(self,size/2)+self(self,size-size/2);
    };
    for (unsigned room=0;room<n;++room) {
        auto &list=lists[room];
        list.firstGroup=groups;
        unsigned fixed=0,lanes=0;
        for (unsigned k=list.head;k!=end;k=members[k].next) {
            draws[order++]=k;
            if (items[members[k].object-n].object.sceneryCall) ++fixed;
            if (++lanes==32 || members[k].next==end) {
                ++groups;
                if (fixed>1) nodes+=nodeCount(nodeCount,fixed);
                fixed=lanes=0;
            }
        }
        list.groups=groups-list.firstGroup;
        list.first=order; // Temporary exclusive end of this room's links.
        list.head=end;
    }
    if (order!=used || nodes>65535) return false;
    const unsigned bytes=groups*sizeof(PropGroup)+nodes*sizeof(PropNode);
    if (bytes>linkBudget) return false;
    propGroups.reset(new(std::nothrow) PropGroup[groups]);
    if (nodes) propNodes.reset(new(std::nothrow) PropNode[nodes]);
    if (!propGroups || (nodes && !propNodes)) return false;
    linkBudget-=bytes;
    geometryBytes+=bytes;

    // Reuse the former next links as an ordered lookup, with no separate
    // membership allocation. Dynamic links begin after this entire range.
    for (unsigned i=n;i<used;++i) members[i].next=draws[i];
    unsigned first=n,cursor=0;
    for (unsigned room=0;room<n;++room) {
        const auto &list=lists[room];
        for (unsigned j=0;j<list.groups;++j) {
            auto &group=propGroups[list.firstGroup+j];
            group={first,cursor,cursor,0};
            const unsigned length=std::min(32u,list.first-first);
            unsigned lanes[32],fixed=0;
            auto placement=[&](unsigned lane)->const Instance & {
                return items[members[draws[first+lane]].object-n].object;
            };
            for (unsigned lane=0;lane<length;++lane) {
                if (placement(lane).sceneryCall) lanes[fixed++]=lane;
                else group.live|=1u<<lane; // Sliding doors have live bounds.
            }
            auto build=[&](auto &self,unsigned *begin,unsigned size)->void {
                auto &node=propNodes[cursor++];
                node.box=placement(*begin).bounds;
                auto &lo=node.box.lower;
                auto &hi=node.box.upper;
                node.lanes=0;
                for (unsigned i=0;i<size;++i) {
                    node.lanes|=1u<<begin[i];
                    const auto &b=placement(begin[i]).bounds;
                    lo.x=std::min(lo.x,b.lower.x);
                    lo.y=std::min(lo.y,b.lower.y);
                    lo.z=std::min(lo.z,b.lower.z);
                    hi.x=std::max(hi.x,b.upper.x);
                    hi.y=std::max(hi.y,b.upper.y);
                    hi.z=std::max(hi.z,b.upper.z);
                }
                if (size>4) {
                    const float x=hi.x-lo.x,y=hi.y-lo.y,z=hi.z-lo.z;
                    auto center=[&](unsigned lane) {
                        const auto &b=placement(lane).bounds;
                        if (x>=y && x>=z) return b.lower.x+b.upper.x;
                        if (y>=z) return b.lower.y+b.upper.y;
                        return b.lower.z+b.upper.z;
                    };
                    const unsigned half=size/2;
                    std::nth_element(begin,begin+half,begin+size,
                                     [&](unsigned a,unsigned b){ return center(a)<center(b); });
                    self(self,begin,half);
                    self(self,begin+half,size-half);
                }
                node.after=uint16_t(cursor);
                node.count=uint16_t(size);
            };
            if (fixed>1) build(build,lanes,fixed);
            else if (fixed) group.live|=1u<<lanes[0];
            group.after=cursor;
            first+=length;
        }
    }
    return first==used && cursor==nodes;
}

unsigned World::visibleLanes(const PropGroup &group,unsigned views)
{
    unsigned selected=group.live;
    for (unsigned i=group.root;i<group.after;) {
        const auto &node=propNodes[i++];
        ++scene.stats.propNodeTests;
        if (!scene.visibleViews(node.box,views)) {
            scene.stats.skippedLinks+=node.count;
            i=node.after;
        } else if (i==node.after) selected|=node.lanes;
    }
    return selected;
}

bool World::linkPlacements(const Placement *items,unsigned count)
{
    if (!loaded || (count && !items) || count>ScenerySpan::firstMask+1 || scenery) return false;
    if (!indexPlacements(items,count)) return false;
    // Only placements with a fixed transform and fixed mesh range belong
    // here. Doors and damage states select their own pose or part at runtime.
    uint64_t words=0;
    for (unsigned i=0;i<count;++i) {
        const auto &p=items[i];
        if (!p.object.sceneryCall || p.object.part) continue;
        const auto *layersForProp=modelLayers(p.model);
        if (!layersForProp) return false;
        for (unsigned pass=0;pass<2;++pass) {
            const auto &range=layersForProp[pass].whole;
            if (range.count) words+=3+range.words;
        }
    }
    if (!words) return true;
    const uint64_t bytes=words*sizeof(uint32_t)+count*sizeof(ScenerySpan);
    if (bytes>linkBudget) return false;
    scenery.reset(new(std::nothrow) ScenerySpan[count]{});
    sceneryCalls.reset(new(std::nothrow) uint32_t[unsigned(words)]);
    if (!scenery || !sceneryCalls) return false;
    auto *next=sceneryCalls.get();
    for (unsigned pass=0;pass<2;++pass) {
        MaterialKey previous{};
        for (unsigned i=0;i<count;++i) {
            const auto &p=items[i];
            if (!p.object.sceneryCall || p.object.part) continue;
            const auto &range=modelLayers(p.model)[pass].whole;
            if (!range.count) continue;
            auto *before=next;
            if (previous.program()<3)
                ResidentState::transition(next,materialBank,previous,range.summary.initial);
            // A span may begin at any placement. Its entry binding always
            // comes from the camera's live state, skipping the transition.
            scenery[i].passes[pass].call=next;
            scenery[i].passes[pass].transitions=uint16_t(next-before);
            *next++=p.object.sceneryCall;
            std::memcpy(next,range.calls,range.words*sizeof(uint32_t));
            next+=range.words;
            previous=range.summary.last;
        }
    }
    sceneryCount=count;
    geometryBytes+=unsigned(bytes);
    linkBudget-=unsigned(bytes);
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
    if (!loaded || count<authoredCount || count>objectLimit-n || (count && (!items || !animate)))
        return false;
    // Match reserves roomLimit entries per prop at level load. Keep a
    // stable consecutive slice for every pickup, including unused slots.
    if (count-authoredCount>(linkLimit-n-authoredLinks)/Placement::roomLimit) return false;
    for (unsigned i=0;i<n;++i) lists[i].head=end;
    residentProps=items;
    propCount=count;
    propLinks=authoredLinks+(count-authoredCount)*Placement::roomLimit;
    animateProp=animate;
    propContext=context;
    relocations=changedLinks=0;
    for (unsigned i=count;i>authoredCount;)
        if (!insertPickup(--i)) return false;
    return true;
}

bool World::insertPickup(unsigned slot)
{
    const auto &p=residentProps[slot];
    const unsigned n=rooms.size();
    if (p.model>=modelCount || p.roomCount>Placement::roomLimit || (p.roomCount && !p.rooms))
        return false;
    const unsigned first=n+authoredLinks+(slot-authoredCount)*Placement::roomLimit;
    for (unsigned j=0;j<p.roomCount;++j) {
        const unsigned room=p.rooms[j]-1u;
        if (room>=n) return false;
        // Match the original placement order after any sequence of drops.
        unsigned *link=&lists[room].head;
        while (*link!=end && members[*link].object<n+slot) link=&members[*link].next;
        members[first+j]={n+slot,*link,0,uint16_t(j)};
        *link=first+j;
    }
    return true;
}

bool World::relocatePickup(unsigned slot,const uint16_t *previous,unsigned count)
{
    if (slot<authoredCount || slot>=propCount || count>Placement::roomLimit) return false;
    const auto &p=residentProps[slot];
    ++relocations;
    if (count==p.roomCount && std::equal(previous,previous+count,p.rooms)) return true;
    const unsigned n=rooms.size();
    const unsigned first=n+authoredLinks+(slot-authoredCount)*Placement::roomLimit;
    for (unsigned j=0;j<count;++j) {
        const unsigned room=previous[j]-1u;
        if (room>=n) return false;
        unsigned *link=&lists[room].head;
        while (*link!=end && *link!=first+j) link=&members[*link].next;
        if (*link==end) return false;
        *link=members[first+j].next;
    }
    if (!insertPickup(slot)) return false;
    changedLinks+=count+p.roomCount;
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
    if (!++propFrame) {
        for (unsigned i=n;i<objectLimit;++i) prepared[i].propFrame=0;
        ++propFrame;
    }
    viewCount = players;
    for (unsigned i=0;i<players;++i) {
        eyes[i] = origins[i].eye;
        windows[i] = cameras[i].viewport;
    }
    // Collision has already populated the first part of the same frame arena.
    scene.stats.poseJoints = sampled;
    scene.stats.residentProps=propCount;
    sampled = 0;
    // Only visible rooms accept frame-local actors. Their chains end at
    // the room mesh and never become part of the persistent pickup list.
    for (unsigned row=0;row<rooms.activeRooms();++row) {
        const unsigned i=rooms.activeRoom(row)-1;
        lists[i].dynamic=i;
    }
    // Prepend in reverse so room lists keep the game's instance order.
    unsigned used = n+propLinks;
    for (unsigned i = count; i--;) {
        const Placement &item = items[i];
        if (item.model >= modelCount || (item.roomCount && !item.rooms)) return false;
        unsigned mask = 0;
        objects[base+i] = item.object;
        objects[base+i].mesh = assets[n+item.model].mesh;
        prepared[base+i]={};
        prepared[base+i].source.layers=modelLayers(item.model);
        auto &object=objects[base+i];
        if (object.actor) {
            if (i>=actorSlots) return false;
            object.actor->passes=actorPasses.get()+2*i;
            object.actor->visibleViews=0;
        }
        if (object.actorClips) {
            if (item.roomCount!=1 || !item.rooms[0] || item.rooms[0]>n) return false;
            const unsigned home=item.rooms[0];
            mask=rooms.actorCandidates(home)&object.playerMask;
            if (!mask) continue;
            if (!scene.boundDynamic(base+i,mask)) return false;
            if (!mask) continue;
            unsigned owner[4]{};
            mask=rooms.actorWindows(home,object.bounds,mask,owner,object.actorClips);
            if (!mask) continue;
            if (item.lighting) shadeActor(object,*item.lighting,home);
            if (object.rigid && object.mesh->lighting) shadeRigid(object,home);
            if (!scene.include(base+i,mask)) return false;
            mask=prepared[base+i].views;
            if (object.actor) object.actor->visibleViews=uint8_t(mask);
            for (unsigned v=0;v<players;++v) {
                if (!(mask&(1u<<v))) continue;
                unsigned group=0;
                for (unsigned j=v;j<players;++j)
                    if ((mask&(1u<<j)) && owner[j]==owner[v]) {
                        group|=1u<<j;
                        if (owner[j]!=home) ++scene.stats.adjacentViews;
                    }
                if (used==linkLimit) return false;
                auto &head=lists[owner[v]-1].dynamic;
                members[used]={base+i,head,uint16_t(group)};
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
            auto &head=lists[id-1].dynamic;
            members[used] = {base+i, head};
            head = used++;
        }
        if (!scene.include(base+i, mask)) return false;
    }
    frameReady=prepareLists(used);
    return frameReady;
}

bool World::prepareProp(unsigned member)
{
    const unsigned id=members[member].object;
    const unsigned n=rooms.size(), slot=id-n;
    auto &item=prepared[id];
    item={};
    item.propFrame=propFrame;
    const auto &p=residentProps[slot];
    if (!p.object.playerMask) return true;
    objects[id]=p.object;
    objects[id].mesh=assets[n+p.model].mesh;
    if (rooms.tileCount() && p.roomCount && objects[id].mesh->lighting)
        shadeRoom(objects[id],p.rooms[0]);
    item.source.layers=modelLayers(p.model);
    if (p.roomCount==1) {
        members[member].views=15;
        return scene.include(id,rooms.viewMask(p.rooms[0]),animateProp,propContext,slot);
    }
    auto *links=members.get()+(member-members[member].slot);
    unsigned mask=0;
    for (unsigned j=0;j<p.roomCount;++j) {
        const unsigned views=rooms.viewMask(p.rooms[j]);
        links[j].views=uint16_t(views);
        mask|=views;
    }
    if (!scene.include(id,mask,animateProp,propContext,slot)) return false;
    if (!item.views) return true;

    // propSetRoom chooses one visible room per player. The smallest
    // portal depth wins, with the first candidate winning equal depths.
    // Select all four owners before any room can queue the prop.
    unsigned owners[4]{};
    int depths[4]{};
    unsigned assigned=0;
    for (unsigned j=0;j<p.roomCount;++j) {
        unsigned candidates=links[j].views&item.views;
        links[j].views=0;
        for (;candidates;candidates&=candidates-1) {
            const unsigned v=__builtin_ctz(candidates), bit=1u<<v;
            const int depth=rooms.visibility(v,p.rooms[j]).depth;
            if (assigned&bit) {
                ++scene.stats.duplicatePropRooms;
                if (depth>=depths[v]) continue;
            }
            assigned|=bit;
            depths[v]=depth;
            owners[v]=j;
        }
    }
    for (;assigned;assigned&=assigned-1) {
        const unsigned v=__builtin_ctz(assigned);
        links[owners[v]].views|=uint16_t(1u<<v);
        ++scene.stats.propOwners;
    }
    return true;
}

bool World::prepareLists(unsigned memberships)
{
    const unsigned n=rooms.size();
    unsigned cursor=0,used=0;
    for (unsigned row=0;row<rooms.activeRooms();++row) {
        unsigned previousMask=0,previousPasses=0;
        const unsigned roomId=rooms.activeRoom(row);
        const unsigned i=roomId-1;
        const unsigned views=rooms.viewMask(roomId);
        auto &list=lists[i];
        list.first=cursor;
        list.firstBlock=used;
        list.layerViews[0]=0;
        list.layerViews[1]=decalHeads[roomId] ? views : 0;
        prepared[i]={};
        prepared[i].source.layers=layers.get()+2*i;
        if (!scene.include(i,views)) return false;
        // bgGfx tests the portal rectangle for room visibility but sets
        // the viewport as the raster clip. A neighbour can own the trim
        // on this side of the opening. Keep those sections in both passes.
        const unsigned opaqueRoom=scene.selectRoom(*assets[i].mesh,layers[2*i],windows,views);
        // Keep authored props, dynamic actors and room geometry in their
        // original order. Both passes address this same sequence.
        unsigned group=0,lanes=0,groupFirst=0,live=list.head;
        unsigned dynamic=list.dynamic;
        for (;;) {
            while (!lanes && group<list.groups) {
                const auto &batch=propGroups[list.firstGroup+group++];
                groupFirst=batch.first;
                lanes=visibleLanes(batch,views);
            }
            unsigned k;
            if (lanes) {
                k=members[groupFirst+__builtin_ctz(lanes)].next;
                lanes&=lanes-1;
            } else {
                if (live==end) {
                    if (dynamic==end) break;
                    live=dynamic;
                    dynamic=end;
                }
                k=live;
                live=members[k].next;
            }
            ++scene.stats.memberships;
            const auto &member=members[k];
            const unsigned id=member.object;
            auto &item=prepared[id];
            if (id>=n && id<n+propCount && item.propFrame!=propFrame && !prepareProp(k))
                return false;
            const unsigned mask=views&member.views&item.views;
            if (!mask) continue;
            if (!item.source.mesh) {
                if (!item.plan(objects[id],scene.stats)) return false;
                if (id>=n && id-n<sceneryCount) scenery[id-n].reset(item.source);
                if (objects[id].carried) for (unsigned pass:item.passes)
                    scene.stats.carriedPlans+=unsigned(bool(pass&2))+unsigned(bool(pass&4));
            }
            // Opaque sections can all miss a portal while glass, decals
            // or other transparent geometry in the same room remain visible.
            const unsigned opaqueViews=id==i ? mask&opaqueRoom : mask;
            const bool opaque=item.passes[0] && opaqueViews;
            const bool alpha=item.passes[1]!=0;
            if (!opaque && !alpha) continue;
            if (opaque) list.layerViews[0]|=opaqueViews;
            if (alpha) list.layerViews[1]|=mask;
            ++scene.stats.scheduledObjects;
            scene.stats.passEntries+=unsigned(opaque)+unsigned(alpha);
            unsigned entry=id;
            const unsigned slot=id-n;
            if (slot<sceneryCount && item.source.sceneryCall && !objects[id].part) {
                const unsigned passes=unsigned(opaque)+2*unsigned(alpha);
                if ((opaque && !scenery[slot].passes[0].call) ||
                    (alpha && !scenery[slot].passes[1].call)) return false;
                bool join=cursor>list.first && previousMask==mask && previousPasses==passes &&
                          (draws[cursor-1]&0xffffu)+1==slot;
                if (join) {
                    const unsigned first=(draws[cursor-1]>>16)&ScenerySpan::firstMask;
                    for (unsigned p=0;p<2;++p) if (passes&(1u<<p)) {
                        const auto length=scenery[slot].passes[p].call-scenery[first].passes[p].call;
                        if (length+1+item.source.ranges[p]->words>Commands::blockWords) join=false;
                    }
                }
                scenery[slot].account(item.source,mask,join,scene.stats);
                const unsigned light=item.source.movingLight ? ScenerySpan::lit : 0;
                if (join) {
                    draws[cursor-1]=(draws[cursor-1]&0xffff0000u)|light|slot;
                    continue;
                }
                previousMask=mask;
                previousPasses=passes;
                entry=ScenerySpan::marker|light|(slot<<16)|slot;
                ++scene.stats.sceneryStreams;
            } else previousMask=0;
            if (cursor==memberships) return false;
            const unsigned lane=(cursor-list.first)&31;
            if (!lane) {
                if (used==blockLimit) return false;
                blocks[used++]={};
            }
            draws[cursor++]=entry;
            auto &block=blocks[used-1];
            const unsigned bit=1u<<lane;
            for (unsigned m=mask;m;m&=m-1) {
                const unsigned v=__builtin_ctz(m);
                if (opaque && (opaqueViews&(1u<<v))) block.selected[0][v]|=bit;
                if (alpha) block.selected[1][v]|=bit;
            }
        }
        list.blocks=used-list.firstBlock;
    }
    scene.stats.drawBlocks=used;
    return true;
}

bool World::drawSky(Commands &out, unsigned camera)
{
    // Sky geometry follows the eye. It fills the entire player viewport,
    // independent of portal membership and without occluding the level.
    Joint pose{};
    const Point eye = eyes[camera];
    pose.world = identity;
    pose.world.rows[3] = {eye.x,eye.y,eye.z,1};
    DrawSource object{sky,&pose,nullptr,nullptr,nullptr,1,layers.get()+2*(rooms.size()+modelCount),{}};
    if (!object.select(0)) return false;
    const Visit visit{&object,windows[camera],camera};
    for (unsigned layer=0;layer<2;++layer)
        if (!scene.replay(out,visit,layer)) return false;
    scene.invalidateState();
    return true;
}

bool World::loadGlass(unsigned &budget)
{
    if (!glassGroups) return true;
    const unsigned blockCount=(paneCount+31)/32;
    const uint64_t bytes=uint64_t(glassGroups)*sizeof(GlassGroup)+uint64_t(paneCount)*sizeof(Pane)+
                         uint64_t(blockCount)*sizeof(PaneBlock);
    if (bytes>budget) return false;
    panes.reset(new(std::nothrow) Pane[paneCount]);
    paneBlocks.reset(new(std::nothrow) PaneBlock[blockCount]);
    glass.reset(new(std::nothrow) GlassGroup[glassGroups]);
    if (!panes || !glass || !paneBlocks) return false;
    budget-=unsigned(bytes);
    unsigned groups=0;
    for (unsigned i=0;i<rooms.size();++i) {
        const auto &mesh=*assets[i].mesh;
        auto &layer=layers[2*i+1];
        for (unsigned j=0;j<mesh.drawCount;++j) {
            const auto &d=mesh.draws()[j];
            if (!d.glassGroup()) continue;
            auto *group=glass.get()+groups++;
            if (!layer.glass) layer.glass=group;
            for (unsigned k=0;k<d.vertexCount/4;++k) {
                const unsigned id=intact++;
                auto &p=panes[id];
                p.group=group;
                p.room=uint16_t(i+1);
                p.slot=k;
                for (unsigned c=0;c<4;++c) {
                    auto &v=p.corners[c];
                    std::memcpy(&v,mesh.vertices(d)+(4*k+c)*d.stride(),sizeof v);
                    if (!c) p.low=p.high=v;
                    p.low={std::min(p.low.x,v.x),std::min(p.low.y,v.y),std::min(p.low.z,v.z)};
                    p.high={std::max(p.high.x,v.x),std::max(p.high.y,v.y),std::max(p.high.z,v.z)};
                }
                paneBlocks[id/32].index.insert({p.low,p.high},1u<<(id%32));
            }
        }
    }
    return groups==glassGroups && intact==paneCount;
}

void World::tickGlass(unsigned ticks,bool restore)
{
    if (intact==paneCount) return;
    for (unsigned base=0;base<paneCount;base+=32) {
        auto &block=paneBlocks[base/32];
        for (unsigned bits=restore ? block.broken : block.fadingMarks;bits;bits&=bits-1) {
            const unsigned slot=__builtin_ctz(bits);
            auto &p=panes[base+slot];
            p.timer-=std::min(ticks,p.timer);
            if (block.fadingMarks&(1u<<slot)) {
                constexpr unsigned end=Pane::restoreTicks-Pane::fadeTicks;
                const unsigned remaining=p.timer>end ? p.timer-end : 0;
                fadeGlass(p,remaining);
                if (!remaining) block.fadingMarks&=~(1u<<slot);
            }
            if (!restore) continue;
            if (p.timer<120) layers[2*p.room-1].panes->update(*p.group,p.slot,p.timer);
            if (p.timer) continue;
            p.damage=0;
            block.broken&=~(1u<<slot);
            ++intact;
        }
    }
}

unsigned World::hitGlass(Point from,Point to,float power,Random &random,GlassBreak (&events)[5],
                         bool crossing,unsigned kind,bool *touched)
{
    if (touched) *touched=false;
    if (!intact || !(power>0)) return 0;
    const Point low{std::min(from.x,to.x),std::min(from.y,to.y),std::min(from.z,to.z)};
    const Point high{std::max(from.x,to.x),std::max(from.y,to.y),std::max(from.z,to.z)};
    auto diff=[](Point a,Point b) { return Point{a.x-b.x,a.y-b.y,a.z-b.z}; };
    auto dot=[](Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; };
    auto cross=[](Point a,Point b) {
        return Point{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    };
    const Point delta=diff(to,from);
    float fraction=0;
    Point normal{};
    auto intersects=[&](Point a,Point b,Point c) {
        const Point e=diff(b,a), f=diff(c,a), h=cross(delta,f), s=diff(from,a);
        const float det=dot(e,h);
        if (det>-1e-8f && det<1e-8f) return false;
        const float inv=1.f/det, u=dot(s,h)*inv;
        if (u<0 || u>1) return false;
        const Point q=cross(s,e);
        const float v=dot(delta,q)*inv, t=dot(f,q)*inv;
        if (!(v>=0 && u+v<=1 && t>0 && t<=1)) return false;
        fraction=t;
        normal=cross(e,f);
        return true;
    };
    unsigned hits=0, count=0;
    ++paneQueries;
    const SpatialBlock::Region region(low,high);
    for (unsigned base=0;base<paneCount && hits<5;base+=32) {
        auto &block=paneBlocks[base/32];
        unsigned bits=block.index.query(region)&~block.broken;
        for (;bits && hits<5;bits&=bits-1) {
            ++paneCandidates;
            const unsigned slot=__builtin_ctz(bits);
            auto &p=panes[base+slot];
            if (low.x>p.high.x || high.x<p.low.x || low.y>p.high.y ||
                high.y<p.low.y || low.z>p.high.z || high.z<p.low.z) continue;
            const auto *v=p.corners;
            if (!intersects(v[0],v[1],v[2]) && !intersects(v[2],v[1],v[3])) continue;
            ++hits;
            if (touched) *touched=true;
            if (!crossing) {
                p.damage+=power;
                if (p.damage<.5f-.1f*float(random.next())*0x1p-32f) {
                    const Point center{from.x+delta.x*fraction,from.y+delta.y*fraction,
                                       from.z+delta.z*fraction};
                    const float inv=(dot(normal,delta)>0 ? -1.f : 1.f)/std::sqrt(dot(normal,normal));
                    markGlass(p,center,{normal.x*inv,normal.y*inv,normal.z*inv},random,kind);
                    continue;
                }
            }
            block.broken|=1u<<slot;
            for (auto mark:p.marks) if (mark) block.fadingMarks|=1u<<slot;
            p.timer=Pane::restoreTicks;
            layers[2*p.room-1].panes->update(*p.group,p.slot,p.timer);
            --intact;
            ++shattered;
            if (crossing) ++crossings;
            events[count++]={v[1],201+(random.next()&3)};
        }
    }
    return count;
}

bool World::draw(Commands &out, unsigned camera)
{
    if (!frameReady || camera>=viewCount) return false;
    const unsigned n = rooms.visibleCount(camera);
    if (!n) return false;
    scene.invalidateState();
    if (sky && !drawSky(out,camera)) return false;
    // Roomless scenery is world-space geometry beyond the room graph.
    // Keep parallax and normal depth tests. Opaque room walls drawn
    // after it cover the exterior except where there are openings.
    if (exteriorCount) {
        for (unsigned pass=0;pass<2;++pass) for (unsigned i=0;i<authoredCount;++i) {
            const auto &p=residentProps[i];
            if (p.roomCount || !(p.object.playerMask&(1u<<camera))) continue;
            DrawSource prop{p.object.mesh,&p.object.rigid->root,nullptr,nullptr,nullptr,1,
                            modelLayers(p.model),{}};
            if (!prop.layers || !prop.select(p.object.part) ||
                !scene.replay(out,{&prop,windows[camera],camera},pass)) return false;
        }
        scene.invalidateState();
    }
    unsigned intensity=255;
    auto submitRoom=[&](unsigned id,unsigned layer) {
        const auto &list=lists[id-1];
        if (!(list.layerViews[layer]&(1u<<camera))) return true;
        if (layer) ++scene.stats.translucentRooms;
        else ++scene.stats.opaqueRooms;
        const unsigned value=rooms.intensity(id);
        if (value!=intensity && !Geometry::roomIntensity(out,value)) return false;
        intensity=value;
        // Rooms::walk starts at the viewport and only intersects or unions
        // clips within it. Actor windows inherit that same invariant.
        const Clip portal=rooms.visibility(camera,id).clip;
        if (layer && decalHeads[id] && !drawDecals(out,camera,id,windows[camera])) return false;
        for (unsigned j=0;j<list.blocks;++j) {
            uint32_t selected=blocks[list.firstBlock+j].selected[layer][camera];
            const auto *span=draws.get()+list.first+32*j;
            for (;selected;selected&=selected-1) {
                const unsigned index=span[__builtin_ctz(selected)];
                if (index&ScenerySpan::marker) {
                    if (!scene.replayScenery(out,scenery.get(),rooms.size(),index,portal,camera,layer))
                        return false;
                    continue;
                }
                const auto &item=prepared[index];
                const auto &object=objects[index];
                const Clip clip=index==id-1 ? windows[camera] :
                                object.actorClips ? object.actorClips[camera] : portal;
                ++scene.stats.roomVisits;
                const unsigned mask=item.passes[layer];
                if (item.source.actor) {
                    if ((mask>>3) && !scene.replayActor(out,{&item.source,clip,camera},object.carried,0,mask>>3))
                        return false;
                    if ((mask&7) && !scene.replayActor(out,{&item.source,clip,camera},object.carried,layer,mask&7))
                        return false;
                    continue;
                }
                if ((mask&8) && !scene.replay(out,{&item.source,clip,camera},0,true)) return false;
                if ((mask&1) && !scene.replay(out,{&item.source,clip,camera},layer)) return false;
            }
        }
        return true;
    };

    // Visibility stores deeper portals first. Populate reversed Z from
    // the camera outward, keeping the original order at equal depth and
    // within each room. The existing per-view masks select both passes.
    for (unsigned end=n;end;) {
        unsigned first=end-1;
        const auto depth=rooms.visibility(camera,rooms.at(camera,first)).depth;
        while (first && rooms.visibility(camera,rooms.at(camera,first-1)).depth==depth) --first;
        ++scene.stats.depthGroups;
        for (unsigned i=first;i<end;++i)
            if (!submitRoom(rooms.at(camera,i),0)) return false;
        end=first;
    }
    // Glass, decals, fading actors and props blend against the completed
    // opaque scene in the original far-to-near portal sequence.
    for (unsigned i=0;i<n;++i)
        if (!submitRoom(rooms.at(camera,i),1)) return false;
    return intensity==255 || Geometry::roomIntensity(out,255);
}
}
