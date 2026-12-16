#include "material.h"
#include <pbkit/pbkit.h>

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
    if (!out.fits(14)) return false;
    auto emit=[&](unsigned method,uint32_t value) {
        put(out.cursor,method,value);
        out.cursor+=2;
    };
    // Textured surfaces clamp both products through the second stage.
    // Vertex-only draws stop after stage zero. Both use the same final RGB
    // and alpha routing, including HUD, foreground and particle passes.
    emit(NV097_SET_SHADER_OTHER_STAGE_INPUT,0);
    emit(NV097_SET_COMBINER_COLOR_ICW+4,product(primary,one));
    emit(NV097_SET_COMBINER_COLOR_OCW+4,rgbOut);
    emit(NV097_SET_COMBINER_ALPHA_ICW+4,product(primary,one,alpha));
    emit(NV097_SET_COMBINER_ALPHA_OCW+4,alphaOut);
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

bool MaterialState::bind(Commands &out,const TextureBinding &target,const Pass &pass,Clip clip)
{
    if (clip.left < 0 || clip.top < 0 || clip.right > 640 || clip.bottom > 480 ||
        clip.left >= clip.right || clip.top >= clip.bottom || !out.fits(128) ||
        target.program>TextureBinding::ExtendedTexture) return false;
    auto *p = out.cursor;
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    const bool textured=target.program!=TextureBinding::Vertex;
    const bool reset=binding.program==TextureBinding::Unknown;
    if (reset || textured!=(binding.program!=TextureBinding::Vertex)) {
        emit(NV097_SET_SHADER_STAGE_PROGRAM,textured ? sample2D : 0);
        if (!textured) emit(NV097_SET_TEXTURE_CONTROL0,0);
        emit(NV097_SET_COMBINER_COLOR_ICW,textured ?
             product(texture0|signedInput,primary|signedInput) : product(alpha,alpha,alpha));
        emit(NV097_SET_COMBINER_COLOR_OCW,textured ?
             rgbOut|field(NV097_SET_COMBINER_COLOR_OCW_OP,NV097_SET_COMBINER_COLOR_OCW_OP_SHIFTLEFTBY1) : 0);
        emit(NV097_SET_COMBINER_ALPHA_ICW,textured ?
             product(texture0|signedInput,primary|signedInput,alpha) : product(primary|signedInput,one,alpha));
        emit(NV097_SET_COMBINER_CONTROL,stages(textured ? 2 : 1));
    }
    // The converter retains extended alpha in 8-bit surfaces. Switching
    // between the two encodings changes just the alpha product scale.
    if (binding.program!=target.program)
        emit(NV097_SET_COMBINER_ALPHA_OCW,
             target.program==TextureBinding::ExtendedTexture ? fullAlpha : doubleAlpha);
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
    binding=target;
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
        emit(NV097_SET_ALPHA_TEST_ENABLE, pass.cutout);
        emit(NV097_SET_ALPHA_FUNC, NV097_SET_ALPHA_FUNC_V_GREATER);
        emit(NV097_SET_ALPHA_REF, pass.threshold);
        emit(NV097_SET_DEPTH_TEST_ENABLE, pass.depthTest);
        emit(NV097_SET_DEPTH_FUNC, NV097_SET_DEPTH_FUNC_V_GEQUAL);
        emit(NV097_SET_DEPTH_MASK, pass.depthWrite);
        emit(NV097_SET_SHADE_MODEL, NV097_SET_SHADE_MODEL_SMOOTH);
        emit(NV097_SET_COLOR_MASK, NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
            NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE | NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
            NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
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
    out.cursor = p;
    return true;
}
}
