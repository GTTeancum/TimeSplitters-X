#include "mesh.h"
#include <cmath>
#include <cstring>

namespace tsx {
bool MeshArchive::open()
{
    if (file) return true;
    auto *f = std::fopen("D:\\geometry.xms", "rb");
    if (!f) return false;
    struct Header { char magic[4]; uint32_t count, directory, stride; } h;
    if (std::fread(&h, 1, sizeof h, f) != sizeof h || std::memcmp(h.magic,"XMSE",4) ||
        h.stride != 64 || !h.count || h.directory < 16 || h.directory >= 0x80000000u ||
        h.count > (0x7fffffffu - h.directory) / 64 || std::fseek(f,0,SEEK_END) ||
        std::ftell(f) != long(h.directory + h.count * 64)) {
        std::fclose(f);
        return false;
    }
    file = f;
    directory = h.directory;
    count = h.count;
    return true;
}

bool MeshArchive::find(const char *asset, uint32_t room, MeshLocation &out)
{
    out = {};
    if (!file || !asset || std::strlen(asset) > 48) return false;
    struct Entry { char name[48]; uint32_t room; MeshLocation location; uint32_t reserved; } e;
    static_assert(sizeof e == 64);
    uint32_t low = 0, high = count;
    while (low < high) {
        const uint32_t mid = low + (high - low) / 2;
        if (std::fseek(file, directory + mid * 64, SEEK_SET) ||
            std::fread(&e, 1, sizeof e, file) != sizeof e) return false;
        const int order = std::strncmp(asset, e.name, sizeof e.name);
        if (order < 0 || (!order && room < e.room)) high = mid;
        else if (order > 0 || room > e.room) low = mid + 1;
        else {
            out = e.location;
            return true;
        }
    }
    return false;
}

bool MeshArchive::read(MeshLocation loc, void *storage, uint32_t capacity)
{
    if (!file || !storage || !loc.size ||
        loc.offset < 2048 || (loc.offset & 2047) || loc.offset > directory ||
        loc.size > directory - loc.offset || loc.size > capacity ||
        std::fseek(file, loc.offset, SEEK_SET) ||
        std::fread(storage, 1, loc.size, file) != loc.size) return false;
    return true;
}

Mesh *MeshArchive::load(MeshLocation loc, void *storage, uint32_t capacity, bool room)
{
    if ((reinterpret_cast<uintptr_t>(storage) & 63) || loc.size < sizeof(Mesh) ||
        !read(loc, storage, capacity)) return nullptr;
    auto *m = static_cast<Mesh *>(storage);
    if (room && (m->jointCount || m->lighting)) return nullptr;
    if (!m->partCount || m->partCount > 65535 || m->drawCount > 65535 ||
        ((m->vertexStart | m->indexStart) & 63) ||
        m->vertexStart < sizeof(Mesh) + m->partCount * sizeof(Part) + m->drawCount * sizeof(Draw) + 4 ||
        m->indexStart > loc.size || m->vertexStart > m->indexStart ||
        m->vertexBytes > m->indexStart - m->vertexStart ||
        m->indexBytes != loc.size - m->indexStart) return nullptr;
    if (*m->rigCount()>128 || (*m->rigCount() && *m->rigCount()!=m->jointCount) ||
        sizeof(Mesh)+m->partCount*sizeof(Part)+m->drawCount*sizeof(Draw)+4+
        *m->rigCount()*sizeof(RigBone)+sizeof(LocalBounds)+4>m->vertexStart) return nullptr;
    const unsigned shapes = *m->shapeCount();
    if (shapes && (shapes!=m->partCount || !*m->rigCount() ||
        reinterpret_cast<const uint8_t *>(m->shapes())-static_cast<const uint8_t *>(storage)
        +shapes*sizeof(PartShape)+sizeof(float)>m->vertexStart)) return nullptr;
    unsigned channels[128]{};
    if (shapes) {
        constexpr int parents[]={-1,0,1,2,3,4,5,2,7,8,9,2,0,12,13,0,15,16};
        if (m->jointCount<18 || !std::isfinite(*m->shapeReach()) || *m->shapeReach()<0)
            return nullptr;
        for (unsigned i=0;i<m->jointCount;++i) {
            const auto &bone=m->rig()[i];
            if (bone.output>=m->jointCount || channels[bone.output]) return nullptr;
            if (i<18) {
                if (bone.channel!=i || bone.parent!=parents[i]) return nullptr;
                channels[bone.output]=35+3*i;
            } else {
                if (bone.channel!=255 || unsigned(bone.parent)>=m->jointCount ||
                    !channels[bone.parent]) return nullptr;
                channels[bone.output]=channels[bone.parent];
            }
        }
    }
    const auto &b = m->bounds();
    if (!(b.minX<=b.maxX && b.minY<=b.maxY && b.minZ<=b.maxZ)) return nullptr;
    unsigned next = 0, packetOffset=0, glass=0;
    for (unsigned i = 0; i < m->partCount; ++i) {
        const auto &part = m->parts()[i];
        if (shapes) {
            if (!part.region || part.region>6) return nullptr;
            for (unsigned k=0; k<3; ++k)
                if (m->shapes()[i].slots[k].radius>=0 &&
                    unsigned(part.palette[k])>=m->jointCount) return nullptr;
        }
        if (part.first != next || part.count > m->drawCount - next) return nullptr;
        for (unsigned j = 0; j < part.count; ++j) {
            const auto &d = m->draws()[next++];
            if (d.glassGroup() && (d.glassGroup()!=++glass || i+1!=m->partCount ||
                d.layer!=1 || d.vertexCount>128 || d.vertexCount%4 ||
                d.indexCount!=6*(d.vertexCount/4))) return nullptr;
            if (d.part != i || d.layer > 1 || !d.vertexCount || !d.indexCount || d.indexCount % 3 ||
                (room ? d.shader!=Shader::Room : d.shader != Shader::Plain && d.shader != Shader::Reflection &&
                 (shapes ? d.shader!=Shader::Actor : d.shader!=Shader::Lit)) ||
                (!room && d.shader!=Shader::Actor && unsigned(part.palette[0])>=m->jointCount) ||
                (d.vertexOffset & 15) || (d.indexOffset & 3) ||
                d.vertexOffset > m->vertexBytes || d.vertexCount * d.stride() > m->vertexBytes - d.vertexOffset ||
                d.indexOffset!=packetOffset || d.packetWords()*4 > m->indexBytes-packetOffset)
                return nullptr;
            packetOffset+=d.packetWords()*4;
            if (shapes && d.shader!=Shader::Actor && !(m->shapes()[i].slots[0].radius>=0))
                return nullptr;
            if (d.shader==Shader::Actor) {
                for (unsigned k=0; k<d.vertexCount; ++k) {
                    float address;
                    std::memcpy(&address,m->vertices(d)+k*44+40,4);
                    bool found=false;
                    for (unsigned s=0;s<3;++s)
                        if (m->shapes()[i].slots[s].radius>=0 &&
                            address==channels[unsigned(part.palette[s])]) found=true;
                    if (!found) return nullptr;
                }
            }
            for (unsigned k = 0; k < d.indexCount; ++k)
                if (m->index(d,k) >= d.vertexCount) return nullptr;
        }
    }
    const auto start = reinterpret_cast<const uint8_t *>(m->shapeReach()+(shapes!=0)) -
                       static_cast<const uint8_t *>(storage);
    if (uint64_t(start)+sizeof(AmbientIndex)>m->vertexStart) return nullptr;
    const auto &tree = m->ambient();
    if (uint64_t(start)+sizeof(AmbientIndex)+uint64_t(tree.count)*sizeof(AmbientNode)+
        uint64_t(tree.faces)*sizeof(AmbientFace)>m->vertexStart) return nullptr;
    unsigned covered=0;
    for (unsigned i=0;i<tree.count;++i) {
        const auto &node=tree.nodes()[i];
        if (node.end()<=i || node.end()>tree.count || !(node.left<=node.right && node.top<=node.bottom))
            return nullptr;
        if (!node.size()) {
            if (node.first!=~0u || node.end()<i+3) return nullptr;
            continue;
        }
        if (node.size()>8 || node.end()!=i+1 || node.first!=covered ||
            node.size()>tree.faces-covered) return nullptr;
        covered+=node.size();
    }
    if (covered!=tree.faces) return nullptr;
    for (unsigned i=0;i<tree.faces;++i) {
        const auto &ref=tree.refs()[i];
        if (ref.draw>=m->drawCount || ref.index%3 || ref.index+3>m->draws()[ref.draw].indexCount ||
            m->draws()[ref.draw].layer) return nullptr;
    }
    return next == m->drawCount && packetOffset==m->indexBytes ? m : nullptr;
}
}
