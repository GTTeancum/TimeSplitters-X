#include "scene.h"
#include <cstring>
#include <new>

namespace tsx {
bool MeshLayer::link(const Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget,bool sky)
{
    pass=levelPass(layer);
    if (sky) pass.depthTest=pass.depthWrite=false;
    constexpr Clip placeholder{0,0,640,480};
    constexpr unsigned maxWords=8192;
    // Size first so the resident allocation covers exactly the emitted words.
    // No room, texture or command data is copied into a temporary level arena.
    unsigned words=0;
    for (unsigned phase=0;phase<2;++phase) {
        unsigned used=0, groups=0;
        MeshRun run{};
        const Draw *head=nullptr;
        auto finish = [&]() {
            if (!head) return;
            if (phase) runs[groups]=run;
            ++groups;
        };
        for (unsigned i=0;i<mesh.drawCount;++i) {
            const Draw &d=mesh.draws()[i];
            if (d.layer!=layer) continue;
            uint32_t scratch[129];
            Commands out{scratch,scratch+129};
            // Actor vertices select joints from one world palette. A rigid
            // or reflective part still needs its own projection constants.
            if (!head || d.shader!=head->shader ||
                (d.shader!=Shader::Actor && d.shader!=Shader::Room && d.part!=head->part) ||
                run.words>maxWords-129) {
                finish();
                head=&d;
                run={};
                run.first=i;
                run.offset=used;
                // Only simulate this bind. The live first draw supplies the
                // actual portal, projection, lighting and starting material.
                if (!run.finalState.bind(out,textures,d,pass,placeholder)) return false;
                continue;
            }
            if (!run.finalState.bind(out,textures,d,pass,placeholder) ||
                !Geometry::draw(out,mesh,d)) return false;
            const unsigned n=unsigned(out.cursor-scratch);
            if (phase) {
                if (n>words-used) return false;
                std::memcpy(stream.get()+used,scratch,n*sizeof(uint32_t));
            }
            ++run.draws;
            run.triangles+=d.indexCount/3;
            run.packetWords+=d.packetWords();
            run.words+=n;
            used+=n;
        }
        finish();
        if (phase) return groups==count && used==words;
        count=groups;
        words=used;
        if (!count) return true;
        const unsigned bytes=count*sizeof(MeshRun)+words*sizeof(uint32_t);
        if (bytes>budget) return false;
        runs.reset(new(std::nothrow) MeshRun[count]);
        if (words) stream.reset(new(std::nothrow) uint32_t[words]);
        if (!runs || (words && !stream)) return false;
        budget-=bytes;
    }
    return false;
}

bool Scene::replay(Commands &commands, const Textures &textures, const Visit &visit, const MeshLayer &layer)
{
    if (visit.camera>=cameraCount) return false;
    const Mesh &mesh=*visit.object->mesh;
    for (unsigned i=0;i<layer.count;++i) {
        const MeshRun &run=layer.runs[i];
        const Draw &d=mesh.draws()[run.first];
        if (!submit(commands,textures,layer.pass,visit,d)) return false;
        if (visit.object->actor) ++stats.characterRuns;
        else if (d.shader==Shader::Room) ++stats.roomRuns;
        else ++stats.modelRuns;
        if (!run.words) continue;
        if (!commands.reserve(run.words)) return false;
        std::memcpy(commands.cursor,layer.stream.get()+run.offset,run.words*sizeof(uint32_t));
        commands.cursor+=run.words;
        const auto x=materials.clipX, y=materials.clipY;
        materials=run.finalState;
        materials.clipX=x;
        materials.clipY=y;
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
