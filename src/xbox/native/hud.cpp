#include "roster.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tsx {
const char *const Hud::assets[20] = {
    "textures/misc/font09.qpm", "textures/misc/font07.qpm",
    "textures/misc/newsfont.qpm", "textures/misc/squarefont.qpm",
    "textures/misc/radarspot.qpm", nullptr,
    "textures/misc/ammo_small.qpm", "textures/misc/ammo_big.qpm",
    "textures/misc/ammo_shell.qpm", "textures/misc/ammo_plasma.qpm",
    "textures/misc/ammo_rocket.qpm", "textures/misc/ammo_granade.qpm",
    nullptr, nullptr, nullptr, "textures/misc/ammo_brick.qpm",
    "textures/misc/ammo_remote.qpm", "textures/misc/ammo_timed.qpm",
    "textures/misc/ammo_prox.qpm", "textures/misc/ammo_tnt.qpm"
};

bool Hud::open(const Textures &textures)
{
    static_assert(sizeof(Font)==889);
    auto file = std::fopen("D:\\levels\\hud.xhf","rb");
    if (!file) return false;
    char magic[4];
    bool valid = std::fread(magic,4,1,file)==1 && !std::memcmp(magic,"XHF1",4) &&
                 std::fread(fonts,sizeof fonts,1,file)==1;
    std::fclose(file);
    if (!valid) return false;
    views = quads = batches = glyphs = textWords = 0;
    for (unsigned i=0;i<4;++i) {
        status[i] = {};
        atlas[i] = textures.find(assets[i]);
        if (atlas[i]==Textures::None) return false;
        for (const auto &g : fonts[i].glyphs)
            if (g.left<0 || g.left>10 || g.right<0 || g.right>10) return false;
    }
    spot = textures.find(assets[4]);
    for (unsigned i=0;i<15;++i)
        icons[i] = assets[i+5] ? textures.find(assets[i+5]) : Textures::None;
    return spot!=Textures::None;
}

namespace {
constexpr uint32_t plain = Textures::None, white = 0x80808080;
using Vertex = Geometry::SpriteVertex;
struct Canvas {
    Commands &out;
    const Textures &art;
    Hud &hud;
    Clip clip;
    MaterialState state{};
    Vertex vertices[4*64];
    unsigned count = 0;
    uint32_t current = plain;
    bool ok = true;

