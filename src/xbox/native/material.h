#pragma once
#include "geometry.h"
#include "textures.h"

namespace tsx {
struct Clip {
    int left, top, right, bottom;
    Clip raster() const {
        return {outputMode.column(left),outputMode.row(top),
                outputMode.column(right),outputMode.row(bottom)};
    }
};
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
// Aligned GPU address with the combiner selection in its two low bits.
// Zero is the untextured material. Three is the invalid initial state.
struct MaterialKey {
    uint32_t value=3;
    unsigned program() const { return value&3; }
    uint32_t call() const { return (value&~3u)|2u; }
};
struct MaterialIndex {
    // Temporary level linker index. Allocate only referenced groups of IDs.
    std::unique_ptr<uint32_t[]> groups[256];
    unsigned bytes=0;
};
class MaterialBank {
    struct Page;
    Page *pages=nullptr;
    unsigned used=0, pageBytes=0;
    std::unique_ptr<MaterialKey[]> overlays;
    unsigned firstNamed=0, named=0;
    bool surface(const TextureBinding &binding,unsigned &budget,uint32_t &call);
    bool store(const uint32_t *words,unsigned count,unsigned &budget,uint32_t &call);
    void release();
public:
    MaterialBank()=default;
    MaterialBank(const MaterialBank &)=delete;
    MaterialBank &operator=(const MaterialBank &)=delete;
    ~MaterialBank();
    enum Mode : unsigned { Opaque, Transparent, SkyOpaque, Overlay, Additive, Modes };
    uint32_t transition[4][3]{}, raster[Modes]{};
    bool beginAfterFence(unsigned &budget);
    bool linkScenery(const Joint &root,const Matrix *colors,unsigned &budget,uint32_t &call);
    unsigned residentBytes() const { return pageBytes+named*sizeof(MaterialKey); }
    bool linkOverlays(const Textures &art,const char *const *names,unsigned count,unsigned &budget);
    MaterialKey overlay(unsigned id) const {
        if (id==Textures::None) return {0};
        return id-firstNamed<named ? overlays[id-firstNamed] : MaterialKey{};
    }
    bool link(MaterialIndex &index,unsigned texture,const TextureBinding &binding,
              unsigned &budget,MaterialKey &key);
};
struct ResidentState {
    MaterialKey binding{};
    uint32_t raster=0, clipX=~0u, clipY=~0u;
    static constexpr unsigned maxWords=3+17;
    // At most two calls. The caller owns the raster and clip for the span.
    static void transition(uint32_t *&p,const MaterialBank &bank,MaterialKey from,MaterialKey to) {
        if (from.program()!=to.program()) *p++=bank.transition[from.program()][to.program()];
        if (to.value && from.value!=to.value) *p++=to.call();
    }
    bool bind(Commands &out,const MaterialBank &bank,MaterialKey target,uint32_t pass,
              Clip clip,unsigned &calls);
};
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
