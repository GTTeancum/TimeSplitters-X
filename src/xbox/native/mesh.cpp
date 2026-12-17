#include "mesh.h"
#include <cmath>
#include <cstring>
#include <memory>
#include <new>

namespace tsx {
bool MeshArchive::open()
{
    if (file) return true;
    auto *f = std::fopen("D:\\geometry.xms", "rb");
    if (!f) return false;
    struct Header { char magic[4]; uint32_t count, directory, stride; } h;
    if (std::fread(&h, 1, sizeof h, f) != sizeof h || std::memcmp(h.magic,"XMS3",4) ||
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

namespace {
bool actorRanges(const Mesh &mesh,const unsigned *channels)
{
    if (!mesh.drawCount) return false;
    // Ranges partition each material in source order even when successive
    // parts visit different materials. Verify all triangles exactly once.
    std::unique_ptr<uint16_t[]> covered(new(std::nothrow) uint16_t[mesh.drawCount]{});
    if (!covered) return false;
    const auto *ranges=mesh.contacts();
    const auto offset=reinterpret_cast<const uint8_t *>(ranges)-reinterpret_cast<const uint8_t *>(&mesh);
    const unsigned bytes=mesh.vertexStart-offset;
    const auto &last=mesh.parts()[mesh.partCount-1];
    const unsigned capacity=last.first+last.count;
    if (capacity>bytes/sizeof(ActorRange)) return false;
    unsigned cursor=capacity*sizeof(ActorRange);
    unsigned next=0;
    for (unsigned i=0;i<mesh.partCount;++i) {
        const auto &part=mesh.parts()[i];
        if (!part.region || part.region>6 || part.first!=next || part.count>capacity-next)
            return false;
        unsigned palette[3]{};
        for (unsigned k=0;k<3;++k) {
            if (!(mesh.shapes()[i].slots[k].radius>=0)) continue;
            if (unsigned(part.palette[k])>=mesh.jointCount) return false;
            palette[k]=channels[unsigned(part.palette[k])];
        }
        for (unsigned j=0;j<part.count;++j) {
            const auto &span=ranges[next++];
            if (span.draw>=mesh.drawCount || !span.count || span.count%3 ||
                span.first!=covered[span.draw] || !span.points || span.points>ActorRange::capacity ||
                span.offset!=cursor || span.points*3u+span.count>bytes-cursor) return false;
            cursor+=span.points*3u+span.count;
            const auto &d=mesh.draws()[span.draw];
            const unsigned end=span.first+span.count;
            if (end>d.indexCount) return false;
            covered[span.draw]=uint16_t(end);
            const auto *data=span.data(ranges);
            const auto *corners=data+3*span.points;
            const auto *pool=mesh.vertices(d);
            for (unsigned k=0;k<span.points;++k) {
                const unsigned ref=ActorRange::reference(data,k);
                const unsigned index=ref&65535u,joint=ref>>16;
                if (index>=d.vertexCount || joint>=mesh.jointCount) return false;
                float address;
                std::memcpy(&address,pool+44*index+40,4);
                if (!(address>=35) || address!=channels[joint] ||
                    mesh.rig()[(unsigned(address)-35)/3].output!=joint ||
                    (address!=palette[0] && address!=palette[1] && address!=palette[2])) return false;
            }
            for (unsigned k=0;k<span.count;++k) {
                if (corners[k]>=span.points) return false;
                const unsigned index=mesh.index(d,span.first+k);
                const unsigned point=ActorRange::reference(data,corners[k])&65535u;
                if (index>=d.vertexCount) return false;
                if (index==point) continue;
                // A texture seam may use different normals or UVs.
                const auto *a=pool+44*index,*b=pool+44*point;
                if (std::memcmp(a,b,12) || std::memcmp(a+40,b+40,4)) return false;
            }
        }
    }
    for (unsigned i=0;i<mesh.drawCount;++i)
        if (covered[i]!=mesh.draws()[i].indexCount) return false;
    return true;
}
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
    if (room && shapes) return nullptr;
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
    unsigned packetOffset=0;
    for (unsigned i=0;i<m->drawCount;++i) {
        const auto &d=m->draws()[i];
        if (d.layer>1 || !d.vertexCount || !d.indexCount || d.indexCount%3 ||
            (d.vertexOffset&15) || d.vertexOffset>m->vertexBytes ||
            d.vertexCount*d.stride()>m->vertexBytes-d.vertexOffset ||
            d.indexOffset!=packetOffset || d.packetWords()*4>m->indexBytes-packetOffset)
            return nullptr;
        if (shapes && (d.shader!=Shader::Actor || d.vertexOffset || d.part ||
                       d.vertexCount*44u!=m->vertexBytes)) return nullptr;
        packetOffset+=d.packetWords()*4;
    }
    if (packetOffset!=m->indexBytes) return nullptr;
    if (shapes) return actorRanges(*m,channels) ? m : nullptr;
    unsigned next=0, glass=0;
    for (unsigned i = 0; i < m->partCount; ++i) {
        const auto &part = m->parts()[i];
        if (part.first != next || part.count > m->drawCount - next) return nullptr;
        if (room && i+1<m->partCount && !part.count) return nullptr;
        for (unsigned j = 0; j < part.count; ++j) {
            const auto &d = m->draws()[next++];
            if (room && d.layer!=unsigned(i+1==m->partCount)) return nullptr;
            if (d.glassGroup() && (d.glassGroup()!=++glass || i+1!=m->partCount ||
                d.layer!=1 || d.vertexCount>128 || d.vertexCount%4 ||
                d.indexCount!=6*(d.vertexCount/4))) return nullptr;
            if (d.part != i ||
                (room ? d.shader!=Shader::Room : d.shader != Shader::Plain && d.shader != Shader::Reflection &&
                 d.shader!=Shader::Lit) || (!room && unsigned(part.palette[0])>=m->jointCount))
                return nullptr;
            for (unsigned k = 0; k < d.indexCount; ++k)
                if (m->index(d,k) >= d.vertexCount) return nullptr;
        }
    }
    const auto start = reinterpret_cast<const uint8_t *>(m->shapeReach()) -
                       static_cast<const uint8_t *>(storage);
    if (uint64_t(start)+sizeof(AmbientIndex)>m->vertexStart) return nullptr;
    const auto &tree = m->ambient();
    const RoomTree sections(room ? m->partCount-1 : 0);
    if (uint64_t(start)+sizeof(AmbientIndex)+uint64_t(tree.count)*sizeof(AmbientNode)+
        uint64_t(tree.faces)*sizeof(AmbientFace)+
        sections.boxes*sizeof(LocalBounds)>m->vertexStart) return nullptr;
    if (room) for (unsigned level=0;level<=sections.top;++level) {
        const auto &tier=sections.levels[level];
        const auto *boxes=m->roomBoxes()+tier.offset;
        for (unsigned i=0;i<tier.count;++i) {
            const auto &box=boxes[i];
            if (!(box.minX<=box.maxX && box.minY<=box.maxY && box.minZ<=box.maxZ))
                return nullptr;
            if (level==sections.top) continue;
            const auto &parent=m->roomBoxes()[sections.levels[level+1].offset+i/8];
            if (!(parent.minX<=box.minX && parent.minY<=box.minY && parent.minZ<=box.minZ &&
                  parent.maxX>=box.maxX && parent.maxY>=box.maxY && parent.maxZ>=box.maxZ))
                return nullptr;
        }
    }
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
    return next == m->drawCount ? m : nullptr;
}
}
