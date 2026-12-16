#pragma once
#include "geometry.h"
#include "textures.h"

namespace tsx {
struct Clip { int left, top, right, bottom; };
enum class Blend : uint8_t { Opaque, Alpha, Add, Subtract };
struct Pass {
    Blend blend = Blend::Opaque;
    bool linear = true, depthTest = true, depthWrite = true;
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
    enum : uint8_t { Vertex, UnitTexture, ExtendedTexture, Unknown=255 };
    uint32_t offset=0, format=0, control=0;
    uint8_t program=Unknown, u=0, v=0, minFilter=0;
    bool resolve(const Textures &textures,const Draw &draw,const Pass &pass);
};
static_assert(sizeof(TextureBinding)==16);
struct MaterialState {
    static bool beginFrame(Commands &out);
    TextureBinding binding{};
    uint32_t clipX = ~0u, clipY = ~0u;
    uint32_t raster = ~0u;
    bool bind(Commands &out, const Textures &textures, const Draw &draw,
              const Pass &pass, Clip clip);
    bool bind(Commands &out,const TextureBinding &target,const Pass &pass,Clip clip);
};
}
