#include "preview.h"
#include "hud.h"
#include "../xbox_log.h"
#include <xboxkrnl/xboxkrnl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tsx {
namespace {
// The selection prop table at 0x353620 supplies idle, confirmation and
// exit tracks. Slot seven is unreferenced. Use it for the static set piece.
struct Accessory { const char *name; uint16_t tracks[3]; };
constexpr Accessory accessories[]={
    {nullptr,{}},
    {"ob/props/maleperhor_prop.raw",{0,630,664}},
    {"ob/props/fefutcopprop2.raw",{0,694,711}},
    {"ob/props/femalehoodprop.raw",{678,671,678}},
    {"ob/props/femalerobotprop.raw",{680,673,686}},
    {"ob/props/malecopprop.raw",{0,628,0}},
    {"ob/props/maleresdogprop.raw",{0,632,0}},
    {"ob/props/mrbigprop.raw",{}},
    {"ob/props/swampthingprop2.raw",{660,641,0}},
    {"ob/props/fespacemarineprop.raw",{0,712,0}}
};
constexpr unsigned accessory(unsigned action)
{
    switch (action) {
    case 629: return 1;
    case 669: return 2;
    case 670: return 3;
    case 672: return 4;
    case 627: return 5;
    case 631: return 6;
    case 635: return 7;
    case 640: return 8;
    case 713: return 9;
    default: return 0;
    }
}
constexpr bool visibleProp(unsigned slot,unsigned phase,float seconds)
{
    if (slot==7) return true;
    if (slot==5 && seconds>=5.983333110809326f) return false;
    return accessories[slot].tracks[phase]!=0;
}
static_assert(!visibleProp(0,1,0) && visibleProp(3,0,0) && !visibleProp(2,0,0) &&
              visibleProp(2,2,0) && visibleProp(5,1,5.98f) && !visibleProp(5,1,6.f));

// animTick creates class 1 attachments on entry. Class 2 draws them
// during confirmation and keeps them until the player cancels.
constexpr unsigned previewGun(unsigned id,bool ready)
{
    switch (id) {
    case 13: return 20;
    case 1: return 1;
    case 30: case 49: return 8;
    case 6: return 7;
    case 51: case 53: return 2;
    case 3: case 26: return ready ? 11 : 0;
    case 58: return ready ? 22 : 0;
    default: return 0;
    }
}
constexpr unsigned previewFlash(unsigned clip,float seconds,unsigned tick)
{
    if (clip==695 && seconds>=.7f && seconds<1.7f && tick%6==0) return 1;
    if (clip==667 && seconds>=3.f && seconds<5.4f)
        return tick%10==0 ? 1 : tick%10==5 ? 2 : 0;
    if (clip==674 && tick%4==0) {
        constexpr float bursts[][2]={{9.166849f,9.6168585f},{10.116868f,10.783548f},
            {11.133555f,11.450229f},{11.766901f,12.083574f},{12.400248f,13.033593f}};
        for (const auto &window:bursts)
            if (seconds>=window[0] && seconds<window[1]) return 1;
    }
    return 0;
}
static_assert(previewGun(13,false)==20 && previewGun(58,false)==0 && previewGun(58,true)==22);
static_assert(previewFlash(695,.7f,42)==1 && !previewFlash(695,1.7f,102) &&
              previewFlash(667,3,180)==1 && previewFlash(667,3.1f,185)==2 &&
              !previewFlash(667,3.1f,186) && !previewFlash(667,5.4f,330) &&
              previewFlash(674,10.5f,632)==1 && !previewFlash(674,11.f,660));
}