    bool bind(unsigned words)
    {
        Draw d{};
        d.texture = current;
        d.material[0] = d.material[1] = 1;
        Pass pass{};
        pass.blend = Blend::Alpha;
        pass.depthTest = pass.depthWrite = false;
        return out.reserve(128+words) && state.bind(out,art,d,pass,clip);
    }
    void flush()
    {
        if (!ok || !count) return;
        ok = bind(5+28*count) && Geometry::sprites(out,vertices,count);
        if (ok) { hud.quads += count; ++hud.batches; }
        count = 0;
    }
    void push(uint32_t texture, Vertex a, Vertex b, Vertex c, Vertex d)
    {
        if (texture!=current || count==64) flush();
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
    void text(unsigned index,const char *s,int x,int y,int align)
    {
        const auto &f = hud.fonts[index];
        const unsigned half = index==2;
        Surface a{};
        if (!art.surface(hud.atlas[index],a)) { ok=false; return; }
        const float du=1.f/a.pitchWidth, dv=1.f/a.pitchHeight;
        int pen[64], n=0, width=0;
        for (;n<64 && s[n];++n) {
            if (s[n]<32 || s[n]>126) { ok=false; return; }
            const auto &g=f.glyphs[s[n]-32];
            pen[n]=width;
            int k=s[n+1]>=32 && s[n+1]<=126 ? f.pairs[g.right*11+f.glyphs[s[n+1]-32].left] : 0;
            width+=(g.w+g.spacing+k)>>half;
        }
        x-=(width-1)*align/2;
        flush();
        if (!ok) return;
        constexpr uint32_t outline=0x80000000;
        for (int i=0;i<n;++i) {
            const auto &g=f.glyphs[s[i]-32];
            rect(x+pen[i],y+(g.top>>half),g.w>>half,g.h>>half,
                 outline,outline,hud.atlas[index],g.x*du,g.y*dv,(g.x+g.w)*du,(g.y+g.h)*dv);
        }
        if (!count) return;
        const unsigned words=Geometry::textWords(count);
        ok=bind(words) && Geometry::outlined(out,vertices,count,white);
        if (!ok) return;
        hud.quads+=5*count;
        hud.batches+=5;
        hud.glyphs+=count;
        hud.textWords+=words;
        count=0;
    }
    void panel(int x,int y,int w,uint32_t rgb,const char *title,const char *number)
    {
        rect(x,y,w,9,0x70000000|rgb,0x70000000|rgb);
        rect(x,y+9,w,13,0x70000000|rgb,0x08000000|rgb);
        text(2,title,x+w/2,y+1,1);
        text(3,number,x+w/2,y+10,1);
    }
    void radar(float x,float y,float radius,const Character *actors,unsigned size,
               unsigned self,const PlayerView &view)
    {
        Vertex center{x,y,1,0x7f006400,0,0,1};
        Vertex edge{x+radius,y,1,0x00006400,0,0,1};
        for (int i=1;i<=16;++i) {
            float angle=i*0.392699082f;
            Vertex next{x+radius*std::cos(angle),y+0.5f*radius*std::sin(angle),1,0x00006400,0,0,1};
            push(plain,center,edge,next,center);
            edge=next;
        }
        float yaw=(view.yaw+view.yawOffset)*0.01745329252f;
        float c=std::cos(yaw), s=std::sin(yaw);
        const auto team=actors[self].settings.team;
        for (unsigned i=0;i<size;++i) {
            if (i==self || !actors[i].active) continue;
            float dx=(actors[i].feet.x-view.feet.x)/50, dz=(actors[i].feet.z-view.feet.z)/50;
            float d2=dx*dx+dz*dz;
            float scale=d2>radius*radius ? radius/std::sqrt(d2) : 1;
            uint32_t color=team && team==actors[i].settings.team ? 0x80008000 : 0x80800000;
            rect(x+(dx*c-dz*s)*scale-2,y-(dx*s+dz*c)*scale*0.5f-1,4,2,color,color,hud.spot);
        }
        rect(x-2,y-1,4,2,white,white,hud.spot);
    }
};
}

bool Menu::paint(Commands &out,const Camera &camera,unsigned,void *context)
{
    Menu &m=*static_cast<Menu *>(context);
    Canvas b{out,*m.art,*m.fonts,camera.viewport};
    if (!m.rows) {
        for (unsigned i=0;i<3;++i) {
            Surface s{};
            if (!m.art->surface(m.logo[i],s)) return false;
            b.rect(256*i,0,s.width,224,white,white,m.logo[i],0,0,
                   float(s.width)/s.pitchWidth,float(s.height)/s.pitchHeight);
        }
        b.text(0,"PRESS START",320,188,1);
    } else if (m.brief) {
        b.rect(12,12,616,200,0x70102038,0x70000814);
        b.text(0,m.labels[1],320,22,1);
        const char *p=m.brief;
        for (int y=52;*p && y<200;y+=18) {
            char line[65]{};
            unsigned n=0;
            while (*p && *p!='\n' && n<64) line[n++]=*p++;
            if (*p=='\n') ++p;
            b.text(0,line,320,y,1);
        }
    } else {
        int top=112-int(m.rows)*10;
        b.rect(112,top-8,416,m.rows*20+16,0x70102038,0x70000814);
        b.rect(116,top+20*m.row,408,19,0x683080c0,0x680c3050);
        for (unsigned i=0;i<m.rows;++i) b.text(0,m.labels[i],320,top+i*20+4,1);
    }
    b.flush();
    return b.ok;
}

bool Hud::draw(Commands &out,const Camera &camera,unsigned slot,Roster &r)
{
    if (slot>=r.local || !Geometry::overlay(out)) return false;
    auto &game=r.session.game();
    auto &inv=r.equipment(slot);
    const auto &a=r.actors[slot];
    Canvas b{out,game.environment().art(),*this,camera.viewport};
    const auto win=GameWindow::player(slot,r.local);
    int sx=r.local>2, sy=r.local>1;
    int left=win.left+(32>>sx), w=160>>sx, h=8>>sy;
    auto &st=status[slot];
    st.damageTicks-=std::min(st.damageTicks,unsigned(r.time.elapsed));
    st.scoreTicks-=std::min(st.scoreTicks,unsigned(r.time.elapsed));
    const float hp=std::clamp(inv.health,0.f,1.f), armour=std::clamp(inv.armour,0.f,1.f);
    if (st.health>hp && !st.damageTicks) st.damageTicks=127;
    if (!st.damageTicks || hp>=st.health || !a.active) { st.health=hp; st.damageTicks=0; }
    if (a.active) {
        int top=win.top+h;
        b.rect(left,top,w,h,0x64282828,0x64282828);
        uint32_t color=0x60000064|(unsigned(50+50*armour)<<8);
        b.rect(left,top,w*armour,h,color,color);
        top+=h+1;
        b.rect(left,top,w,h,0x64282828,0x64282828);
        if (st.damageTicks) {
            color=0x007f7f7f|(st.damageTicks<<24);
            b.rect(left+w*hp,top,w*(st.health-hp),h,color,color);
        }
        color=0x60000000|(unsigned(hp<.5f ? 127 : 127-127*hp)<<16)|
              (unsigned(hp<.5f ? 127*hp : 127)<<8)|unsigned(30-30*hp);
        b.rect(left,top,w*hp,h,color,color);
        if (r.rules.flags&2) {
            int radius=sx ? 40 : 50;
            b.radar(win.right-8-radius,win.top+4+radius/2,radius,r.actors.get(),r.count,
                    slot,game.local().views[slot]);
        }
    }
    char buf[32];
    if (r.rules.mode==6) {
        if (r.time.level<r.stand.noticeUntil)
            std::snprintf(buf,sizeof buf,"BONUS %u",r.stand.bonus);
        else std::snprintf(buf,sizeof buf,"WAVE %u",r.stand.number);
        b.text(1,buf,(win.left+win.right)/2,win.top+(r.scenario ? 42 : 8),1);
    }
    if (r.scenario) {
        r.scenario->format(buf,sizeof buf,r.challengeValue);
        b.text(0,buf,320,8,1);
        if (r.objective.deadline) {
            // Challenge deadlines expire on the first tick past the limit.
            const unsigned seconds=(r.standings.remainingTicks+58)/60;
            std::snprintf(buf,sizeof buf,"%u:%02u",seconds/60,seconds%60);
            b.text(0,buf,320,24,1);
        }
    } else if (r.rules.mode!=7 && a.teamRank<r.standings.teamCount) {
        constexpr uint32_t palette[]={0x107f10,0x7f1010,0x203f7f,0x7f7f00,0x107f10};
        uint32_t rgb=a.settings.hudColor ? a.settings.hudColor&0xffffff :
                     palette[a.settings.team<=4 ? a.settings.team : 0];
        int y=win.top+(sy ? 14 : 26);
        int score=r.standings.teams[a.teamRank].score;
        if (st.score!=score) { st.score=score; st.scoreTicks=304; }
        bool last=r.rules.mode==6, timed=r.rules.mode==1;
        int width=timed ? 100 : 54;
        int slide=last ? width+4 : (width+4)*int(std::min(32u,std::min(st.scoreTicks,304-st.scoreTicks)))/32;
        if (slide) {
            if (timed) std::snprintf(buf,sizeof buf,"%d:%02d",score/3600,score/60%60);
            else std::snprintf(buf,sizeof buf,"%d",score);
            b.panel(left+slide-width-4,y,width,rgb,"SCORE",buf);
        }
        if (!last) {
            unsigned rank=a.teamRank+1, digit=rank%10;
            const char *suffix=rank%100>=11 && rank%100<=13 ? "th" :
                               digit==1 ? "st" : digit==2 ? "nd" : digit==3 ? "rd" : "th";
            std::snprintf(buf,sizeof buf,"%u%s",rank,suffix);
            b.panel(left+slide,y,54,rgb,"RANK",buf);
        }
    }
    if (a.active && inv.selected) {
        const auto &gear=game.map().equipment(inv.selected);
        unsigned group=gear.group;
        if (group<15 && icons[group]!=plain) {
            Surface icon{};
            if (!b.art.surface(icons[group],icon)) return false;
            int margin=sx ? 60 : 80;
            int x=gear.hands==2 && inv.leftAvailable ? win.left+margin : win.right-margin;
            int y=win.bottom-(sy ? 14 : 20);
            b.rect(x-16,y-2*sy,icon.width,icon.height/2,white,white,icons[group],
                   0,0,float(icon.width)/icon.pitchWidth,float(icon.height)/icon.pitchHeight);
            std::snprintf(buf,sizeof buf,"%u",inv.reserve[group]);
            b.text(sy,buf,x+16,y+2,0);
            if (gear.capacity>0) {
                std::snprintf(buf,sizeof buf,"%u",inv.loaded[group]);
                b.text(sy,buf,x-20,y+2,2);
            }
        }
    }
    if (!r.time.elapsed) {
        b.rect(win.left,win.top,win.right-win.left,win.bottom-win.top,0x48000000,0x48000000);
        b.text(0,"PAUSED",(win.left+win.right)/2,(win.top+win.bottom)/2-10,1);
        b.text(1,"START  RESUME    BACK  QUIT",(win.left+win.right)/2,(win.top+win.bottom)/2+4,1);
    }
    b.flush();
    if (b.ok) ++views;
    return b.ok;
}
}
