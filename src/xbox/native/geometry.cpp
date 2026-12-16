#include "geometry.h"
#include <pbkit/pbkit.h>
#include <xboxkrnl/xboxkrnl.h>
#include <cstring>
#include <xmmintrin.h>

namespace tsx {
namespace {
constexpr uint32_t plain[] = {
#include "gs_xf_plain.inl"
};
constexpr uint32_t reflection[] = {
#include "gs_xf_env.inl"
};
constexpr uint32_t lit[] = {
#include "gs_xf_lit.inl"
};
constexpr uint32_t skin[] = {
#include "gs_xf_skin.inl"
};
constexpr uint32_t actor[] = {
#include "actor.inl"
};
constexpr uint32_t room[] = {
#include "room.inl"
};
constexpr uint32_t billboard[] = {
#include "billboard.inl"
};
constexpr unsigned roomStart = (sizeof plain + sizeof reflection + sizeof lit + sizeof skin + sizeof actor)/16;
constexpr unsigned billboardStart = roomStart+sizeof room/16;
constexpr unsigned words = billboardStart*4+sizeof billboard/4;
static_assert(words <= 136 * 4 && sizeof(Matrix) == 64);
constexpr unsigned program(Shader shader)
{
    switch (shader) {
    case Shader::Plain: return 0;
    case Shader::Room: return roomStart;
    case Shader::Reflection: return sizeof plain / 16;
    case Shader::Lit: return (sizeof plain + sizeof reflection) / 16;
    case Shader::Actor: return (sizeof plain + sizeof reflection + sizeof lit + sizeof skin) / 16;
    default: return (sizeof plain + sizeof reflection + sizeof lit) / 16;
    }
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

Matrix project(const Matrix &world, const Matrix &view)
{
    const auto x = _mm_loadu_ps(&view.rows[0].x), y = _mm_loadu_ps(&view.rows[1].x);
    const auto z = _mm_loadu_ps(&view.rows[2].x), w = _mm_loadu_ps(&view.rows[3].x);
    Matrix result;
    for (unsigned i = 0; i < 4; ++i) {
        const auto &r = world.rows[i];
        auto v = _mm_mul_ps(x, _mm_set1_ps(r.x));
        v = _mm_add_ps(v, _mm_mul_ps(y, _mm_set1_ps(r.y)));
        v = _mm_add_ps(v, _mm_mul_ps(z, _mm_set1_ps(r.z)));
        _mm_storeu_ps(&result.rows[i].x, _mm_add_ps(v, _mm_mul_ps(w, _mm_set1_ps(r.w))));
    }
    return result;
}
}

bool Geometry::install(Commands &out)
{
    if (!out.fits(6 + words / 4 * 5 + 11)) return false;
    set(out, NV097_SET_TRANSFORM_EXECUTION_MODE, NV097_SET_TRANSFORM_EXECUTION_MODE_MODE_PROGRAM |
        (NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE_PRIV << 2));
    set(out, NV097_SET_TRANSFORM_PROGRAM_CXT_WRITE_EN, 0);
    set(out, NV097_SET_TRANSFORM_PROGRAM_LOAD, 0);
    upload(out, plain);
    upload(out, reflection);
    upload(out, lit);
    upload(out, skin);
    upload(out, actor);
    upload(out, room);
    upload(out, billboard);
    const Float4 literals[] = {{127.f / 255.f,0,0.5f,0}, {0,1,0.5f,0}};
    constants(out, 33, literals, 2);
    return true;
}

bool Geometry::setView(Commands &out, const View &view)
{
    if (!out.fits(30)) return false;
    const Float4 viewport[] = {view.scale, view.bias};
    constants(out, 28, viewport, 2);
    constants(out, 89, view.projectionView.rows, 4);
    return true;
}

bool Geometry::setActor(Commands &out,ActorPalette &palette,const Matrix &colors)
{
    // A shared pose lives in the same fenced command storage as its callers.
    // The call returns before the mesh call, so PFIFO never nests calls.
    const bool shared=palette.shared && out.owner;
    if (shared && palette.call && palette.generation==out.generation) {
        if (!out.fits(1)) return false;
        *out.cursor++=palette.call;
        return true;
    }
    if (!out.fits(actorWords+(shared ? 3 : 0))) return false;
    if (shared) {
        const auto address=uint32_t(reinterpret_cast<uintptr_t>(out.cursor+1))&0x03ffffffu;
        palette.call=address|2u;
        palette.generation=out.generation;
        // Skip the subroutine body and land on its first CALL.
        *out.cursor++=(address+4*(actorWords+1))|1u;
    }
    // NV2A exposes eight consecutive float4 constant methods per packet.
    for (unsigned i=0;i<54;i+=8)
        constants(out,35+i,palette.columns+i,i==48 ? 6 : 8);
    constants(out,12,palette.directions.rows,4);
    constants(out,24,colors.rows,4);
    if (shared) {
        *out.cursor++=0x00020000u;
        *out.cursor++=palette.call;
    }
    return true;
}

bool Geometry::setPose(Commands &out, Shader shader, const View &view, const Joint *pose,
                       unsigned joints, const Part &part, const Matrix &lightColors)
{
    const bool lighting=shader==Shader::Lit || shader==Shader::Skin;
    const unsigned n = shader!=Shader::Skin || !part.kind ? 1 : part.palette[2] < 0 ? 2 : 3;
    if (!pose || !out.fits(38*n + 34)) return false;
    for (unsigned i = 0; i < n; ++i)
        if (unsigned(part.palette[i]) >= joints) return false;
    for (unsigned i = 0; i < n; ++i) {
        const Joint &joint = pose[part.palette[i]];
        const Matrix transform = project(joint.world, view.projectionView);
        constants(out, i*4, transform.rows, 4);
        if (lighting) constants(out, 12+i*4, joint.lightDirections.rows, 4);
    }
    if (lighting) constants(out, 24, lightColors.rows, 4);
    if (shader==Shader::Reflection) constants(out, 30, pose[part.palette[0]].world.rows, 3);
    return true;
}

namespace {
struct Corner { float x,y,base; Float4 tex; };
static_assert(sizeof(Corner)==28);
}

void *Geometry::createCorners()
{
    auto *data=static_cast<Corner *>(MmAllocateContiguousMemoryEx(
        billboardCount*4*sizeof(Corner),0,0x03ffafffu,4096,PAGE_READWRITE));
    if (!data) return nullptr;
    for (unsigned i=0;i<billboardCount;++i) {
        const float base=float(35+3*i);
        data[4*i+0]={-1, 1,base,{0,0,0,1}};
        data[4*i+1]={ 1, 1,base,{1,0,0,1}};
        data[4*i+2]={ 1,-1,base,{1,1,0,1}};
        data[4*i+3]={-1,-1,base,{0,1,0,1}};
    }
    return data;
}

void Geometry::releaseCorners(void *data)
{
    if (data) MmFreeContiguousMemory(data);
}

bool Geometry::beginBillboards(Commands &out,const View &view)
{
    if (!out.corners || !out.reserve(34)) return false;
    const auto address=uint32_t(reinterpret_cast<uintptr_t>(out.corners))&0x03ffffffu;
    const Float4 viewport[]={view.scale,view.bias};
    constants(out,28,viewport,2);
    set(out,NV097_SET_TRANSFORM_PROGRAM_START,billboardStart);
    header(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT,16);
    for (unsigned i=0;i<16;++i) {
        unsigned format=NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        if (!i || i==9) format|=(sizeof(Corner)<<8)|((i ? 4u : 3u)<<4);
        *out.cursor++=format;
    }
    set(out,NV097_SET_VERTEX_DATA_ARRAY_OFFSET,address);
    set(out,NV097_SET_VERTEX_DATA_ARRAY_OFFSET+36,address+12);
    return true;
}

void Geometry::BillboardBatch::put(unsigned i,float x,float y,float z,Float4 axes,uint32_t argb)
{
    constexpr float unit=1.f/255;
    rows[3*i]={x,y,z,1};
    rows[3*i+1]=axes;
    rows[3*i+2]={((argb>>16)&255)*unit,((argb>>8)&255)*unit,
                 (argb&255)*unit,(argb>>24)*unit};
}

bool Geometry::BillboardBatch::submit(Commands &out,unsigned count) const
{
    if (!count || count>billboardCount || !out.fits(words(count))) return false;
    // The actor palette is dead after the last world draw in this viewport.
    // Each later viewport rebinds its first actor before consuming that range.
    for (unsigned i=0;i<count*3;i+=8) {
        const unsigned left=count*3-i;
        constants(out,35+i,rows+i,left<8 ? left : 8);
    }
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_QUADS);
    set(out,0x40000000u|NV097_DRAW_ARRAYS,(count*4-1)<<24);
    set(out,NV097_SET_BEGIN_END,NV097_SET_BEGIN_END_OP_END);
    return true;
}

bool Geometry::overlay(Commands &out)
{
    if (!out.reserve(52)) return false;
    const Float4 identity[] = {{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}};
    const Float4 screen[] = {{1,480.f/224.f,1,1},{-0.5f,-0.5f,0,0}};
    constants(out,0,identity,4);
    constants(out,28,screen,2);
    set(out,NV097_SET_TRANSFORM_PROGRAM_START,program(Shader::Plain));
    header(out,NV097_SET_VERTEX_DATA_ARRAY_FORMAT,16);
    for (unsigned i=0; i<16; ++i) {
        unsigned format = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
        if (i==0 || i==9) format |= 3u<<4;
        if (i==3) format = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D | (4u<<4);
        *out.cursor++ = format;
    }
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

bool Geometry::outlined(Commands &out,SpriteVertex *vertices,unsigned count,uint32_t fill)
{
    if (!out.owner || !count || count>64 || !out.fits(textWords(count))) return false;
    // Keep the whole string in one committed span. The four non-nested
    // calls finish before a rewind can reuse the outline's inline vertices.
    auto *jump=out.cursor++;
    const uint32_t address=uint32_t(reinterpret_cast<uintptr_t>(out.cursor))&0x03ffffffu;
    if (!sprites(out,vertices,count)) return false;
    *out.cursor++=0x00020000u;
    *jump=(uint32_t(reinterpret_cast<uintptr_t>(out.cursor))&0x03ffffffu)|1u;
    // Overlay uses the identity matrix. Translating its last row offsets
    // the glyphs in game pixels before viewport scaling and pixel centering.
    constexpr Float4 offsets[]={{-1,0,0,1},{1,0,0,1},{0,-1,0,1},{0,1,0,1}};
    for (const auto &offset:offsets) {
        constants(out,3,&offset,1);
        *out.cursor++=address|2u;
    }
    constexpr Float4 origin{0,0,0,1};
    constants(out,3,&origin,1);
    for (unsigned i=0;i<4*count;++i) vertices[i].color=fill;
    return sprites(out,vertices,count);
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
            format |= stride | ((d.shader == Shader::Skin || d.shader == Shader::Actor ? 4u : 3u) << 4);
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

bool Geometry::linkNext(Mesh &mesh,const Draw &previous,const Draw &next,
                        const uint32_t *material,unsigned words)
{
    // Entries in a run share their shader and vertex layout. Place the
    // material delta immediately before the next draw's array offsets.
    // Only the run head receives a CALL. Forward jumps preserve its return
    // address until the last packet, including across interleaved layers.
    if (words>layoutWords || previous.shader!=next.shader || previous.layer!=next.layer ||
        previous.indexOffset>=next.indexOffset) return false;
    auto *tail=mesh.packet(previous)+previous.packetWords()-1;
    auto *entry=mesh.packet(next)+layoutWords-words;
    if (*tail!=0x00020000u) return false;
    std::memcpy(entry,material,words*sizeof(uint32_t));
    *tail=(uint32_t(reinterpret_cast<uintptr_t>(entry))&0x03ffffffu)|1u;
    return true;
}

bool Geometry::draw(Commands &out,const Mesh &mesh,const Draw &d)
{
    if (!out.fits(1)) return false;
    // A single-level PFIFO call. The packet and vertices share one contiguous
    // allocation whose lifetime extends through the final display fence.
    const auto address=uint32_t(reinterpret_cast<uintptr_t>(mesh.packet(d)))&0x03ffffffu;
    *out.cursor++=address|2u;
    return true;
}
}