Previews::~Previews()
{
    for (unsigned i=0;i<4;++i) {
        const auto &seat=seats[i];
        if (!seat.firstExit) continue;
        const auto &m=models[seat.id];
        char line[160];
        const int n=std::snprintf(line,sizeof line,
            "[TS:previewExit] seat=%u actor=%u clips=%u,%u start=%u lastAction=%u firstExit=%u\n",
            i+1,seat.id,unsigned(m.clips[1]),unsigned(m.clips[2]),seat.started,seat.lastAction,seat.firstExit);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    if (armedViews) {
        char line[112];
        const int n=std::snprintf(line,sizeof line,
            "[TS:previewProps] armed=%u paired=%u flashes=%u\n",armedViews,pairedViews,flashes);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    if (propViews[0] || propViews[1] || propViews[2]) {
        char line[96];
        const int n=std::snprintf(line,sizeof line,
            "[TS:stageProps] idle=%u action=%u exit=%u\n",propViews[0],propViews[1],propViews[2]);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    for (auto *mesh:props) if (mesh) MmFreeContiguousMemory(mesh);
    for (auto *gun:guns) if (gun) MmFreeContiguousMemory(gun);
    if (stage) MmFreeContiguousMemory(stage);
    for (auto &m:models) if (m.mesh) MmFreeContiguousMemory(m.mesh);
}

bool Previews::load(const unsigned *ids,unsigned count)
{
    struct Row { uint16_t id,clips[3],voice,loops; } rows[64];
    struct Definition { char name[48]; uint32_t female; float scale; };
    static_assert(sizeof(Row)==12 && sizeof(Definition)==56);
    if (!count || count>64 || !art.open() || !motion.open()) return false;
    char magic[4];
    auto f=std::fopen("D:\\levels\\preview.xpv","rb");
    if (!f) return false;
    bool valid=std::fread(magic,4,1,f)==1 && !std::memcmp(magic,"XPV3",4) &&
               std::fread(rows,sizeof rows,1,f)==1 && std::fgetc(f)==EOF;
    std::fclose(f);
    if (!valid) return false;
    for (const auto &r:rows) {
        if (r.id>=80 || !r.clips[0] || models[r.id].clips[0]) return false;
        if (r.voice>=1215 || !r.clips[1] || r.loops>7 || (!r.clips[2] && (r.loops&4))) return false;
        models[r.id].loops=r.loops;
        models[r.id].voice=r.voice;
        std::memcpy(models[r.id].clips,r.clips,sizeof r.clips);
    }
    std::unique_ptr<std::FILE,decltype(&std::fclose)> roster(
        std::fopen("D:\\roster.xrc","rb"),std::fclose);
    MeshArchive archive;
    uint32_t total;
    if (!roster || !archive.open() || std::fread(magic,4,1,roster.get())!=1 ||
        std::memcmp(magic,"XRC1",4) || std::fread(&total,4,1,roster.get())!=1 || total!=80)
        return false;
    // Bot-only characters also need their roster icon, without loading
    // their models or clips. Read the small directory in one pass.
    std::unique_ptr<Definition[]> definitions(new(std::nothrow) Definition[80]);
    if (!definitions || std::fread(definitions.get(),sizeof(Definition),80,roster.get())!=80) return false;
    for (unsigned i=0;i<80;++i) {
        if (definitions[i].female>1) return false;
        silhouette[i]=uint8_t(definitions[i].female);
    }
    MeshLocation location{};
    if (!archive.find("ob/props/frontend_stage.raw",0,location) || location.size>8192) return false;
    stage=static_cast<Mesh *>(MmAllocateContiguousMemoryEx(8192,0,0x03ffafffu,4096,PAGE_READWRITE));
    if (!stage || !archive.load(location,stage,8192,false) || stage->jointCount!=1 ||
        stage->drawCount!=16 || !Geometry::linkDraws(*stage) || !art.select(*stage)) return false;
    for (unsigned i=0;i<stage->drawCount;++i)
        if (stage->draws()[i].shader!=Shader::Lit || stage->draws()[i].layer) return false;
    unsigned bytes=8192,n=0,held=0;
    uint16_t clips[64*3+9*3];
    auto loadProp=[&](Mesh *&mesh,const char *name) {
        MeshLocation entry{};
        if (!archive.find(name,0,entry) || !entry.size || entry.size>(6u<<20)-bytes) return false;
        const unsigned size=(entry.size+4095)&~4095u;
        bytes+=size;
        mesh=static_cast<Mesh *>(MmAllocateContiguousMemoryEx(size,0,0x03ffafffu,4096,PAGE_READWRITE));
        return mesh && archive.load(entry,mesh,size,false) && Geometry::linkDraws(*mesh) && art.select(*mesh);
    };
    for (unsigned i=0;i<count;++i) {
        const unsigned id=ids[i];
        if (id>=80) return false;
        auto &m=models[id];
        const auto &d=definitions[id];
        MeshLocation loc{};
        if (m.mesh || !m.clips[0] || !d.name[0] || d.name[47] ||
            !(d.scale>0 && d.scale<=3) || !archive.find(d.name,0,loc) ||
            loc.size>(6u<<20)-bytes) return false;
        const unsigned allocation=(loc.size+4095)&~4095u;
        bytes+=allocation;
        m.mesh=static_cast<Mesh *>(MmAllocateContiguousMemoryEx(allocation,0,0x03ffafffu,4096,PAGE_READWRITE));
        if (!m.mesh || !archive.load(loc,m.mesh,allocation,false) || m.mesh->jointCount>32 ||
            *m.mesh->rigCount()<18 || !Geometry::linkDraws(*m.mesh) || !art.select(*m.mesh)) return false;
        for (unsigned j=0;j<m.mesh->drawCount;++j)
            if (m.mesh->draws()[j].shader!=Shader::Actor || m.mesh->draws()[j].layer>1) return false;
        m.scale=d.scale*(d.female ? 1.03999f : 1.f);
        const unsigned gun=previewGun(id,true);
        if (gun && !guns[gun]) {
            char name[48];
            std::snprintf(name,sizeof name,"ob/chrgun%u/chrgun%u.raw",gun,gun);
            auto &mesh=guns[gun];
            if (!loadProp(mesh,name) || mesh->partCount!=2) return false;
            for (unsigned j=0;j<mesh->drawCount;++j) {
                const auto &d=mesh->draws()[j];
                if (d.layer>1 || d.part!=d.layer || d.shader!=(d.layer ? Shader::Plain : Shader::Lit))
                    return false;
            }
        }
        const unsigned slot=accessory(m.clips[1]);
        if (slot && !props[slot]) {
            auto &mesh=props[slot];
            if (!loadProp(mesh,accessories[slot].name)) return false;
            for (unsigned j=0;j<mesh->drawCount;++j)
                if (mesh->draws()[j].shader!=Shader::Lit || mesh->draws()[j].layer) return false;
        }
        if (!m.clips[2]) ++held;
        for (auto clip:m.clips) if (clip) clips[n++]=clip;
    }
    const unsigned actors=n;
    for (unsigned i=1;i<10;++i) if (props[i])
        for (auto clip:accessories[i].tracks) if (clip) clips[n++]=clip;
    if (!motion.select(clips,n,5u<<20) || !art.loadAfterFence(4u<<20)) return false;
    for (unsigned i=0;i<n;++i) {
        const auto *clip=motion.get(clips[i]);
        if (!clip || (i<actors ? clip->bones<18 : clip->bones!=1) || !(clip->duration()>0)) return false;
    }
    char line[112];
    int length=std::snprintf(line,sizeof line,"[TS:preview] models=%u mesh=%u textures=%u motion=%u noEnd=%u\n",
                             count,bytes,art.residentBytes(),motion.residentBytes(),held);
    if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,length);
    return true;
}

// animTick holds 524/525 at the first frame until confirmation.
// Character 29 uses a slower idle and action, then a normal exit loop.
static constexpr float previewRate(unsigned id,unsigned idle,bool confirmed)
{
    if (!confirmed && (idle==524 || idle==525)) return 0.f;
    return id==29 ? .55f : 1.f;
}
static_assert(previewRate(41,524,false)==0 && previewRate(42,525,true)==1 &&
              previewRate(29,655,true)==.55f && previewRate(25,617,false)==1);

// calPropMatrices advances past the final key before wrapping. A
// non-looping clip keeps that key until the menu changes the pose.
static constexpr float previewTime(float elapsed,float duration,bool loop)
{
    if (elapsed<=duration) return elapsed;
    if (!loop) return duration;
    const float remainder=std::fmod(elapsed,duration);
    return remainder ? remainder : duration;
}
static_assert(previewTime(1,1,true)==1 && previewTime(3,1,false)==1 &&
              previewTime(.5f,1,false)==.5f);

bool Previews::draw(Commands &out,const Menu &menu)
{
    const Matrix directions{{{.45f,-.65f,0,0},{.55f,.35f,0,0},{.70f,-.67f,0,0},{0,0,0,1}}};
    const Matrix colors{{{.65f,.61f,.56f,0},{.26f,.32f,.44f,0},{0,0,0,0},{.48f,.48f,.5f,0}}};
    // The local camera looks down -Z. The stage rear wall is at z=-.98
    // and the floor shares the character root at the same camera depth.
    Joint floor{{{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}},directions};
    MaterialState state{};
    for (unsigned i=0;i<menu.seats;++i) {
        auto &seat=seats[i];
        const unsigned id=menu.character[i];
        if (id>=80 || !models[id].mesh) return false;
        const auto &m=models[id];
        if (seat.id!=id) seat={id,menu.ticks,false};
        if (seat.ready!=menu.ready[i]) {
            seat.ready=menu.ready[i];
            seat.started=menu.ticks;
            seat.lastAction=seat.firstExit=0;
        }
        unsigned phase=seat.ready ? 1 : 0;
        const auto *clip=motion.get(m.clips[phase]);
        const float seconds=(menu.ticks-seat.started)/60.f;
        const float rate=previewRate(id,m.clips[0],seat.ready);
        float elapsed=seconds*rate;
        if (seat.ready && m.clips[2] && seconds>clip->duration()/rate) {
            elapsed=seconds-clip->duration()/rate;
            phase=2;
            clip=motion.get(m.clips[phase]);
        }
        if (phase==1) seat.lastAction=menu.ticks;
        if (phase==2 && !seat.firstExit) seat.firstExit=menu.ticks;
        MotionPose pose{};
        pose.current={clip,previewTime(elapsed,clip->duration(),m.loops&(1u<<phase)),m.scale};
        // These clips were authored in stage coordinates. Removing X/Z
        // movement breaks the relative position of the hands and props.
        const unsigned slot=accessory(m.clips[1]);
        pose.consumeTravel=false;
        // tlhAdjustChrPosition and drawChar use a +Z camera and 180
        // degree base yaw. Rotate the stage into the local -Z view.
        const bool wide=id==2 || id==27 || id==28 || id==62;
        const bool turned=id==40 || id==46 || id==60;
        const float c=turned ? .95105652f : 1.f,s=turned ? .30901699f : 0.f;
        floor.world.rows[3].x=menu.slide[i];
        const float x=menu.slide[i]+(wide ? .95f : 0.f);
        const float depthOffset=wide ? -.30f : turned ? -.29f : 0.f;
        pose.base={{{c,0,-s,0},{0,1,0,0},{s,0,c,0},{x,0,depthOffset,1}}};
        if (!pose.evaluate(*m.mesh,joints,m.mesh->jointCount)) return false;
        packActor(palette,*m.mesh,joints,directions,{},false);
        const int left=menu.seats==1 ? 20 : (i%2)*320+4;
        const int top=menu.seats<=2 ? 32 : (i/2)*112+2;
        const int w=menu.seats==1 ? 270 : 132;
        const int h=menu.seats<=2 ? 188 : 108;
        GameWindow stageView{left,top,left+w,top+h};
        if (menu.arcadePreview) {
            // The name and selectors share the seat center. Keep the preview
            // above their baseline across both single and split views.
            stageView=menu.previewSeat(i);
            stageView.bottom=stageView.top+menu.arcadeRow();
        }
        Camera camera{};
        const float z=menu.seats==2 ? 2.9f : 2.3f;
        if (!Lens{}.project(camera,stageView,{0,1,z},{0,1,0},{0,1,0}) ||
            !out.reserve(30+Geometry::modelWords(true)) || !Geometry::setView(out,camera.view) ||
            !Geometry::setModel(out,floor,&colors,nullptr)) return false;
        auto draw=[&](const Mesh &mesh,unsigned layer) {
            for (unsigned j=0;j<mesh.drawCount;++j) {
                const auto &d=mesh.draws()[j];
                if (d.layer!=layer) continue;
                if (!out.reserve(129) || !state.bind(out,art,d,levelPass(layer),camera.viewport)) return false;
                const uintptr_t address=reinterpret_cast<uintptr_t>(mesh.packet(d));
                *out.cursor++=(uint32_t(address)&0x03ffffffu)|2u;
            }
            return true;
        };
        if (!draw(*stage,0) || !out.reserve(Geometry::actorWords) ||
            !Geometry::setActor(out,palette,colors) || !draw(*m.mesh,0)) return false;
        const unsigned gun=previewGun(id,seat.ready);
        if (gun) {
            const unsigned hands=gun==22 && seconds>=2.f ? 2 : 1;
            const unsigned pulse=phase==1 && elapsed<=clip->duration() ?
                previewFlash(m.clips[1],pose.current.seconds,menu.ticks) : 0;
            ++armedViews;
            pairedViews+=hands==2;
            Joint prop{};
            for (unsigned side=0;side<hands;++side) {
                const auto &hand=joints[m.mesh->rig()[side ? 6 : 10].output].world;
                carriedTransform(prop.world,hand,side,false);
                carriedLighting(prop,directions);
                if (!out.reserve(Geometry::modelWords(true)) ||
                    !Geometry::setModel(out,prop,&colors,nullptr) || !draw(*guns[gun],0)) return false;
                if (pulse&(1u<<side)) {
                    if (!draw(*guns[gun],1)) return false;
                    ++flashes;
                }
            }
        }
        if (visibleProp(slot,phase,pose.current.seconds)) {
            Joint object{};
            if (slot==7) {
                // The set piece stays on the floor at depth 1.9, relative
                // to selectChar's 2.3 depth in the local -Z camera.
                object.world=floor.world;
                object.world.rows[3].z=.4f;
            } else {
                const auto *track=motion.get(accessories[slot].tracks[phase]);
                const float when=std::min(pose.current.seconds,track->duration());
                if (!track->rigid(when,m.scale,pose.base,object.world)) return false;
            }
            carriedLighting(object,directions);
            if (!out.reserve(Geometry::modelWords(true)) ||
                !Geometry::setModel(out,object,&colors,nullptr) || !draw(*props[slot],0)) return false;
            ++propViews[phase];
        }
        if (!draw(*m.mesh,1)) return false;
    }
    return Geometry::overlay(out);
}
}
