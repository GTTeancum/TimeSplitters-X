#include "roster.h"
#include "preview.h"
#include "mapmaker.h"
#include "map_routes.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <xmmintrin.h>

namespace tsx {
namespace {
constexpr uint32_t palette[]={0x107f10,0x7f1010,0x203f7f,0x7f7f00,0x107f10};
uint32_t playerColor(const Participant &p)
{
    return p.hudColor ? p.hudColor&0xffffff : palette[p.team<=4 ? p.team : 0];
}
}
const char *const Hud::assets[Hud::buttonStart+5] = {
    "textures/misc/font09.qpm", "textures/misc/font07.qpm",
    "textures/misc/newsfont.qpm", "textures/misc/squarefont.qpm",
    "textures/misc/radarspot.qpm", nullptr,
    "textures/misc/ammo_small.qpm", "textures/misc/ammo_big.qpm",
    "textures/misc/ammo_shell.qpm", "textures/misc/ammo_plasma.qpm",
    "textures/misc/ammo_rocket.qpm", "textures/misc/ammo_granade.qpm",
    nullptr, nullptr, nullptr, "textures/misc/ammo_brick.qpm",
    "textures/misc/ammo_remote.qpm", "textures/misc/ammo_timed.qpm",
    "textures/misc/ammo_prox.qpm", "textures/misc/ammo_tnt.qpm",
    "textures/misc/blood.qpm",
    "textures/misc/mm_cursor21.qpm", "textures/misc/mm_cursor22.qpm",
    // Same order as xboxglyphs.py (B, A, Y, X, White).
    "textures/misc/mm_button01.qpm", "textures/misc/mm_button02.qpm",
    "textures/misc/mm_button03.qpm", "textures/misc/mm_button04.qpm",
    "textures/misc/mm_cursor13.qpm"
};

bool Hud::open(const Textures &textures)
{
    static_assert(sizeof(Font)==889);
    auto file = std::fopen("D:\\levels\\hud.xhf","rb");
    if (!file) return false;
    char magic[4];
    bool valid = std::fread(magic,4,1,file)==1 && !std::memcmp(magic,"XHF2",4) &&
                 std::fread(fonts,sizeof fonts,1,file)==1;
    std::fclose(file);
    if (!valid) return false;
    views = quads = batches = glyphs = textWords = materialCalls = 0;
    for (unsigned i=0;i<5;++i) {
        if (i<4) status[i] = {};
        atlas[i] = textures.find(i==4 ? "textures/misc/itckabelfont.qpm" : assets[i]);
        if (atlas[i]==Textures::None) return false;
        for (const auto &g : fonts[i].glyphs)
            if (g.left<0 || g.left>10 || g.right<0 || g.right>10) return false;
    }
    spot = textures.find(assets[4]);
    for (unsigned i=0;i<15;++i)
        icons[i] = assets[i+5] ? textures.find(assets[i+5]) : Textures::None;
    compactLabels=scaledLabels=0;
    frames=radarSources=radarDots=sharedLabels=labelReplays=0;
    radarBatches=radarEdge=radarObjectives=radarCarriers=0;
    readoutLayouts=sharedReadouts=retainedReadouts=plannedElements=0;
    ready=false;
    gameplay.reset();
    return spot!=Textures::None;
}

bool Hud::openGameplay(const Textures &textures,const char *bag)
{
    // The menu opens its font directory before loading any texture pages.
    // Only gameplay has all four atlas surfaces resident at this point.
    if (!open(textures)) return false;
    painViews=bagViews=0;
    blood=textures.find(assets[20]);
    if (blood==Textures::None) return false;
    bagTexture=bag ? textures.find(bag) : Textures::None;
    if (bag && bagTexture==Textures::None) return false;
    gameplay.reset(new (std::nothrow) Gameplay);
    if (!gameplay) return false;
    auto &g=*gameplay;
    for (unsigned i=0;i<5;++i) {
        g.buttons[i]=textures.find(assets[buttonStart+i]);
        if (g.buttons[i]==Textures::None) return false;
    }
    for (unsigned i=0;i<2;++i) {
        g.arrows[i]=textures.find(assets[21+i]);
        if (g.arrows[i]==Textures::None) return false;
    }
    for (unsigned i=0;i<18;++i) {
        const float angle=((i*2048+9)/18)*(6.28318530718f/2048);
        g.painRing[i]={std::cos(angle),std::sin(angle),0,0};
    }
    g.fan[0]={0,0,1,0x7f006400,0,0,1};
    for (unsigned i=0;i<=16;++i) {
        const float angle=i*0.392699082f;
        g.fan[i+1]={std::cos(angle),.5f*std::sin(angle),1,0x00006400,0,0,1};
    }
    return g.rank.layout(*this,textures,2,"RANK") &&
        g.score.layout(*this,textures,2,"SCORE");
}

bool Hud::Label::layout(const Hud &hud,const Textures &art,unsigned index,const char *s,
                        Float4 *storage,unsigned capacity,bool half)
{
    vertices=storage;
    Surface a{};
    if (!art.surface(hud.atlas[index],a)) return false;
    const float du=1.f/a.pitchWidth,dv=1.f/a.pitchHeight;
    const auto &f=hud.fonts[index];
    packet={};
    count=0;
    font=index;
    width=0;
    for (unsigned n=0;n<64 && s[n];++n) {
        if (s[n]<32 || s[n]>126) return false;
        const auto &g=f.glyphs[s[n]-32];
        const int k=s[n+1]>=32 && s[n+1]<=126 ? f.pairs[g.right*11+f.glyphs[s[n+1]-32].left] : 0;
        // Space has metrics but no ink. Filtering its one-row placeholder
        // samples adjacent atlas pixels along the baseline at full size.
        if (s[n]!=' ' && (g.w>>half) && (g.h>>half)) {
            if (count==capacity) return false;
            const float x=float(width),y=float(g.top>>half);
            const float right=x+(g.w>>half),bottom=y+(g.h>>half);
            const float u=g.x*du,v=g.y*dv,u1=(g.x+g.w)*du,v1=(g.y+g.h)*dv;
            auto *p=vertices+4*count++;
            p[0]={x,y,u,v}; p[1]={right,y,u1,v};
            p[2]={right,bottom,u1,v1}; p[3]={x,bottom,u,v1};
        }
        width+=(g.w+g.spacing+k)>>half;
    }
    return true;
}

Hud::Label *Hud::readout(const Textures &art,Format format,unsigned font,int64_t value)
{
    auto &g=*gameplay;
    // Plans reference these slots directly. Pin each selected slot until
    // every view has finished and retain unchanged geometry across frames.
    for (unsigned bits=g.valid;bits;bits&=bits-1) {
        const unsigned i=__builtin_ctz(bits);
        auto &entry=g.readouts[i];
        if (entry.format==format && entry.font==font && entry.value==value) {
            if (g.used&(1u<<i)) ++sharedReadouts;
            else ++retainedReadouts;
            g.used|=1u<<i;
            return &entry.line;
        }
    }
    // During staggered changes each gun can have a separate reserve.
    // Four counts, one score and one rank per player.
    constexpr unsigned slots=sizeof(g.readouts)/sizeof(g.readouts[0]);
    static_assert(slots>=4*6 && slots<32);
    constexpr unsigned mask=(1u<<slots)-1;
    const unsigned vacant=mask&~g.valid;
    const unsigned available=vacant ? vacant : mask&~g.used;
    if (!available) return nullptr;
    const unsigned slot=__builtin_ctz(available);
    auto &entry=g.readouts[slot];
    g.valid&=~(1u<<slot);
    entry.format=format;
    entry.font=font;
    entry.value=value;
    char buf[16];
    switch (format) {
    case Score: std::snprintf(buf,sizeof buf,"%d",int(value)); break;
    case Clock: std::snprintf(buf,sizeof buf,"%d:%02d",int(value)/3600,int(value)/60%60); break;
    case Quantity: std::snprintf(buf,sizeof buf,"%u",unsigned(value)); break;
    case Rank: {
        const unsigned rank=unsigned(value),digit=rank%10;
        const char *suffix=rank%100>=11 && rank%100<=13 ? "th" :
                           digit==1 ? "st" : digit==2 ? "nd" : digit==3 ? "rd" : "th";
        std::snprintf(buf,sizeof buf,"%u%s",rank,suffix);
        break;
    }
    }
    ++readoutLayouts;
    if (!entry.line.layout(*this,art,font,buf)) return nullptr;
    g.valid|=1u<<slot;
    g.used|=1u<<slot;
    return &entry.line;
}

// A reconnect acknowledgement can resume the session after begin() has
// already scheduled a stationary frame. Only a global pause covers all seats.
static constexpr unsigned panelSeats(bool paused,bool playing,unsigned count,unsigned personal)
{
    return paused ? (1u<<count)-1 : playing ? personal : 0;
}
static_assert([] {
    for (unsigned count=1;count<=4;++count) {
        const auto all=(1u<<count)-1;
        for (unsigned mask=0;mask<=all;++mask) {
            if (panelSeats(true,true,count,mask)!=all || panelSeats(true,false,count,mask)!=all ||
                panelSeats(false,true,count,mask)!=mask || panelSeats(false,false,count,mask)) return false;
        }
    }
    return true;
}());

void Hud::prepare(Roster &r)
{
    ready=false;
    if (!gameplay || !r.local || r.local>4 || r.count>BodyPool::capacity) return;
    auto &radar=gameplay->radar;
    auto &game=r.session.game();
    const auto &art=game.environment().art();
    gameplay->used=0;
    gameplay->players=r.local;
    gameplay->interfaceTicks+=r.time.interfaceTicks;
    // A lost Story player can read their own statistics while the
    // survivor continues. A global pause or the final results cover all views.
    gameplay->visiblePanels=panelSeats(r.session.isPaused(),
        r.objective.outcome==ObjectiveState::Playing,r.local,gameplay->livePanels);
    gameplay->demo=r.session.demo();
    static_assert(BodyPool::capacity+20<=Radar::capacity);
    if (r.scenario) {
        char buf[32];
        const auto &c=*r.scenario;
        const char *heading=r.challengeCounter(buf);
        if (heading && (!gameplay->challengeTitle.layout(*this,art,2,heading) ||
                        !gameplay->challenge.layout(*this,art,3,buf))) return;
        if (r.objective.deadline) {
            // The condition expires one tick past its target.
            const unsigned seconds=(r.standings.remainingTicks+58)/60;
            std::snprintf(buf,sizeof buf,"%02u:%02u",seconds/60%60,seconds%60);
            if (!gameplay->timeTitle.layout(*this,art,2,"TIME LEFT") ||
                !gameplay->deadline.layout(*this,art,3,buf)) return;
        }
    }
    // hudTick advances a single phase for all local views. Build only
    // the moving UV offsets once, and only while a damage ring is visible.
    bool pain=false;
    for (unsigned v=0;v<r.local;++v) {
        const auto &a=r.actors[v];
        const unsigned ticks=a.active ? a.painTicks : 600;
        const unsigned alpha=160*std::min(300u,ticks)/300;
        gameplay->painColor[v]=alpha ? (alpha<<24)|(ticks==600 ? 0x3f1414 : 0x7f140a) : 0;
        pain|=alpha!=0;
    }
    if (pain) {
        const unsigned phase=r.time.level%600;
        for (unsigned i=0;i<18;++i) {
            auto &p=gameplay->painRing[i];
            const unsigned sample=((phase*3+100*i)*2048+900)/1800;
            const float angle=(sample&2047)*(6.28318530718f/2048);
            p.u=int(64*std::cos(angle)+16*p.y);
            p.v=int(64*std::sin(angle)+16*p.x);
        }
    }
    for (unsigned v=0;v<r.local;++v)
        if (!prepareView(r,v)) return;
    ++frames;
    ready=true;
    if (!(r.rules.flags&2)) return;
    // The original draws the local marker before the roster and objectives.
    // The fan and marker sizes live through all views of this display.
    gameplay->fanPacket=gameplay->sizePacket={};
    float x[4]{},z[4]{},c[4]{},s[4]{};
    unsigned live=0;
    for (unsigned v=0;v<r.local;++v) {
        radar[v].count=0;
        if (!r.actors[v].active || (gameplay->visiblePanels&(1u<<v))) continue;
        live|=1u<<v;
        radar[v].add(0,0,0x7f7f7f);
        const auto &view=r.session.game().local().views[v];
        const float yaw=(view.yaw+view.yawOffset)*0.01745329252f;
        x[v]=view.feet.x;
        z[v]=view.feet.z;
        c[v]=std::cos(yaw);
        s[v]=std::sin(yaw);
    }
    const auto ox=_mm_loadu_ps(x),oz=_mm_loadu_ps(z),cs=_mm_loadu_ps(c),sn=_mm_loadu_ps(s);
    if (!live) return;
    // World range is 50 in every layout. Pixel radius is applied only
    // in the shader. Positive world X is left at zero heading.
    const auto range=_mm_set1_ps(50.f);
    const auto limit=_mm_mul_ps(range,range);
    auto project=[&](Point p,unsigned lanes,uint32_t color,bool objective) {
        const auto dx=_mm_sub_ps(_mm_set1_ps(p.x),ox);
        const auto dz=_mm_sub_ps(_mm_set1_ps(p.z),oz);
        const auto d2=_mm_add_ps(_mm_mul_ps(dx,dx),_mm_mul_ps(dz,dz));
        const unsigned edge=unsigned(_mm_movemask_ps(_mm_cmpge_ps(d2,limit)));
        const auto scale=_mm_div_ps(_mm_set1_ps(-1),_mm_sqrt_ps(_mm_max_ps(limit,d2)));
        float u[4],v[4];
        _mm_storeu_ps(u,_mm_mul_ps(_mm_sub_ps(_mm_mul_ps(dx,cs),_mm_mul_ps(dz,sn)),scale));
        _mm_storeu_ps(v,_mm_mul_ps(_mm_add_ps(_mm_mul_ps(dx,sn),_mm_mul_ps(dz,cs)),scale));
        while (lanes) {
            const unsigned j=__builtin_ctz(lanes);
            lanes&=lanes-1;
            const bool outside=(edge&(1u<<j))!=0;
            radar[j].add(u[j],v[j]*.5f,outside ? 0x505050 : color);
            radarEdge+=outside;
            radarObjectives+=objective;
            ++radarDots;
        }
    };
    for (unsigned i=0;i<r.count;++i) {
        const auto &a=r.actors[i];
        const unsigned lanes=i<r.local ? live&~(1u<<i) : live;
        if (!a.active || !lanes) continue;
        ++radarSources;
        project(a.feet,lanes,(r.rules.flags&1) ? playerColor(a.settings) : 0x7f1010,false);
    }
    if (r.time.level&16) {
        // Attached bags remain active radar objectives even for their owner.
        if (r.rules.mode==1 || r.rules.mode==5) {
            for (unsigned i=0;i<r.count;++i) {
                if (!r.actors[i].active || r.equipment(i).bag>=game.itemCount()) continue;
                project(r.actors[i].feet,live,0x7f7f7f,true);
                ++radarCarriers;
            }
        }
        for (unsigned i=0;i<game.radarBagCount();++i) {
            const auto id=game.radarBag(i);
            if (game.available(id)) project(game.itemPosition(id),live,0x7f7f7f,true);
        }
        if (r.rules.mode==4 && r.objective.escort<r.count && r.actors[r.objective.escort].active)
            project(r.actors[r.objective.escort].feet,live,0x7f7f7f,true);
    }
}

namespace {
// Authored menu literals are RRGGBBAA. Sprite diffuse colors are AARRGGBB.
constexpr uint32_t menuColor(uint32_t rgba) { return (rgba>>8)|(rgba<<24); }
static_assert(menuColor(0x12345678u)==0x78123456u);
static_assert(menuColor(0x1515256fu)==0x6f151525u);
static_assert(menuColor(0x1f1f2f5fu)==0x5f1f1f2fu);
constexpr uint32_t plain = Textures::None, white = 0x80808080;
using Vertex = Geometry::SpriteVertex;
struct Canvas {
    Commands &out;
    const Textures &art;
    Hud &hud;
    Clip clip;
    const MaterialBank *materials=nullptr;
    ResidentState resident{};
    MaterialState state{};
    Vertex vertices[4*8];
    unsigned count = 0;
    uint32_t current = plain;
    bool ok = true;
    bool textLayout = false;
    bool repeat=false;
    Blend blend=Blend::Alpha;

