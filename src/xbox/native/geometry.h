#pragma once
#include "mesh.h"

namespace tsx {
// Visibility and HUD layout use logical 640x480 coordinates. Convert only
// at the raster boundary so shared edges agree across every draw pass.
struct OutputMode {
    unsigned width=640, height=480;
    float x=1, y=1;
    int screenX=0;
    int shift() const { return screenX*int(width)/640; }
    int column(int n) const {
        const int x=(n+screenX)*int(width)/640;
        return x<0 ? 0 : x>int(width) ? int(width) : x;
    }
    int row(int n) const { return (n*int(height)+240)/480; }
};
inline OutputMode outputMode;
struct Float4 { float x,y,z,w; };
struct Matrix { Float4 rows[4]; };
struct ConstantPacket {
    uint32_t call, generation;
    uint16_t words;
    bool shared;
};
struct ColumnColors {
    ConstantPacket packet{};
    uint32_t bottom,top;
};
struct GlassGroup {
    ConstantPacket packet{};
    const Draw *draw=nullptr;
    uint32_t *slotCall=nullptr;
    uint32_t intactCall=0;
    GlassGroup *next=nullptr;
    uint32_t broken=0;
    unsigned missing=0, fading=0;
    uint8_t fade[32]{};
    bool change(unsigned slot,unsigned ticks) {
        const unsigned bit=1u<<slot;
        const bool hidden=ticks>=120;
        const unsigned alpha=ticks && !hidden ? ((120-ticks)*127+60)/120 : 0;
        if (bool(broken&bit)==hidden && fade[slot]==alpha) return false;
        if (broken&bit) { broken&=~bit; --missing; }
        if (hidden) { broken|=bit; ++missing; }
        if (fade[slot]) --fading;
        fade[slot]=uint8_t(alpha);
        if (alpha) ++fading;
        packet={};
        packet.shared=true;
        return true;
    }
};
struct ActorStream;
struct ActorPalette {
    Float4 columns[54];
    Matrix directions;
    ConstantPacket packet;
    ActorStream *passes=nullptr;
    float opacity=1;
    // Until the first frame is submitted, assume the actor can be seen.
    uint8_t visibleViews=15;
};
struct Joint {
    Matrix world;
    Matrix lightDirections;
};
struct RigidPose {
    Joint root;
    ConstantPacket packet;
};
struct View {
    Matrix projectionView;
    Float4 scale, bias;
};

// Reserve only between draws. A draw and its associated state changes
// must reach the hardware in the same committed span.
struct Commands {
    static constexpr unsigned blockWords=48*1024/4;
    uint32_t *cursor, *end;
    class Display *owner = nullptr;
    uint32_t generation = 0;
    const void *corners = nullptr;
    bool roomLighting = false;
    bool fits(unsigned words) const { return end - cursor >= words; }
    bool canReplay(const ConstantPacket &p,unsigned words) const {
        return owner && p.shared && p.call && p.generation==generation && p.words==words;
    }
    bool reserve(unsigned words);
};

struct Geometry {
    static constexpr unsigned billboardCount=16;
    struct BillboardBatch {
        Float4 world[billboardCount*2];
        void put(unsigned i,float x,float y,float z,float cosine,float sine,uint32_t rgb);
        static constexpr unsigned rowWords(unsigned n) { return 4*n+3*((n+7)/8); }
        static constexpr unsigned packetWords(unsigned count) {
            return rowWords(2*count)+rowWords(count)+6;
        }
        bool submit(Commands &out,unsigned count,ConstantPacket &packet,const Float4 *shapes) const;
    };
    static void *createCorners();
    static void releaseCorners(void *data);
    static bool beginBillboards(Commands &out,const View &view,ConstantPacket *code,bool explosions);
    static bool restoreWorld(Commands &out,ConstantPacket &packet);
    static bool particlePass(Commands &out,float zoom,bool smoke);
    struct SpriteVertex { float x,y,z; uint32_t color; float u,v,q; };
    static bool decal(Commands &out,const SpriteVertex *polygon,unsigned count,ConstantPacket &packet);
    static bool radarFan(Commands &out,const SpriteVertex *fan,ConstantPacket &packet,
                         float x,float y,float radius);
    static bool radarMarkers(Commands &out,ConstantPacket &sizes);
    static bool radarBatch(Commands &out,const BillboardBatch &batch,unsigned count);
    struct Streak {
        static constexpr unsigned samples=20;
        Float4 rows[2+samples],personal;
        ConstantPacket packet;
        bool submit(Commands &out,bool line,unsigned &wordsWritten,bool owner);
    };
    static bool gunSparks(Commands &out,const Float4 *rows,unsigned count,bool load);
    static bool beginStreaks(Commands &out,const View &view,float zoom);
    static bool streakStyle(Commands &out,unsigned style,ConstantPacket *program);
    static bool overlay(Commands &out,bool gameplay=false);
    static bool spriteStrip(Commands &out,const SpriteVertex *vertices,unsigned count);
    static bool sprites(Commands &out, const SpriteVertex *vertices, unsigned count);
    static constexpr unsigned textWords(unsigned count) {
        // Layout, one skipped subroutine with RETURN, five constant updates and calls.
        return 8+2+(5+16*count)+5*8;
    }
    enum TextInk { HudInk, MenuInk, DisabledInk };
    static bool outlined(Commands &out,const Float4 *vertices,unsigned count,int x,int y,
                         ConstantPacket &packet,bool switchLayout,TextInk ink);
    static void spriteLayout(Commands &out,Shader shader=Shader::Room);
    static constexpr unsigned layoutWords=19;
    static constexpr unsigned columnWords=layoutWords+5+7*48;
    static bool column(Commands &out,const Mesh &mesh,const Draw &d,ColumnColors &colors);
    static bool install(Commands &out,bool variableLight);
    static bool linkDraws(Mesh &mesh);
    // A program selection (2 words) and the complete vertex format (17).
    static constexpr unsigned linkedPrefix(const Draw &previous,const Draw &next) {
        return previous.vertexOffset==next.vertexOffset ? Draw::prefixWords-2 : layoutWords;
    }
    static bool linkNext(Mesh &mesh,const Draw &previous,Draw &next,
                         const uint32_t *material,unsigned words);
    static bool roomIntensity(Commands &out,unsigned value);
    static bool setView(Commands &out, const View &view);
    static constexpr unsigned actorWords = 54*4 + 7*3 + 2*19;
    static bool setActor(Commands &out,ActorPalette &actor,const Matrix &colors);
    static constexpr unsigned modelWords(bool lit) { return lit ? 57u : 19u; }
    static bool setModel(Commands &out,const Joint &joint,const Matrix *lightColors,
                         ConstantPacket *packet);
    static constexpr unsigned movingLightWords=15+7;
    static constexpr unsigned sceneryWords(bool lit) {
        return lit ? movingLightWords+19+7+11+7 : 19;
    }
    static bool compileScenery(Commands &out,const Joint &root,const Matrix *colors);
    static bool setScenery(Commands &out,uint32_t call,const Joint &root,
                           const Matrix *moving,ConstantPacket *packet);
    // The caller binds material, viewport and clip state in scene order.
    static uint32_t drawCall(const Mesh &mesh,const Draw &draw) {
        return (uint32_t(reinterpret_cast<uintptr_t>(mesh.packet(draw)))&0x03ffffffu)|2u;
    }
    static unsigned glassWords(const Draw &d,const GlassGroup &group) {
        const unsigned visible=d.vertexCount/4-group.missing;
        return group.fading ? layoutWords+5+28*visible : Draw::prefixWords+3+3*visible;
    }
    static bool glass(Commands &out,const Mesh &mesh,const Draw &draw,GlassGroup &group);
};
}
