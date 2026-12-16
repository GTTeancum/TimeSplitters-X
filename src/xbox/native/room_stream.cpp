#include "scene.h"
#include <new>

namespace tsx {
bool MeshLayer::link(Mesh &mesh, const Textures &textures, unsigned layer, unsigned &budget,bool sky)
{
    pass=levelPass(layer);
    if (sky) pass.depthTest=pass.depthWrite=false;
    constexpr Clip placeholder{0,0,640,480};
    // Count heads before allocating. Only the second pass edits packets,
    // after both texture addresses and physical vertex addresses are final.
    for (unsigned phase=0;phase<2;++phase) {
        unsigned groups=0;
        MeshRun run{};
        const Draw *previous=nullptr;
        for (unsigned i=0;i<mesh.drawCount;++i) {
            const Draw &d=mesh.draws()[i];
            if (d.layer!=layer) continue;
            uint32_t scratch[128];
            Commands out{scratch,scratch+128};
            if (previous && d.shader==previous->shader &&
                (d.shader==Shader::Actor || d.shader==Shader::Room ||
                 mesh.parts()[d.part].palette[0]==mesh.parts()[previous->part].palette[0])) {
                // Keep the old final state intact if the new material needs
                // a longer program change than the packet prefix can hold.
                auto next=run.finalState;
                if (!next.bind(out,textures,d,pass,placeholder)) return false;
                const unsigned words=unsigned(out.cursor-scratch);
                if (words<=Geometry::layoutWords) {
                    if (phase && !Geometry::linkNext(mesh,*previous,d,scratch,words)) return false;
                    run.finalState=next;
                    ++run.draws;
                    run.triangles+=d.indexCount/3;
                    run.packetWords+=d.packetWords()-Geometry::layoutWords+words;
                    run.linkedWords+=words;
                    previous=&d;
                    continue;
                }
            }
            if (phase && groups) runs[groups-1]=run;
            if (phase && groups>=count) return false;
            ++groups;
            run={};
            run.first=i;
            previous=&d;
            out.cursor=scratch;
            if (!run.finalState.bind(out,textures,d,pass,placeholder)) return false;
        }
        if (phase) {
            if (groups!=count) return false;
            runs[groups-1]=run;
            return true;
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
        if (!run.draws) continue;
        stats.linkedWords+=run.linkedWords;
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
