#include "preview.h"
#include "hud.h"
#include "../xbox_log.h"
#include <xboxkrnl/xboxkrnl.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tsx {
Previews::~Previews()
{
    for (auto &m:models) if (m.mesh) MmFreeContiguousMemory(m.mesh);
}

bool Previews::load(const unsigned *ids,unsigned count)
{
    struct Row { uint16_t id,clips[3]; } rows[64];
    struct Definition { char name[48]; uint32_t female; float scale; };
    static_assert(sizeof(Row)==8 && sizeof(Definition)==56);
    if (!count || count>64 || !art.open() || !motion.open()) return false;
    char magic[4];
    auto f=std::fopen("D:\\levels\\preview.xpv","rb");
    if (!f) return false;
    bool valid=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XPV1",4) &&
               std::fread(rows,sizeof rows,1,f)==1 && std::fgetc(f)==EOF;
    std::fclose(f);
    if (!valid) return false;
    for (const auto &r:rows) {
        if (r.id>=80 || !r.clips[0] || models[r.id].clips[0]) return false;
        std::memcpy(models[r.id].clips,r.clips,sizeof r.clips);
    }
    std::unique_ptr<std::FILE,decltype(&std::fclose)> roster(
        std::fopen("D:\\roster.xrc","rb"),std::fclose);
    MeshArchive archive;
    uint32_t total;
    if (!roster || !archive.open() || std::fread(magic,4,1,roster.get())!=1 ||
        std::memcmp(magic,"XRC1",4) || std::fread(&total,4,1,roster.get())!=1 || total!=80)
        return false;
    unsigned bytes=0,n=0;
    uint16_t clips[64*3];
    for (unsigned i=0;i<count;++i) {
        const unsigned id=ids[i];
        if (id>=80) return false;
        auto &m=models[id];
        Definition d{};
        MeshLocation loc{};
        if (m.mesh || !m.clips[0] || std::fseek(roster.get(),8+id*sizeof d,SEEK_SET) ||
            std::fread(&d,sizeof d,1,roster.get())!=1 || !d.name[0] || d.name[47] ||
            d.female>1 || !(d.scale>0 && d.scale<=3) || !archive.find(d.name,0,loc) ||
            loc.size>(6u<<20)-bytes) return false;
        const unsigned allocation=(loc.size+4095)&~4095u;
        bytes+=allocation;
        m.mesh=static_cast<Mesh *>(MmAllocateContiguousMemoryEx(allocation,0,0x03ffafffu,4096,PAGE_READWRITE));
        if (!m.mesh || !archive.load(loc,m.mesh,allocation,false) || m.mesh->jointCount>32 ||
            *m.mesh->rigCount()<18 || !Geometry::linkDraws(*m.mesh) || !art.select(*m.mesh)) return false;
        for (unsigned j=0;j<m.mesh->drawCount;++j)
            if (m.mesh->draws()[j].shader!=Shader::Actor || m.mesh->draws()[j].layer>1) return false;
        m.scale=d.scale*(d.female ? 1.03999f : 1.f);
        for (auto clip:m.clips) clips[n++]=clip;
    }
    if (!motion.select(clips,n,5u<<20) || !art.loadAfterFence(4u<<20)) return false;
    for (unsigned i=0;i<n;++i) {
        const auto *clip=motion.get(clips[i]);
        if (!clip || clip->bones<18 || !(clip->duration()>0)) return false;
    }
    char line[112];
    int length=std::snprintf(line,sizeof line,"[TS:preview] models=%u mesh=%u textures=%u motion=%u\n",
                             count,bytes,art.residentBytes(),motion.residentBytes());
    if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,length);
    return true;
}

bool Previews::draw(Commands &out,const Menu &menu)
{
    const Matrix directions{{{.45f,-.65f,0,0},{.55f,.35f,0,0},{.70f,-.67f,0,0},{0,0,0,1}}};
    const Matrix colors{{{.65f,.61f,.56f,0},{.26f,.32f,.44f,0},{0,0,0,0},{.48f,.48f,.5f,0}}};
    MaterialState state{};
    for (unsigned i=0;i<menu.seats;++i) {
        auto &seat=seats[i];
        const unsigned id=menu.character[i];
        if (id>=80 || !models[id].mesh) return false;
        const auto &m=models[id];
        if (seat.id!=id) seat={id,menu.ticks,menu.ticks,false};
        if (seat.ready!=menu.ready[i]) {
            seat.ready=menu.ready[i];
            seat.started=menu.ticks;
        }
        const auto *clip=motion.get(m.clips[seat.ready ? 1 : 0]);
        float elapsed=(menu.ticks-seat.started)/60.f;
        if (id==29) elapsed*=.55f;
        if (seat.ready && elapsed>=clip->duration()) {
            elapsed-=clip->duration();
            clip=motion.get(m.clips[2]);
        }
        MotionPose pose{};
        pose.current={clip,std::fmod(elapsed,clip->duration()),m.scale};
        pose.consumeTravel=true;
        const float age=(menu.ticks-seat.changed)/60.f;
        const float angle=age<.3f ? (.3f-age)*3.f : 0.f;
        const float c=std::cos(angle),s=std::sin(angle);
        pose.base={{{c,0,-s,0},{0,1,0,0},{s,0,c,0},{0,0,0,1}}};
        if (!pose.evaluate(*m.mesh,joints,m.mesh->jointCount)) return false;
        packActor(palette,*m.mesh,joints,directions,{},false);
        const int left=menu.seats==1 ? 20 : (i%2)*320+4;
        const int top=menu.seats<=2 ? 32 : (i/2)*112+2;
        const int w=menu.seats==1 ? 270 : 132;
        const int h=menu.seats<=2 ? 188 : 108;
        Camera camera{};
        const float z=menu.seats==2 ? 2.9f : 2.3f;
        if (!Lens{}.project(camera,{left,top,left+w,top+h},{0,1,z},{0,1,0},{0,1,0}) ||
            !out.reserve(30+Geometry::actorWords) || !Geometry::setView(out,camera.view) ||
            !Geometry::setActor(out,palette,colors)) return false;
        for (unsigned layer=0;layer<2;++layer) {
            for (unsigned j=0;j<m.mesh->drawCount;++j) {
                const auto &d=m.mesh->draws()[j];
                if (d.layer!=layer) continue;
                if (!out.reserve(129) || !state.bind(out,art,d,levelPass(layer),camera.viewport)) return false;
                const uintptr_t address=reinterpret_cast<uintptr_t>(m.mesh->packet(d));
                *out.cursor++=(uint32_t(address)&0x03ffffffu)|2u;
            }
        }
    }
    return Geometry::overlay(out);
}
}
