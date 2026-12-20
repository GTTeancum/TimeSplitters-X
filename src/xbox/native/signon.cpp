#include "signon.h"
#include "hud.h"
#include "run_log.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#define NOMINMAX
#include <windows.h>

namespace tsx {
namespace {
constexpr const char *paths[]={
    "E:\\UDATA\\54530001\\players0.dat",
    "E:\\UDATA\\54530001\\players1.dat"
};
constexpr char keys[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.";
constexpr unsigned done=sizeof(keys)-1;
constexpr unsigned create=16;
}

uint32_t SignOn::Bank::digest() const
{
    const auto *bytes=reinterpret_cast<const unsigned char *>(this);
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<offsetof(Bank,checksum);++i) hash=(hash^bytes[i])*16777619u;
    return hash;
}

void SignOn::load(bool mounted)
{
    if (!mounted) return;
    bool found=false;
    for (auto path:paths) {
        auto f=std::fopen(path,"rb");
        if (!f) continue;
        found=true;
        Bank b{};
        bool valid=std::fread(&b,sizeof b,1,f)==1 && std::fgetc(f)==EOF &&
                   b.format==bank.format && b.checksum==b.digest();
        std::fclose(f);
        for (const auto &p:b.entries) {
            if (p.name[15] || p.preset>2 || p.invert>1 || p.toggleAim>1 || p.toggleCrouch>1)
                valid=false;
            for (char c:p.name) if (c && !std::strchr(keys,c)) valid=false;
        }
        if (valid && b.generation>bank.generation) bank=b;
    }
    writable=!found || bank.generation;
    logStage(writable ? "sign on storage ready" : "invalid sign on storage preserved");
}

bool SignOn::save()
{
    dirty=true;
    if (!writable) return false;
    CreateDirectoryA("E:\\UDATA",nullptr);
    CreateDirectoryA("E:\\UDATA\\54530001",nullptr);
    Bank next=bank;
    ++next.generation;
    next.checksum=next.digest();
    auto f=std::fopen(paths[next.generation&1],"wb");
    if (!f) return false;
    bool ok=std::fwrite(&next,sizeof next,1,f)==1;
    if (std::fclose(f) || !ok) return false;
    bank=next;
    dirty=false;
    return true;
}

void SignOn::reset()
{
    for (auto &s:seat) {
        s=Seat{};
        while (s.index<create && !bank.entries[s.index].name[0]) ++s.index;
    }
}

bool SignOn::taken(unsigned index) const
{
    for (auto &s:seat)
        if (s.page!=List && s.page!=Edit && s.index==index) return true;
    return false;
}

void SignOn::input(Seat &s,unsigned k)
{
    if (!k) return;
    s.error=nullptr;
    const bool back=k&(Y|B|BackButton);
    if (back) { s.page=List; return; }
    if (s.page==Ready) return;
    if (s.page==Remove) {
        if (k&A) {
            bank.entries[s.index]=Profile{};
            save();
            s.page=List;
        }
        return;
    }
    if (s.page==Settings) {
        if (k&Up) s.key=(s.key+4)%5;
        if (k&Down) s.key=(s.key+1)%5;
        if (k&(Left|Right|A)) {
            auto &p=s.draft;
            if (!s.key) p.preset=(p.preset+((k&Left)?2:1))%3;
            if (s.key==1) p.invert^=1;
            if (s.key==2) p.toggleAim^=1;
            if (s.key==3) p.toggleCrouch^=1;
            if (s.key==4 && (k&A)) {
                bank.entries[s.index]=p;
                save();
                s.page=List;
            }
        }
        return;
    }
    if (s.page==Edit) {
        if (k&Up) s.key=(s.key+30)%40;
        if (k&Down) s.key=(s.key+10)%40;
        if (k&Left) s.key=(s.key+39)%40;
        if (k&Right) s.key=(s.key+1)%40;
        unsigned n=std::strlen(s.name);
        if ((k&X) && n) { s.name[n-1]=0; return; }
        if (!(k&A)) return;
        if (s.key!=done) {
            if (n<15 && (n || keys[s.key]!=' ')) s.name[n]=keys[s.key];
            return;
        }
        while (n && s.name[n-1]==' ') s.name[--n]=0;
        if (!n) { s.error="Enter a name"; return; }
        unsigned free=create;
        for (unsigned i=0;i<create;++i) {
            if (!std::strcmp(bank.entries[i].name,s.name)) { s.error="Name already used"; return; }
            if (!bank.entries[i].name[0] && free==create) free=i;
        }
        if (free==create) { s.error="16 Sign Ons reached"; return; }
        s.index=free;
        std::memcpy(bank.entries[free].name,s.name,sizeof s.name);
        save();
        s.page=Ready;
        return;
    }
    if (k&(Up|Down)) {
        do { s.index=(s.index+((k&Up)?16:1))%17; }
        while (s.index<create && !bank.entries[s.index].name[0]);
        return;
    }
    if (s.index==create) {
        if (k&A) {
            s.page=Edit;
            s.key=0;
            std::memset(s.name,0,sizeof s.name);
        }
    } else if (taken(s.index)) s.error="Already in use";
    else if (k&X) s.page=Remove;
    else if (k&White) {
        s.draft=bank.entries[s.index];
        s.key=0;
        s.page=Settings;
    } else if (k&A) s.page=Ready;
}

bool SignOn::tick(const Controllers &pads,const unsigned *ports,unsigned count,bool &cancel)
{
    unsigned ready=0;
    for (unsigned i=0;i<count;++i) {
        auto &s=seat[i];
        const auto k=pads.get(ports[i]).pressed;
        if (s.page==List && (k&(Y|B|BackButton))) { cancel=true; return false; }
        if (s.index<create && !bank.entries[s.index].name[0]) s.index=create;
        input(s,k);
        if (s.page==Ready) ++ready;
    }
    return ready==count;
}

unsigned SignOn::preset(unsigned player) const
{
    return seat[player].page==Ready ? bank.entries[seat[player].index].preset : 0;
}

bool SignOn::preferences(unsigned player,unsigned layout,bool invert,bool aim,bool crouch)
{
    if (seat[player].page!=Ready || layout>2) return false;
    auto &p=bank.entries[seat[player].index];
    p.preset=layout;
    p.invert=invert;
    p.toggleAim=aim;
    p.toggleCrouch=crouch;
    return save();
}

ControlProfile SignOn::controls(unsigned player) const
{
    ControlProfile c{};
    if (seat[player].page!=Ready) return c;
    const auto &p=bank.entries[seat[player].index];
    c.invert=p.invert;
    c.toggleAim=p.toggleAim;
    c.toggleCrouch=p.toggleCrouch;
    using Axis=StickAxis;
    if (p.preset==1) c.normal={Axis::RightY,Axis::LeftX,Axis::LeftY,Axis::RightX};
    if (p.preset==2) {
        c.normal=c.sight={Axis::RightY,Axis::RightX,Axis::LeftY,Axis::LeftX};
        c.primary=LeftTrigger; c.secondary=White; c.interact=Left; c.reload=Up;
        c.aim=RightTrigger; c.zoomIn=Black; c.zoomOut=A; c.crouch=Y;
        c.next=B; c.previous=X;
    }
    return c;
}

void SignOn::draw(Menu &menu,unsigned count) const
{
    menu.seats=count;
    for (unsigned i=0;i<count;++i) {
        const auto &s=seat[i];
        auto &p=menu.panels[i];
        p={};
        p.highlight=p.key=-1;
        auto line=[&](int row,const char *text) {
            std::snprintf(p.lines[row],sizeof p.lines[row],"%s",text);
        };
        std::snprintf(p.lines[0],40,"Player %u",i+1);
        const auto name=s.index==create ? "New Player..." : bank.entries[s.index].name;
        if (s.page==Ready) {
            line(2,name);
            line(3,"Awaiting other players");
            line(5,"Y Back");
        } else if (s.page==Remove) {
            line(2,"Delete Sign On?");
            line(3,name);
            line(5,"A Yes    Y No");
        } else if (s.page==Settings) {
            const auto &d=s.draft;
            std::snprintf(p.lines[1],40,"Controls %u",unsigned(d.preset)+1);
            line(2,d.invert ? "Invert On" : "Invert Off");
            line(3,d.toggleAim ? "Aim Toggle" : "Aim Hold");
            line(4,d.toggleCrouch ? "Crouch Toggle" : "Crouch Hold");
            line(5,"Save");
            p.highlight=s.key+1;
        } else if (s.page==Edit) {
            static_assert(done==39);
            p.key=s.key;
            if (s.name[0]) line(0,s.name);
            for (unsigned j=0;j<4;++j) std::memcpy(p.lines[j+1],keys+j*10,10);
            line(5,"A Select   X Erase   Y Back");
        } else {
            unsigned items[17],n=0,pos=0;
            for (unsigned j=0;j<=create;++j) {
                if (j<create && !bank.entries[j].name[0]) continue;
                if (j==s.index) pos=n;
                items[n++]=j;
            }
            const unsigned start=pos/3*3;
            for (unsigned j=start;j<n && j<start+3;++j)
                line(1+j-start,items[j]==create ? "New Player..." : bank.entries[items[j]].name);
            p.highlight=1+pos-start;
            if (s.index!=create) line(4,"White Controls  X Delete");
            line(5,"A Select   Y Back");
        }
        if (dirty) line(0,"Changes unsaved");
        if (s.error) line(5,s.error);
    }
}
}
