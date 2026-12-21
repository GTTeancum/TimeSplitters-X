#pragma once
#include <cstdint>
#include <cstdio>

namespace tsx {
enum class Shader : uint8_t { Plain = 0, Room = 1, Reflection = 2, Lit = 3, Actor = 5 };

struct Part {
    int8_t kind, joint, parent, child, sibling, link;
    uint8_t flags, extra;
    int8_t palette[3];
    uint8_t region;
    uint16_t first, count;
};

struct Draw {
    // After linking, indexOffset anchors the index data at prefixWords.
    // Only run heads retain an executable prefix at that offset.
    uint32_t texture, material[3], vertexOffset, indexOffset;
    uint16_t vertexCount, indexCount;
    Shader shader;
    uint8_t layer;
    uint16_t part;
    static constexpr uint32_t tileTag=0x80000000u;
    static constexpr uint8_t hidden=2;
    unsigned impactFamily() const { return (material[2]>>24)&127; }
    unsigned glassGroup() const {
        return shader==Shader::Room && !(material[2]&tileTag) ? (material[2]&0xffffffu) : 0;
    }
    unsigned stride() const {
        return shader == Shader::Actor ? 44 : shader == Shader::Lit ? 40 : 28;
    }
    static constexpr unsigned prefixWords=29, pairsPerMethod=2046;
    unsigned packetWords() const {
        const unsigned pairs=indexCount/2;
        return prefixWords+pairs+(pairs+pairsPerMethod-1)/pairsPerMethod+2*(indexCount&1)+3;
    }
};

// Parent is an earlier rig entry, or a source palette slot for channel 255.
struct RigBone { uint8_t channel, output; int16_t parent; };
struct LocalBounds { float minX, minY, minZ, maxX, maxY, maxZ; };
// Opaque sections are a forest with at most eight roots. A 16-bit
// section index needs at most six levels of three bits each.
struct RoomTree {
    struct Level { unsigned offset,count; };
    Level levels[6];
    unsigned top=0,boxes=0;
    explicit RoomTree(unsigned count) {
        for (;;) {
            levels[top]={boxes,count};
            boxes+=count;
            if (count<=8) break;
            count=(count+7)/8;
            ++top;
        }
    }
};
struct PartShape { struct Sphere { float x,y,z,radius; } slots[3]; };
// draw and first are used only to verify topology at load time. The CPU
// consumes packed point references followed by byte-sized corner indices.
struct ActorRange {
    static constexpr unsigned capacity=64;
    uint16_t draw, first, count, points;
    uint32_t offset;
    const uint8_t *data(const ActorRange *base) const {
        return reinterpret_cast<const uint8_t *>(base)+offset;
    }
    static unsigned reference(const uint8_t *data,unsigned i) {
        const auto *p=data+3*i;
        return unsigned(p[0])|(unsigned(p[1])<<8)|(unsigned(p[2])<<16);
    }
};
static_assert(sizeof(ActorRange)==12);
struct AmbientNode {
    float left, top, right, bottom;
    uint32_t packed, first;
    unsigned end() const { return packed&0x0fffffffu; }
    unsigned size() const { return packed>>28; }
};
struct AmbientFace { uint16_t draw, index; };
struct AmbientIndex {
    uint32_t count, faces;
    const AmbientNode *nodes() const { return reinterpret_cast<const AmbientNode *>(this+1); }
    const AmbientFace *refs() const { return reinterpret_cast<const AmbientFace *>(nodes()+count); }
};
static_assert(sizeof(AmbientNode)==24 && sizeof(AmbientFace)==4 && sizeof(AmbientIndex)==8);
struct Mesh {
    uint32_t partCount, jointCount, lighting, drawCount;
    uint32_t vertexStart, vertexBytes, indexStart, indexBytes;
    const Part *parts() const { return reinterpret_cast<const Part *>(this + 1); }
    const Draw *draws() const { return reinterpret_cast<const Draw *>(parts() + partCount); }
    Draw *draws() { return reinterpret_cast<Draw *>(reinterpret_cast<Part *>(this+1)+partCount); }
    const uint32_t *rigCount() const { return reinterpret_cast<const uint32_t *>(draws()+drawCount); }
    const RigBone *rig() const { return reinterpret_cast<const RigBone *>(rigCount()+1); }
    const LocalBounds &bounds() const {
        return *reinterpret_cast<const LocalBounds *>(rig()+*rigCount());
    }
    const uint32_t *shapeCount() const {
        return reinterpret_cast<const uint32_t *>(&bounds()+1);
    }
    const PartShape *shapes() const {
        return reinterpret_cast<const PartShape *>(shapeCount()+1);
    }
    const float *shapeReach() const {
        return reinterpret_cast<const float *>(shapes()+*shapeCount());
    }
    const ActorRange *contacts() const {
        return reinterpret_cast<const ActorRange *>(shapeReach()+1);
    }
    const AmbientIndex &ambient() const {
        return *reinterpret_cast<const AmbientIndex *>(shapeReach());
    }
    // Static rooms end with a single transparent part, even when empty.
    const LocalBounds *roomBoxes() const {
        return reinterpret_cast<const LocalBounds *>(ambient().refs()+ambient().faces);
    }
    const uint8_t *vertices(const Draw &d) const {
        return reinterpret_cast<const uint8_t *>(this) + vertexStart + d.vertexOffset;
    }
    const uint32_t *packet(const Draw &d) const {
        return reinterpret_cast<const uint32_t *>(reinterpret_cast<const uint8_t *>(this)
                                                  + indexStart + d.indexOffset);
    }
    uint32_t *packet(const Draw &d) {
        return reinterpret_cast<uint32_t *>(reinterpret_cast<uint8_t *>(this)
                                            + indexStart + d.indexOffset);
    }
    // Used for geometry validation and static room queries.
    unsigned index(const Draw &d,unsigned i) const {
        const auto *p=packet(d);
        if ((d.indexCount&1) && i+1==d.indexCount) return p[d.packetWords()-4];
        const unsigned pair=i/2;
        const unsigned word=p[Draw::prefixWords+1+pair+pair/Draw::pairsPerMethod];
        return (word>>(16*(i&1)))&65535u;
    }
};
static_assert(sizeof(Mesh) == 32 && sizeof(Part) == 16 && sizeof(Draw) == 32);

struct MeshLocation { uint32_t offset, size; };

class MeshArchive {
    std::FILE *file = nullptr;
    uint32_t directory = 0, count = 0;
public:
    MeshArchive() = default;
    MeshArchive(const MeshArchive &) = delete;
    MeshArchive &operator=(const MeshArchive &) = delete;
    ~MeshArchive() { if (file) std::fclose(file); }
    bool open();
    bool find(const char *asset, uint32_t room, MeshLocation &out);
    bool read(MeshLocation location, void *storage, uint32_t capacity);
    // The caller owns contiguous GPU-visible storage until its last use retires.
    Mesh *load(MeshLocation location, void *storage, uint32_t capacity, bool room);
};
}
