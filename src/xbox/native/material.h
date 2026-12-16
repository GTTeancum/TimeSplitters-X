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
struct MaterialState {
    int program = -1;
    uint32_t offset = 0, format = 0, filter = 0, address = 0;
    uint32_t clipX = ~0u, clipY = ~0u;
    uint32_t raster = ~0u;
    bool bind(Commands &out, const Textures &textures, const Draw &draw,
              const Pass &pass, Clip clip);
};
}
