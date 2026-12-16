#pragma once
#include "geometry.h"
#include "textures.h"

namespace tsx {
struct Clip { int left, top, right, bottom; };
enum class Combine : uint8_t { Modulate, Decal, Highlight };
enum class Blend : uint8_t { Opaque, Alpha, Add, Subtract };
struct Pass {
    Combine combine = Combine::Modulate;
    Blend blend = Blend::Opaque;
    bool textureAlpha = true, linear = true, depthTest = true, depthWrite = true;
    bool cutout = false;
    uint8_t threshold = 0;
    bool operator==(const Pass &) const = default;
};
inline Pass levelPass(unsigned layer)
{
    Pass pass{};
    if (layer) {
        pass.blend = Blend::Alpha;
        pass.depthWrite = false;
    }
    return pass;
}
// A binding is valid for the lifetime of the fenced texture allocation.
// Program 0 disables sampling. 255 forces the first program after a reset.
struct TextureBinding {
    uint32_t offset=0, format=0, control=0;
    uint8_t program=255, u=0, v=0, minFilter=0;
    bool resolve(const Textures &textures,const Draw &draw,const Pass &pass);
};
static_assert(sizeof(TextureBinding)==16);
struct MaterialState {
    TextureBinding binding{};
    uint32_t clipX = ~0u, clipY = ~0u;
    uint32_t raster = ~0u;
    bool bind(Commands &out, const Textures &textures, const Draw &draw,
              const Pass &pass, Clip clip);
    bool bind(Commands &out,const TextureBinding &target,const Pass &pass,Clip clip);
};
}
