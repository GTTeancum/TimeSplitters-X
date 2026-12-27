#pragma once
#include "display.h"
#include <memory>

namespace tsx {
class Roster;
class Previews;
struct Hud;
struct Credits {
    uint32_t tune;
    struct Page { uint8_t first,count; uint16_t ticks; } pages[15];
    struct Line { uint8_t y,align,font,tint; char text[32]; } lines[106];
    bool load();
};
struct MapMaker;
struct Menu {
    const Textures *art;
    Hud *fonts;
    const MapMaker *maker=nullptr;
    Previews *previews=nullptr;
    unsigned character[4]{};
    uint32_t rosterIcons[2]{};
    uint32_t buttons[5]{};
    unsigned promptRows=0;
    struct Lineup {
        struct Entry { uint8_t id,team; } entries[14];
        unsigned count,mask;
        bool escort;
        void add(unsigned id,unsigned team) {
            if (id<80 && team<=4 && count<14) entries[count++]={uint8_t(id),uint8_t(mask ? team : 0)};
        }
    } lineup{};
    bool ready[4]{};
    float flash[4]{},slide[4]{};
    const Credits *credits=nullptr;
    unsigned creditTicks=0,rewardAge=0,rewardSweep=0;
    uint32_t tunnels[3]{};
    struct Layer {
        uint32_t texture;
        float start,end,fromX,fromY,toX,toY;
        float from[4],to[4];
    };
    uint32_t logo[5], background[2], loading[3];
    char notice[5][128];
    static bool boot(Commands &out,const Camera &camera,unsigned,void *context);
    Layer layers[20];
    struct Flare {
        char name[48];
        float offset,radius;
        uint32_t tint;
    } flares[5];
    uint32_t flareIds[5]{};
    unsigned ticks;
    bool title, opening=false, calibrating=false, loadingLevel=false;
    unsigned row, rows;
    char labels[10][48];
    enum Layout { List, GameType, Arcade, Story, Options, Sets } layout=List;
    struct Option { const char *name; char value[24]; bool enabled; };
    Option options[12]{}; // Ten mode fields plus weapon and bot selectors.
    struct SetPage {
        const char *preset, *help, *available[10], *chosen[10];
        struct Attribute { unsigned team,skill; bool enabled,allowed; } attributes[10];
        unsigned focus, column, candidate, slot, source;
        bool bots, custom, teams, above, below, pending;
    } sets{};
    bool challengeOpen=false, creditsOpen=false, fixedCharacter=false;
    unsigned players=0, modes=0, mapActions=0, difficulties=0;
    const char *brief=nullptr, *mapDescription=nullptr;
    const char *heading=nullptr;
    uint32_t arrows[2]{}, botIcons[7]{};
    int selector=-1;
    bool previous=false, next=false, cheatsOn=false;
    unsigned seats=0, available=0;
    struct ProfileList {
        const char *names[8]{};
        unsigned rows=0,disabled=0,focus=0,first=0,total=0;
    } signOns[4]{};
    unsigned zoomSeat=0,zoomTick=0;
    uint32_t edge=0;
    bool deleting=false;
    // The shutter and character labels use the same seat as the stage.
    GameWindow previewSeat(unsigned slot) const {
        return GameWindow::menu(slot,seats,false);
    }
    // Character menu rows at 0x237df4, 0x23b9bc and 0x23c58c use the split shift.
    int characterRow() const { return seats==1 ? 170 : seats==2 ? 300/2 : 150/2; }
    struct Panel {
        char lines[6][40];
        int highlight, key;
        enum PauseView : uint8_t { Other, Paused, Waiting, SetupTab, EndTab, ConfirmEnd } pauseView=Other;
        bool lower=false,challengeResult=false,tabHeading=false;
        unsigned team=0, promptRows=0;
        const char *briefing=nullptr;
    } panels[4];
    static bool paint(Commands &out, const Camera &camera, unsigned, void *context);
};
struct Hud {
    struct Glyph { uint8_t x,y,w,h; int8_t top,left,right,spacing; };
    struct Font { Glyph glyphs[96]; int8_t pairs[121]; };
    struct Status {
        float health = 1;
        unsigned damageTicks = 0, painPeak = 0;
    };
    Font fonts[5];
    struct Label {
        Float4 *vertices;
        ConstantPacket packet{};
        unsigned count, font;
        int width;
        bool layout(const Hud &hud,const Textures &textures,unsigned index,const char *text,
                    Float4 *storage,unsigned capacity,bool half);
    };
    template<unsigned N> struct Line : Label {
        Float4 storage[4*N];
        bool layout(const Hud &hud,const Textures &art,unsigned index,const char *text) {
            return Label::layout(hud,art,index,text,storage,N,index==2);
        }
    };
    struct Radar {
        static constexpr unsigned capacity=128;
        static_assert(capacity%Geometry::billboardCount==0);
        Geometry::BillboardBatch markers[capacity/Geometry::billboardCount];
        unsigned count;
        void add(float x,float y,uint32_t color)
        {
            const unsigned i=count++;
            markers[i/Geometry::billboardCount].put(i%Geometry::billboardCount,x,y,1,1,0,color);
        }
    };
    struct Plan {
        enum Kind { Rectangle, Text, Scanner };
        struct Element {
            Kind kind;
            float x,y,w,h;
            Label *line;
            uint32_t top,bottom,texture;
            float right,lower;
        };
        // Health, radar, four panels (time, score, rank, challenge),
        // both guns, sight, pause, bag and both message channels.
        Element elements[5+1+4*4+1+6+4+1+1+3];
        unsigned count;
        bool ok;
        void add(Element element);
        void rect(float x,float y,float w,float h,uint32_t top,uint32_t bottom,
                  uint32_t texture=Textures::None,float right=1,float lower=1);
        void label(Label &line,int x,int y,int align=1);
        void panel(int x,int y,int w,uint32_t rgb,Label &title,Label &number);
        void radar(float x,float y,float radius);
    };
    enum Format { Score, Clock, Rank, Quantity };
    struct Readout {
        Format format;
        unsigned font;
        int64_t value;
        Line<12> line;
    };
    struct Gameplay {
        struct Lamp {
            uint16_t room;
            uint8_t kind,directional;
            Point center,corners[4],normal;
            uint8_t red,green,blue,pad;
        };
        struct Glow { Lamp lamp; uint8_t previous[4]{},brightness=0; };
        std::unique_ptr<Glow[]> glows;
        unsigned glowCount=0,glowArt=0;
        Line<5> rank,score;
        Line<16> deadline;
        Line<48> messages[4][3];
        unsigned revision[4][2]{};
        Line<16> challenge,challengeTitle,timeTitle;
        Menu::Panel pause[4]{};
        int pauseX[4],pauseY[4];
        uint32_t arrows[2]{}, buttons[5]{};
        unsigned interfaceTicks=0;
        unsigned livePanels=0, visiblePanels=0;
        bool demo=false;
        Plan plans[4];
        Readout readouts[24];
        unsigned valid=0,used=0,players=0;
        Radar radar[4];
        Geometry::SpriteVertex fan[18],painStrip[38];
        struct PainPoint { float x,y; int u,v; } painRing[18];
        uint32_t painColor[4]{};
        ConstantPacket fanPacket{},sizePacket{};
    };
    std::unique_ptr<Gameplay> gameplay;
    unsigned compactLabels=0,scaledLabels=0;
    unsigned frames=0, radarSources=0, radarDots=0, sharedLabels=0, labelReplays=0;
    unsigned radarBatches=0, radarEdge=0, radarObjectives=0, radarCarriers=0;
    unsigned sightViews=0, bagViews=0, painViews=0;
    uint32_t blood=Textures::None;
    uint32_t bagTexture=Textures::None;
    unsigned readoutLayouts=0,sharedReadouts=0,retainedReadouts=0,plannedElements=0;
    bool ready=false;
    Status status[4]{};
    uint32_t atlas[5]{}, icons[15]{}, spot = Textures::None;
    unsigned views = 0, quads = 0, batches = 0, glyphs = 0, textWords = 0, materialCalls = 0;
    static constexpr unsigned buttonStart=23;
    static const char *const assets[buttonStart+5];
    bool open(const Textures &textures);
    bool openGameplay(const Textures &textures,const char *bag);
    unsigned glowViews=0,glowRolls=0,glowDips=0,glowOccluded=0,glowSeats[4]{};
    bool openGlows(unsigned level,const World &world,const MapMaker *map);
    bool drawGlows(Roster &r,Commands &out,const Camera &camera,unsigned slot);
    void prepare(Roster &roster);
    bool draw(Commands &out,const Camera &camera,unsigned slot,const World &world);
private:
    Label *readout(const Textures &art,Format format,unsigned font,int64_t value);
    bool prepareView(Roster &roster,unsigned slot);
};
}
