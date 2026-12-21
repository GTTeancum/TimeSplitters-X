#include "scene.h"
#include <cstring>
#include <new>

namespace tsx {
bool MeshLayer::link(Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget,
                     bool sky,Partition partition,LinkStats &stats,MaterialBank &materials,MaterialIndex &index)
{
    auto pass=levelPass(layer);
    bank=&materials;
    raster=materials.raster[layer+2*unsigned(sky)];
    whole={};
    // An entirely hidden opaque section has no executable boundary.
    // In that case keep portal clipping and submit the visible runs together.
    if (partition==Partition::RoomSections) {
        for (unsigned i=0;i+1<mesh.partCount;++i) {
            const auto &p=mesh.parts()[i];
            unsigned j=0;
            while (j<p.count && mesh.draws()[p.first+j].layer==Draw::hidden) ++j;
            if (j==p.count) { partition=Partition::Whole; break; }
        }
    }
    const bool separateParts=partition!=Partition::Whole;
    if (partition==Partition::RoomSections) {
        // The final transparent part doubles as the end boundary.
        if (layer) return false;
        if (mesh.partCount==1) return true; // No opaque sections.
        const unsigned bytes=mesh.partCount*sizeof(Boundary);
        if (bytes>budget) return false;
        boundaries.reset(new(std::nothrow) Boundary[mesh.partCount]);
        if (!boundaries) return false;
        budget-=bytes;
    } else if (separateParts) {
        const unsigned bytes=mesh.partCount*sizeof(Range);
        if (bytes>budget) return false;
        parts.reset(new(std::nothrow) Range[mesh.partCount]);
        if (!parts) return false;
        budget-=bytes;
    }
    auto &count=whole.count;
    if (sky) pass.depthTest=pass.depthWrite=false;
    // Only a skeletal mesh can change its model transform between parts.
    const bool articulated=*mesh.shapeCount()!=0;
    bool breakable=false;
    constexpr Clip placeholder{0,0,640,480};
    // Count heads before allocating. Only the second pass edits packets,
    // after both texture addresses and physical vertex addresses are final.
    for (unsigned phase=0;phase<2;++phase) {
        unsigned groups=0;
        MeshRun run{};
        MaterialState state{};
        const Draw *previous=nullptr;
        auto *next=calls.get();
        auto record=[&](Range &span,const uint32_t *head) {
            const auto &draw=mesh.draws()[run.first];
            auto &sum=span.summary;
            if (!span.calls) {
                span.calls=head;
                sum.first=run.first;
                sum.initial=run.initial;
            } else {
                // All counts exclude the first draw, already accounted
                // for by submit. Subsequent run heads are interior draws.
                ++sum.draws;
                sum.triangles+=draw.indexCount/3;
                sum.packetWords+=draw.packetWords();
            }
            sum.draws+=run.draws;
            sum.triangles+=run.triangles;
            sum.packetWords+=run.packetWords;
            sum.linkedWords+=run.linkedWords;
            sum.last=run.last;
            span.words=unsigned(next-span.calls);
            span.lit|=draw.shader==Shader::Lit;
        };
        auto finish=[&]() {
            // Interior material transitions are already in the mesh. Only
            // the entry and exit bindings cross the CPU submission boundary.
            if (run.draws && !materials.link(index,previous->texture,state.binding,budget,run.last))
                return false;
            const auto &draw=mesh.draws()[run.first];
            if (whole.calls)
                ResidentState::transition(next,materials,whole.summary.last,run.initial);
            auto *head=next;
            *next++=Geometry::drawCall(mesh,draw);
            if (draw.glassGroup()) {
                // Hidden groups enter at the last word. Glass must never
                // share a packet tail with another draw.
                if (run.draws || mesh.packet(draw)[draw.packetWords()-1]!=0x00020000u)
                    return false;
                auto &group=glass[draw.glassGroup()-1];
                group.draw=&draw;
                group.slotCall=head;
                group.intactCall=*head;
            }
            record(whole,head);
            if (parts) record(parts[draw.part],head);
            if (boundaries) {
                if (draw.part+1u>=mesh.partCount) return false;
                auto &start=boundaries[draw.part];
                if (!start.begin) {
                    start.begin=head;
                    start.initial=run.initial;
                }
                auto &stop=boundaries[draw.part+1];
                stop.end=next;
                stop.last=run.last;
                const auto &first=mesh.draws()[whole.summary.first];
                stop.heads=groups;
                stop.draws=whole.summary.draws+1;
                stop.triangles=whole.summary.triangles+first.indexCount/3;
                stop.packetWords=whole.summary.packetWords+first.packetWords();
                stop.linkedWords=whole.summary.linkedWords;
                stop.programs=whole.programChanges;
                stop.alpha=whole.alphaChanges;
            }
            return true;
        };
        for (unsigned i=0;i<mesh.drawCount;++i) {
            Draw &d=mesh.draws()[i];
            if (d.layer!=layer) continue;
            if (!phase && d.glassGroup()) breakable=true;
            TextureBinding binding;
            if (!binding.resolve(textures,d,pass)) return false;
            uint32_t scratch[128];
            Commands out{scratch,scratch+128};
            if (previous && !d.glassGroup() && !previous->glassGroup() &&
                d.shader==previous->shader && (!separateParts || previous->part==d.part) &&
                (!articulated || d.shader==Shader::Actor ||
                 mesh.parts()[d.part].palette[0]==mesh.parts()[previous->part].palette[0])) {
                // Entering a textured run takes six register pairs, four
                // consecutive texture registers with one header, and a
                // filter pair. The clip and raster state stay unchanged.
                static_assert(6*2+5+2<=Geometry::layoutWords);
                auto candidate=state;
                if (!candidate.bind(out,binding,pass,placeholder)) return false;
                const unsigned words=unsigned(out.cursor-scratch);
                if (words<=Geometry::layoutWords) {
                    if (phase && !Geometry::linkNext(mesh,*previous,d,scratch,words)) return false;
                    if (phase && state.binding.program!=binding.program) {
                        ++whole.programChanges;
                        const bool changedAlpha=state.binding.program && binding.program;
                        if (changedAlpha) ++whole.alphaChanges;
                        if (parts) {
                            ++parts[d.part].programChanges;
                            if (changedAlpha) ++parts[d.part].alphaChanges;
                        }
                    }
                    state=candidate;
                    ++run.draws;
                    run.triangles+=d.indexCount/3;
                    run.packetWords+=d.packetWords()-Geometry::linkedPrefix(*previous,d)+words;
                    if (previous+1==&d) {
                        --run.packetWords; // Previous RETURN replaced in place.
                        if (phase) {
                            ++stats.linearLinks;
                            if (previous->vertexOffset==d.vertexOffset) ++stats.sharedBases;
                        }
                    }
                    run.linkedWords+=words;
                    previous=&d;
                    continue;
                }
            }
            if (phase && groups && !finish()) return false;
            if (phase && groups>=count) return false;
            if (phase && parts) ++parts[d.part].count;
            ++groups;
            run={};
            run.first=i;
            if (phase && !materials.link(index,d.texture,binding,budget,run.initial)) return false;
            run.last=run.initial;
            previous=&d;
            out.cursor=scratch;
            state={};
            if (!state.bind(out,binding,pass,placeholder)) return false;
        }
        if (phase) {
            if (groups!=count || !finish()) return false;
            stats.staticRuns+=count;
            stats.callWords+=whole.words;
            return true;
        }
        count=groups;
        if (!count) return true;
        // Each head needs one mesh call and at most two material calls
        // between heads. Entry state is bound against the live camera.
        const unsigned words=3*count-2;
        const unsigned bytes=words*sizeof(uint32_t)+(breakable ? sizeof(GlassPlan) : 0);
        if (bytes>budget) return false;
        if (breakable) {
            if (!glass || separateParts) return false;
            panes.reset(new(std::nothrow) GlassPlan);
            if (!panes) return false;
        }
        calls.reset(new(std::nothrow) uint32_t[words]);
        if (!calls) return false;
        budget-=bytes;
    }
    return false;
}

bool DrawSource::select(unsigned part)
{
    if (!mesh || !layers || (part && part!=Instance::rootOnly && part>=mesh->partCount))
        return false;
    for (unsigned layer=0;layer<2;++layer) {
        if (part && !layers[layer].parts) return false;
        ranges[layer]=&layers[layer].range(part);
    }
    return true;
}

void ActorStream::Totals::add(SceneStats &stats,unsigned views) const
{
    stats.linkedPrograms+=views*programs;
    stats.linkedAlphaChanges+=views*alpha;
    stats.materialCalls+=views*materials;
    stats.liveStateWords+=views*materials;
    stats.characterRuns+=views*bodyRuns;
    stats.characterDraws+=views*(bodyDraws-bodyRuns);
    stats.actorDraws+=views*bodyDraws;
    stats.modelRuns+=views*modelRuns;
    stats.modelDraws+=views*(modelDraws-modelRuns);
    stats.linkedWords+=views*linked;
    stats.draws+=views*(bodyDraws+modelDraws);
    stats.triangles+=views*triangles;
    stats.residentWords+=views*resident;
}

namespace {
unsigned viewCount(unsigned mask)
{
    unsigned views=0;
    for (;mask;mask&=mask-1) ++views;
    return views;
}

// Link resident material and geometry calls after a pose slot. Keep a
// single-view tally so changing visibility never invalidates the list.
bool emitRuns(uint32_t *&next,MaterialKey &binding,const DrawSource &source,
              unsigned layer,ActorStream::Totals &totals,SceneStats &stats)
{
    const auto &pass=source.layers[layer];
    const auto &range=*source.ranges[layer];
    const auto &sum=range.summary;
    ++stats.meshSequences;
    stats.interiorRuns+=range.count-1;
    const auto &first=source.mesh->draws()[sum.first];
    auto *before=next;
    ResidentState::transition(next,*pass.bank,binding,sum.initial);
    std::memcpy(next,range.calls,range.words*sizeof(uint32_t));
    next+=range.words;
    binding=sum.last;
    totals.programs+=range.programChanges;
    totals.alpha+=range.alphaChanges;
    totals.materials+=unsigned(next-before)-range.count;
    if (source.actor) {
        totals.bodyRuns+=range.count;
        totals.bodyDraws+=1+sum.draws;
    } else {
        totals.modelRuns+=range.count;
        totals.modelDraws+=1+sum.draws;
    }
    totals.linked+=sum.linkedWords;
    totals.triangles+=first.indexCount/3+sum.triangles;
    totals.resident+=first.packetWords()+sum.packetWords;
    return source.mesh->lighting || range.lit;
}

bool planActor(const Prepared &item,const Carried *held,unsigned layer,SceneStats &stats)
{
    const unsigned mask=item.passes[layer];
    if (!mask) return true;
    auto &stream=item.source.actor->passes[layer];
    // Pose addresses belong to this frame, even if the same roster slot
    // and the same mesh survived a respawn.
    stream.ready=false;
    auto part=[&](unsigned i)->const DrawSource & {
        return i ? held->sources[i-1] : item.source;
    };
    const MeshLayer::Range *ranges[3]{};
    for (unsigned m=mask;m;m&=m-1) {
        const unsigned i=__builtin_ctz(m);
        ranges[i]=part(i).ranges[layer];
    }
    if (ranges[0]==stream.parts[0] && ranges[1]==stream.parts[1] && ranges[2]==stream.parts[2]) {
        ++stats.actorRetained;
    } else {
        MaterialKey binding=ranges[__builtin_ctz(mask)]->summary.initial;
        stream.initial=binding.value;
        stream.lit=0;
        stream.totals={};
        auto *next=stream.calls;
        for (unsigned m=mask;m;m&=m-1) {
            const unsigned i=__builtin_ctz(m);
            const auto &range=*ranges[i];
            const unsigned used=unsigned(next-stream.calls);
            if (!range.calls || used+1+range.words+(m==mask ? 0 : 2)>stream.capacity)
                return false;
            stream.slot[i]=used;
            *next++=0;
            if (emitRuns(next,binding,part(i),layer,stream.totals,stats)) stream.lit|=1u<<i;
        }
        for (unsigned i=0;i<3;++i) stream.parts[i]=ranges[i];
        stream.last=binding.value;
        stream.words=unsigned(next-stream.calls);
        ++stats.actorStreams;
    }
    const unsigned views=viewCount(item.views);
    stream.totals.add(stats,views);
    stats.carriedPasses+=views*viewCount(mask>>1);
    return true;
}
}

bool Prepared::plan(const Instance &object,SceneStats &stats)
{
    source.mesh=object.mesh;
    source.colors=&object.lightColors;
    source.column=object.column;
    source.actor=object.actor;
    source.packet=object.rigid ? &object.rigid->packet : nullptr;
    source.jointCount=object.jointCount;
    if (!source.select(object.part)) return false;
    for (unsigned layer=0;layer<2;++layer)
        passes[layer]=source.ranges[layer]->count ? 1 : 0;
    fading=object.rigid && !object.sceneryCall && object.rigid->root.world.rows[3].w<1;
    if (fading) {
        // A fading prop can also have authored translucent parts. Keep
        // those draws and move its opaque span to the same pass.
        if (passes[0]) passes[1]|=8;
        passes[0]=0;
    }
    auto *held=object.carried;
    if (held && (!source.actor || held->count>2)) return false;
    for (unsigned hand=0;held && hand<held->count;++hand) {
        auto &pose=held->hands[hand];
        auto &child=held->sources[hand];
        child={held->mesh[hand],&pose.root,source.colors,nullptr,&pose.packet,1,held->layers[hand],{}};
        const bool whole=(held->bag && hand+1==held->count) || (held->flashes&(1u<<hand));
        if (!child.select(whole ? 0 : Instance::rootOnly)) return false;
        for (unsigned layer=0;layer<2;++layer)
            if (child.ranges[layer]->count) passes[layer]|=2u<<hand;
    }
    if (source.actor) {
        if (!source.actor->passes) return false;
        for (unsigned layer=0;layer<2;++layer)
            if (!planActor(*this,held,layer,stats)) return false;
        // Keep each original mesh range, but schedule both in the alpha pass.
        if (source.actor->opacity<1 && passes[0]) {
            passes[1]|=passes[0]<<3;
            passes[0]=0;
        }
    }
    return true;
}

void ScenerySpan::reset(const DrawSource &source)
{
    // A prop can belong to several rooms. Restore both CPU slots once
    // before resolving any of its owner cameras for the new frame.
    for (auto &pass:passes) if (pass.call) {
        *pass.call=source.sceneryCall;
        pass.through=0;
    }
    if (source.movingLight && (passes[0].call || passes[1].call))
        source.packet->shared=true;
}

void ScenerySpan::account(const DrawSource &source,unsigned mask,bool joined,SceneStats &stats) const
{
    const unsigned views=viewCount(mask);
    ++stats.sceneryEntries;
    stats.sceneryViews+=views;
    for (unsigned p=0;p<2;++p) {
        if (!passes[p].call) continue;
        const auto &range=*source.ranges[p];
        const auto &sum=range.summary;
        const auto &first=source.mesh->draws()[sum.first];
        const unsigned extra=joined ? passes[p].transitions : 0;
        const unsigned calls=views*(range.words-range.count+extra);
        stats.sceneryCalls+=views;
        // Include whole-span copies. A newly emitted light below replaces
        // one of these expected replays with an upload.
        if (source.movingLight) stats.sceneryLightReplays+=views;
        stats.roomVisits+=views;
        stats.liveStateWords+=calls;
        stats.materialCalls+=calls;
        stats.linkedPrograms+=views*range.programChanges;
        stats.linkedAlphaChanges+=views*range.alphaChanges;
        stats.modelRuns+=views*range.count;
        stats.modelDraws+=views*(1+sum.draws-range.count);
        stats.linkedWords+=views*sum.linkedWords;
        stats.draws+=views*(1+sum.draws);
        stats.triangles+=views*(first.indexCount/3+sum.triangles);
        stats.residentWords+=views*(first.packetWords()+sum.packetWords);
    }
}

bool Scene::beginStream(Commands &commands,const MaterialBank &bank,Clip clip,
                        unsigned camera,unsigned pass,MaterialKey initial)
{
    if (camera>=cameraCount) return false;
    if (currentCamera!=camera && !Geometry::setView(commands,cameras[camera].view)) return false;
    currentCamera=camera;
    unsigned calls=0;
    auto *before=commands.cursor;
    if (!materials.bind(commands,bank,initial,bank.raster[pass],clip,calls)) return false;
    stats.liveStateWords+=unsigned(commands.cursor-before);
    stats.materialCalls+=calls;
    return true;
}

bool Scene::replayActor(Commands &commands,const Visit &visit,const Carried *held,
                        unsigned pass,unsigned mask)
{
    const auto &body=*visit.object;
    auto &stream=body.actor->passes[pass];
    const unsigned words=30+ResidentState::maxWords+stream.words;
    // A reserve can rewind PFIFO. Only use the short reservation when
    // all pose calls are live and no new block is needed.
    if (!stream.ready || stream.generation!=commands.generation || !commands.fits(words)) {
        const unsigned poses=(mask&1 ? Geometry::actorWords+3 : 0)+
            viewCount(mask>>1)*(Geometry::modelWords(true)+3);
        if (!commands.reserve(words+poses)) return false;
    }
    if (!beginStream(commands,*body.layers[pass].bank,visit.clip,visit.camera,
                     body.actor->opacity<1 ? 1 : pass,{stream.initial})) return false;
    if (stream.ready && stream.generation==commands.generation) {
        std::memcpy(commands.cursor,stream.calls,stream.words*sizeof(uint32_t));
        commands.cursor+=stream.words;
        stats.paletteReplays+=mask&1;
        stats.modelReplays+=viewCount(mask>>1);
        ++stats.actorCopies;
    } else {
        if (stream.ready) ++stats.actorRelinks;
        stream.ready=commands.owner!=nullptr;
        stream.generation=commands.generation;
        for (unsigned m=mask;m;) {
            const unsigned i=__builtin_ctz(m);
            m&=m-1;
            const auto &source=i ? held->sources[i-1] : body;
            auto *start=commands.cursor;
            if (!i) {
                if (!Geometry::setActor(commands,*body.actor,*body.colors)) return false;
                if (commands.cursor-start==1) ++stats.paletteReplays;
                else if (body.actor->packet.call) ++stats.palettePackets;
            } else {
                const bool lit=stream.lit&(1u<<i);
                if (!Geometry::setModel(commands,*source.pose,lit ? source.colors : nullptr,
                                        source.packet)) return false;
                if (commands.cursor-start==1) ++stats.modelReplays;
                else {
                    ++stats.modelLoads;
                    if (source.packet->call) ++stats.modelPackets;
                }
            }
            // Single-view poses are inline. Shared poses supply the CALL
            // for subsequent views in the same push-buffer generation.
            const auto &packet=i ? *source.packet : body.actor->packet;
            stream.calls[stream.slot[i]]=packet.call;
            stream.ready&=packet.call && packet.generation==commands.generation;
            const unsigned begin=stream.slot[i]+1;
            const unsigned end=m ? stream.slot[__builtin_ctz(m)] : stream.words;
            std::memcpy(commands.cursor,stream.calls+begin,(end-begin)*sizeof(uint32_t));
            commands.cursor+=end-begin;
        }
    }
    if (mask&1) ++stats.paletteLoads;
    if (mask>>1) { currentJoint=nullptr; modelLit=false; }
    materials.binding={stream.last};
    return true;
}

bool Scene::replayScenery(Commands &commands,ScenerySpan *spans,unsigned base,unsigned entry,
                          Clip clip,unsigned camera,unsigned pass)
{
    const unsigned first=(entry>>16)&ScenerySpan::firstMask,last=entry&0xffffu;
    auto &start=spans[first].passes[pass];
    const auto &head=ready[base+first].source;
    const auto &tail=*ready[base+last].source.ranges[pass];
    const auto *end=spans[last].passes[pass].call+1+tail.words;
    const unsigned words=unsigned(end-start.call);
    if (!commands.reserve(30+ResidentState::maxWords+words) ||
        !beginStream(commands,*head.layers[pass].bank,clip,camera,pass,
                     head.ranges[pass]->summary.initial)) return false;

    const uint32_t *next=start.call;
    if ((entry&ScenerySpan::lit) &&
        (start.generation!=commands.generation || start.through<=last)) {
        // A camera may select a shorter prefix than the next camera.
        // Rebuild only transient light slots, never the mesh or material
        // calls. Previously issued GPU commands own their original copies.
        const unsigned generation=commands.generation;
        start.through=0;
        for (unsigned i=first;i<=last;++i) {
            const auto &prop=ready[base+i].source;
            if (!prop.movingLight) continue;
            auto *slot=spans[i].passes[pass].call;
            const unsigned prefix=unsigned(slot-next);
            if (!commands.reserve(prefix+Geometry::movingLightWords+3)) return false;
            std::memcpy(commands.cursor,next,prefix*sizeof(uint32_t));
            commands.cursor+=prefix;
            auto *before=commands.cursor;
            if (!Geometry::setScenery(commands,prop.sceneryCall,*prop.pose,prop.colors,
                                       prop.packet)) return false;
            if (commands.cursor-before!=1) {
                --stats.sceneryLightReplays;
                ++stats.sceneryLightUpdates;
            }
            *slot=prop.packet->call;
            next=slot+1;
        }
        if (commands.owner && commands.generation==generation) {
            start.generation=generation;
            start.through=uint16_t(last+1);
        }
    }
    const unsigned remaining=unsigned(end-next);
    if (next!=start.call && !commands.reserve(remaining)) return false;
    std::memcpy(commands.cursor,next,remaining*sizeof(uint32_t));
    commands.cursor+=remaining;
    materials.binding=tail.summary.last;
    currentJoint=nullptr;
    modelLit=false;
    return true;
}

void MeshLayer::GlassPlan::update(GlassGroup &g,unsigned slot,unsigned ticks)
{
    const unsigned count=g.draw->vertexCount/4;
    const unsigned before=g.missing;
    const bool wasPartial=before<count && (before || g.fading);
    if (!g.change(slot,ticks)) return;
    const bool isPartial=g.missing<count && (g.missing || g.fading);
    missing=missing-before+g.missing;
    if (before==count) --hidden;
    if (g.missing==count) ++hidden;
    if (wasPartial || before==count) displacedWords-=g.draw->packetWords();
    if (isPartial || g.missing==count) displacedWords+=g.draw->packetWords();

    // Only CPU call slots change. Earlier submissions own their copies.
    // An empty group enters its standalone resident packet at RETURN,
    // preserving the surrounding material transitions and draw order.
    if (!isPartial)
        *g.slotCall=g.intactCall+(g.missing ? 4*(g.draw->packetWords()-1) : 0);
    if (wasPartial || isPartial) ready=false;
    if (wasPartial==isPartial) return;
    auto **link=&active;
    while (*link && (*link)->slotCall<g.slotCall) link=&(*link)->next;
    if (isPartial) {
        g.next=*link;
        *link=&g;
        ++partial;
    } else {
        *link=g.next;
        g.next=nullptr;
        --partial;
    }
}

bool MeshLayer::GlassPlan::emit(Commands &out,const Mesh &mesh,const Range &span,SceneStats &stats)
{
    if (!active || (ready && generation==out.generation)) {
        std::memcpy(out.cursor,span.calls,span.words*sizeof(uint32_t));
        out.cursor+=span.words;
        stats.glassReplays+=partial;
        return true;
    }
    // Only filtered groups reference the fenced push buffer. Fill those
    // slots in draw order on the first view after a change or rewind.
    // Reserve each group separately so a large fade can cross a rewind.
    ready=false;
    generation=out.generation;
    const auto *start=span.calls;
    for (auto *g=active;g;g=g->next) {
        const unsigned prefix=unsigned(g->slotCall-start);
        const unsigned words=Geometry::glassWords(*g->draw,*g);
        if (!out.reserve(prefix+words+3)) return false;
        std::memcpy(out.cursor,start,prefix*sizeof(uint32_t));
        out.cursor+=prefix;
        const bool reuse=out.canReplay(g->packet,words);
        if (!Geometry::glass(out,mesh,*g->draw,*g)) return false;
        if (reuse) ++stats.glassReplays;
        else ++stats.glassPackets;
        ++stats.breakableRuns;
        *g->slotCall=g->packet.call;
        start=g->slotCall+1;
    }
    const unsigned tail=unsigned(span.calls+span.words-start);
    if (!out.reserve(tail)) return false;
    std::memcpy(out.cursor,start,tail*sizeof(uint32_t));
    out.cursor+=tail;
    ready=out.owner && generation==out.generation;
    return true;
}

bool Scene::replayRoom(Commands &commands,const Visit &visit,const MeshLayer &layer)
{
    const unsigned camera=visit.camera,limit=visit.object->mesh->partCount-1;
    const auto *bound=layer.boundaries.get();
    unsigned first=bound[limit].next[camera];
    if (first==limit) return true;
    // At most two material calls between mesh heads. The room clip,
    // raster state and camera are the same across all visible intervals.
    if (!commands.reserve(30+ResidentState::maxWords+3*layer.whole.count-2) ||
        !beginStream(commands,*layer.bank,visit.clip,camera,0,bound[first].initial))
        return false;
    do {
        const auto &start=bound[first];
        const unsigned last=start.next[camera];
        const auto &stop=bound[last];
        const unsigned heads=stop.heads-start.heads;
        const unsigned draws=stop.draws-start.draws;
        const unsigned words=unsigned(stop.end-start.begin);
        auto *before=commands.cursor;
        // Only gaps need a fresh transition. All intervening changes
        // already reside in the linked list, in authored order.
        ResidentState::transition(commands.cursor,*layer.bank,materials.binding,start.initial);
        std::memcpy(commands.cursor,start.begin,words*sizeof(uint32_t));
        commands.cursor+=words;
        materials.binding=stop.last;

        const unsigned changes=unsigned(commands.cursor-before)-heads;
        stats.materialCalls+=changes;
        stats.liveStateWords+=changes;
        ++stats.roomSpans;
        ++stats.meshSequences;
        stats.interiorRuns+=heads-1;
        stats.roomRuns+=heads;
        stats.compiledDraws+=draws-heads;
        stats.draws+=draws;
        stats.triangles+=stop.triangles-start.triangles;
        stats.residentWords+=stop.packetWords-start.packetWords;
        stats.linkedWords+=stop.linkedWords-start.linkedWords;
        stats.linkedPrograms+=stop.programs-start.programs;
        stats.linkedAlphaChanges+=stop.alpha-start.alpha;
        if (last==limit) break;
        first=stop.next[camera];
    } while (first!=limit);
    return true;
}

bool Scene::replay(Commands &commands,const Visit &visit,unsigned pass,bool fading)
{
    if (visit.camera>=cameraCount) return false;
    const auto &span=*visit.object->ranges[pass];
    if (!span.count) return true;
    const auto &layer=visit.object->layers[fading ? 1 : pass];
    if (layer.boundaries) return replayRoom(commands,visit,layer);
    if (!submit(commands,layer,visit,span)) return false;
    ++stats.meshSequences;
    stats.interiorRuns+=span.count-1;
    stats.linkedPrograms+=span.programChanges;
    stats.linkedAlphaChanges+=span.alphaChanges;
    const auto &run=span.summary;
    const auto &d=visit.object->mesh->draws()[run.first];
    const unsigned hidden=layer.panes ? layer.panes->hidden : 0;
    const unsigned heads=span.count-hidden;
    const unsigned interior=1+run.draws-span.count;
    if (d.shader==Shader::Room) {
        stats.roomRuns+=heads;
        stats.compiledDraws+=interior;
    } else {
        stats.modelRuns+=heads;
        stats.modelDraws+=interior;
    }
    stats.linkedWords+=run.linkedWords;
    materials.binding=run.last;
    stats.draws+=1+run.draws-hidden;
    stats.triangles+=d.indexCount/3+run.triangles;
    stats.residentWords+=d.packetWords()+run.packetWords;
    if (layer.panes) {
        stats.glassSkipped+=hidden;
        stats.triangles-=2*layer.panes->missing;
        stats.residentWords-=layer.panes->displacedWords;
        stats.residentWords+=hidden; // RETURN only
    }
    return true;
}
}
