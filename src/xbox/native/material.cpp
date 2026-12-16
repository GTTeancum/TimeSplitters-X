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

bool MaterialState::bind(Commands &out, const Textures &textures, const Draw &draw,
                         const Pass &pass, Clip clip)
{
    if (clip.left < 0 || clip.top < 0 || clip.right > 640 || clip.bottom > 480 ||
        clip.left >= clip.right || clip.top >= clip.bottom || !out.fits(128)) return false;
    const bool sampled = draw.texture != Textures::None;
    Surface surface{};
    if (sampled && !textures.surface(draw.texture, surface)) return false;
    const int mode = int(pass.combine);
    const int shader = !sampled ? 0 : !pass.textureAlpha ? 1 + mode*2 :
                       (surface.flags & 1) ? 7 + mode : 2 + mode*2;
    auto *p = out.cursor;
    auto emit = [&](unsigned method, uint32_t value) {
        put(p, method, value);
        p += 2;
    };
    if (program != shader) {
        p = programs[shader](p);
        if (!sampled) {
            emit(NV097_SET_SHADER_STAGE_PROGRAM, 0);
            emit(NV097_SET_TEXTURE_CONTROL0, 0);
            format = 0;
        }
        program = shader;
    }
    if (sampled) {
        if (offset != surface.address || format != surface.format) {
            offset = surface.address;
            format = surface.format;
            emit(NV097_SET_TEXTURE_OFFSET, offset);
            emit(NV097_SET_TEXTURE_FORMAT, format);
            emit(NV097_SET_TEXTURE_CONTROL0, surface.control);
        }
        const uint32_t wrap = (draw.material[0] ? 3u : 1u) |
                              (draw.material[1] ? 3u : 1u) << 8 | (3u << 16);
        const uint32_t sampling = !pass.linear ? 0x01012000u :
                                  surface.levels > 1 ? 0x02062000u : 0x02022000u;
        if (address != wrap) emit(NV097_SET_TEXTURE_ADDRESS, address = wrap);
        if (filter != sampling) emit(NV097_SET_TEXTURE_FILTER, filter = sampling);
    }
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
