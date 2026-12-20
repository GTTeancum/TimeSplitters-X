#include "textures.h"
#include <pbkit/pbkit.h>
#include <xboxkrnl/xboxkrnl.h>
#include <algorithm>
#include <cstring>
#include <new>

namespace tsx {
namespace {
constexpr uint32_t formats[] = {
    NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT1_A1R5G5B5,
    NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT45_A8R8G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8R8G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A1R5G5B5
};
bool valid(const Texture &t)
{
    uint32_t w = t.pitchWidth, h = t.pitchHeight;
    if (!t.width || !t.height || t.width > w || t.height > h || w > 4096 || h > 4096 ||
        (w & (w-1)) || (h & (h-1)) || !t.levels || t.levels > 13 || t.format > 3 ||
        (t.offset & 127)) return false;
    uint32_t total = 0;
    for (unsigned i = 0; i < t.levels; ++i) {
        if (t.format < 2) {
            if (w < 4 || h < 4) return false;
            total += w*h / (t.format == 0 ? 2u : 1u);
        } else total += w*h * (t.format == 2 ? 4u : 2u);
        if (w == 1 && h == 1 && i+1 != t.levels) return false;
        if (w > 1) w >>= 1;
        if (h > 1) h >>= 1;
    }
    return total == t.bytes;
}
uint32_t allocation(uint32_t n) { return (n + 4095u) & ~4095u; }
}

void Textures::release(Page &p)
{
    if (!p.data) return;
    MmFreeContiguousMemory(p.data);
    p.data = nullptr;
    used -= allocation(p.packed);
}

Textures::~Textures()
{
    for (unsigned i = 0; i < pageCount; ++i) release(pages[i]);
    if (file) std::fclose(file);
}

bool Textures::open()
{
    if (file) return true;
    file = std::fopen("D:\\textures.xtn", "rb");
    if (!file) return false;
    if (readIndex()) return true;
    std::fclose(file);
    file = nullptr;
    entries.reset();
    offsets.reset();
    names.reset();
    pages.reset();
    numbered = named = pageCount = 0;
    return false;
}

bool Textures::readIndex()
{
    struct Header { char magic[4]; uint32_t ids, names, pages; } h;
    if (std::fseek(file, 0, SEEK_END)) return false;
    const long end = std::ftell(file);
    if (end <= 0 || std::fseek(file, 0, SEEK_SET) ||
        std::fread(&h, sizeof h, 1, file) != 1 || std::memcmp(h.magic, "XTN1", 4) ||
        !h.ids || h.ids > 65535 || h.names > 4096 || !h.pages || h.pages > 256) return false;
    const unsigned count = h.ids + h.names;
    entries.reset(new (std::nothrow) Texture[count]);
    offsets.reset(new (std::nothrow) uint32_t[count]);
    names.reset(new (std::nothrow) Name[h.names]);
    pages.reset(new (std::nothrow) Page[h.pages]{});
    if (!entries || !offsets || !names || !pages ||
        std::fread(entries.get(), sizeof(Texture), count, file) != count ||
        std::fread(names.get(), sizeof(Name), h.names, file) != h.names) return false;
    for (unsigned i = 1; i < h.names; ++i)
        if (std::strncmp(names[i-1].text, names[i].text, 48) >= 0) return false;
    uint32_t pos = sizeof h + count*sizeof(Texture) + h.names*sizeof(Name) + h.pages*4;
    for (unsigned i = 0; i < h.pages; ++i) {
        Page &p = pages[i];
        p.offset = (pos + 2047u) & ~2047u;
        if (std::fread(&p.bytes, 4, 1, file) != 1 || !p.bytes || p.bytes > 4u*1024*1024 ||
            p.offset > uint32_t(end) || p.bytes > uint32_t(end)-p.offset) return false;
        pos = p.offset + p.bytes;
    }
    if (pos != uint32_t(end)) return false;
    for (unsigned i = 0; i < count; ++i) {
        const Texture &t = entries[i];
        if (t.page >= h.pages || !valid(t) || t.offset > pages[t.page].bytes ||
            t.bytes > pages[t.page].bytes - t.offset) return false;
    }
    numbered = h.ids;
    named = h.names;
    pageCount = h.pages;
    beginSelection();
    return true;
}

uint32_t Textures::find(const char *name) const
{
    if (!name || std::strlen(name) > 48) return None;
    unsigned low = 0, high = named;
    while (low < high) {
        unsigned mid = (low + high) / 2;
        int cmp = std::strncmp(name, names[mid].text, 48);
        if (cmp == 0) return numbered + mid;
        if (cmp < 0) high = mid;
        else low = mid + 1;
    }
    return None;
}
void Textures::beginSelection()
{
    std::fill_n(offsets.get(), numbered + named, None);
}
bool Textures::select(uint32_t id)
{
    if (id >= numbered + named) return false;
    if (offsets[id] == None) offsets[id] = None - 1;
    return true;
}
bool Textures::select(const Mesh &mesh)
{
    for (unsigned i = 0; i < mesh.drawCount; ++i) {
        if (mesh.draws()[i].layer==Draw::hidden) continue;
        uint32_t id = mesh.draws()[i].texture;
        if (id != None && (id >= numbered || !select(id))) return false;
    }
    return true;
}
uint32_t Textures::sourcePageBytes() const
{
    uint32_t bytes = 0;
    for (unsigned i = 0; i < pageCount; ++i)
        if (pages[i].data) bytes += allocation(pages[i].bytes);
    return bytes;
}
bool Textures::loadAfterFence(uint32_t budget)
{
    if (!file) return false;
    for (unsigned i = 0; i < pageCount; ++i) {
        release(pages[i]);
        pages[i].packed = 0;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < numbered + named; ++i) count += offsets[i] != None;
    if (!count) return true;
    std::unique_ptr<uint32_t[]> ids(new (std::nothrow) uint32_t[count]);
    if (!ids) return false;
    for (unsigned i = 0, j = 0; i < numbered + named; ++i)
        if (offsets[i] != None) ids[j++] = i;
    std::sort(ids.get(), ids.get() + count, [this](unsigned a, unsigned b) {
        const Texture &x = entries[a], &y = entries[b];
        return x.page == y.page ? x.offset < y.offset : x.page < y.page;
    });

    // Plan in disk order before committing any contiguous memory.
    const Texture *last = nullptr;
    for (unsigned i = 0; i < count; ++i) {
        const Texture &t = entries[ids[i]];
        Page &p = pages[t.page];
        if (last && last->page == t.page && last->offset == t.offset) {
            if (last->bytes != t.bytes) return false;
            offsets[ids[i]] = offsets[ids[i-1]];
            continue;
        }
        if (last && last->page == t.page && last->offset + last->bytes > t.offset)
            return false;
        offsets[ids[i]] = (p.packed + 127u) & ~127u;
        p.packed = offsets[ids[i]] + t.bytes;
        last = &t;
    }
    uint32_t needed = 0;
    for (unsigned i = 0; i < pageCount; ++i) needed += allocation(pages[i].packed);
    if (needed > budget) return false;
    auto discard = [this]() {
        __asm__ volatile("sfence" ::: "memory");
        for (unsigned i = 0; i < pageCount; ++i) release(pages[i]);
        return false;
    };
    for (unsigned i = 0; i < pageCount; ++i) {
        Page &p = pages[i];
        if (!p.packed) continue;
        p.data = static_cast<uint8_t *>(MmAllocateContiguousMemoryEx(
            allocation(p.packed), 0, 0x03ffafffu, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE));
        if (!p.data) return discard();
        used += allocation(p.packed);
    }
    // Read adjacent mip chains together, skipping aliases and unused gaps.
    for (unsigned i = 0; i < count;) {
        const unsigned id = ids[i++];
        const Texture &first = entries[id];
        const Page &p = pages[first.page];
        uint32_t end = first.offset + first.bytes;
        while (i < count) {
            const Texture &next = entries[ids[i]];
            if (next.page != first.page ||
                next.offset - first.offset != offsets[ids[i]] - offsets[id]) break;
            end = next.offset + next.bytes;
            ++i;
        }
        const uint32_t bytes = end - first.offset;
        if (std::fseek(file, p.offset + first.offset, SEEK_SET) ||
            std::fread(p.data + offsets[id], 1, bytes, file) != bytes) return discard();
    }
    __asm__ volatile("sfence" ::: "memory");
    return true;
}

bool Textures::surface(uint32_t id, Surface &out) const
{
    if (id >= numbered + named) return false;
    const auto &t = entries[id];
    const auto *data = pages[t.page].data;
    if (!data || offsets[id] >= pages[t.page].packed) return false;
    out.address = uint32_t(reinterpret_cast<uintptr_t>(data + offsets[id])) & 0x03ffffffu;
    out.format = 0x2au | (formats[t.format] << 8) | (uint32_t(t.levels) << 16) |
                 (uint32_t(__builtin_ctz(t.pitchWidth)) << 20) |
                 (uint32_t(__builtin_ctz(t.pitchHeight)) << 24);
    out.control = NV097_SET_TEXTURE_CONTROL0_ENABLE |
                  (((t.levels - 1u) << 14) & NV097_SET_TEXTURE_CONTROL0_MAX_LOD_CLAMP);
    out.width = t.width;
    out.height = t.height;
    out.pitchWidth = t.pitchWidth;
    out.pitchHeight = t.pitchHeight;
    out.levels = t.levels;
    out.flags = t.flags;
    return true;
}
}
