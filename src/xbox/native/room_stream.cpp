#include "scene.h"
#include <cstring>
#include <new>

namespace tsx {
bool MeshLayer::link(Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget,
                     bool sky,bool separateParts,LinkStats &stats,MaterialBank &materials,MaterialIndex &index)
{
    auto pass=levelPass(layer);
    bank=&materials;
    raster=materials.raster[layer+2*unsigned(sky)];
    whole={};
    if (separateParts) {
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
            if (breakable) {
                runs[groups-1]=run;
            } else {
                const auto &draw=mesh.draws()[run.first];
                if (whole.calls)
                    ResidentState::transition(next,materials,whole.summary.last,run.initial);
                const auto *head=next;
                *next++=Geometry::drawCall(mesh,draw);
                record(whole,head);
                if (separateParts) record(parts[draw.part],head);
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
                        if (separateParts) {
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
            if (phase && separateParts) {
                auto &span=parts[d.part];
                if (!span.count) span.first=groups;
                ++span.count;
            }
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
            if (!breakable) {
                stats.staticRuns+=count;
                stats.callWords+=whole.words;
            }
            return true;
        }
        count=groups;
        if (!count) return true;
        // Each head needs one mesh call and at most two material calls
        // between heads. Entry state is bound against the live camera.
        const unsigned words=3*count-2;
        const unsigned bytes=breakable ? count*sizeof(MeshRun) : words*sizeof(uint32_t);
        if (bytes>budget) return false;
        if (breakable) {
            runs.reset(new(std::nothrow) MeshRun[count]);
            if (!runs) return false;
        } else {
            calls.reset(new(std::nothrow) uint32_t[words]);
            if (!calls) return false;
        }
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

namespace {
unsigned viewCount(unsigned mask)
{
    unsigned views=0;
    for (;mask;mask&=mask-1) ++views;
    return views;
}

// Both fixed scenery and animated characters use the same flat material
// and mesh commands. The caller supplies one pose slot per source.
bool emitRuns(uint32_t *&next,MaterialKey &binding,const DrawSource &source,
              unsigned layer,unsigned views,SceneStats &stats)
{
    const auto &pass=source.layers[layer];
    const auto &range=*source.ranges[layer];
    stats.linkedPrograms+=views*range.programChanges;
    stats.linkedAlphaChanges+=views*range.alphaChanges;
    const auto &sum=range.summary;
    ++stats.meshSequences;
    stats.interiorRuns+=range.count-1;
    const auto &first=source.mesh->draws()[sum.first];
    auto *before=next;
    ResidentState::transition(next,*pass.bank,binding,sum.initial);
    std::memcpy(next,range.calls,range.words*sizeof(uint32_t));
    next+=range.words;
    binding=sum.last;
    const unsigned calls=views*(unsigned(next-before)-range.count);
    stats.materialCalls+=calls;
    stats.liveStateWords+=calls;
    const unsigned interior=1+sum.draws-range.count;
    if (source.actor) {
        stats.characterRuns+=views*range.count;
        stats.characterDraws+=views*interior;
        stats.actorDraws+=views*(1+sum.draws);
    } else {
        stats.modelRuns+=views*range.count;
        stats.modelDraws+=views*interior;
    }
    stats.linkedWords+=views*sum.linkedWords;
    stats.draws+=views*(1+sum.draws);
    stats.triangles+=views*(first.indexCount/3+sum.triangles);
    stats.residentWords+=views*(first.packetWords()+sum.packetWords);
    return source.mesh->lighting || range.lit;
}

void planActor(const Prepared &item,const Carried *held,unsigned layer,SceneStats &stats)
{
    auto &stream=item.source.actor->passes[layer];
    stream.words=0;
    stream.ready=false;
    const unsigned mask=item.passes[layer];
    if (!mask || !(item.views&(item.views-1))) return;
    auto part=[&](unsigned i)->const DrawSource & {
        return i ? held->sources[i-1] : item.source;
    };
    // One pose per source and up to two material calls between sources.
    unsigned bound=0;
    for (unsigned m=mask;m;m&=m-1) {
        const auto &range=*part(__builtin_ctz(m)).ranges[layer];
        if (!range.calls) return;
        bound+=1+range.words+(m==mask ? 0 : 2);
    }
    if (bound>ActorStream::capacity) { ++stats.actorOverflow; return; }
    const auto &head=part(__builtin_ctz(mask));
    MaterialKey binding=head.ranges[layer]->summary.initial;
    stream.initial=binding.value;
    stream.lit=0;
    const unsigned views=viewCount(item.views);
    auto *next=stream.calls;
    for (unsigned m=mask;m;m&=m-1) {
        const unsigned i=__builtin_ctz(m);
        stream.slot[i]=uint8_t(next-stream.calls);
        *next++=0;
        if (emitRuns(next,binding,part(i),layer,views,stats)) stream.lit|=1u<<i;
        if (i) stats.carriedPasses+=views;
    }
    stream.last=binding.value;
    stream.words=uint8_t(next-stream.calls);
    ++stats.actorStreams;
}
}

bool Prepared::plan(const Instance &object,SceneStats &stats)
{
    source.mesh=object.mesh;
    source.colors=&object.lightColors;
    source.actor=object.actor;
    source.packet=object.rigid ? &object.rigid->packet : nullptr;
    source.jointCount=object.jointCount;
    if (!source.select(object.part)) return false;
    for (unsigned layer=0;layer<2;++layer)
        passes[layer]=source.ranges[layer]->count ? 1 : 0;
    fading=object.rigid && object.actorClips && object.rigid->root.world.rows[3].w<1;
    if (fading) {
        if (!passes[0] || passes[1]) return false;
        passes[0]=0;
        passes[1]=1;
    }
    auto *held=object.carried;
    for (unsigned hand=0;held && hand<held->count;++hand) {
        auto &pose=held->hands[hand];
        auto &child=held->sources[hand];
        child={held->mesh,&pose.root,source.colors,nullptr,&pose.packet,1,held->layers,{}};
        if (!child.select(held->flashes&(1u<<hand) ? 0 : Instance::rootOnly)) return false;
        for (unsigned layer=0;layer<2;++layer)
            if (child.ranges[layer]->count) passes[layer]|=2u<<hand;
    }
    if (source.actor && source.actor->passes)
        for (unsigned layer=0;layer<2;++layer) planActor(*this,held,layer,stats);
    return true;
}

bool SceneryWriter::append(const DrawSource &source,unsigned layer,unsigned mask,SceneStats &stats)
{
    const auto &range=*source.ranges[layer];
    const unsigned group=mask|(layer<<4);
    if (!range.calls || range.words>=limit) return false;
    const bool start=!stream || key!=group || stream[0]+3+range.words>limit;
    const unsigned bound=1+range.words+(start ? 0 : 2);
    if (unsigned(end-next)<bound+(start ? header : 0)) return false;
    if (start) {
        stream=next;
        next+=header;
        stream[0]=0;
        stream[1]=stream[2]=range.summary.initial.value;
        key=group;
        ++stats.sceneryStreams;
    }
    const unsigned views=viewCount(mask);
    ++stats.sceneryEntries;
    stats.sceneryViews+=views;
    stats.roomVisits+=views;
    stats.sceneryCalls+=views;
    *next++=source.sceneryCall;
    MaterialKey binding{stream[2]};
    emitRuns(next,binding,source,layer,views,stats);
    stream[0]=unsigned(next-stream)-header;
    stream[2]=binding.value;
    return true;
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
    if (!beginStream(commands,*body.layers[pass].bank,visit.clip,visit.camera,pass,
                     {stream.initial})) return false;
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
                else ++stats.palettePackets;
            } else {
                const bool lit=stream.lit&(1u<<i);
                if (!Geometry::setModel(commands,*source.pose,lit ? source.colors : nullptr,
                                        source.packet)) return false;
                if (commands.cursor-start==1) ++stats.modelReplays;
                else { ++stats.modelLoads; ++stats.modelPackets; }
            }
            // The upload just emitted the first CALL. Patch its CPU copy
            // for later views and emit only the following resident calls.
            const auto &packet=i ? *source.packet : body.actor->packet;
            stream.calls[stream.slot[i]]=packet.call;
            stream.ready&=packet.call && packet.generation==commands.generation;
            const unsigned begin=stream.slot[i]+1;
            const unsigned end=m ? stream.slot[__builtin_ctz(m)] : stream.words;
            std::memcpy(commands.cursor,stream.calls+begin,(end-begin)*sizeof(uint32_t));
            commands.cursor+=end-begin;
        }
    }
    if (mask&1) { currentActor=body.actor; ++stats.paletteLoads; }
    if (mask>>1) { currentJoint=nullptr; modelLit=false; }
    materials.binding={stream.last};
    return true;
}

bool Scene::replayScenery(Commands &commands,const uint32_t *stream,const MaterialBank &bank,
                          Clip clip,unsigned camera,unsigned pass)
{
    const unsigned words=stream[0];
    if (!commands.reserve(30+ResidentState::maxWords+words) ||
        !beginStream(commands,bank,clip,camera,pass,{stream[1]})) return false;
    // Copy into the main stream. A PFIFO subroutine here would nest the
    // resident mesh and material calls and destroy the return address.
    std::memcpy(commands.cursor,stream+SceneryWriter::header,words*sizeof(uint32_t));
    commands.cursor+=words;
    materials.binding={stream[2]};
    currentJoint=nullptr;
    modelLit=false;
    return true;
}

bool Scene::replay(Commands &commands,const Visit &visit,unsigned pass,bool fading)
{
    if (visit.camera>=cameraCount) return false;
    const Mesh &mesh=*visit.object->mesh;
    const auto &layer=visit.object->layers[pass];
    const auto &span=*visit.object->ranges[pass];
    stats.linkedPrograms+=span.programChanges;
    stats.linkedAlphaChanges+=span.alphaChanges;
    const unsigned entries=span.calls ? 1 : span.count;
    if (span.calls) {
        ++stats.meshSequences;
        stats.interiorRuns+=span.count-1;
    } else stats.breakableRuns+=entries;
    for (unsigned i=0;i<entries;++i) {
        const MeshRun &run=span.calls ? span.summary : layer.runs[span.first+i];
        const Draw &d=mesh.draws()[run.first];
        GlassGroup *group=nullptr;
        if (d.glassGroup()) {
            if (!layer.glass) return false;
            auto &g=layer.glass[d.glassGroup()-1];
            if (g.missing==d.vertexCount/4) { ++stats.glassSkipped; continue; }
            if (g.missing || g.fading) group=&g;
        }
        const auto &state=fading ? visit.object->layers[1] : layer;
        if (!submit(commands,run.initial,state,visit,d,group,span.calls ? &span : nullptr))
            return false;
        const unsigned heads=span.calls ? span.count : 1;
        const unsigned interior=1+run.draws-heads;
        if (visit.object->actor) stats.characterRuns+=heads;
        else if (d.shader==Shader::Room) stats.roomRuns+=heads;
        else stats.modelRuns+=heads;
        if (!run.draws) continue;
        stats.linkedWords+=run.linkedWords;
        // Linked commands change the texture binding only. The live
        // portal clip and layer raster state carry through unchanged.
        materials.binding=run.last;
        if (visit.object->actor) stats.characterDraws+=interior;
        else if (d.shader==Shader::Room) stats.compiledDraws+=interior;
        else stats.modelDraws+=interior;
        if (d.shader==Shader::Actor) stats.actorDraws+=run.draws;
        stats.draws+=run.draws;
        stats.triangles+=run.triangles;
        stats.residentWords+=run.packetWords;
    }
    return true;
}
}
