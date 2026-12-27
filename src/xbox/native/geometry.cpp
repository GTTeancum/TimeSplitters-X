#include "geometry.h"
#include <pbkit/pbkit.h>
#include <xboxkrnl/xboxkrnl.h>
#include <cstring>

namespace tsx {
namespace {
constexpr uint32_t plain[] = {
#include "model_plain.inl"
};
constexpr uint32_t reflection[] = {
#include "model_env.inl"
};
constexpr uint32_t lit[] = {
#include "model_lit.inl"
};
constexpr uint32_t actor[] = {
#include "actor.inl"
};
constexpr uint32_t room[] = {
#include "room.inl"
};
constexpr uint32_t tile[] = {
#include "tile.inl"
};
constexpr uint32_t billboard[] = {
#include "billboard.inl"
};
constexpr uint32_t glyph[] = {
#include "glyph.inl"
};
constexpr uint32_t pulse[] = {
#include "pulse.inl"
};
constexpr uint32_t gunspark[] = {
#include "gunspark.inl"
};
constexpr uint32_t streak[] = {
#include "streak.inl"
};
constexpr uint32_t explosion[] = {
#include "explosion.inl"
};
constexpr uint32_t particle[] = {
#include "particle.inl"
};
constexpr unsigned actorStart = (sizeof plain + sizeof reflection + sizeof lit)/16;
constexpr unsigned roomStart = actorStart+sizeof actor/16;
static_assert(sizeof tile>=sizeof room);
constexpr unsigned billboardStart = roomStart+sizeof tile/16;
constexpr unsigned glyphStart = billboardStart+sizeof billboard/16;
constexpr unsigned words = glyphStart*4+sizeof glyph/4;
static_assert(words <= 136 * 4 && sizeof(Matrix) == 64);
// Each effect program owns the instruction store until the next switch.
static_assert(sizeof pulse<=136*16 && sizeof particle<=136*16 && sizeof streak<=136*16);
constexpr unsigned program(Shader shader)
{
    switch (shader) {
    case Shader::Plain: return 0;
    case Shader::Room: return roomStart;
    case Shader::Reflection: return sizeof plain / 16;
    case Shader::Lit: return (sizeof plain + sizeof reflection) / 16;
    case Shader::Actor: return actorStart;
    }
    return 0;
}

inline void header(Commands &out, unsigned method, unsigned count)
{
    *out.cursor++ = (count << 18) | (uint32_t(SUBCH_3D) << 13) | method;
}
inline void set(Commands &out, unsigned method, uint32_t value)
{
    header(out, method, 1);
    *out.cursor++ = value;
}
inline void constants(Commands &out, unsigned start, const Float4 *rows, unsigned n)
{
    set(out, NV097_SET_TRANSFORM_CONSTANT_LOAD, 96 + start);
    header(out, NV097_SET_TRANSFORM_CONSTANT, 4 * n);
    std::memcpy(out.cursor, rows, 16 * n);
    out.cursor += 4 * n;
}
template<unsigned N> void upload(Commands &out, const uint32_t (&code)[N])
{
    static_assert(N % 4 == 0);
    for (unsigned i = 0; i < N; i += 4) {
        header(out, NV097_SET_TRANSFORM_PROGRAM, 4);
        std::memcpy(out.cursor, code + i, 16);
        out.cursor += 4;
    }
}

// Only the prefix touched by the effect programs needs restoring. Stop
// at shader boundaries so the normal installation and restore share code.
constexpr unsigned effectBytes=sizeof particle>sizeof pulse ? sizeof particle : sizeof pulse;
constexpr unsigned overlayBytes=sizeof streak>effectBytes ? sizeof streak : effectBytes;
constexpr unsigned restoreSlots=overlayBytes<=roomStart*16 ? roomStart :
    overlayBytes<=billboardStart*16 ? billboardStart :
    overlayBytes<=glyphStart*16 ? glyphStart : words/4;
// Restore every overwritten shader including the selected room variant.
static_assert(sizeof explosion<=roomStart*16);
static_assert(overlayBytes<=136*16 && sizeof gunspark<=roomStart*16);
template<unsigned slots> void uploadWorld(Commands &out,bool variableLight=false)
{
    set(out, NV097_SET_TRANSFORM_PROGRAM_LOAD, 0);
    upload(out, plain);
    upload(out, reflection);
    upload(out, lit);
    upload(out, actor);
    if constexpr (slots>roomStart) {
        if (variableLight) upload(out,tile);
        else {
            upload(out,room);
            set(out,NV097_SET_TRANSFORM_PROGRAM_LOAD,billboardStart);
        }
    }
    if constexpr (slots>billboardStart) upload(out, billboard);
    if constexpr (slots>glyphStart) upload(out, glyph);
}
}

bool Geometry::install(Commands &out,bool variableLight)
{
    if (!out.fits(8 + words / 4 * 5 + 11 + 7)) return false;
    set(out, NV097_SET_TRANSFORM_EXECUTION_MODE, NV097_SET_TRANSFORM_EXECUTION_MODE_MODE_PROGRAM |
        (NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE_PRIV << 2));
    set(out, NV097_SET_TRANSFORM_PROGRAM_CXT_WRITE_EN, 0);
    uploadWorld<words/4>(out,variableLight);
    const Float4 literals[] = {{127.f / 255.f,0,0.5f,0}, {0,1,0.5f,outputMode.y}};
    constants(out, 33, literals, 2);
    return !variableLight || roomIntensity(out,255);
}

bool Geometry::roomIntensity(Commands &out,unsigned value)
{
    if (!out.reserve(7)) return false;
    const float scale=value/256.f;
    const Float4 row=value==255 ? Float4{256,.5f,256,1.f/255} :
        Float4{255*scale,15*(1-scale),255*255.f/256,1.f/255};
    constants(out,93,&row,1);
    return true;
}

bool Geometry::setView(Commands &out, const View &view)
{
    if (!out.fits(30)) return false;
    Float4 viewport[] = {view.scale, view.bias};
    for (auto &v:viewport) { v.x*=outputMode.x; v.y*=outputMode.y; }
    viewport[1].x+=outputMode.shift();
    constants(out, 28, viewport, 2);
    constants(out, 89, view.projectionView.rows, 4);
    return true;
}

namespace {
template<class Emit>
bool sharedCommands(Commands &out,ConstantPacket *packet,unsigned words,Emit emit,
                    uint32_t exitWord=0x00020000u)
{
    // Shared commands live in the same fenced storage as their callers.
    // The call returns before the mesh call, so PFIFO never nests calls.
    const bool shared=packet && packet->shared && out.owner;
    if (packet && out.canReplay(*packet,words)) {
        if (!out.fits(1)) return false;
        *out.cursor++=packet->call;
        return true;
    }
    if (!out.fits(words+(shared ? 3 : 0))) return false;
    if (shared) {
        const auto address=uint32_t(reinterpret_cast<uintptr_t>(out.cursor+1))&0x03ffffffu;
        packet->call=address|2u;
        packet->generation=out.generation;
        packet->words=uint16_t(words);
        // Skip the subroutine body and land on its first CALL.
        *out.cursor++=(address+4*(words+1))|1u;
    }
    emit();
    if (shared) {
        *out.cursor++=exitWord;
        *out.cursor++=packet->call;
    }
    return true;
}
}

bool Geometry::setActor(Commands &out,ActorPalette &palette,const Matrix &colors)
{
    return sharedCommands(out,&palette.packet,actorWords,[&] {
        // NV2A exposes eight consecutive float4 constant methods per packet.
        for (unsigned i=0;i<54;i+=8)
            constants(out,35+i,palette.columns+i,i==48 ? 6 : 8);
        constants(out,12,palette.directions.rows,4);
        constants(out,24,colors.rows,4);
        // k27.w is unused by RGB lighting. Keep the fade in the shared packet.
        std::memcpy(out.cursor-1,&palette.opacity,sizeof(float));
    });
}

bool Geometry::setModel(Commands &out,const Joint &joint,const Matrix *lightColors,
                        ConstantPacket *packet)
{
    return sharedCommands(out,packet,modelWords(lightColors!=nullptr),[&] {
        constants(out,0,joint.world.rows,4);
        if (lightColors) {
            constants(out,4,joint.lightDirections.rows,4);
            constants(out,8,lightColors->rows,4);
        }
    });
}

namespace {
void movingLight(Commands &out,const Joint &root,const Matrix &colors)
{
    // Directions in model space share rows with the two room lights.
    constants(out,4,root.lightDirections.rows,3);
    constants(out,10,colors.rows+2,1);
}
}

bool Geometry::compileScenery(Commands &out,const Joint &root,const Matrix *colors)
{
    if (!out.fits(sceneryWords(colors!=nullptr))) return false;
    // Two entry points share a single RETURN. A moving light skips the
    // default direction and color prefix after supplying its own.
    auto *start=out.cursor;
    if (colors) {
        movingLight(out,root,*colors);
        if (out.cursor-start!=movingLightWords) return false;
    }
    constants(out,0,root.world.rows,4);
    if (colors) {
        constants(out,7,root.lightDirections.rows+3,1);
        constants(out,8,colors->rows,2);
        constants(out,11,colors->rows+3,1);
    }
    return out.cursor-start==sceneryWords(colors!=nullptr);
}

bool Geometry::setScenery(Commands &out,uint32_t call,const Joint &root,
                          const Matrix *moving,ConstantPacket *packet)
{
    if (!out.fits(1)) return false;
    if (!moving) {
        *out.cursor++=call;
        return true;
    }
    const auto pose=call+4*movingLightWords;
    if (!packet || !packet->shared || !out.owner) {
        if (!out.fits(movingLightWords+1)) return false;
        movingLight(out,root,*moving);
        *out.cursor++=pose;
        return true;
    }
    // Tail-jump to the resident pose. Its RETURN goes directly to the
    // mesh list, keeping a lit placement in the same one-word call slot.
    return sharedCommands(out,packet,movingLightWords,[&] { movingLight(out,root,*moving); },
                          (pose&~3u)|1u);
}

namespace {
struct Corner { float x,y,base,screen; Float4 tex; };
// One constant index and two UV components keep both layouts on one page.
struct PulseCorner { float x,y,row,u,v; };
struct Corners {
    Corner billboards[Geometry::billboardCount*4];
    PulseCorner pulses[Geometry::Streak::samples*4];
};
static_assert(sizeof(Corners)<=4096);
static_assert(sizeof(Corner)==32 && Geometry::billboardCount==16);
}

void *Geometry::createCorners()
{
    auto *storage=static_cast<Corners *>(MmAllocateContiguousMemoryEx(
        sizeof(Corners),0,0x03ffafffu,4096,PAGE_READWRITE));
    if (!storage) return nullptr;
    auto *data=storage->billboards;
    for (unsigned i=0;i<billboardCount;++i) {
        const float base=float(35+2*i),screen=float(67+i);
        data[4*i+0]={-1, 1,base,screen,{0,0,0,1}};
        data[4*i+1]={ 1, 1,base,screen,{1,0,0,1}};
        data[4*i+2]={ 1,-1,base,screen,{1,1,0,1}};
        data[4*i+3]={-1,-1,base,screen,{0,1,0,1}};
    }
    for (unsigned i=0;i<Streak::samples;++i) {
        const float row=float(37+i);
        auto *p=storage->pulses+4*i;
        p[0]={ 1, 0,row,0,0}; p[1]={0, 1,row,0,1};
        p[2]={-1, 0,row,1,1}; p[3]={0,-1,row,1,0};
    }
    return storage;
}

void Geometry::releaseCorners(void *data)
{
    if (data) MmFreeContiguousMemory(data);
}

bool Geometry::restoreWorld(Commands &out,ConstantPacket &packet)
{
    // The fixed-light program skips the unused tail of the tile slot
    // with one PROGRAM_LOAD. The jump over a shared packet must be exact.
    const bool tileLights=out.roomLighting;
    const unsigned size=2+5*restoreSlots-
        (restoreSlots>roomStart && !tileLights ? 5*((sizeof tile-sizeof room)/16)-2 : 0);
    if (!out.reserve(size+3)) return false;
    packet.shared=true;
    return sharedCommands(out,&packet,size,[&] { uploadWorld<restoreSlots>(out,tileLights); });
}

bool Geometry::Streak::submit(Commands &out,bool line,unsigned &wordsWritten,bool owner)
{
    const unsigned n=line ? 2 : 2+samples;
    const unsigned size=BillboardBatch::rowWords(n)+6;
    if (!out.reserve(size+3)) return false;
    auto *start=out.cursor;
    // Keep the spectator command packet intact even when its owner
    // draws between two observers. Only the origin constant differs.
    ConstantPacket local{};
    const auto carried=rows[0];
    if (owner) rows[0]=personal;
    const bool ok=sharedCommands(out,owner ? &local : &packet,size,[&] {
        for (unsigned i=0;i<n;i+=8)
            constants(out,35+i,rows+i,n-i<8 ? n-i : 8);
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
        set(out,0x40000000u|NV097_DRAW_ARRAYS,((line ? 1 : samples)*4-1)<<24);
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
    if (owner) rows[0]=carried;
    if (!ok) return false;
    wordsWritten+=unsigned(out.cursor-start);
    return true;
}

namespace {
void bindCorners(Commands &out,bool pulses=false,unsigned programStart=billboardStart)
{
    const auto *data=static_cast<const Corners *>(out.corners);
    const auto base=pulses ? reinterpret_cast<uintptr_t>(data->pulses)
                           : reinterpret_cast<uintptr_t>(data->billboards);
    const auto address=uint32_t(base)&0x03ffffffu;
    set(out,NV097_SET_TRANSFORM_PROGRAM_START,programStart);
    header(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT,16);
    for (unsigned i=0;i<16;++i) {
        unsigned format=NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        if (!i || i==9) {
            if (pulses) format|=(sizeof(PulseCorner)<<8)|((i ? 2u : 3u)<<4);
            else format|=(sizeof(Corner)<<8)|(4u<<4);
        }
        *out.cursor++=format;
    }
    set(out,NV097_SET_VERTEX_DATA_ARRAY_OFFSET,address);
    set(out,NV097_SET_VERTEX_DATA_ARRAY_OFFSET+36,address+(pulses ? 12 : 16));
}
}

bool Geometry::beginStreaks(Commands &out,const View &view,float zoom)
{
    if (!out.corners || !out.reserve(23+19+31)) return false;
    bindCorners(out,true,0);
    constants(out,89,view.projectionView.rows,4);
    const Float4 camera[]={
        {view.scale.x,view.scale.y,-32767,0},
        {view.bias.x,view.bias.y,32768,256},
        {zoom,.00001f,32767,0},{1,224.f/480,1,.5f},{outputMode.x,outputMode.height/224.f,outputMode.shift()-.5f,-.5f},
        {},{1.1f,30,5,1.e-20f}
    };
    constants(out,16,camera,7);
    return true;
}

bool Geometry::gunSparks(Commands &out,const Float4 *rows,unsigned count,bool load)
{
    // Reuse the axial corners and projection installed by beginStreaks.
    if (!count || count>10 || !out.reserve((load ? 2+5*sizeof gunspark/16 : 0)+2+38+22+6)) return false;
    if (load) {
        set(out,NV097_SET_TRANSFORM_PROGRAM_LOAD,0);
        upload(out,gunspark);
    }
    set(out,NV097_SET_TRANSFORM_PROGRAM_START,0);
    const unsigned n=count+2;
    constants(out,35,rows,n<8 ? n : 8);
    if (n>8) constants(out,43,rows+8,n-8);
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
    set(out,0x40000000u|NV097_DRAW_ARRAYS,(count*4-1)<<24);
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    return true;
}

bool Geometry::streakStyle(Commands &out,unsigned style,ConstantPacket *programPacket)
{
    if (style>3) return false;
    if (programPacket) {
        const unsigned size=2+5*(style ? sizeof pulse : sizeof streak)/16;
        if (!out.reserve(size+3+2+7)) return false;
        programPacket->shared=true;
        if (!sharedCommands(out,programPacket,size,[&] {
            set(out,NV097_SET_TRANSFORM_PROGRAM_LOAD,0);
            if (style) upload(out,pulse);
            else upload(out,streak);
        })) return false;
        set(out,NV097_SET_TRANSFORM_PROGRAM_START,0);
    } else if (!out.reserve(7)) return false;
    constexpr float u=1.f/255;
    constexpr Float4 colors[]={{1,1,1,128*u},{1,48*u,48*u,128*u},
                               {48*u,1,48*u,128*u},{96*u,128*u,1,128*u}};
    constants(out,21,colors+style,1);
    return true;
}

bool Geometry::beginBillboards(Commands &out,const View &view,ConstantPacket *code,bool explosions)
{
    const unsigned size=2+5*((explosions ? sizeof explosion : sizeof particle)/16);
    if (!out.corners || !out.reserve((code ? size+3 : 0)+30+23) || !setView(out,view)) return false;
    if (code) {
        code->shared=true;
        if (!sharedCommands(out,code,size,[&] {
            set(out,NV097_SET_TRANSFORM_PROGRAM_LOAD,0);
            if (explosions) upload(out,explosion);
            else upload(out,particle);
        })) return false;
    }
    bindCorners(out,false,0);
    return true;
}



bool Geometry::particlePass(Commands &out,float zoom,bool smoke)
{
    if (!out.reserve(15)) return false;
    const Float4 rows[]={
        {zoom,1.f,smoke ? 100.f/32767 : 0,1.f},
        {1.e-20f,1.f/255,32767.f/32768,127},
        {-float(outputMode.height)*(smoke ? .5f : 1.f)/224.f,smoke ? 1.f : .5f,smoke ? 1.f : 2.f,2147483648.f}
    };
    constants(out,30,rows,3);
    return true;
}

bool Geometry::decal(Commands &out,const SpriteVertex *polygon,unsigned count,ConstantPacket &packet)
{
    if (count<3 || count>8 || !out.reserve(8+7*count)) return false;
    return sharedCommands(out,&packet,5+7*count,[&] {
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_TRIANGLE_FAN);
        header(out,0x40000000u|0x1818u,7*count);
        std::memcpy(out.cursor,polygon,count*sizeof(SpriteVertex));
        out.cursor+=7*count;
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
}

bool Geometry::radarFan(Commands &out,const SpriteVertex *fan,ConstantPacket &packet,
                        float x,float y,float radius)
{
    // Overlay already installed identity projection. Only the center and
    // scale change across players. Share a single closed 16-triangle fan.
    constexpr unsigned payload=18*7;
    if (!out.reserve(11+payload+5+3)) return false;
    const Float4 viewport[]={{radius*outputMode.y,radius*(outputMode.height/224.f),1,1},
                             {x*outputMode.y+outputMode.shift()-.5f,y*(outputMode.height/224.f)-.5f,0,0}};
    constants(out,28,viewport,2);
    packet.shared=true;
    return sharedCommands(out,&packet,payload+5,[&] {
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_TRIANGLE_FAN);
        header(out,0x40000000u|0x1818u,payload);
        std::memcpy(out.cursor,fan,payload*4);
        out.cursor+=payload;
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
}

bool Geometry::radarMarkers(Commands &out,ConstantPacket &sizes)
{
    // All markers share the same pixel footprint and opacity. Corner Y
    // runs upwards in the resident quad, while HUD coordinates run down.
    constexpr unsigned words=11;
    if (!out.corners || !out.reserve(23+words+3)) return false;
    bindCorners(out);
    sizes.shared=true;
    return sharedCommands(out,&sizes,words,[&] {
        // radarspot.qpm stores the five-texel disc in the upper left of
        // a 16x8 surface. Keep the full quad UVs for world billboards.
        const Float4 rows[]={{2*outputMode.y,-float(outputMode.height)/224,128.f/255,1},
                             {5.f/16,5.f/8,1,1}};
        constants(out,67,rows,2);
    });
}

bool Geometry::radarBatch(Commands &out,const BillboardBatch &batch,unsigned count)
{
    if (!count || count>billboardCount || !out.reserve(BillboardBatch::rowWords(2*count)+6))
        return false;
    for (unsigned i=0;i<2*count;i+=8)
        constants(out,35+i,batch.world+i,2*count-i<8 ? 2*count-i : 8);
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
    set(out,0x40000000u|NV097_DRAW_ARRAYS,(count*4-1)<<24);
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    return true;
}

void Geometry::BillboardBatch::put(unsigned i,float x,float y,float z,float cosine,float sine,uint32_t rgb)
{
    constexpr float unit=1.f/255;
    world[2*i]={x,y,z,cosine};
    world[2*i+1]={((rgb>>16)&255)*unit,((rgb>>8)&255)*unit,(rgb&255)*unit,sine};
}

bool Geometry::BillboardBatch::submit(Commands &out,unsigned count,ConstantPacket &packet,
                                      const Float4 *shapes) const
{
    if (!count || count>billboardCount) return false;
    auto uploadRows=[&](unsigned start,const Float4 *data,unsigned n) {
        for (unsigned i=0;i<n;i+=8) constants(out,start+i,data+i,n-i<8 ? n-i : 8);
    };
    return sharedCommands(out,&packet,packetWords(count),[&] {
        uploadRows(35,world,count*2);
        uploadRows(67,shapes,count);
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
        set(out,0x40000000u|NV097_DRAW_ARRAYS,(count*4-1)<<24);
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
}

void Geometry::spriteLayout(Commands &out,Shader shader)
{
    set(out,NV097_SET_TRANSFORM_PROGRAM_START,program(shader));
    header(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT,16);
    for (unsigned i=0; i<16; ++i) {
        unsigned format = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        if (i==0 || i==9) format |= 3u<<4;
        if (i==3) format = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D | (4u<<4);
        *out.cursor++ = format;
    }
}

bool Geometry::overlay(Commands &out,bool gameplay)
{
    if (!out.reserve(52)) return false;
    const Float4 identity[] = {{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}};
    const Float4 screen[] = {{gameplay ? outputMode.y : outputMode.x,outputMode.height/224.f,1,1},{outputMode.shift()-.5f,-0.5f,0,0}};
    constants(out,89,identity,4);
    constants(out,28,screen,2);
    spriteLayout(out);
    return true;
}

bool Geometry::spriteStrip(Commands &out,const SpriteVertex *vertices,unsigned count)
{
    if (count<3 || count>288 || !out.fits(5+7*count)) return false;
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP);
    header(out,0x40000000u | 0x1818u,7*count);
    std::memcpy(out.cursor,vertices,count*sizeof(SpriteVertex));
    out.cursor+=7*count;
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    return true;
}

bool Geometry::sprites(Commands &out, const SpriteVertex *vertices, unsigned count)
{
    static_assert(sizeof(SpriteVertex)==28);
    if (!count || count>72 || !out.fits(5+28*count)) return false;
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
    header(out,0x40000000u | 0x1818u,28*count); // NV097 inline array
    std::memcpy(out.cursor,vertices,112*count);
    out.cursor += 28*count;
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    return true;
}

bool Geometry::outlined(Commands &out,const Float4 *vertices,unsigned count,int x,int y,
                        ConstantPacket &packet,bool switchLayout,TextInk ink)
{
    if (!out.owner || !count || count>64 || !out.fits(textWords(count))) return false;
    if (switchLayout) {
        // Overlay starts with only position, color and UV enabled.
        constexpr unsigned f=NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        set(out,NV097_SET_TRANSFORM_PROGRAM_START,glyphStart);
        set(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT,f|(4u<<4));
        set(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT+12,f);
        set(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT+36,f);
    }
    // frontmpgReset and std_drawmenuitemtext supply grayscale menu pairs.
    constexpr float alpha=128.f/255.f;
    const float face=(ink==HudInk ? 128.f : ink==MenuInk ? 100.f : 30.f)/255.f;
    const float edge=ink==MenuInk ? 20.f/255.f : 0.f;
    const float opacity=ink==DisabledInk ? 64.f/255.f : alpha;
    const float left=float(x),top=float(y),dx=ink==HudInk ? 1.f : 2.f;
    const Float4 passes[]={{left-dx,top,edge,opacity},{left+dx,top,edge,opacity},
                           {left,top-1,edge,opacity},{left,top+1,edge,opacity},{left,top,face,alpha}};
    packet.shared=true;
    for (const auto &pass:passes) {
        constants(out,30,&pass,1);
        if (!sharedCommands(out,&packet,5+16*count,[&] {
            set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
            header(out,0x40000000u | 0x1818u,16*count);
            std::memcpy(out.cursor,vertices,64*count);
            out.cursor+=16*count;
            set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
        })) return false;
    }
    return true;
}

namespace {
// The loader validates every index and span before linking. Overwrite every
// command word here so only index arguments come from the installed file.
bool linkDraw(Commands &out, const Mesh &mesh, const Draw &d)
{
    const auto *start=out.cursor;
    const uint32_t base = uint32_t(reinterpret_cast<uintptr_t>(mesh.vertices(d))) & 0x03ffffffu;
    const bool plainMode = d.shader == Shader::Plain || d.shader == Shader::Room;
    const bool reflectionMode = d.shader == Shader::Reflection;
    const unsigned stride = d.stride() << 8;
    constexpr unsigned f = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
    constexpr unsigned color = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D;
    set(out, NV097_SET_TRANSFORM_PROGRAM_START, program(d.shader));
    header(out, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);
    for (unsigned slot = 0; slot < 16; ++slot) {
        unsigned format = f;
        if (slot == 0 || (slot == 2 && !plainMode)) format |= stride | (3u << 4);
        if (slot == 3) format = color | stride | (4u << 4);
        if (slot == 9 && !reflectionMode)
            format |= stride | ((d.shader == Shader::Actor ? 4u : 3u) << 4);
        *out.cursor++ = format;
    }
    if (out.cursor-start!=Geometry::layoutWords) return false;
    set(out, NV097_SET_VERTEX_DATA_ARRAY_OFFSET, base);
    set(out, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 8, base + 12);
    set(out, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 12, base + 24);
    set(out, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + 36, base + (plainMode ? 12 : reflectionMode ? 0 : 28));
    set(out, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLES);
    if (out.cursor-start!=Draw::prefixWords) return false;
    for (unsigned left=d.indexCount/2;left;) {
        const unsigned count=left<Draw::pairsPerMethod ? left : Draw::pairsPerMethod;
        header(out, 0x40000000u | NV097_ARRAY_ELEMENT16, count);
        out.cursor += count;
        left-=count;
    }
    if (d.indexCount&1) {
        header(out,0x40000000u | NV097_ARRAY_ELEMENT32,1);
        ++out.cursor;
    }
    set(out, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
    *out.cursor++=0x00020000u; // PFIFO return
    return out.cursor==out.end;
}
}

bool Geometry::linkDraws(Mesh &mesh)
{
    for (unsigned i=0;i<mesh.drawCount;++i) {
        const Draw &d=mesh.draws()[i];
        auto *p=mesh.packet(d);
        Commands out{p,p+d.packetWords()};
        if (!linkDraw(out,mesh,d)) return false;
    }
    return true;
}

bool Geometry::linkNext(Mesh &mesh,const Draw &previous,Draw &next,
                        const uint32_t *material,unsigned words)
{
    // A run shares its program and layout. Shared pools also keep the
    // vertex offsets live across every material in the pass.
    if (words>layoutWords || previous.shader!=next.shader || previous.layer!=next.layer ||
        previous.indexOffset>=next.indexOffset) return false;
    auto *tail=mesh.packet(previous)+previous.packetWords()-1;
    const unsigned skip=linkedPrefix(previous,next);
    auto *entry=mesh.packet(next)+skip-words;
    if (*tail!=0x00020000u) return false;
    if (&previous+1==&next) {
        // Replace the old RETURN with the material delta, then slide
        // the primitive down. CPU queries follow the relocated indices.
        // Never cross an intervening packet belonging to another pass.
        const auto shift=entry-tail;
        if (shift<=0 || unsigned(shift)>next.indexOffset/4) return false;
        std::memcpy(tail,material,words*sizeof(uint32_t));
        std::memmove(tail+words,entry+words,(next.packetWords()-skip)*sizeof(uint32_t));
        next.indexOffset-=unsigned(shift)*4;
        return true;
    }
    std::memcpy(entry,material,words*sizeof(uint32_t));
    *tail=(uint32_t(reinterpret_cast<uintptr_t>(entry))&0x03ffffffu)|1u;
    return true;
}

bool Geometry::column(Commands &out,const Mesh &mesh,const Draw &d,ColumnColors &colors)
{
    // Each column owns its fade. Never edit the common mesh under an in-flight draw.
    if (mesh.drawCount!=1 || d.shader!=Shader::Plain || d.vertexCount!=24 ||
        d.indexCount!=48) return false;
    return sharedCommands(out,&colors.packet,columnWords,[&] {
        spriteLayout(out,Shader::Plain);
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_TRIANGLES);
        header(out,0x40000000u|0x1818u,7*d.indexCount);
        for (unsigned i=0;i<d.indexCount;++i) {
            const auto *v=mesh.vertices(d)+28*mesh.index(d,i);
            float y;
            std::memcpy(&y,v+4,4);
            std::memcpy(out.cursor,v,12);
            out.cursor[3]=y>0 ? colors.top : colors.bottom;
            std::memcpy(out.cursor+4,v+12,12);
            out.cursor+=7;
        }
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
}

bool Geometry::glass(Commands &out,const Mesh &mesh,const Draw &d,GlassGroup &group)
{
    // Only partially broken groups need a filtered packet. Leave resident
    // vertices and commands intact for earlier frames still on the GPU.
    const unsigned panes=d.vertexCount/4, pairs=3*(panes-group.missing);
    return sharedCommands(out,&group.packet,glassWords(d,group),[&] {
        if (group.fading) {
            // Keep the camera constants and the original translucent order.
            // Inline only during the fade so no live vertex buffer is edited.
            spriteLayout(out);
            set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
            header(out,0x40000000u|0x1818u,28*(panes-group.missing));
            constexpr unsigned order[]={1,3,2,0};
            for (unsigned i=0;i<panes;++i) if (!(group.broken&(1u<<i))) {
                const unsigned alpha=group.fade[i] ? group.fade[i] : 127;
                for (unsigned j:order) {
                    const auto *v=mesh.vertices(d)+28*(4*i+j);
                    std::memcpy(out.cursor,v,12);
                    out.cursor[3]=(alpha<<24)|0x7f7f7f;
                    std::memcpy(out.cursor+4,v+12,12);
                    out.cursor+=7;
                }
            }
            set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
            return;
        }
        const auto *source=mesh.packet(d);
        std::memcpy(out.cursor,source,Draw::prefixWords*4);
        out.cursor+=Draw::prefixWords;
        header(out,0x40000000u|NV097_ARRAY_ELEMENT16,pairs);
        source+=Draw::prefixWords+1;
        for (unsigned i=0;i<panes;++i) if (!(group.broken&(1u<<i))) {
            std::memcpy(out.cursor,source+3*i,12);
            out.cursor+=3;
        }
        set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    });
}

}
