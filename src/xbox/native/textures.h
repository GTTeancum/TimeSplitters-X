#pragma once
#include "mesh.h"
#include <memory>

namespace tsx {
struct Texture {
    uint32_t offset, bytes;
    uint16_t width, height, pitchWidth, pitchHeight;
    uint8_t page, format, levels, flags;
};
static_assert(sizeof(Texture) == 20);

struct Surface {
    uint32_t address, format, control;
    uint16_t width, height, pitchWidth, pitchHeight;
    uint8_t levels, flags;
};

// The index remains resident. Pages are requested while assembling a level
// or menu and released only after the last frame using them has retired.
class Textures {
    struct Name { char text[48]; };
    struct Page {
        uint32_t offset, bytes;
        uint8_t *data;
        bool requested;
    };
    std::FILE *file = nullptr;
    std::unique_ptr<Texture[]> entries;
    std::unique_ptr<Name[]> names;
    std::unique_ptr<Page[]> pages;
    uint32_t numbered = 0, named = 0, pageCount = 0, used = 0;
    bool readIndex();
    void release(Page &p);
public:
    static constexpr uint32_t None = 0xffffffffu;
    Textures() = default;
    Textures(const Textures &) = delete;
    Textures &operator=(const Textures &) = delete;
    ~Textures();
    bool open();
    uint32_t find(const char *name) const;
    void beginSelection();
    bool select(uint32_t id);
    bool select(const Mesh &mesh);
    uint32_t requiredBytes() const;
    bool loadAfterFence(uint32_t budget);
    bool surface(uint32_t id, Surface &out) const;
    uint32_t residentBytes() const { return used; }
};
}