    bool bind(unsigned words)
    {
        if (materials)
            return out.reserve(ResidentState::maxWords+words) &&
                resident.bind(out,*materials,materials->overlay(current),
                              materials->raster[MaterialBank::Overlay],clip,hud.materialCalls);
        // The title menu owns its textures independently of level residency.
        Draw d{};
        d.texture = current;
        d.material[0] = d.material[1] = repeat ? 0 : 1;
        Pass pass{};
        pass.blend = blend;
        pass.depthTest = pass.depthWrite = false;
        return out.reserve(128+words) && state.bind(out,art,d,pass,clip);
    }
    void flush()
    {
        if (!ok || !count) return;
        ok = bind(5+28*count+(textLayout ? Geometry::layoutWords : 0));
        if (ok && textLayout) Geometry::spriteLayout(out);
        textLayout=false;
        ok = ok && Geometry::sprites(out,vertices,count);
        if (ok) { hud.quads += count; ++hud.batches; }
        count = 0;
    }
    void push(uint32_t texture, Vertex a, Vertex b, Vertex c, Vertex d)
    {
        if (texture!=current || count==8) flush();
        if (!ok) return;
        current = texture;
        Vertex *p = vertices+4*count++;
        p[0]=a; p[1]=b; p[2]=c; p[3]=d;
    }
    void rect(float x,float y,float w,float h,uint32_t top,uint32_t bottom,
              uint32_t id=plain,float u=0,float v=0,float right=1,float lower=1)
    {
        if (w<=0 || h<=0) return;
        push(id,{x,y,1,top,u,v,1},{x+w,y,1,top,right,v,1},
                {x+w,y+h,1,bottom,right,lower,1},{x,y+h,1,bottom,u,lower,1});
    }
    // textOutline on the 640 x 224 front-end canvas.
    void menuOutline(const Hud::Label &line,int x,int y,unsigned rgba,unsigned outline=0x5080u)
    {
        constexpr int offsets[][2]={{-2,0},{0,-1},{2,0},{0,1},{0,0}};
        for (const auto &d:offsets) {
            if (!outline && (d[0] || d[1])) continue;
            const uint32_t tint=menuColor(d[0] || d[1] ? outline : rgba);
            for (unsigned i=0;i<line.count;++i) {
                const auto *v=line.vertices+4*i;
                rect(x+d[0]+v[0].x,y+d[1]+v[0].y,v[2].x-v[0].x,v[2].y-v[0].y,
                       tint,tint,hud.atlas[line.font],v[0].z,v[0].w,v[2].z,v[2].w);
            }
        }
    }
    enum Ink : unsigned { Normal=0, Disabled=1, Heading=0x40787880u, Record=0x407f7f80u };
    void text(unsigned index,const char *s,int x,int y,int align,unsigned ink=Normal)
    {
        Hud::Line<64> line;
        if (!line.layout(hud,art,index,s)) { ok=false; return; }
        label(line,x,y,align,false,ink);
    }
    template<unsigned Capacity=40>
    void panelText(unsigned font,const char *s,int x,int y,int limit,int align=1,unsigned ink=Normal)
    {
        // Kerning and the last glyph's advance can leave ink beyond the
        // logical width. Only resize this draw's private vertices.
        Hud::Line<Capacity> line;
        auto measure=[&](unsigned index) {
            if (!line.layout(hud,art,index,s)) { ok=false; return; }
            for (unsigned i=0;i<line.count;++i)
                line.width=std::max(line.width,int(line.vertices[4*i+1].x));
        };
        measure(font);
        if (!ok) return;
        if (!font && line.width>limit) {
            measure(1);
            if (!ok) return;
            ++hud.compactLabels;
        }
        if (line.width>limit) {
            const float scale=float(limit)/line.width;
            for (unsigned i=0;i<4*line.count;++i) line.vertices[i].x*=scale;
            line.width=limit;
            ++hud.scaledLabels;
        }
        label(line,x,y,align,false,ink);
    }
    void label(Hud::Label &line,int x,int y,int align=1,bool shared=true,unsigned ink=Normal)
    {
        x-=(line.width-1)*align/2;
        if (ink>Disabled) {
            menuOutline(line,x,y,ink);
            return;
        }
        flush();
        if (!ok || !line.count) return;
        if (shared) ++hud.sharedLabels;
        current=hud.atlas[line.font];
        if (!bind(Geometry::textWords(line.count))) { ok=false; return; }
        const auto *start=out.cursor;
        if (out.canReplay(line.packet,5+16*line.count)) ++hud.labelReplays;
        ok=Geometry::outlined(out,line.vertices,line.count,x,y,line.packet,!textLayout,
                              materials ? Geometry::HudInk :
                              ink==Disabled ? Geometry::DisabledInk : Geometry::MenuInk);
        if (!ok) return;
        textLayout=true;
        hud.quads+=5*line.count;
        hud.batches+=5;
        hud.glyphs+=line.count;
        hud.textWords+=unsigned(out.cursor-start);
    }
    // Original textPrint advances inline images independently of the font.
    // Only authored prompts opt in. Player names and map text stay literal.
    void prompt(const Menu &m,unsigned font,const char *s,int center,int y,
                int limit=608,unsigned ink=Normal)
    {
        prompt(m.buttons,font,s,center,y,limit,ink,font==2);
    }
    void prompt(const uint32_t (&buttons)[5],unsigned font,const char *s,int center,int y,
                int limit,unsigned ink,bool half=false)
    {
        struct Icon { unsigned id; int x; } icons[8];
        unsigned used=0;
        Hud::Line<64> line{};
        line.vertices=line.storage;
        line.font=font;
        const int size=half ? 12 : 24;
        auto append=[&](const char *start,unsigned length) {
            if (!length) return true;
            char text[65]{};
            if (length>64) return false;
            std::memcpy(text,start,length);
            Hud::Label run{};
            if (!run.layout(hud,art,font,text,line.storage+4*line.count,64-line.count,half)) return false;
            for (unsigned i=0;i<4*run.count;++i) run.vertices[i].x+=line.width;
            line.count+=run.count;
            line.width+=run.width;
            return true;
        };
        const char *start=s;
        for (const char *p=s;*p;) {
            if (p!=s && p[-1]!=' ') { ++p; continue; }
            unsigned id=5,bytes=1;
            if (*p=='B') id=0;
            else if (*p=='A') id=1;
            else if (*p=='Y') id=2;
            else if (*p=='X') id=3;
            else if (!std::strncmp(p,"White",5)) { id=4; bytes=5; }
            if (id==5 || (p[bytes] && p[bytes]!=' ')) { ++p; continue; }
            if (used==8 || !append(start,p-start)) { ok=false; return; }
            icons[used++]={id,line.width};
            line.width+=size;
            p+=bytes;
            start=p;
        }
        if (!append(start,std::strlen(start))) { ok=false; return; }
        const float scale=line.width>limit ? float(limit)/line.width : 1.f;
        const int left=center-std::min(limit,line.width)/2;
        for (unsigned i=0;i<used;++i) {
            const auto &icon=icons[i];
            const bool small=icon.id==4;
            const float h=small ? size*.3f : size*.5f;
            const float top=y+(half ? 3.f : font==1 ? 5.5f : 8.f)-h*.5f;
            rect(left+scale*icon.x,top,size*scale,h,white,white,buttons[icon.id],
                 0,0,small ? 31.f/32 : 24.f/32,small ? 17.f/32 : 24.f/32);
        }
        for (unsigned i=0;i<4*line.count;++i) line.vertices[i].x*=scale;
        if (line.count) label(line,left,y,0,false,ink);
    }
    void radar(float x,float y,float radius,const Hud::Radar &dots)
    {
        flush();
        if (!ok) return;
        auto &g=*hud.gameplay;
        current=plain;
        ok=bind(0) && Geometry::radarFan(out,g.fan,g.fanPacket,x,y,radius);
        current=hud.spot;
        ok=ok && bind(0) && Geometry::radarMarkers(out,g.sizePacket);
        if (!ok) return;
        ++hud.batches;
        constexpr unsigned n=Geometry::billboardCount;
        for (unsigned i=0;i<dots.count;i+=n) {
            const unsigned size=std::min(n,dots.count-i);
            if (!Geometry::radarBatch(out,dots.markers[i/n],size)) { ok=false; return; }
            ++hud.radarBatches;
            ++hud.batches;
            hud.quads+=size;
        }
        ok=Geometry::overlay(out,true);
    }
};
}

bool Menu::boot(Commands &out,const Camera &camera,unsigned,void *context)
{
    auto &m=*static_cast<Menu *>(context);
    Canvas b{out,*m.art,*m.fonts,camera.viewport};
    for (unsigned i=0;i<3;++i) {
        Surface s{};
        if (!m.art->surface(m.loading[i],s) || s.width!=512 || s.height!=(i==2 ? 64 : 128))
            return false;
        b.rect(64,10+64*i,512,s.height/2,white,white,m.loading[i],0,0,
               float(s.width)/s.pitchWidth,float(s.height)/s.pitchHeight);
    }
    // loadingGfx selects half-size font 1. Draw plain glyphs directly,
    // since the legal lines exceed the capacity of outlined HUD labels.
    const auto &font=m.fonts->fonts[1];
    const auto atlas=m.fonts->atlas[1];
    Surface s{};
    if (!m.art->surface(atlas,s)) return false;
    const float du=1.f/s.pitchWidth,dv=1.f/s.pitchHeight;
    const auto advance=[&](const char *p) {
        const auto &g=font.glyphs[*p-32];
        const int k=p[1] ? font.pairs[g.right*11+font.glyphs[p[1]-32].left] : 0;
        return (g.w+g.spacing+k)>>1;
    };
    int width=0;
    for (const auto &line:m.notice) {
        int w=0;
        for (const char *p=line;*p;++p) w+=advance(p);
        width=std::max(width,w);
    }
    int y=224-10-6*5;
    for (const auto &line:m.notice) {
        int x=320-width/2;
        for (const char *p=line;*p;++p) {
            const auto &g=font.glyphs[*p-32];
            if (*p!=' ') b.rect(x,y+(g.top>>1),g.w>>1,g.h>>1,white,white,atlas,
                   g.x*du,g.y*dv,(g.x+g.w)*du,(g.y+g.h)*dv);
            x+=advance(p);
        }
        y+=6;
    }
    b.flush();
    return b.ok;
}

bool Credits::load()
{
    static_assert(sizeof(Page)==4 && sizeof(Line)==36);
    auto f=std::fopen("D:\\levels\\credits.xcr","rb");
    if (!f) return false;
    char header[4];
    bool ok=std::fread(header,4,1,f)==1 && !std::memcmp(header,"XCR1",4) &&
            std::fread(&tune,4,1,f)==1 && tune>=1001 && tune<=1027 &&
            std::fread(pages,sizeof pages,1,f)==1 && std::fread(lines,sizeof lines,1,f)==1 &&
            std::fgetc(f)==EOF;
    std::fclose(f);
    if (!ok) return false;
    unsigned start=0;
    for (auto &p:pages) {
        if (p.first!=start || p.ticks<480 || p.ticks>780) return false;
        start+=p.count;
    }
    for (auto &l:lines) {
        if (l.y>224 || l.align>2 || (l.font!=2 && l.font!=4) ||
            l.tint>1 || !l.text[0] || l.text[31]) return false;
        for (unsigned char ch:l.text) if (ch && (ch<32 || ch>126)) return false;
    }
    return start==106;
}

static float creditWave(float t,float hold)
{
    // creditsCalcTextWave uses a damped entrance followed by a quarter sine exit.
    constexpr float at[]={-2,.5f,1,1.2f,1.5f,10};
    constexpr float scale[]={1000,-150,15,-5,0};
    if (t<0) return 700;
    if (t>=4+hold) {
        float exit=t-4-hold;
        return exit>=1 ? -700 : -1200*std::sin(exit*1.57079633f);
    }
    for (unsigned i=0;i<5;++i) if (t<at[i+1])
        return scale[i]*std::sin(3.14159265f*(t-at[i])/(at[i+1]-at[i]));
    return 0;
}

static bool paintCredits(Canvas &b,const Menu &m)
{
    // A moving tube projected into the menu's 640 by 224 coordinate space.
    const float seconds=m.creditTicks/60.f;
    b.repeat=true;
    Vertex ring[2][13];
    float dx[13],dy[13];
    for (unsigned j=0;j<=12;++j) {
        float angle=(j%12)*.523598776f+seconds*.21f;
        dx[j]=std::cos(angle);
        dy[j]=.5f*std::sin(angle);
    }
    const unsigned segment=m.creditTicks/10;
    const float phase=(m.creditTicks%10)*.1f;
    for (int i=48;i>=0;--i) {
        float z=i+2-phase,r=1160/z;
        float x=320+64*std::sin(.14f*z+seconds);
        float y=112+24*std::cos(.19f*z+seconds*.7f);
        uint32_t color=0x80000000u+unsigned(48-i)*0x010101u;
        auto &row=ring[i&1];
        auto &next=ring[(i+1)&1];
        for (unsigned j=0;j<=12;++j) {
            row[j]={x+r*dx[j],y+r*dy[j],1,color,j/4.f,((segment%8)+i)/8.f,1};
            if (i<48 && j) b.push(m.tunnels[((segment+i)/8)%3],row[j-1],row[j],next[j],next[j-1]);
        }
    }
    b.flush();
    b.repeat=false;
    unsigned cycle=0;
    for (const auto &p:m.credits->pages) cycle+=p.ticks;
    unsigned time=m.creditTicks%cycle;
    for (const auto &p:m.credits->pages) {
        if (time>=p.ticks) { time-=p.ticks; continue; }
        for (unsigned i=p.first;i<p.first+p.count;++i) {
            const auto &l=m.credits->lines[i];
            const auto &font=b.hud.fonts[l.font];
            const unsigned atlas=b.hud.atlas[l.font];
            Surface a{};
            if (!b.art.surface(atlas,a)) return false;
            const float du=1.f/a.pitchWidth,dv=1.f/a.pitchHeight;
            const uint32_t color=l.tint ? menuColor(0x40648080u) : white;
            int width=0,offset[32];
            for (unsigned k=0;l.text[k];++k) {
                const auto &g=font.glyphs[l.text[k]-32];
                offset[k]=width;
                width+=g.w+g.spacing;
                if (l.text[k+1]) width+=font.pairs[g.right*11+font.glyphs[l.text[k+1]-32].left];
            }
            int left=l.align==0 ? 64 : l.align==1 ? 320-width/2 : 580-width;
            float y=l.y+(l.font==4 ? 6 : 10);
            left+=int(std::round(creditWave(time/60.f-y/112.f,p.ticks/60.f-8)));
            for (unsigned k=0;l.text[k];++k) {
                const auto &g=font.glyphs[l.text[k]-32];
                if (l.text[k]==' ') continue;
                b.rect(left+offset[k],l.y+g.top,g.w,g.h,color,color,atlas,
                       g.x*du,g.y*dv,(g.x+g.w)*du,(g.y+g.h)*dv);
            }
        }
        break;
    }
    b.flush();
    return b.ok;
}

// guiLoadingGfx composites over the outgoing page. Its outline uses
// two horizontal pixels for each vertical pixel on the 640 x 224 canvas.
static bool paintLoading(Canvas &b)
{
    Hud::Line<7> line;
    if (!line.layout(b.hud,b.art,4,"LOADING") || line.count!=7) return false;
    int height=0;
    for (unsigned i=0;i<line.count;++i)
        height=std::max(height,int(line.vertices[4*i+2].y));
    const int x=(640-(line.width-1))/2,y=(224-height)/2;
    b.rect(0,0,640,224,menuColor(0x2850u),menuColor(0x2850u));
    b.menuOutline(line,x,y,Canvas::Heading);
    b.flush();
    return b.ok;
}

static int rewardOffset(int age)
{
    if (age>=60 && age<180) return 0;
    const int elapsed=age<60 ? std::max(0,age) : age-180;
    const int index=(elapsed*512+30)/60+(age>=180 ? 512 : 0);
    const float wave=std::sin(index*(6.28318530718f/2048));
    return int((age<60 ? 640 : -640)*(1-wave));
}

static bool paintReward(Canvas &b,const Menu &m)
{
    // The narrow moving band is the only part with a nonzero red
    // component. Sample the two original top halves at pixel boundaries.
    const int center=int(m.rewardSweep)*3-64;
    b.blend=Blend::Add;
    for (int x=std::max(0,center-34);x<=std::min(511,center+34);++x) {
        const float t=1-std::abs(x-center)/35.f;
        const unsigned red=unsigned(80*t*t*t*t);
        if (!red) continue;
        const unsigned texture=m.logo[3+x/256];
        Surface s{};
        if (!m.art->surface(texture,s)) return false;
        const float du=1.f/s.pitchWidth;
        const uint32_t color=0x80000000|(red<<16);
        b.rect(64+x,40,1,100,color,color,texture,(x%256)*du,0,
               (x%256+1)*du,float(s.height)/s.pitchHeight);
    }
    b.flush();
    Hud::Line<48> line;
    if (!line.layout(b.hud,b.art,4,m.labels[0])) return false;
    // Eight successive positions form the trail. At rest they coincide.
    for (int sample=0;sample<8;++sample) {
        const int left=320-line.width/2+rewardOffset(int(m.rewardAge)-sample);
        if (left>=640 || left+line.width<=0) continue;
        constexpr uint32_t tint=menuColor(0x10102040u);
        for (unsigned i=0;i<line.count;++i) {
            const auto *v=line.vertices+4*i;
            b.rect(left+v[0].x,160+v[0].y,v[2].x-v[0].x,v[2].y-v[0].y,
                   tint,tint,b.hud.atlas[4],v[0].z,v[0].w,v[2].z,v[2].w);
        }
    }
    b.flush();
    b.blend=Blend::Alpha;
    if (m.rewardAge>=60 && m.rewardAge<180) b.prompt(m,0,"A Ok",320,180);
    b.flush();
    return b.ok;
}

namespace {
struct LogoScale { float x,y; };
constexpr LogoScale logoScale(bool title,bool opening,unsigned tick)
{
    if (!title) return {.5f,.2f};
    if (!opening) return {1.5f,.8f};
    if (tick<18) return {0,1.7f};
    // frontfxTick adds (1 - age) * 3 / 60 on each tick starting
    // at age zero. Sum the discrete steps even after skipped refreshes.
    const unsigned n=std::min(tick-17,60u);
    return {float(n*(121-n))/2400.f,.8f+float(60-std::min(tick-18,60u))/60.f};
}
static_assert(logoScale(true,true,17).x==0 && logoScale(true,true,18).x==.05f &&
              logoScale(true,true,48).x==1.1625f && logoScale(true,true,78).x==1.525f &&
              logoScale(true,true,198).y==.8f && logoScale(true,false,200).x==1.5f &&
              logoScale(false,false,0).x==.5f);

void paintFront(Canvas &b,const Menu &m)
{
    // frontfxBgGfx uses the same 16 by 8 control points for both
    // layers. The two wave fields separate into row and column terms.
    b.repeat=true;
    b.blend=Blend::Alpha;
    const float seconds=m.ticks/60.f;
    for (unsigned layer=0;layer<2;++layer) {
        const float dx=layer ? 4.f : 7.f, dy=layer ? 2.f : 5.f;
        const float scroll=m.ticks*(layer ? .00035f : .0008f);
        const uint32_t color=menuColor(layer ? 0x1f1f2f5fu : 0x1515256fu);
        float x[16],y[8],xx[16],xy[16],yx[8],yy[8];
        for (int i=0;i<16;++i) {
            x[i]=(640+4*dx)*i/15-2*dx;
            xx[i]=std::sin(x[i]*(layer ? .15f : .1f)+seconds);
            xy[i]=std::sin(x[i]*(layer ? .07f : .15f)+seconds*.7f);
        }
        for (int j=0;j<8;++j) {
            y[j]=(224+4*dy)*j/7-2*dy;
            yx[j]=std::sin(y[j]*(layer ? .08f : .12f)+seconds*1.5f);
            yy[j]=std::sin(y[j]*(layer ? .12f : .07f)+seconds*.9f);
        }
        // The overlay shader projects UVs by the third texture component.
        // Both scrolling grids are affine, so every vertex needs q = 1.
        auto point=[&](int i,int j) -> Vertex {
            return {x[i]+dx*(xx[i]+yx[j]),y[j]+dy*(xy[i]+yy[j]),1,color,
                    i/(layer ? 16.f : 9.f)+(layer ? 0.f : .2f),
                    j/(layer ? 8.f : 4.f)+scroll-std::floor(scroll),1};
        };
        for (int j=0;j<7;++j) for (int i=0;i<15;++i)
            b.push(m.background[layer],point(i,j),point(i+1,j),point(i+1,j+1),point(i,j+1));
    }
    b.flush();
    b.repeat=false;
    const float cx=m.title ? 320.f : 500.f,cy=m.title ? 89.f : 19.f;
    const auto [sx,sy]=logoScale(m.title,m.opening,m.ticks);
    auto image=[&](unsigned index,float x,float halfW,float halfH,uint32_t color) {
        if (halfW<=0 || halfH<=0) return;
        Surface surface{};
        if (!m.art->surface(m.logo[index],surface)) { b.ok=false; return; }
        // frontfxRenderLayer uses integer edges and the last texel.
        const int left=int(x-halfW),top=int(cy-halfH);
        b.rect(left,top,int(x+halfW)-left,int(cy+halfH)-top,color,color,m.logo[index],0,0,
               float(surface.width-1)/surface.pitchWidth,float(surface.height-1)/surface.pitchHeight);
    };
    const float clock=(m.ticks%180)/60.f;
    for (const auto &l:m.layers) {
        const float age=clock+(clock<l.end-3 ? 3.f : 0.f)-l.start;
        if (age<0 || age>=l.end-l.start) continue;
        const float t=age/(l.end-l.start);
        auto mix=[&](float a,float z) { return a+(z-a)*t; };
        auto channel=[&](unsigned i,float gain=1.f) {
            return unsigned(127*std::clamp(gain*mix(l.from[i],l.to[i]),0.f,1.f));
        };
        const float opacity=m.title ? 1.f : l.texture==2 ? .3f : .6f;
        const uint32_t color=(channel(3,opacity)<<24)|(channel(0)<<16)|(channel(1)<<8)|channel(2);
        image(l.texture,cx,320*sx*mix(l.fromX,l.toX),56*sy*mix(l.fromY,l.toY),color);
    }
    b.flush();
    // Mode 1 branches to the two alpha pulses at 0x22b0ec. The
    // compact setup logo goes directly to its steady additive glow.
    if (m.title) {
        const unsigned phase=((m.ticks%200)*2048+100)/200;
        auto pulse=[&](unsigned index,float depth,uint32_t rgb) {
            const float wave=std::sin((index&2047)*(6.28318530718f/2048));
            const unsigned alpha=unsigned(127*std::max(0.f,.4f+depth*wave));
            image(0,cx,320*sx*1.01f,56*sy*1.01f,(alpha<<24)|rgb);
        };
        pulse(phase,.5f,0x001f5f3f);
        pulse(phase+1024,.3f,0x00003f5f);
        b.flush();
    }
    b.blend=Blend::Add;
    image(0,cx,320*sx,56*sy,m.title ? 0x455f5f5f : 0x453f3f3f);
    b.flush();
    b.blend=Blend::Alpha;
    image(3,cx-128*sx,128*sx,56*sy,m.title ? 0x7f000000 : 0x45000000);
    image(4,cx+128*sx,128*sx,56*sy,m.title ? 0x7f000000 : 0x45000000);
    b.flush();
    // frontfxTick and frontfxGfx. The central flare peaks as the
    // logo starts to expand. The four satellites then arc away.
    if (m.opening && m.ticks<198) {
        auto wave=[](float quarters) {
            const int index=int(quarters*512.f+.5f)&2047;
            return std::sin(index*(6.28318530718f/2048));
        };
        float x,y,core,outer;
        if (m.ticks<18) {
            x=wave(3.f+m.ticks/18.f);
            y=.2f;
            core=1+x;
            outer=1;
        } else if (m.ticks<78) {
            const float age=(m.ticks-18)/60.f;
            x=1.2f*wave(age);
            y=.2f*(1+wave(2+age));
            core=wave(1+age);
            outer=1;
        } else {
            const float age=(m.ticks-78)/60.f;
            x=1.2f*wave(1+age);
            y=.1f*wave(2+age);
            core=0;
            outer=1-age*.5f;
        }
        b.blend=Blend::Add;
        for (unsigned i=0;i<5;++i) {
            const auto &f=m.flares[i];
            const auto alpha=unsigned(std::clamp(i==2 ? core : outer,0.f,1.f)*127+.5f);
            if (!alpha) continue;
            const auto color=(alpha<<24)|f.tint;
            b.rect(cx+640*x*f.offset-f.radius,cy-224*y*f.offset-f.radius*.5f,
                   f.radius*2,f.radius,color,color,m.flareIds[i]);
        }
        b.flush();
    }
    b.blend=Blend::Alpha;
}
}

bool Menu::paint(Commands &out,const Camera &camera,unsigned,void *context)
{
    Menu &m=*static_cast<Menu *>(context);
    Canvas b{out,*m.art,*m.fonts,camera.viewport};
    if (m.credits) return paintCredits(b,m);
    // frontfxGfx mode 2 leaves the backdrop to the character stage.
    if (!m.previews) paintFront(b,m);
    if (m.rewardAge) return paintReward(b,m);
    // pagebackgroundGfx uses horizontal alpha ramps under the page name
    // and on both sides of the current selection.
    auto ramp=[&](float x,float y,float w,float h,uint32_t left,uint32_t right) {
        b.push(plain,{x,y,1,left,0,0,1},{x+w,y,1,right,1,0,1},
                     {x+w,y+h,1,right,1,1,1},{x,y+h,1,left,0,1,1});
    };
    auto highlight=[&](float x,float y,float half,float height) {
        b.flush();
        b.blend=Blend::Add;
        ramp(x-half,y,half,height,0x00282850,0x7f282850);
        ramp(x,y,half,height,0x7f282850,0x00282850);
        b.flush();
        b.blend=Blend::Alpha;
    };
    // guiFlashAlpha folds a 128-tick period into a 64..128 red channel.
    const unsigned phase=m.ticks&127;
    const unsigned pulse=64+std::min(phase,128u-phase);
    auto itemInk=[&](bool selected,bool enabled=true) -> unsigned {
        if (!enabled) return Canvas::Disabled;
        return selected ? ((pulse<<24)|0x00787880u) : Canvas::Normal;
    };
    constexpr unsigned teamInk[]={0x7f101080,0x203f7f80,0x7f7f0080,0x107f1080};
    auto selector=[&](unsigned i,int x,int y) {
        b.rect(x,y,32,8,menuColor(0x00800080),menuColor(0x00800080),m.arrows[i],
               0,0,31.f/32,15.f/16);
    };
    auto selectors=[&](float y) {
        for (unsigned i=0;i<2;++i) {
            if (!(i ? m.next : m.previous)) continue;
            // Original 32 x 16 sprites use half height on the 224-line canvas.
            selector(i,i ? 576 : 32,int(y)+5);
        }
    };
    if (m.heading && !m.calibrating && m.seats<=2) {
        ramp(0,8,192,21,0x7f000a14,0x00000a14);
        b.text(4,m.heading,32,10,0,Canvas::Heading);
    }
    if (m.calibrating) {
        // Keep the guide in the same logical space as the picture being adjusted.
        constexpr unsigned white=0x7fffffff, gold=0x7fffc040;
        for (int x:{2,634}) b.rect(x,2,4,220,white,white);
        for (int y:{2,220}) b.rect(2,y,636,2,white,white);
        for (int y:{4,202}) b.rect(318,y,4,18,gold,gold);
        for (int x:{6,598}) b.rect(x,111,36,2,gold,gold);
    }
    // zoomboxDraw (0x22ed18) fills just the interior and uses eight
    // mm_edge tiles outside it. Only explicit dialog and editor calls
    // get a frame. Ordinary text rows have no backplate.
    auto zoomBox=[&](int left,int top,int w,int h,unsigned fill,unsigned rim=0x7f7f7f80u) {
        if (fill) b.rect(left,top,w,h,menuColor(fill),menuColor(fill));
        const int xs[]={left-8,left,left+w,left+w+8},ys[]={top-4,top,top+h,top+h+4};
        for (int j=0;j<3;++j) for (int i=0;i<3;++i) {
            if (i==1 && j==1) continue;
            b.rect(xs[i],ys[j],xs[i+1]-xs[i],ys[j+1]-ys[j],menuColor(rim),menuColor(rim),
                   m.edge,i*.25f,j*.25f,(i+1)*.25f,(j+1)*.25f);
        }
    };
    const unsigned keyFill=menuColor(0x8000u|pulse);
    auto keyboard=[&](int x,int y,int selected,bool lower,int step=17) {
        zoomBox(x-148,y+19,296,5*step,0x2880);
        for (int n=0;n<44;++n) {
            const int cx=x-135+27*(n%11),top=y+19+step*(n/11);
            if (selected==n) b.rect(cx-13,top,26,step-1,keyFill,keyFill);
            char c[]={TextKeys::keys[lower][n],0};
            b.text(1,c,cx,top+2,1);
        }
        constexpr int boundaries[]={0,3,7,9,11};
        const char *actions[]={lower ? "ABC" : "abc","Space","Del","OK"};
        for (int k=0;k<4;++k) {
            int left=x-148+27*boundaries[k],w=27*(boundaries[k+1]-boundaries[k]);
            if (selected==44+boundaries[k]) b.rect(left,y+19+4*step,w-1,step-1,keyFill,keyFill);
            b.panelText(1,actions[k],left+w/2,y+21+4*step,w-4);
        }
    };
    auto description=[&](const char *text,int y) {
        // Reserve enough room on the remaining rows even for unbroken words.
        unsigned left=std::strlen(text);
        for (int row=0;row<4 && left;++row) {
            unsigned n=std::min(40u,left);
            if (left>40) {
                unsigned split=n;
                while (split && text[split]!=' ') --split;
                if (split && left-split-1<=40u*(3-row)) n=split;
            }
            char line[41]{};
            std::memcpy(line,text,n);
            b.panelText(1,line,320,y+11*row,540);
            if (text[n]==' ') ++n;
            text+=n;
            left-=n;
        }
    };
    if (m.maker && m.maker->mode==MapMaker::Text) {
        const auto &map=*m.maker;
        b.text(0,map.field==2 ? "Enter Map Name" : "Enter Map Description:",320,30,1);
        zoomBox(44,48,552,46,0x2880);
        description(map.draft,49);
        keyboard(320,79,TextKeys::command(map.key),map.lower);
        b.prompt(m,1,map.notice ? map.notice : "A Select    X Delete    Y Cancel",320,191);
    } else if (m.maker) {
        const auto &map=*m.maker;
        const auto &info=map.active.info;
        const bool routes=map.mode==MapMaker::Routes;
        const bool editing=map.mode!=MapMaker::Browse && !routes;
        const bool placing=map.mode==MapMaker::Place;
        highlight(320,32,320,18);
        selectors(32);
        b.panelText(0,info.name,320,34,500);
        char line[64];
        if (routes) std::snprintf(line,sizeof line,"Floor %d    Reachable tiles %u/%u    Items %u/%u",
            map.floor,map.reachedTiles,info.count,map.reachedItems,info.items);
        else if (placing) std::snprintf(line,sizeof line,"Tile %u    %s    Floor %d    %s",
            map.type+1,map.moving ? "Move" : map.source>=0 ? "Copy" : "Insert",
            map.floor,map.valid ? "A Place" : "Cannot place");
        else std::snprintf(line,sizeof line,"Floor %d    %u tiles    %u items    %u / 5000%s",
            map.floor,info.count,info.items,map.cost(map.active),map.dirty ? " *" : "");
        if (placing) b.prompt(m,1,line,320,52);
        else b.text(1,line,320,52,1);
        const float size=editing ? 11.f :
            std::min(32.f,std::min(528.f/(map.right-map.left),224.f/(map.bottom-map.top)));
        const float ox=editing ? 320 : 320-(map.left+map.right)*size*.5f;
        const float oy=editing ? 128 : 128-(map.top+map.bottom)*size*.25f;
        if (editing) for (int i=-20;i<=20;++i) {
            b.rect(ox+i*size,73,1,110,0x38104058,0x38104058);
            b.rect(100,oy+i*size*.5f,440,.5f,0x38104058,0x38104058);
        }
        for (unsigned i=0;i<info.count+unsigned(placing);++i) {
            const bool ghost=i==info.count;
            if (placing && map.moving && int(i)==map.source) continue;
            const auto &t=ghost ? map.ghost : map.active.tiles[i];
            const auto &s=map.shapes[t.type][t.rotation];
            const int floor=map.floor-t.y;
            if (floor<0 || floor>=s.height) continue;
            const auto *cells=s.cells+floor*s.width*s.depth;
            const unsigned tint=routes ? (map.reached[i] ? 0x80107038 : 0x807f1818) :
                                         ghost ? (map.valid ? 0x80187f24 : 0x807f1010) :
                                         0x80000000|(t.light>>8);
            for (int z=0;z<s.depth;++z) for (int x=0;x<s.width;++x) {
                const unsigned cell=cells[z*s.width+x];
                if (!cell || t.x+x>=20 || t.z+z>=20) continue;
                const float u=ox+(x+t.x)*size,v=oy+(z+t.z)*size*.5f;
                b.rect(u+1,v+.5f,size-2,size*.5f-1,tint,tint);
                constexpr unsigned exitColor=0x807f7f7f;
                if (cell&1) b.rect(u+size*.3f,v-1,size*.4f,2,exitColor,exitColor);
                if (cell&2) b.rect(u+size-2,v+size*.15f,4,size*.2f,exitColor,exitColor);
                if (cell&4) b.rect(u+size*.3f,v+size*.5f-1,size*.4f,2,exitColor,exitColor);
                if (cell&8) b.rect(u-2,v+size*.15f,4,size*.2f,exitColor,exitColor);
            }
        }
        if (editing) {
            const float u=ox+map.cursorX*size,v=oy+map.cursorZ*size*.5f;
            b.rect(u-1,v-.5f,size+2,size*.5f+1,0x607f6810,0x607f6810);
        }
        if (routes) {
            b.prompt(m,1,"Green reached    Red unreachable    Up/Down Floor    Y Back",320,194);
        } else if (map.mode==MapMaker::Items) {
            const auto &tile=map.active.tiles[map.source];
            const auto &list=map.points[info.theme][tile.type];
            const auto &shape=map.shapes[tile.type][tile.rotation];
            const float scale=std::min(294.f/shape.width,204.f/shape.depth);
            const float baseX=198-shape.width*scale*.5f,baseY=128-shape.depth*scale*.25f;
            zoomBox(48,68,544,120,0x2850);
            const int layer=map.floor-tile.y;
            if (layer>=0 && layer<shape.height)
                for (unsigned z=0;z<shape.depth;++z) for (unsigned x=0;x<shape.width;++x)
                    if (shape.cells[(layer*shape.depth+z)*shape.width+x])
                        b.rect(baseX+x*scale,baseY+z*scale*.5f,scale-1,scale*.5f-.5f,
                               0x80183858,0x800c2440);
            for (unsigned j=0;j<list.count;++j) {
                const auto &p=list.data[j];
                if (int((p.y+.5f)/4)!=layer) continue;
                float x=p.x/5,z=p.z/5;
                switch (tile.rotation) {
                case 1: { const float a=x; x=shape.width-z; z=a; break; }
                case 2: x=shape.width-x; z=shape.depth-z; break;
                case 3: { const float a=x; x=z; z=shape.depth-a; break; }
                }
                x=baseX+x*scale;
                z=baseY+z*scale*.5f;
                const int old=map.itemAt(tile,p.ref);
                const uint32_t color=old<0 ? 0x80404040 :
                    0x80000000|(map.kinds[map.active.items[old].kind].color>>8);
                if (j==map.marker) b.rect(x-7,z-3.5f,14,7,0x807f7f7f,0x807f7f7f);
                b.rect(x-4,z-2,8,4,color,color);
            }
            const int old=map.itemAt(tile,list.data[map.marker].ref);
            std::snprintf(line,sizeof line,"Point %u / %u",map.marker+1,list.count);
            b.text(1,line,468,82,1);
            b.text(1,old<0 ? "Empty" : map.kinds[map.active.items[old].kind].name,468,101,1);
            highlight(468,124,110,18);
            b.text(1,map.kinds[map.kind].name,468,126,1);
            b.prompt(m,1,map.notice ? map.notice : "A Place    White Clear",468,158);
            b.prompt(m,1,"Left/Right Point   Up/Down Item   Y Back",320,194);
        } else if (map.mode==MapMaker::Light || map.mode==MapMaker::Settings) {
            const bool light=map.mode==MapMaker::Light;
            zoomBox(106,72,428,110,0x2850);
            highlight(320,80+map.field*21,light ? 256 : 185,18);
            if (light) {
                constexpr const char *channels[]={"Red","Green","Blue"};
                for (unsigned j=0;j<3;++j) {
                    std::snprintf(line,sizeof line,"%s   < %u >",channels[j],(map.color>>(24-8*j))&127);
                    b.text(1,line,320,82+j*21,1);
                }
                const unsigned tint=0x80000000|(map.color>>8);
                b.rect(136,77,40,52,tint,tint);
                std::snprintf(line,sizeof line,"Effect   < %s >",map.lightName());
                b.text(1,line,320,145,1);
                std::snprintf(line,sizeof line,"Phase   < %u / 12 >",map.phase+1);
                b.text(1,line,320,166,1);
            } else {
                std::snprintf(line,sizeof line,"Tile Set   < %s >",map.themes[map.theme]);
                b.text(1,line,320,82,1);
                std::snprintf(line,sizeof line,"Music   < %s >",map.tunes[map.tune].name);
                b.text(1,line,320,103,1);
                b.panelText(1,map.pending.name,320,124,404);
                b.text(1,"Enter Map Description...",320,145,1);
                if (map.notice) b.text(1,map.notice,320,165,1);
            }
            b.prompt(m,1,!light && map.field>=2 ? "A Edit    Start Apply    Y Cancel" :
                       "Left/Right Change    A Apply    Y Cancel",320,194);
        } else if (map.mode==MapMaker::Options || map.mode==MapMaker::Confirm) {
            zoomBox(130,74,380,134,0x2850);
            if (map.mode==MapMaker::Confirm) {
                b.text(1,map.option==MapMaker::Save ? "Overwrite saved map?" :
                    map.option==MapMaker::Clear ? "Clear the map?" : "Discard unsaved changes?",320,108,1);
                b.prompt(m,1,"A Confirm    Y Cancel",320,134);
            } else {
                std::snprintf(line,sizeof line,"< Save Map %u   %s >",map.slot+1,
                              !map.writable[map.slot] ? "Unavailable" : map.occupied[map.slot] ? "Used" : "Empty");
                const char *rows[]={"Resume",map.canUndo ? "Undo last change" : "No change to undo",
                                    "Clear Map",line,"Map Settings...","Check Routes","Back to maps"};
                highlight(320,82+map.option*18,178,18);
                for (int j=0;j<MapMaker::Commands;++j) b.text(1,rows[j],320,84+j*18,1);
            }
        } else {
            b.prompt(m,1,map.notice ? map.notice : map.selecting ? "Left/Right Map    Up/Down Floor    A Select    Y Back" :
                !editing ? "Left/Right Map    Up/Down Floor    A Edit    Y Back" :
                placing ? "X Rotate    White/Black Tile    B Cancel" :
                "A Insert/Move   Black Copy   B Delete   LT/RT Floor",320,190);
            if (editing) b.prompt(m,1,placing ? "Triggers Floor    A Place" : "White Items   Right Stick Light   Start Options",320,205);
            else {
                std::snprintf(line,sizeof line,"Deathmatch%s%s%s",
                    info.modes&1 ? "   BagTag" : "",info.modes&2 ? "   Capture the Bag" : "",
                    info.modes&16 ? "   KnockOut" : "");
                b.text(1,line,320,205,1);
            }
        }
    } else if (m.previews) {
        if (!b.ok || !m.previews->draw(out,m)) return false;
        // Preview materials use a different directory and a per-seat clip.
        b.state={};
        for (unsigned i=0;i<m.seats;++i) {
            const auto &p=m.panels[i];
            if (m.flash[i]>0) {
                const auto window=m.previewSeat(i);
                const float h=window.bottom-window.top,w=window.right-window.left;
                const float bar=h*.5f*m.flash[i];
                const uint32_t whiteFlash=(unsigned(127*m.flash[i])<<24)|0x007f7f7f;
                b.rect(window.left,window.top,w,h,whiteFlash,whiteFlash);
                // fxSelectCharGfx switches blend mode at 0x238d64.
                // Only the exposed strip should show the flashed stage.
                b.flush();
                b.blend=Blend::Opaque;
                // dlFillRectangle enables ABE. Blend 0 (0x380814 = 0x88)
                // computes (Cs - 0) * As + 0. Both 0x7f000000 RRGGBBAA
                // bars have zero alpha, so the final RGB is black.
                constexpr uint32_t shutter=0x80000000u;
                const int upper=int(window.top+bar),lower=int(window.bottom-bar);
                b.rect(window.left,window.top,w,upper-window.top,shutter,shutter);
                b.rect(window.left,lower,w,window.bottom-lower,shutter,shutter);
                b.flush();
                b.blend=Blend::Alpha;
            }
            // 0x353d88..0x353ec7. The null first label fails the
            // 0x2370c0 fill guard. drawCharName draws it separately.
            const auto win=m.previewSeat(i);
            const int center=(win.left+win.right)/2;
            const int shift=m.seats>1;
            const int row=win.top+m.characterRow();
            const unsigned font=shift ? 2 : 1;
            if (p.highlight<0) {
                b.prompt(m,font,p.lines[1],center,row,win.right-win.left,itemInk(true));
            } else {
                Hud::Line<40> name;
                // textSelect(2) changes the atlas, not the half-size flag.
                // chrplayer_pageDraw uses the seat scale for the team name.
                if (!name.Label::layout(b.hud,b.art,p.team ? 2 : font,p.lines[1],
                                        name.storage,40,shift!=0)) return false;
                // drawCharName receives zero for the fixed Challenge cast
                // (0x23c39c) and one for the selectable Story pair (0x23b600).
                if (!m.fixedCharacter) {
                    const int radius=std::max(400>>shift,int(name.width))/2;
                    selector(0,center-radius-18,row+3);
                    selector(1,center+radius,row+3);
                }
                if (p.team) {
                    const auto color=menuColor(teamInk[p.team-1]);
                    ramp(center-(180>>shift),row-1,360>>shift,2+(16>>shift),color,color&0xffffff);
                }
                if (p.highlight==4) b.text(font,"Select Handicap",center,row-12,1);
                const bool cyan=!m.fixedCharacter && bool(m.ticks&32)==(p.highlight==1);
                b.menuOutline(name,center-name.width/2,row,cyan ? 0x40787880 : 0x7f7f7f80);
            }
            b.prompt(m,font,p.lines[5],center,row+((p.team ? 16 : 12)>>shift),win.right-win.left);
        }
        // characterselect_pageDrawAfter restores the full canvas before
        // drawLittleGuys. A single strip serves all seats, players first.
        if (m.lineup.count || m.lineup.mask) {
            const auto &line=m.lineup;
            int counts[5]{},groups=0,largest=0;
            for (unsigned i=0;i<line.count;++i) ++counts[line.entries[i].team];
            for (unsigned team=1;team<=4;++team) if (line.mask&(1u<<team)) {
                ++groups;
                if (counts[team]>counts[largest]) largest=team;
            }
            const int width=608/std::max(1,groups);
            const int extra=std::max(0,counts[largest]*16+8-width);
            int left=16;
            for (unsigned team=0;team<=4;++team) {
                if (line.mask ? !(line.mask&(1u<<team)) : team!=0) continue;
                const int size=width+(team==unsigned(largest) ? extra : -extra/std::max(1,groups-1));
                const int right=std::min(624,left+size);
                const unsigned color=team ? menuColor(teamInk[team-1]) : menuColor(0x50505080);
                b.rect(left,215,right-left,9,color&0xffffff,color);
                int x=left+4;
                if (line.escort) {
                    b.text(2,team==1 ? "DEFENDERS" : "ATTACKERS",x,216,0,Canvas::Heading);
                    x=std::min(x+608/5,right-4-counts[team]*16);
                }
                for (unsigned i=0;i<line.count;++i) {
                    const auto &e=line.entries[i];
                    if (e.team!=team) continue;
                    const auto id=m.rosterIcons[m.previews->rosterIcon(e.id)];
                    const unsigned face=menuColor(0x80808080),shadow=menuColor(0x40);
                    b.rect(x+3,215,16,8,shadow,shadow,id,0,0,15.f/16,15.f/16);
                    b.rect(x,214,16,8,face,face,id,0,0,15.f/16,15.f/16);
                    x+=16;
                }
                left=right;
            }
        }
    } else if (m.seats) {
        for (unsigned i=0;i<m.seats;++i) {
            const auto &p=m.panels[i];
            const int x=m.seats==1 ? 320 : (i%2 ? 480 : 160);
            // The compact logo occupies the header even during name entry.
            const bool split=m.seats>2;
            const int y=split ? GameWindow::menu(i,m.seats,true).top+1 : 58;
            const int step=split ? 14 : 17;
            const auto &list=m.signOns[i];
            if (list.rows) {
                const int top=y+((split ? 92 : 108)-int(list.rows)*11)/2;
                b.panelText(1,p.lines[0],x,top-11,300);
                for (unsigned j=0;j<list.rows;++j) {
                    const int row=top+11*j;
                    b.panelText(1,list.names[j],x,row,260,1,
                                itemInk(list.focus==j,!(list.disabled&(1u<<j))));
                }
                const int bottom=top+11*list.rows;
                if (list.rows<list.total) {
                    const int h=11*list.rows;
                    b.rect(x+134,top,3,h,0x40204060,0x40204060);
                    b.rect(x+134,top+h*list.first/list.total,3,h*list.rows/list.total,
                           0x7f7f7f7f,0x7f7f7f7f);
                }
                b.prompt(m,1,p.lines[5],x,bottom,300);
                continue;
            }
            if (p.key>=0) {
                if (*p.lines[0]) b.panelText(1,p.lines[0],x,y+4,300);
                keyboard(x,y,p.key,p.lower,step);
            } else for (int j=0;j<6;++j) if (p.lines[j][0]) {
                if (p.promptRows&(1u<<j)) b.prompt(m,1,p.lines[j],x,y+4+step*j,300);
                else b.panelText(0,p.lines[j],x,y+4+step*j,300,1,itemInk(p.highlight==j));
            }
        }
        if (m.zoomSeat) {
            // soZoomStart and soZoomGfx use ten integer steps from the
            // initiating viewport. zoomboxDraw uses the eight edge tiles.
            const unsigned seat=m.zoomSeat-1;
            const auto win=GameWindow::menu(seat,m.seats,false);
            auto edge=[&](int from,int to) {
                return m.zoomTick==10 ? to : from+(to-from)/10*int(m.zoomTick);
            };
            const int y=win.top-(seat>=2 ? 32 : 0);
            const int left=edge(m.seats==1 ? 256 : win.left+40,80);
            const int right=edge(m.seats==1 ? 383 : win.left+280,559);
            const int top=edge(m.seats==1 ? 88 : y+14,56);
            const int bottom=edge(m.seats==1 ? 135 : y+98,167);
            zoomBox(left,top,right-left+1,bottom-top+1,0x2880);
            if (m.zoomTick==10 && !m.deleting) b.text(0,"Load Sign Ons...",320,104,1);
            if (m.zoomTick==10 && m.deleting) {
                b.text(0,"Are you sure you want to delete",320,75,1);
                b.panelText(1,m.panels[seat].lines[3],320,102,464);
                b.prompt(m,0,"A Yes    Y No",320,132);
            }
        }
    } else if (m.title) {
        constexpr int x[]={75,225,365,515};
        if (!m.opening || m.ticks>=138) {
            // Page 0x3564e0 skips the highlight gradient at 0x2307b0.
            // Its four 0x100 entries use left anchors and disabled flag 0x40.
            for (unsigned i=0;i<4;++i)
                b.text(0,m.labels[i],x[i],186,0,itemInk(m.row==i,i<m.available));
            if (!m.available) b.text(0,"Connect Controller",320,156,1);
        }
    } else if (m.layout==Menu::GameType) {
        // gametype_pageTick shifts the first pair when Challenge is locked.
        // Coordinates are in the original 640 x 224 front-end canvas.
        auto item=[&](unsigned id,const char *name,int y,bool enabled=true) {
            const int x=id<3 ? 256 : 320;
            if (m.row==id) highlight(x,y,256,id<3 ? 18 : 11);
            b.text(id<3 ? 0 : 1,name,x,y,1,itemInk(m.row==id,enabled));
        };
        item(0,"STORY",m.challengeOpen ? 40 : 50,m.players<=2);
        item(1,"ARCADE",m.challengeOpen ? 60 : 70);
        if (m.challengeOpen) item(2,"CHALLENGE",80,m.players==1);
        if (m.creditsOpen) item(3,"View Credits",130);
        item(4,"View Statistics",141);
        item(5,"Audio / Video Options",152);
        b.prompt(m,1,"Y Back",320,174);
        if (m.labels[0][0]) b.text(1,m.labels[0],320,193,1);
    } else if (m.layout==Menu::Story) {
        // story_pageDraw uses the mission selector and a separate
        // right-aligned record for each of the three difficulty boxes.
        selectors(100);
        b.text(0,m.labels[1],320,100,1,Canvas::Heading);
        constexpr const char *names[]={"EASY","NORMAL","HARD"};
        for (unsigned d=0;d<3;++d) {
            const int y=115+11*d;
            if (m.row==2+d) highlight(320,y,320,11);
            const auto ink=itemInk(m.row==2+d,m.difficulties&(1u<<d));
            b.text(1,names[d],320,y,1,ink);
            // story_pageDraw uses the same ink for all three times,
            // including the empty record on a locked difficulty.
            b.text(1,m.labels[2+d],540,y,2,Canvas::Record);
        }
        b.prompt(m,1,"Y Back",112,174);
        if (m.difficulties&(1u<<(m.row-2))) b.prompt(m,1,"A Select",256,174);
        if (m.rows>5) b.prompt(m,1,m.labels[5],464,174);
        if (m.labels[9][0]) b.text(1,m.labels[9],320,194,1);
    } else if (m.layout==Menu::Sets) {
        const auto &p=m.sets;
        const int top=p.bots ? 47 : 52, right=p.bots ? 288 : 312;
        if (!p.focus) {
            highlight(320,30,266,15);
            selectors(28);
        }
        b.text(1,p.bots ? "Current Bot Set" : "Current Weapon Set",80,32,0);
        b.text(1,p.preset,558,32,2);
        // chrsets_pageDraw and weapons_pageDraw put the active cell
        // underneath the translucent list frame. Only the editor has a grid.
        constexpr int edges[]={288,509,531,553,575};
        if (p.focus) {
            const bool left=p.focus==1;
            const int x=left ? 64 : right;
            b.rect(x,top,left ? 200 : 288,122,menuColor(0x2040),menuColor(0x2040));
            const int start=left ? 64 : edges[p.column];
            const int end=left ? 264 : edges[!p.column && !p.teams ? 2 : p.column+1];
            b.rect(start,top+12+11*(left ? p.candidate : p.slot),end-start,11,keyFill,keyFill);
        }
        const unsigned available=p.focus==1 ? 0x6e6e6e80u : p.custom ? 0x40404080u : 0x20202040u;
        const unsigned chosen=!p.bots || p.focus==2 ? 0x6e6e6e80u : 0x40404080u;
        zoomBox(64,top,200,122,p.focus==1 ? 0x2040 : 0x80,available);
        zoomBox(right,top,576-right,p.bots ? 122 : 68,!p.bots || p.focus==2 ? 0x2040 : 0x80,chosen);
        // textPrint draws one pass. textOutline takes the page-specific
        // shadow color as its fifth argument, including the list fill.
        auto setText=[&](const char *str,int x,int y,int align,unsigned ink,unsigned shadow) {
            Hud::Line<40> line;
            if (!line.layout(b.hud,b.art,1,str)) { b.ok=false; return; }
            b.menuOutline(line,x-line.width*align/2,y,ink,shadow);
        };
        setText(p.bots ? "Available Bots" : "Available Weapons",164,top,1,available,p.focus==1 ? 0x2040 : 0x80);
        const char *heading=p.bots ? (p.custom ? "Selected Bots" : "Preset Bots") :
                                     (p.custom ? "Selected Weapons" : "Preset Weapons");
        setText(heading,(right+576)/2,top,1,chosen,!p.bots || p.focus==2 ? 0x2040 : 0x80);
        auto icon=[&](unsigned id,int x,int y,unsigned rgba) {
            const float w=id==1 || id==2 ? 32 : 16, h=id==0 ? 8 : w;
            b.rect(x,y,w,h/2,menuColor(rgba),menuColor(rgba),m.botIcons[id],0,0,1-1/w,1-1/h);
        };
        for (unsigned i=0;i<10;++i) {
            const int y=top+12+11*int(i);
            b.rect(64,y,200,.5f,menuColor(available),menuColor(available));
            if (p.available[i]) setText(p.available[i],66,y,0,available,0);
            if (!p.bots && i>=5) continue;
            b.rect(right,y,576-right,.5f,menuColor(chosen),menuColor(chosen));
            if (!p.bots) {
                // weapons_pageDraw uses five horizontal fades from 0x3a1b80.
                constexpr unsigned colors[]={0x00640080,0x32640080,0x64640080,0x64320080,0x64000080};
                ramp(right,y+1,576-right,10,menuColor(colors[i]),menuColor(colors[i])&0xffffff);
                const char number[]={char('1'+i),0};
                setText(number,302,y,2,chosen,0x2040);
                if (p.chosen[i]) setText(p.chosen[i],right+2,y,0,chosen,0x50);
                continue;
            }
            if (!p.chosen[i]) continue;
            const auto &a=p.attributes[i];
            setText(p.chosen[i],290,y,0,a.enabled ? chosen : 0x20202040u,0);
            if (p.teams) {
                const unsigned c=menuColor(teamInk[a.team-1]);
                b.push(plain,{510.f,float(y+1),1,c,0,0,1},{531.f,float(y+1),1,c-0x40000000,1,0,1},
                             {531.f,float(y+11),1,c-0x80000000,1,1,1},{510.f,float(y+11),1,c-0x40000000,0,1,1});
                if (!a.allowed) icon(3,517,y+2,(pulse<<24)|(pulse<<16)|128);
            }
            constexpr unsigned ink[]={0x80502880,0x60504080,0x60606080,0x80804080,0x80802080};
            constexpr int dots[][5][2]={
                {{538,3}},{{534,3},{544,3}},{{533,1},{538,3},{545,6}},
                {{533,1},{533,6},{544,1},{544,6}},
                {{533,1},{533,6},{538,3},{544,1},{544,6}}};
            for (unsigned j=0;j<=a.skill;++j)
                icon(0,dots[a.skill][j][0],y+dots[a.skill][j][1],ink[a.skill]);
            icon(a.enabled ? 1 : 2,555,y+2,a.enabled ? 0x00800080 : 0x80000080);
        }
        if (p.bots) for (int k=p.teams ? 1 : 2;k<=3;++k)
            b.rect(edges[k],59,1,110,menuColor(chosen),menuColor(chosen));
        if (p.bots && p.focus) {
            const int left=p.focus==1 ? 64 : edges[p.column];
            const int end=p.focus==1 ? 264 : edges[!p.column && !p.teams ? 2 : p.column+1];
            const int y=60+11*(p.focus==1 ? p.candidate : p.slot);
            zoomBox(left+1,y,end-left,9,0,0x6e6e6e80u);
        }
        if (p.pending) icon(6,264,61+11*p.slot,((64+pulse/2)<<16)|128);
        else if (p.custom) {
            const unsigned tint=((pulse/2)<<24)|(pulse<<16)|(pulse<<8)|128;
            if (p.above) icon(5,p.bots ? 32 : 40,top+14,tint);
            if (p.below) icon(4,p.bots ? 32 : 40,top+112,tint);
        }
        if (*p.help) b.prompt(m,1,p.help,320,194);
        if (!p.pending) b.prompt(m,1,"Y Back",320,206);
    } else if (m.layout==Menu::Options) {
        // arcadeoptions_pageTick builds the mode fields above the two
        // set selectors and GO. Last Stand omits both selectors.
        b.text(0,m.labels[0],320,31,1);
        const int first=51+(12-int(m.rows))*5;
        for (unsigned i=0;i<m.rows;++i) {
            const auto &option=m.options[i];
            const int y=first+int(i)*10;
            if (m.row==i) highlight(320,y,288,10);
            const auto ink=itemInk(m.row==i,option.enabled);
            b.text(1,option.name,80,y,0,ink);
            b.text(1,option.value,540,y,2,ink);
            if (m.row==i) selectors(y-3);
        }
        if (m.row==m.rows) highlight(320,173,256,17);
        b.text(0,"GO!",320,174,1,itemInk(m.row==m.rows));
        b.prompt(m,1,"Y Back",100,196);
        b.prompt(m,1,m.labels[1],450,196);
        if (m.labels[2][0]) b.text(1,m.labels[2],320,208,1);
    } else if (m.layout==Menu::Arcade) {
        if (m.mapDescription) {
            selectors(30);
            b.text(0,"MapMaker",320,32,1);
            b.panelText(0,m.labels[0],320,49,520);
            description(m.mapDescription,65);
        } else {
            selectors(64);
            b.text(0,m.labels[0],320,66,1);
        }
        const unsigned count=m.modes+m.mapActions;
        for (unsigned i=0;i<count;++i) {
            const int y=(m.mapDescription ? 109 : 95)+11*i+(m.modes && i>=m.modes ? 9 : 0);
            if (i==m.row) highlight(320,y,320,11);
            const auto text=i<m.modes ? m.labels[1+i] :
                            i==m.modes ? "Load Map..." : "Edit/Create New Map...";
            b.text(1,text,320,y,1,itemInk(i==m.row));
        }
        b.prompt(m,1,"Y Back",112,184);
        if (m.rows>count+1) b.prompt(m,1,m.labels[count+1],400,184);
        if (m.labels[9][0]) b.text(1,m.labels[9],320,198,1);
    } else if (m.brief) {
        // challenge_pageDraw uses the selector and briefing boxes at
        // 0x354e38 and 0x354e58. Best sits 60 rows below the description.
        selectors(80);
        b.panelText(0,m.labels[1],64,80,512,0);
        const char *p=m.brief;
        for (int y=95;*p && y<155;y+=11) {
            char line[65]{};
            unsigned n=0;
            while (*p && *p!='\n' && n<64) line[n++]=*p++;
            if (*p=='\n') ++p;
            if (n) b.panelText<64>(1,line,64,y,512,0);
        }
        b.text(0,"Best:",64,155,0);
        b.panelText<48>(0,m.labels[2],540,155,376,2);
        b.prompt(m,1,"Y Back",112,174);
        b.prompt(m,1,"A Start",256,174);
        if (m.labels[3][0]) b.text(1,m.labels[3],320,194,1);
    } else {
        const int top=126-int(m.rows)*9;
        if (m.row<m.rows) highlight(320,top+18*m.row,320,17);
        if (m.selector>=0) selectors(top+18*m.selector);
        for (unsigned i=0;i<m.rows;++i) {
            if (m.promptRows&(1u<<i)) b.prompt(m,0,m.labels[i],320,top+i*18+1,608,itemInk(i==m.row));
            else b.text(0,m.labels[i],320,top+i*18+1,1,itemInk(i==m.row));
        }
    }
    // pagebackgroundGfx places the mode warning independently of
    // the button hints at the bottom of the page.
    if (m.cheatsOn) b.text(1,"CHEATS ON",640-111,26,1,Canvas::Heading);
    b.flush();
    return b.ok && (!m.loadingLevel || paintLoading(b));
}

void Hud::Plan::add(Element element)
{
    if (count>=sizeof(elements)/sizeof(elements[0])) { ok=false; return; }
    elements[count++]=element;
}

void Hud::Plan::rect(float x,float y,float w,float h,uint32_t top,uint32_t bottom,
                     uint32_t texture,float right,float lower)
{
    if (w>0 && h>0) add({Rectangle,x,y,w,h,nullptr,top,bottom,texture,right,lower});
}

void Hud::Plan::label(Label &line,int x,int y,int align)
{
    x-=(line.width-1)*align/2;
    add({Text,float(x),float(y),0,0,&line});
}

void Hud::Plan::panel(int x,int y,int w,uint32_t rgb,Label &title,Label &number)
{
    rect(x,y,w,9,0x80000000|rgb,0x80000000|rgb);
    rect(x,y+9,w,13,0x80000000|rgb,0x08000000|rgb);
    label(title,x+w/2,y+1);
    label(number,x+w/2,y+10);
}

void Hud::Plan::radar(float x,float y,float radius)
{
    add({Scanner,x,y,radius});
}

bool Hud::prepareView(Roster &r,unsigned slot)
{
    auto &game=r.session.game();
    auto &inv=r.equipment(slot);
    const auto &a=r.actors[slot];
    const auto &art=game.environment().art();
    auto &b=gameplay->plans[slot];
    b.count=0;
    b.ok=true;
    auto win=GameWindow::player(slot,r.local);
    // Keep glyphs, bars and ammo icons at the same aspect as at 480p.
    // Expand the space between anchors instead of stretching the sprites.
    auto hudX=[](int x) { return int(x*outputMode.x/outputMode.y+.5f); };
    win.left=hudX(win.left);
    win.right=hudX(win.right);
    int sx=r.local>2, sy=r.local>1;
    int left=win.left+(32>>sx), w=160>>sx, h=8>>sy;
    auto &st=status[slot];
    const float hp=std::clamp(inv.health,0.f,1.f), armour=std::clamp(inv.armour,0.f,1.f);
    if (!a.painTicks || !a.active) {
        st.health=hp;
        st.damageTicks=st.painPeak=0;
    } else if (a.painTicks>st.painPeak) {
        st.painPeak=a.painTicks;
        st.damageTicks=127;
    } else st.damageTicks-=std::min(st.damageTicks,unsigned(r.time.elapsed));
    // hudGfx (0x2b2f98) skips the ordinary HUD for any seat with
    // an open page. Damage is drawn before that check, under the tint.
    if (gameplay->visiblePanels&(1u<<slot)) {
        b.rect(win.left,win.top,win.right-win.left,win.bottom-win.top,menuColor(0x40),menuColor(0x40));
        gameplay->pauseX[slot]=(win.left+win.right)/2;
        gameplay->pauseY[slot]=(win.top+win.bottom)/2;
        plannedElements+=b.count;
        return b.ok;
    }
    if (a.active) {
        int top=win.top+h;
        b.rect(left,top,w,h,0x64282828,0x64282828);
        uint32_t color=(a.painTicks ? 0x9f000064u : 0x60000064u)|(unsigned(50+50*armour)<<8);
        b.rect(left,top,w*armour,h,color,color);
        top+=h+1;
        b.rect(left,top,w,h,0x64282828,0x64282828);
        if (st.damageTicks) {
            color=0x007f7f7f|(st.damageTicks<<24);
            b.rect(left+w*hp,top,w*(st.health-hp),h,color,color);
        }
        color=(st.painPeak ? 0x7f000000u : 0x60000000u)|(unsigned(hp<.5f ? 127 : 127-127*hp)<<16)|
              (unsigned(hp<.5f ? 127*hp : 127)<<8)|unsigned(30-30*hp);
        b.rect(left,top,w*hp,h,color,color);
        if (r.rules.flags&2) {
            int radius=sx ? 40 : 50;
            b.radar(win.right-8-radius,win.top+4+radius/2,radius);
        }
    }
    int panelY=win.top+(sy ? 14 : 26);
    const int panelStep=22+(2>>sy);
    if (r.scenario && r.objective.deadline) {
        b.panel(left,panelY,112,0x505080,gameplay->timeTitle,gameplay->deadline);
        panelY+=panelStep;
    }
    if (r.rules.mode!=7 && (!r.scenario || r.scenario->displayRank) && a.teamRank<r.standings.teamCount) {
        // Independent players have a slot color even when all team IDs
        // are zero. Explicit character colors and team assignments win.
        constexpr uint32_t slots[]={0x207f20,0x20207f,0x602020,0x60207f};
        const uint32_t rgb=(r.rules.flags&1) || a.settings.hudColor ?
                           playerColor(a.settings) : slots[slot];
        const int y=panelY;
        panelY+=panelStep;
        const bool last=r.rules.mode==6, timed=r.rules.mode==1;
        // hudLSScoreGfx (0x2b1944) reads this player's points. The
        // other score panels use teamGetScore, even in solo modes.
        const int score=last ? a.score : r.standings.teams[a.teamRank].score;
        int width=timed ? 100 : 54;
        int slide=last ? width+4 : (width+4)*int(a.scorePanel.slide())/32;
        if (slide) {
            auto *line=readout(art,timed ? Clock : Score,3,score);
            if (!line) return false;
            b.panel(left+slide-width-4,y,width,rgb,gameplay->score,*line);
        }
        if (!last) {
            auto *line=readout(art,Rank,3,a.teamRank+1);
            if (!line) return false;
            b.panel(left+slide,y,54,rgb,gameplay->rank,*line);
        }
    }
    if (r.scenario && r.scenario->counter!=Challenge::None) {
        b.panel(left,panelY,112,0x505080,gameplay->challengeTitle,gameplay->challenge);
        panelY+=panelStep;
    }
    if (a.active && inv.bag<game.itemCount() && bagTexture!=plain) {
        Surface icon{};
        if (!art.surface(bagTexture,icon)) return false;
        const unsigned team=game.item(inv.bag).group;
        const bool colored=(r.rules.flags&1) && team>=1 && team<=4;
        const uint32_t color=0x80000000|(colored ? palette[team] : 0x7f7f7f);
        b.rect(left+27-int(icon.width)/2,panelY,icon.width,icon.height/2,color,color,
               bagTexture,float(icon.width)/icon.pitchWidth,float(icon.height)/icon.pitchHeight);
        ++bagViews;
    }
    if (a.active) for (unsigned hand=0;hand<2;++hand) {
        const unsigned choice=a.action.weapon(hand);
        if (!choice) continue;
        // hudGfx checks gunIsLeftGunVisible only for the left readout.
        // The right readout follows its active hand through lowering.
        if (hand && (!inv.leftAvailable || game.map().equipment(a.action.selected).primary!=
                                           game.map().equipment(inv.selected).primary)) continue;
        const auto &gear=game.map().equipment(choice);
        const unsigned group=gear.group;
        if (group>=15 || icons[group]==plain) continue;
        Surface icon{};
        if (!art.surface(icons[group],icon)) return false;
        const int margin=sx ? 60 : 80;
        const int x=hand ? win.left+margin : win.right-margin;
        const int y=win.bottom-(sy ? 14 : 20);
        auto *reserve=readout(art,Quantity,sy,inv.reserve[group]);
        if (!reserve) return false;
        b.rect(x-16,y-2*sy,icon.width,icon.height/2,white,white,icons[group],
               float(icon.width)/icon.pitchWidth,float(icon.height)/icon.pitchHeight);
        b.label(*reserve,x+16,y+2,0);
        if (gear.capacity>0) {
            const unsigned rounds=hand ? inv.leftRounds : inv.loaded[group];
            auto *loaded=readout(art,Quantity,sy,rounds);
            if (!loaded) return false;
            b.label(*loaded,x-20,y+2,2);
        }
    }
    const auto &motion=r.session.motion(slot);
    // menuGfx 0x20d028 reads the playerTick sight flag. A later
    // lethal hit in this tick must not erase an already sampled sight.
    const bool hipSight=a.active && !a.spawnWait && r.session.profile(slot).look.crosshair;
    if ((motion.aiming || hipSight) && r.time.elapsed) {
        if (!a.active) {
            ++r.actions.deathSightViews;
            r.actions.lastDeathSightView=r.time.level;
        }
        // menuGfx uses integer half-extents, rounds the travel before
        // applying the smoothed stick and includes both ends of each bar.
        const auto screen=GameWindow::player(slot,r.local);
        const int halfX=(screen.right-screen.left)/2, halfY=(screen.bottom-screen.top)/2;
        auto offset=[](float value,int half) {
            return int(std::round(value*std::round(GameWindow::sightRange*half)));
        };
        const float x=(screen.left+halfX+(motion.aiming ? offset(motion.reticleX,halfX) : 0))*outputMode.x/outputMode.y;
        const float y=screen.top+halfY+(motion.aiming ? offset(motion.reticleY,halfY) : 0);
        // N64Recomp menu_renderer.cpp silver, with full native HUD alpha.
        constexpr uint32_t silver=0x80c0c0c8;
        b.rect(x,y-8,1,6,silver,silver);
        b.rect(x,y+3,1,6,silver,silver);
        b.rect(x-15,y,11,1,silver,silver);
        b.rect(x+5,y,11,1,silver,silver);
        if (motion.aiming) ++sightViews;
    }
    for (unsigned channel=0;channel<2 && r.time.elapsed;++channel) {
        const auto &m=r.messages[slot][channel];
        const unsigned age=r.time.level-m.started;
        if (!m.line[0][0] || age>=180) continue;
        const int width=win.right-win.left;
        int x=(win.left+win.right)/2;
        int y=win.bottom-(sy ? 20 : 32);
        if (channel) {
            const float step=1.57079633f/30;
            if (age<30) x+=int(width*(1-std::sin((age+1)*step)));
            else if (age>=150) x-=int(width*(1-std::cos((age-149)*step)));
            y-=sy ? 16 : 24;
            if (m.line[1][0]) y-=12;
        }
        auto &revision=gameplay->revision[slot][channel];
        for (unsigned row=0;row<=channel && m.line[row][0];++row) {
            auto &line=gameplay->messages[slot][channel+row];
            if (revision!=m.revision) {
                if (!line.layout(*this,art,1,m.line[row])) return false;
                if (line.width>width-24) {
                    const float scale=float(width-24)/line.width;
                    for (unsigned i=0;i<4*line.count;++i) line.vertices[i].x*=scale;
                    line.width=width-24;
                }
            }
            b.label(line,x,y+int(row)*12);
        }
        revision=m.revision;
    }
    plannedElements+=b.count;
    return b.ok;
}

bool Hud::openGlows(unsigned level,const World &world,const MapMaker *map)
{
    auto &g=*gameplay;
    g.glowCount=0;
    glowViews=glowRolls=glowDips=glowOccluded=0;
    for (auto &n:glowSeats) n=0;
    const auto &rooms=world.graph();
    if (map) {
        if (map->active.info.theme>=5 || rooms.tileCount()!=map->active.info.count) return false;
    } else if (!level || level>28) return false;
    g.glowArt=world.art().find(Effects::radiusAsset);
    if (g.glowArt==Textures::None) return false;
    auto *file=std::fopen(map ? "D:\\levels\\tileglow.xlg" : "D:\\levels\\glows.xlg","rb");
    if (!file) return false;
    char magic[4];
    const unsigned entries=map ? 105 : 28;
    uint16_t counts[105]{};
    unsigned offsets[106]{};
    static_assert(sizeof(Gameplay::Lamp)==80);
    bool ok=std::fread(magic,4,1,file)==1 && !std::memcmp(magic,map ? "XTG1" : "XLG1",4) &&
            std::fread(counts,2,entries,file)==entries;
    for (unsigned i=0;i<entries;++i) {
        if (counts[i]>(map ? 28u : 128u)) ok=false;
        offsets[i+1]=offsets[i]+counts[i];
    }
    const unsigned placements=map ? rooms.tileCount() : 1;
    auto source=[&](unsigned i) {
        return map ? 21u*map->active.info.theme+map->active.tiles[i].type : level-1;
    };
    unsigned count=0;
    for (unsigned i=0;i<placements && ok;++i) {
        if (source(i)>=entries) ok=false;
        else count+=counts[source(i)];
    }
    if (ok && count) {
        g.glows.reset(new(std::nothrow) Gameplay::Glow[count]{});
        ok=bool(g.glows);
        for (unsigned i=0;i<placements && ok;++i) {
            const unsigned id=source(i);
            if (!counts[id]) continue;
            ok=!std::fseek(file,long(4+entries*2+offsets[id]*80),SEEK_SET);
            const unsigned first=map ? rooms.tileStart(i) : 0;
            const unsigned end=map ? rooms.tileStart(i+1) : rooms.size();
            for (unsigned j=0;j<counts[id] && ok;++j) {
                auto &lamp=g.glows[g.glowCount++].lamp;
                ok=std::fread(&lamp,sizeof lamp,1,file)==1 && lamp.room &&
                    first+lamp.room<=end && (lamp.kind==0 || lamp.kind==2);
                if (!ok || !map) continue;
                const TileTransform tr(*map,i);
                lamp.room+=first;
                lamp.center=tr.point(lamp.center);
                for (auto &v:lamp.corners) v=tr.point(v);
                lamp.normal=tr.direction(lamp.normal);
                // roomlightGetRoomColourIntensity supplies the tile color
                // for ordinary lights. Flickering lamps retain their own.
                if (!lamp.kind) {
                    const unsigned tint=map->active.tiles[i].light;
                    lamp.red=uint8_t(tint>>24);
                    lamp.green=uint8_t(tint>>16);
                    lamp.blue=uint8_t(tint>>8);
                }
            }
        }
    }
    std::fclose(file);
    return ok && g.glowCount==count;
}

// partGfx samples the center, perimeter and half-radius points. Use
// Xbox world visibility rays for the original weighted depth probes.
bool Hud::drawGlows(Roster &r,Commands &out,const Camera &camera,unsigned slot)
{
    auto &g=*gameplay;
    if (!g.glowCount) return true;
    auto &game=r.session.game();
    const auto &world=game.environment();
    const auto &rooms=world.graph();
    const auto &view=game.local().views[slot];
    const auto &m=camera.view.projectionView.rows;
    const auto &scale=camera.view.scale;
    const auto &bias=camera.view.bias;
    Canvas b{out,world.art(),*this,camera.viewport};
    b.blend=Blend::Add;
    unsigned drawn=0;
    for (unsigned i=0;i<g.glowCount && drawn<60;++i) {
        auto &glow=g.glows[i];
        const auto &l=glow.lamp;
        if (!(rooms.viewMask(l.room)&(1u<<slot))) {
            glow.previous[slot]=0;
            continue;
        }
        if (!l.kind) glow.brightness=uint8_t(rooms.intensity(l.room));
        else if (r.session.updateSpan()) {
            ++glowRolls;
            if (!(r.session.sequence().next()&31)) {
                glow.brightness=160;
                ++glowDips;
            }
            glow.brightness=uint8_t(std::min(255,glow.brightness+8));
        }
        const auto &p=l.center;
        const float w=p.x*m[0].w+p.y*m[1].w+p.z*m[2].w+m[3].w;
        if (w<=.15f) { glow.previous[slot]=0; continue; }
        const float x=bias.x+scale.x*(p.x*m[0].x+p.y*m[1].x+p.z*m[2].x+m[3].x)/w;
        const float y=bias.y+scale.y*(p.x*m[0].y+p.y*m[1].y+p.z*m[2].y+m[3].y)/w;
        const auto clip=rooms.visibility(slot,l.room).clip;
        if (x<clip.left || x>=clip.right || y<clip.top || y>=clip.bottom) {
            glow.previous[slot]=0;
            continue;
        }
        const float z=bias.z+scale.z*(p.x*m[0].z+p.y*m[1].z+p.z*m[2].z+m[3].z)/w;
        const unsigned size=unsigned(std::max(0.f,z/256*.028f*60/view.fov/(g.players>1 ? 2 : 1))+.5f);
        if (!size || (!l.kind && size<8)) { glow.previous[slot]=0; continue; }
        const Point d{view.eye.x-p.x,view.eye.y-p.y,view.eye.z-p.z};
        const float distance=std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
        if (distance<=0) continue;
        const float dot=(d.x*l.normal.x+d.y*l.normal.y+d.z*l.normal.z)/distance;
        const float angle=l.directional ? std::max(0.f,(dot+.5f)/1.5f) : (dot+3)*.25f;
        auto clear=[&](Point at) {
            if (world.collision().blocked(view.eye,at,56)) return false;
            if (!r.actorBlocksGlow(slot,view.eye,at)) return true;
            ++glowOccluded;
            return false;
        };
        unsigned weight=clear(p) ? 100 : 0;
        for (const auto &v:l.corners) {
            if (clear(v)) weight+=10;
            if (clear({(p.x+v.x)*.5f,(p.y+v.y)*.5f,(p.z+v.z)*.5f})) weight+=25;
        }
        const unsigned value=unsigned(std::min(1.f,angle*weight/240)*127);
        const unsigned power=((value+glow.previous[slot])/2)*glow.brightness/256;
        glow.previous[slot]=uint8_t(value);
        const unsigned radius=size*power/127;
        if (!radius || !weight) continue;
        if (!drawn && !Geometry::overlay(out,true)) return false;
        const auto sprite=[&](float width,unsigned rgb) {
            const float height=width*(224.f/480);
            const unsigned color=(power<<24)|rgb;
            b.rect(x*outputMode.x/outputMode.y-width,y*(224.f/480)-height,
                   width*2,height*2,color,color,g.glowArt);
        };
        const unsigned rgb=(l.red<<16)|(l.green<<8)|l.blue;
        sprite(float(radius),rgb);
        if (rgb!=0x7f7f7f) sprite(radius*.75f,0x7f7f7f);
        ++drawn;
    }
    b.flush();
    glowViews+=drawn;
    glowSeats[slot]+=drawn;
    return b.ok;
}

bool Hud::draw(Commands &out,const Camera &camera,unsigned slot,const World &world)
{
    if (!ready || slot>=gameplay->players || !Geometry::overlay(out,true)) return false;
    Canvas b{out,world.art(),*this,camera.viewport,&world.materials()};
    if (const auto color=gameplay->painColor[slot]) {
        const auto win=GameWindow::player(slot,gameplay->players);
        const int w=win.right-win.left,h=win.bottom-win.top;
        const int cx=win.left+w/2,cy=win.top+h/2;
        const float aspect=outputMode.x/outputMode.y;
        auto *strip=gameplay->painStrip;
        for (unsigned i=0;i<18;++i) {
            const auto &p=gameplay->painRing[i];
            const int x=cx+int(p.x*(h/2)),y=cy-int(p.y*(h/4));
            const int ox=cx+int(p.x*w*.75f),oy=cy-int(p.y*h*.75f);
            strip[2*i]={x*aspect,float(y),1,color&0xffffff,
                        (x+p.u+1024)/256.f,(y+p.v+1024)/128.f,1};
            strip[2*i+1]={ox*aspect,float(oy),1,color,
                          (ox+(p.u>>1)+1024)/256.f,(oy+(p.v>>1)+1024)/128.f,1};
        }
        strip[36]=strip[0];
        strip[37]=strip[1];
        b.current=blood;
        if (!b.bind(5+7*38) || !Geometry::spriteStrip(out,strip,38)) return false;
        ++painViews;
        ++batches;
    }
    const auto &plan=gameplay->plans[slot];
    for (unsigned i=0;i<plan.count && b.ok;++i) {
        const auto &e=plan.elements[i];
        switch (e.kind) {
        case Plan::Rectangle:
            b.rect(e.x,e.y,e.w,e.h,e.top,e.bottom,e.texture,0,0,e.right,e.lower);
            break;
        case Plan::Text:
            b.label(*e.line,int(e.x),int(e.y),0);
            break;
        case Plan::Scanner:
            b.radar(e.x,e.y,e.w,gameplay->radar[slot]);
            break;
        }
    }
    if (gameplay->demo) b.text(1,"DEMO",320,32,1);
    if (gameplay->visiblePanels&(1u<<slot)) {
        const auto &panel=gameplay->pause[slot];
        const int x=gameplay->pauseX[slot], y=gameplay->pauseY[slot]-48;
        if (panel.pauseView!=Menu::Panel::Other || panel.tabHeading) {
            // main_pageGfx and drawPause use the vertical center and
            // bottom independently. Do not use the six-row editor grid.
            const auto win=GameWindow::player(slot,gameplay->players);
            const bool split=gameplay->players>1;
            auto caption=[&](unsigned font,const char *text,int top,unsigned ink,unsigned shadow,int dx=0) {
                Line<32> line;
                if (!line.Label::layout(*this,b.art,font,text,line.storage,32,false)) {
                    b.ok=false;
                    return;
                }
                b.menuOutline(line,x+dx-line.width/2,top,ink,shadow);
            };
            const auto view=panel.pauseView;
            if (view==Menu::Panel::Paused || view==Menu::Panel::Waiting)
                caption(split ? 0 : 2,"Game Paused",gameplay->pauseY[slot]-10,0x40787880,0x5080);
            if (view==Menu::Panel::Waiting) {
                caption(1,"Awaiting other players",win.bottom-30,0x64646480,0x40);
            } else {
                const int top=win.top+(split ? 8 : 26);
                const char *heading=panel.tabHeading ? panel.lines[0] :
                                    view==Menu::Panel::Paused ? "PAUSE" :
                                    view==Menu::Panel::SetupTab ? "SETUP" : "END GAME";
                caption(split ? 1 : 0,heading,top,0x007f0080,0x00180080);
                const auto tint=menuColor(gameplay->interfaceTicks&32 ? 0x007f0080 : 0x007f0040);
                const int span=int((win.right-win.left)*outputMode.x/outputMode.y)/3;
                if (view!=Menu::Panel::ConfirmEnd) for (unsigned i=0;i<2;++i)
                    b.rect(i ? x+span+12 : x-span-28,top+(split ? 1 : 4),32,8,
                           tint,tint,gameplay->arrows[i],0,0,31.f/32,15.f/16);
                // std_menumake scales each axis separately. Two seats
                // halve the vertical positions but keep the full width.
                const unsigned font=split ? 1 : 2;
                const int row=win.top+(108>>split);
                auto item=[&](unsigned id,const char *text,int cx,int cy) {
                    const bool focus=panel.highlight==int(id);
                    caption(font,text,cy,focus ? Canvas::Heading : 0x64646480,
                            focus ? 0x5080 : 0x40,cx-x);
                };
                if (view==Menu::Panel::SetupTab) {
                    // 0x32aa60 starts at 68. Skip the debug-only first row.
                    const int first=win.top+(68>>split)+(split ? 11 : 14);
                    item(0,"Setup Controls...",x,first);
                    item(1,"Preferences...",x,first+(split ? 11 : 14));
                    if (panel.lines[4][0]) caption(1,panel.lines[4],row+18,0x64646480,0x40);
                } else if (view==Menu::Panel::EndTab) {
                    b.prompt(gameplay->buttons,font,"Press A to end game",x,row,
                             win.right-win.left-24,Canvas::Heading);
                } else if (view==Menu::Panel::ConfirmEnd) {
                    const int offset=140>>(gameplay->players>2);
                    item(0,"Cancel",x-offset,row);
                    item(1,"Confirm",x+offset,row);
                }
            }
        }
        if (panel.challengeResult) {
            // Challenge is single-player. Give the full title and score the
            // same width as the briefing instead of a split-screen panel.
            for (unsigned i=0;i<6;++i) if (panel.lines[i][0])
                b.panelText(i==1 ? 0 : 1,panel.lines[i],x,y+16*i,528);
        } else if (panel.briefing) {
            const auto win=GameWindow::player(slot,gameplay->players);
            const int width=std::min(544,win.right-win.left-24);
            if (panel.lines[1][0]) b.panelText(1,panel.lines[1],x,y,width-16);
            const char *cursor=panel.briefing;
            for (unsigned row=0;row<5 && *cursor;++row) {
                char line[64]{};
                unsigned n=0;
                while (*cursor && *cursor!='\n' && n<63) line[n++]=*cursor++;
                if (*cursor=='\n') ++cursor;
                if (n) b.panelText<64>(1,line,x,y+16+12*row,width-16);
            }
            b.panelText(1,panel.lines[5],x,y+82,width-16);
        } else if (panel.pauseView==Menu::Panel::Other) {
            for (int i=panel.tabHeading ? 1 : 0;i<6;++i) if (panel.lines[i][0]) {
                const auto ink=panel.highlight==i ? Canvas::Heading : Canvas::Normal;
                if (panel.promptRows&(1u<<i))
                    b.prompt(gameplay->buttons,1,panel.lines[i],x,y+i*16,280,ink);
                else b.panelText(1,panel.lines[i],x,y+i*16,280,1,ink);
            }
        }
    }
    b.flush();
    if (b.ok) ++views;
    return b.ok;
}
}
