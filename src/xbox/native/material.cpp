#include "material.h"
#include <array>
#include <pbkit/pbkit.h>

namespace tsx {
namespace {
inline void put(uint32_t *p, unsigned method, uint32_t value)
{
    p[0] = (1u << 18) | (uint32_t(SUBCH_3D) << 13) | method;
    p[1] = value;
}
// The shader compiler emits method pairs, advancing the pointer itself.
#define pb_push1(p, method, value) put(p, method, value)
uint32_t *program0(uint32_t *p)
{
#include "gs_ps_untextured.inl"
    return p;
}
uint32_t *program1(uint32_t *p)
{
#include "gs_ps_modulate.inl"
    return p;
}
uint32_t *program2(uint32_t *p)
{
#include "gs_ps_modulate_tcc.inl"
    return p;
}
uint32_t *program3(uint32_t *p)
{
#include "gs_ps_decal.inl"
    return p;
}
uint32_t *program4(uint32_t *p)
{
#include "gs_ps_decal_tcc.inl"
    return p;
}
uint32_t *program5(uint32_t *p)
{
#include "gs_ps_highlight.inl"
    return p;
}
uint32_t *program6(uint32_t *p)
{
#include "gs_ps_highlight_tcc.inl"
    return p;
}
uint32_t *program7(uint32_t *p)
{
#include "gs_ps_modulate_tcc_unit.inl"
    return p;
}
uint32_t *program8(uint32_t *p)
{
#include "gs_ps_decal_tcc_unit.inl"
    return p;
}
uint32_t *program9(uint32_t *p)
{
#include "gs_ps_highlight_tcc_unit.inl"
    return p;
}
#undef pb_push1
constexpr auto programs = std::array{program0, program1, program2, program3, program4, program5, program6, program7, program8, program9};
}

bool TextureBinding::resolve(const Textures &textures,const Draw &draw,const Pass &pass)
{
    if (draw.texture==Textures::None) {
        *this={};
        program=0;
        return true;
    }
    Surface surface{};
    if (!textures.surface(draw.texture,surface)) return false;
    const int mode = int(pass.combine);
    program=!pass.textureAlpha ? 1+mode*2 : (surface.flags&1) ? 7+mode : 2+mode*2;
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
        target.program>=programs.size()) return false;
    auto *p = out.cursor;
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    if (binding.program!=target.program) {
        p = programs[target.program](p);
        if (!target.program) {
            emit(NV097_SET_SHADER_STAGE_PROGRAM, 0);
            emit(NV097_SET_TEXTURE_CONTROL0, 0);
        }
    }
    if (target.program) {
        if (binding.offset!=target.offset || binding.format!=target.format) {
            emit(NV097_SET_TEXTURE_OFFSET, target.offset);
            emit(NV097_SET_TEXTURE_FORMAT, target.format);
            emit(NV097_SET_TEXTURE_CONTROL0, target.control);
        }
        if (binding.u!=target.u || binding.v!=target.v)
            emit(NV097_SET_TEXTURE_ADDRESS,target.u | (target.v<<8) | (3u<<16));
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
