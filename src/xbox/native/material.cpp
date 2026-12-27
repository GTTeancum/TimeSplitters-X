#include "material.h"
#include <pbkit/pbkit.h>
#include <xboxkrnl/xboxkrnl.h>
#include <cstring>
#include <new>

namespace tsx {
namespace {
inline void put(uint32_t *p, unsigned method, uint32_t value)
{
    p[0] = (1u << 18) | (uint32_t(SUBCH_3D) << 13) | method;
    p[1] = value;
}
// A single modulation pipeline serves the installed surfaces. Inputs A/B
// are multiplied into primary color. C/D are unused. Each input byte packs
// the register, channel and mapping from low to high bits.
constexpr uint32_t primary=4, texture0=8, alpha=0x10, one=0x20, signedInput=0xc0;
constexpr uint32_t product(uint32_t a,uint32_t b,uint32_t channel=0)
{
    return ((a|channel)<<24)|((b|channel)<<16)|(channel<<8)|channel;
}
constexpr uint32_t field(uint32_t mask,uint32_t value)
{
    return (value<<__builtin_ctz(mask))&mask;
}
constexpr uint32_t rgbOut=field(NV097_SET_COMBINER_COLOR_OCW_AB_DST,primary);
constexpr uint32_t alphaOut=field(NV097_SET_COMBINER_ALPHA_OCW_AB_DST,primary);
constexpr uint32_t doubleAlpha=alphaOut|field(NV097_SET_COMBINER_ALPHA_OCW_OP,
                                            NV097_SET_COMBINER_ALPHA_OCW_OP_SHIFTLEFTBY1);
constexpr uint32_t fullAlpha=alphaOut|field(NV097_SET_COMBINER_ALPHA_OCW_OP,
                                          NV097_SET_COMBINER_ALPHA_OCW_OP_SHIFTLEFTBY2);
constexpr uint32_t sample2D=field(NV097_SET_SHADER_STAGE_PROGRAM_STAGE0,
                                 NV097_SET_SHADER_STAGE_PROGRAM_STAGE0_2D_PROJECTIVE);
constexpr uint32_t stages(unsigned n)
{
    return field(NV097_SET_COMBINER_CONTROL_ITERATION_COUNT,n) |
        field(NV097_SET_COMBINER_CONTROL_FACTOR0,NV097_SET_COMBINER_CONTROL_FACTOR0_SAME_FACTOR_ALL) |
        field(NV097_SET_COMBINER_CONTROL_FACTOR1,NV097_SET_COMBINER_CONTROL_FACTOR1_SAME_FACTOR_ALL);
}
}

bool MaterialState::beginFrame(Commands &out)
{
    if (!out.fits(8)) return false;
    auto emit=[&](unsigned method,uint32_t value) {
        put(out.cursor,method,value);
        out.cursor+=2;
    };
    // The final combiner reads primary D and G with unsigned identity.
    // This clamps the signed modulation result directly, including scaled
    // alpha. No second multiply-by-one stage is needed.
    emit(NV097_SET_SHADER_OTHER_STAGE_INPUT,0);
    emit(NV097_SET_COMBINER_CONTROL,stages(1));
    emit(NV097_SET_COMBINER_SPECULAR_FOG_CW0,
         field(NV097_SET_COMBINER_SPECULAR_FOG_CW0_D_SOURCE,primary));
    emit(NV097_SET_COMBINER_SPECULAR_FOG_CW1,
         field(NV097_SET_COMBINER_SPECULAR_FOG_CW1_G_SOURCE,primary) |
         field(NV097_SET_COMBINER_SPECULAR_FOG_CW1_G_ALPHA,1));
    return true;
}

bool TextureBinding::resolve(const Textures &textures,const Draw &draw,const Pass &pass)
{
    if (draw.texture==Textures::None) {
        *this={};
        program=Vertex;
        return true;
    }
    Surface surface{};
    if (!textures.surface(draw.texture,surface)) return false;
    program=(surface.flags&1) ? UnitTexture : ExtendedTexture;
    offset=surface.address;
    format=surface.format;
    control=surface.control;
    u=draw.material[0] ? 3 : 1;
    v=draw.material[1] ? 3 : 1;
    minFilter=!pass.linear ? 1 : surface.levels>1 ? 6 : 2;
    return true;
}

bool MaterialState::bind(Commands &out, const Textures &textures, const Draw &draw,
                         const Pass &pass, Clip clip)
{
    TextureBinding target;
    return target.resolve(textures,draw,pass) && bind(out,target,pass,clip);
}

namespace {
void writeProgram(uint32_t *&p,unsigned before,unsigned after)
{
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    const bool textured=after!=TextureBinding::Vertex;
    const bool reset=before>TextureBinding::ExtendedTexture;
    if (reset || textured!=(before!=TextureBinding::Vertex)) {
        emit(NV097_SET_SHADER_STAGE_PROGRAM,textured ? sample2D : 0);
        if (!textured) emit(NV097_SET_TEXTURE_CONTROL0,0);
        emit(NV097_SET_COMBINER_COLOR_ICW,textured ?
             product(texture0|signedInput,primary|signedInput) : product(alpha,alpha,alpha));
        emit(NV097_SET_COMBINER_COLOR_OCW,textured ?
             rgbOut|field(NV097_SET_COMBINER_COLOR_OCW_OP,NV097_SET_COMBINER_COLOR_OCW_OP_SHIFTLEFTBY1) : 0);
        emit(NV097_SET_COMBINER_ALPHA_ICW,textured ?
             product(texture0|signedInput,primary|signedInput,alpha) : product(primary|signedInput,one,alpha));
    }
    // The converter retains extended alpha in 8-bit surfaces. Switching
    // between the two encodings changes just the alpha product scale.
    if (before!=after)
        emit(NV097_SET_COMBINER_ALPHA_OCW,
             after==TextureBinding::ExtendedTexture ? fullAlpha : doubleAlpha);
}

void writeSurface(uint32_t *&p,const TextureBinding &binding,const TextureBinding &target)
{
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    const bool reset=binding.program==TextureBinding::Unknown;
    const bool textured=target.program!=TextureBinding::Vertex;
    if (textured) {
        const uint32_t address=target.u|(target.v<<8)|(3u<<16);
        if (binding.offset!=target.offset || binding.format!=target.format || reset ||
            binding.program==TextureBinding::Vertex) {
            static_assert(NV097_SET_TEXTURE_FORMAT==NV097_SET_TEXTURE_OFFSET+4 &&
                          NV097_SET_TEXTURE_ADDRESS==NV097_SET_TEXTURE_OFFSET+8 &&
                          NV097_SET_TEXTURE_CONTROL0==NV097_SET_TEXTURE_OFFSET+12);
            *p++=(4u<<18)|(uint32_t(SUBCH_3D)<<13)|NV097_SET_TEXTURE_OFFSET;
            *p++=target.offset;
            *p++=target.format;
            *p++=address;
            *p++=target.control;
        } else if (binding.u!=target.u || binding.v!=target.v)
            emit(NV097_SET_TEXTURE_ADDRESS,address);
        if (binding.minFilter!=target.minFilter)
            emit(NV097_SET_TEXTURE_FILTER,target.minFilter==1 ? 0x01012000u :
                 target.minFilter==6 ? 0x02062000u : 0x02022000u);
    }
}

// Every blended path uses SRC_ALPHA. At zero alpha the destination
// factor is one, including for reverse subtraction. Leave depth-writing
// passes alone and retain explicit cutout thresholds.
constexpr bool rejectZeroAlpha(const Pass &pass)
{
    return pass.cutout || (!pass.depthWrite && pass.blend!=Blend::Opaque);
}
static_assert([] {
    for (auto mode:{Blend::Opaque,Blend::Alpha,Blend::Add,Blend::Subtract}) {
        Pass p{};
        p.blend=mode;
        if (rejectZeroAlpha(p)) return false;
        p.depthWrite=false;
        if (rejectZeroAlpha(p)!=(mode!=Blend::Opaque)) return false;
        p.cutout=true;
        if (!rejectZeroAlpha(p)) return false;
    }
    return true;
}());

void writeRaster(uint32_t *&p,uint32_t &raster,const Pass &pass)
{
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    const uint32_t key = unsigned(pass.blend) | (unsigned(pass.cutout) << 2) |
        (unsigned(pass.depthTest) << 3) | (unsigned(pass.depthWrite) << 4) |
        (unsigned(pass.threshold) << 8);
    if (raster != key) {
        raster = key;
        emit(NV097_SET_BLEND_ENABLE, pass.blend != Blend::Opaque);
        if (pass.blend != Blend::Opaque) {
            emit(NV097_SET_BLEND_FUNC_SFACTOR, NV097_SET_BLEND_FUNC_SFACTOR_V_SRC_ALPHA);
            emit(NV097_SET_BLEND_FUNC_DFACTOR, pass.blend == Blend::Alpha ?
                 NV097_SET_BLEND_FUNC_SFACTOR_V_ONE_MINUS_SRC_ALPHA : NV097_SET_BLEND_FUNC_DFACTOR_V_ONE);
            emit(NV097_SET_BLEND_EQUATION, pass.blend == Blend::Subtract ?
                 NV097_SET_BLEND_EQUATION_V_FUNC_REVERSE_SUBTRACT : NV097_SET_BLEND_EQUATION_V_FUNC_ADD);
        }
        emit(NV097_SET_ALPHA_TEST_ENABLE, rejectZeroAlpha(pass));
        emit(NV097_SET_ALPHA_FUNC, NV097_SET_ALPHA_FUNC_V_GREATER);
        emit(NV097_SET_ALPHA_REF, pass.cutout ? pass.threshold : 0);
        emit(NV097_SET_DEPTH_TEST_ENABLE, pass.depthTest);
        emit(NV097_SET_DEPTH_FUNC, NV097_SET_DEPTH_FUNC_V_GEQUAL);
        emit(NV097_SET_DEPTH_MASK, pass.depthWrite);
        emit(NV097_SET_SHADE_MODEL, NV097_SET_SHADE_MODEL_SMOOTH);
        emit(NV097_SET_COLOR_MASK, NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
            NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE | NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
            NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
    }
}

void writeClip(uint32_t *&p,uint32_t &clipX,uint32_t &clipY,Clip clip)
{
    clip=clip.raster();
    // A narrow portal can slide entirely off the output. Park its window
    // outside the surface instead of encoding a negative inclusive end.
    if (clip.left>=clip.right) {
        clip.left=int(outputMode.width);
        clip.right=clip.left+1;
    }
    const uint32_t x = uint32_t(clip.left) | (uint32_t(clip.right-1) << 16);
    const uint32_t y = uint32_t(clip.top) | (uint32_t(clip.bottom-1) << 16);
    if (x != clipX || y != clipY) {
        clipX = x;
        clipY = y;
        *p++ = (16u << 18) | (uint32_t(SUBCH_3D) << 13) | NV097_SET_WINDOW_CLIP_HORIZONTAL;
        for (unsigned i = 0; i < 8; ++i) *p++ = x;
        for (unsigned i = 0; i < 8; ++i) *p++ = y;
    }
}
}

bool MaterialState::bind(Commands &out,const TextureBinding &target,const Pass &pass,Clip clip)
{
    if (clip.left < 0 || clip.top < 0 || clip.right > 640 || clip.bottom > 480 ||
        clip.left >= clip.right || clip.top >= clip.bottom || !out.fits(128) ||
        target.program>TextureBinding::ExtendedTexture) return false;
    auto *p = out.cursor;
    writeProgram(p,binding.program,target.program);
    writeSurface(p,binding,target);
    binding=target;
    writeRaster(p,raster,pass);
    writeClip(p,clipX,clipY,clip);
    out.cursor=p;
    return true;
}

struct MaterialBank::Page {
    Page *previous;
    uint32_t words[1023];
};

MaterialBank::~MaterialBank() { release(); }

void MaterialBank::release()
{
    overlays.reset();
    named=0;
    while (pages) {
        auto *page=pages;
        pages=page->previous;
        MmFreeContiguousMemory(page);
    }
    used=pageBytes=0;
}

bool MaterialBank::store(const uint32_t *words,unsigned count,unsigned &budget,uint32_t &call)
{
    static_assert(sizeof(Page)==4096);
    if (!count || count>=1023) return false;
    if (!pages || used+count+1>1023) {
        if (budget<sizeof(Page)) return false;
        auto *memory=MmAllocateContiguousMemoryEx(sizeof(Page),0,0x03ffafffu,4096,PAGE_READWRITE);
        if (!memory) return false;
        auto *page=new(memory) Page;
        page->previous=pages;
        pages=page;
        used=0;
        budget-=sizeof(Page);
        pageBytes+=sizeof(Page);
    }
    auto *dst=pages->words+used;
    std::memcpy(dst,words,count*sizeof(uint32_t));
    dst[count]=0x00020000u;
    call=(uint32_t(reinterpret_cast<uintptr_t>(dst))&0x03ffffffu)|2u;
    used+=count+1;
    return true;
}

bool MaterialBank::linkScenery(const Joint &root,const Matrix *colors,unsigned &budget,uint32_t &call)
{
    uint32_t words[Geometry::sceneryWords(true)];
    Commands out{words,words+Geometry::sceneryWords(colors!=nullptr)};
    return Geometry::compileScenery(out,root,colors) &&
           store(words,unsigned(out.cursor-words),budget,call);
}

bool MaterialBank::beginAfterFence(unsigned &budget)
{
    release();
    uint32_t words[128];
    for (unsigned before=0;before<4;++before) {
        for (unsigned after=0;after<3;++after) {
            if (before==after) continue;
            auto *p=words;
            writeProgram(p,before,after);
            if (!store(words,unsigned(p-words),budget,transition[before][after])) return false;
        }
    }
    for (unsigned mode=0;mode<Modes;++mode) {
        auto pass=levelPass(mode==Additive ? 1 : mode&1);
        if (mode==SkyOpaque || mode==Overlay) pass.depthTest=pass.depthWrite=false;
        if (mode==Additive) pass.blend=Blend::Add;
        auto *p=words;
        uint32_t previous=~0u;
        writeRaster(p,previous,pass);
        if (!store(words,unsigned(p-words),budget,raster[mode])) return false;
    }
    return true;
}

bool MaterialBank::surface(const TextureBinding &binding,unsigned &budget,uint32_t &call)
{
    uint32_t words[128];
    auto *p=words;
    writeSurface(p,{},binding);
    return store(words,unsigned(p-words),budget,call);
}

bool MaterialBank::linkOverlays(const Textures &art,const char *const *names,unsigned count,
                                unsigned &budget)
{
    if (!count) return true;
    // HUD, effects and room decals share one table for this level.
    if (!overlays) {
        const unsigned bytes=art.nameCount()*sizeof(MaterialKey);
        if (bytes>budget) return false;
        overlays.reset(new(std::nothrow) MaterialKey[art.nameCount()]);
        if (!overlays) return false;
        budget-=bytes;
        named=art.nameCount();
        firstNamed=art.firstNamed();
    }
    Draw draw{};
    for (unsigned i=0;i<count;++i) {
        // The damage ring scrolls across multiple repeats of one tile.
        draw.material[0]=draw.material[1]=std::strcmp(names[i],"textures/misc/blood.qpm")!=0;
        draw.texture=art.find(names[i]);
        if (draw.texture-firstNamed>=named) return false;
        auto &key=overlays[draw.texture-firstNamed];
        if (key.program()!=3) continue;
        TextureBinding binding;
        uint32_t call;
        if (!binding.resolve(art,draw,levelPass(1)) || !surface(binding,budget,call)) return false;
        key.value=(call&~3u)|binding.program;
    }
    return true;
}

bool MaterialBank::link(MaterialIndex &index,unsigned texture,const TextureBinding &binding,
                        unsigned &budget,MaterialKey &key)
{
    if (binding.program==TextureBinding::Vertex) { key.value=0; return true; }
    if (texture>=65536 || binding.program>TextureBinding::ExtendedTexture) return false;
    // Mesh passes use linear filtering. Mip selection and alpha encoding
    // are fixed per texture, leaving four possible address mode pairs.
    auto &group=index.groups[texture>>8];
    if (!group) {
        constexpr unsigned bytes=1024*sizeof(uint32_t);
        if (budget<bytes) return false;
        group.reset(new(std::nothrow) uint32_t[1024]{});
        if (!group) return false;
        budget-=bytes;
        index.bytes+=bytes;
    }
    auto &call=group[4*(texture&255)+(binding.u==3)+2*(binding.v==3)];
    if (!call && !surface(binding,budget,call)) return false;
    key.value=(call&~3u)|binding.program;
    return true;
}

bool ResidentState::bind(Commands &out,const MaterialBank &bank,MaterialKey target,uint32_t pass,
                     Clip clip,unsigned &calls)
{
    if (!out.fits(maxWords) || clip.left<0 || clip.top<0 || clip.right>640 || clip.bottom>480 ||
        clip.left>=clip.right || clip.top>=clip.bottom || target.program()>2) return false;
    auto *p=out.cursor;
    // Calls return before the next one starts. Mesh packets never call
    // these routines internally, so the GPU needs only one return address.
    transition(p,bank,binding,target);
    binding=target;
    if (raster!=pass) { *p++=pass; raster=pass; }
    calls+=unsigned(p-out.cursor);
    writeClip(p,clipX,clipY,clip);
    out.cursor=p;
    return true;
}
}
