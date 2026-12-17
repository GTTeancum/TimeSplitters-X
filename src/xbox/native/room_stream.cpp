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
    constexpr Clip placeholder{0,0,640,480};
    // Count heads before allocating. Only the second pass edits packets,
    // after both texture addresses and physical vertex addresses are final.
    for (unsigned phase=0;phase<2;++phase) {
        unsigned groups=0;
        MeshRun run{};
        MaterialState state{};
        const Draw *previous=nullptr;
        auto finish=[&]() {
            // Interior material transitions are already in the mesh. Only
            // the entry and exit bindings cross the CPU submission boundary.
            if (run.draws && !materials.link(index,previous->texture,state.binding,budget,run.last))
                return false;
            runs[groups-1]=run;
            return true;
        };
        for (unsigned i=0;i<mesh.drawCount;++i) {
            Draw &d=mesh.draws()[i];
            if (d.layer!=layer) continue;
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
                auto next=state;
                if (!next.bind(out,binding,pass,placeholder)) return false;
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
                    state=next;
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
            if (groups!=count) return false;
            return finish();
        }
        count=groups;
        if (!count) return true;
        const unsigned bytes=count*sizeof(MeshRun);
        if (bytes>budget) return false;
        runs.reset(new(std::nothrow) MeshRun[count]);
        if (!runs) return false;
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

bool Prepared::plan(const Instance &object)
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
    if (!held) return true;
    for (unsigned hand=0;hand<held->count;++hand) {
        auto &pose=held->hands[hand];
        auto &child=held->sources[hand];
        child={held->mesh,&pose.root,source.colors,nullptr,&pose.packet,1,held->layers,{}};
        if (!child.select(held->flashes&(1u<<hand) ? 0 : Instance::rootOnly)) return false;
        for (unsigned layer=0;layer<2;++layer)
            if (child.ranges[layer]->count) passes[layer]|=2u<<hand;
    }
    return true;
}

bool SceneryWriter::append(const DrawSource &source,unsigned layer,unsigned mask,SceneStats &stats)
{
    const auto &range=*source.ranges[layer];
    const unsigned group=mask|(layer<<4);
    // One transform, one mesh call per run and at most two material calls
    // per run. Never split an object across streams.
    if (range.count>(limit-1)/3) return false;
    const unsigned bound=1+3*range.count;
    const bool start=!stream || key!=group || stream[0]+bound>limit;
    if (unsigned(end-next)<bound+(start ? header : 0)) return false;
    const auto &pass=source.layers[layer];
    const auto *runs=pass.runs.get()+range.first;
    if (start) {
        stream=next;
        next+=header;
        stream[0]=0;
        stream[1]=stream[2]=runs->initial.value;
        key=group;
        ++stats.sceneryStreams;
    }
    unsigned views=0;
    for (;mask;mask&=mask-1) ++views;
    ++stats.sceneryEntries;
    stats.sceneryViews+=views;
    stats.roomVisits+=views;
    stats.sceneryCalls+=views;
    stats.linkedPrograms+=views*range.programChanges;
    stats.linkedAlphaChanges+=views*range.alphaChanges;
    *next++=source.sceneryCall;
    MaterialKey binding{stream[2]};
    for (unsigned i=0;i<range.count;++i) {
        const auto &run=runs[i];
        const auto &draw=source.mesh->draws()[run.first];
        auto *before=next;
        ResidentState::transition(next,*pass.bank,binding,run.initial);
        const unsigned calls=views*unsigned(next-before);
        stats.materialCalls+=calls;
        stats.liveStateWords+=calls;
        *next++=Geometry::drawCall(*source.mesh,draw);
        binding=run.last;
        stats.modelRuns+=views;
        stats.modelDraws+=views*run.draws;
        stats.linkedWords+=views*run.linkedWords;
        stats.draws+=views*(1+run.draws);
        stats.triangles+=views*(draw.indexCount/3+run.triangles);
        stats.residentWords+=views*(draw.packetWords()+run.packetWords);
    }
    stream[0]=unsigned(next-stream)-header;
    stream[2]=binding.value;
    return true;
}

bool Scene::replayScenery(Commands &commands,const uint32_t *stream,const MaterialBank &bank,
                          Clip clip,unsigned camera,unsigned pass)
{
    const unsigned words=stream[0];
    if (camera>=cameraCount || !commands.reserve(30+ResidentState::maxWords+words)) return false;
    if (currentCamera!=camera && !Geometry::setView(commands,cameras[camera].view)) return false;
    currentCamera=camera;
    unsigned calls=0;
    auto *before=commands.cursor;
    if (!materials.bind(commands,bank,{stream[1]},bank.raster[pass],clip,calls)) return false;
    stats.liveStateWords+=unsigned(commands.cursor-before);
    stats.materialCalls+=calls;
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
    for (unsigned i=span.first;i<span.first+span.count;++i) {
        const MeshRun &run=layer.runs[i];
        const Draw &d=mesh.draws()[run.first];
        GlassGroup *group=nullptr;
        if (d.glassGroup()) {
            if (!layer.glass) return false;
            auto &g=layer.glass[d.glassGroup()-1];
            if (g.missing==d.vertexCount/4) { ++stats.glassSkipped; continue; }
            if (g.missing || g.fading) group=&g;
        }
        const auto &state=fading ? visit.object->layers[1] : layer;
        if (!submit(commands,run.initial,state,visit,d,group)) return false;
        if (visit.object->actor) ++stats.characterRuns;
        else if (d.shader==Shader::Room) ++stats.roomRuns;
        else ++stats.modelRuns;
        if (!run.draws) continue;
        stats.linkedWords+=run.linkedWords;
        // Linked commands change the texture binding only. The live
        // portal clip and layer raster state carry through unchanged.
        materials.binding=run.last;
        if (visit.object->actor) stats.characterDraws+=run.draws;
        else if (d.shader==Shader::Room) stats.compiledDraws+=run.draws;
        else stats.modelDraws+=run.draws;
        if (d.shader==Shader::Actor) stats.actorDraws+=run.draws;
        stats.draws+=run.draws;
        stats.triangles+=run.triangles;
        stats.residentWords+=run.packetWords;
    }
    return true;
}
}
