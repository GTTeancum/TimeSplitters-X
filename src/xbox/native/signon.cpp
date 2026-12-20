#include "signon.h"
#include "hud.h"
#include "run_log.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#define NOMINMAX
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>
#include <algorithm>
#include <new>

namespace tsx {
namespace {
constexpr const char *paths[]={
    "E:\\UDATA\\54530001\\players0.dat",
    "E:\\UDATA\\54530001\\players1.dat"
};
// stringeditStart / stringeditTick. The bottom row has four wide keys.
constexpr char keys[][45]={"ABCDEFGHIJKLMNOPQRSTUVWXYZ+-.()&?1234567890!",
                           "abcdefghijklmnopqrstuvwxyz+-.()&?1234567890!"};
constexpr unsigned command(unsigned key)
{
    return key<44 ? key : key<47 ? 44 : key<51 ? 47 : key<53 ? 51 : 53;
}
bool validCharacter(char c)
{
    return c==' ' || std::strchr(keys[0],c) || std::strchr(keys[1],c);
}
constexpr unsigned create=16;
struct Binding { uint32_t button; const char *label; };
constexpr Binding bindings[]={
    {Up,"Up"},{Down,"Down"},{Left,"Left"},{Right,"Right"},
    {Y,"Y"},{A,"A"},{X,"X"},{B,"B"},{White,"White"},{Black,"Black"},
    {LeftTrigger,"LT"},{RightTrigger,"RT"},{LeftClick,"Left Click"},{RightClick,"Right Click"}
};
constexpr unsigned bindingCount=sizeof(bindings)/sizeof(bindings[0]);
constexpr uint32_t ControlProfile::*actions[]={
    &ControlProfile::aim,&ControlProfile::zoomIn,&ControlProfile::zoomOut,
    &ControlProfile::primary,&ControlProfile::secondary,&ControlProfile::reload,
    &ControlProfile::crouch,&ControlProfile::interact,&ControlProfile::previous,&ControlProfile::next
};
uint32_t checksumOf(const void *data,unsigned size)
{
    const auto *bytes=static_cast<const unsigned char *>(data);
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<size;++i) hash=(hash^bytes[i])*16777619u;
    return hash;
}
}

uint32_t SignOn::Bank::digest() const
{
    return checksumOf(this,offsetof(Bank,checksum));
}

void SignOn::load(bool mounted)
{
    if (!mounted) return;
    bool found=false;
    for (auto path:paths) {
        auto f=std::fopen(path,"rb");
        if (!f) continue;
        found=true;
        struct LegacyBank {
            uint32_t format,generation;
            LegacyProfile entries[16];
            uint32_t checksum;
        };
        struct CharacterBank {
            uint32_t format,generation;
            uint8_t entries[16][44];
            uint32_t checksum;
        };
        struct SightBank {
            uint32_t format,generation;
            uint8_t entries[16][43];
            uint32_t checksum;
        };
        struct FeedbackBank {
            uint32_t format,generation;
            uint8_t entries[16][42];
            uint32_t checksum;
        };
        struct CustomBank {
            uint32_t format,generation;
            uint8_t entries[16][40];
            uint32_t checksum;
        };
        static_assert(offsetof(Profile,motors)==40 && sizeof(LegacyBank)==332 &&
                      sizeof(CustomBank)==652 && sizeof(FeedbackBank)==684 &&
                      offsetof(Profile,autoAim)==42 && sizeof(SightBank)==700 &&
                      offsetof(Profile,character)==43 && sizeof(CharacterBank)==716 &&
                      sizeof(Profile)==44 && offsetof(Bank,history)==712 &&
                      sizeof(Lifetime)==524 && offsetof(Bank,handicaps)==25864 &&
                      offsetof(Bank,solo)==25880 && offsetof(Bank,challenges)==27608 &&
                      offsetof(Bank,names)==31064 && offsetof(Bank,coop)==31560 &&
                      offsetof(Bank,legacyCoop)==33288 && sizeof(Bank)==33296);
        Bank b{};
        const auto size=std::fread(&b,1,sizeof b,f);
        const bool exact=std::fgetc(f)==EOF && !std::ferror(f);
        std::fclose(f);
        bool valid=exact && size==sizeof b && b.format==bank.format && b.checksum==b.digest();
        if (exact && size==offsetof(Bank,coop)+4 && b.format==0x414e5354) {
            valid=b.coop[0][0][0]==checksumOf(&b,offsetof(Bank,coop));
            b.coop[0][0][0]=0;
            b.format=bank.format;
        }
        if (exact && size==offsetof(Bank,names)+4 && b.format==0x394e5354) {
            uint32_t checksum;
            std::memcpy(&checksum,b.names,4);
            valid=checksum==checksumOf(&b,offsetof(Bank,names));
            std::memset(b.names,0,sizeof b.names);
            b.format=bank.format;
        }
        // TSN8 only saved shared Challenge records. Leave personal wins
        // empty until that profile actually completes the challenge.
        if (exact && size==offsetof(Bank,challenges)+4 && b.format==0x384e5354) {
            valid=b.challenges[0][0].wins==checksumOf(&b,offsetof(Bank,challenges));
            b.challenges[0][0]={};
            b.format=bank.format;
            b.checksum=b.digest();
        }
        // TSN7 had only shared campaign times. No individual can be
        // credited for those clears. Keep the existing shared records.
        if (exact && size==offsetof(Bank,solo)+4 && b.format==0x374e5354) {
            valid=b.solo[0][0][0]==checksumOf(&b,offsetof(Bank,solo));
            b.solo[0][0][0]=0;
            b.format=bank.format;
            b.checksum=b.digest();
        }
        // TSN6 ends with its checksum in the first four bytes of the new
        // handicap array. Validate that prefix in place before replacing it.
        if (exact && size==offsetof(Bank,handicaps)+4 && b.format==0x364e5354) {
            uint32_t checksum;
            std::memcpy(&checksum,b.handicaps,4);
            valid=checksum==checksumOf(&b,offsetof(Bank,handicaps));
            std::memset(b.handicaps,3,sizeof b.handicaps);
            b.format=bank.format;
            b.checksum=b.digest();
        }
        auto migrate=[&](auto &old) {
            std::memcpy(&old,&b,sizeof old);
            valid=old.checksum==checksumOf(&old,sizeof old-sizeof old.checksum);
            b=Bank{};
            b.generation=old.generation;
            for (unsigned i=0;i<16;++i)
                std::memcpy(&b.entries[i],old.entries[i],sizeof old.entries[i]);
            b.checksum=b.digest();
        };
        if (exact && size==sizeof(CharacterBank) && b.format==0x354e5354) {
            CharacterBank old{};
            migrate(old);
        } else if (exact && size==sizeof(SightBank) && b.format==0x344e5354) {
            SightBank old{};
            migrate(old);
        } else if (exact && size==sizeof(FeedbackBank) && b.format==0x334e5354) {
            FeedbackBank old{};
            migrate(old);
        } else if (exact && size==sizeof(CustomBank) && b.format==0x324e5354) {
            CustomBank old{};
            migrate(old);
        }
        if (exact && size==sizeof(LegacyBank) && b.format==0x314e5354) {
            LegacyBank old{};
            std::memcpy(&old,&b,sizeof old);
            valid=old.checksum==checksumOf(&old,offsetof(LegacyBank,checksum));
            b=Bank{};
            b.generation=old.generation;
            for (unsigned i=0;i<16;++i) {
                if (old.entries[i].preset>2) valid=false;
                b.entries[i].base=old.entries[i];
            }
            b.checksum=b.digest();
        }
        if (b.legacyCoop&~0xffffu) valid=false;
        for (auto h:b.handicaps) if (h>6) valid=false;
        for (const auto &p:b.entries) if (!p.valid()) valid=false;
        if (!valid) continue;
        for (unsigned i=0;i<16;++i) {
            auto &name=b.names[i];
            const auto &prefix=b.entries[i].base.name;
            if (size<=offsetof(Bank,names)+4) std::memcpy(name,prefix,sizeof prefix);
            if (size!=sizeof b && prefix[0]) b.legacyCoop|=1u<<i;
            if (name[30] || std::strncmp(name,prefix,15)) valid=false;
            for (char c:name) if (c && !validCharacter(c)) valid=false;
        }
        if (valid && b.generation>bank.generation) {
            b.checksum=b.digest();
            bank=b;
        }
    }
    writable=!found || bank.generation;
    logStage(writable ? "sign on storage ready" : "invalid sign on storage preserved");
}

void SignOn::Snapshot::exchange(Bank &b,unsigned id)
{
    std::swap(history,b.history[id]);
    std::swap(solo,b.solo[id]);
    std::swap(coop,b.coop[id]);
    std::swap(challenges,b.challenges[id]);
}

bool SignOn::stageResults(unsigned players)
{
    if (!players || players>4) return false;
    for (unsigned i=0;i<players;++i) {
        const auto id=seat[i].index;
        if (seat[i].page!=Ready || id>=16) return false;
        // A retry can add more results before returning to the front end.
        if (prior[id]) continue;
        auto *p=new(std::nothrow) Snapshot;
        if (!p) return false;
        std::memcpy(p->history,bank.history[id],sizeof p->history);
        std::memcpy(p->solo,bank.solo[id],sizeof p->solo);
        std::memcpy(p->coop,bank.coop[id],sizeof p->coop);
        std::memcpy(p->challenges,bank.challenges[id],sizeof p->challenges);
        prior[id].reset(p);
    }
    prompts=(1u<<players)-1;
    return true;
}

bool SignOn::update(unsigned player,bool accept)
{
    if (player>=4 || player!=nextUpdate()) return false;
    const unsigned id=seat[player].index;
    if (id>=16 || !prior[id]) return false;
    const bool ok=!accept || save(id);
    char line[112];
    const int n=std::snprintf(line,sizeof line,
        "[TS:update] seat=%u accept=%u success=%u generation=%u\n",
        player+1,unsigned(accept),unsigned(ok),unsigned(bank.generation));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    if (!ok) return false;
    if (accept) prior[id].reset();
    prompts&=~(1u<<player);
    return true;
}

bool SignOn::save(unsigned approved)
{
    // The bank contains all 16 profiles. Exclude every unapproved result
    // for the duration of the synchronous write, even on a controls save.
    auto exchange=[&]() {
        for (unsigned id=0;id<16;++id)
            if (prior[id] && id!=approved) prior[id]->exchange(bank,id);
    };
    exchange();
    const bool ok=writeBank();
    exchange();
    return ok;
}

bool SignOn::writeBank()
{
    dirty=true;
    if (!writable) return false;
    CreateDirectoryA("E:\\UDATA",nullptr);
    CreateDirectoryA("E:\\UDATA\\54530001",nullptr);
    // Reuse the in-memory bank instead of copying every player's history
    // onto the game stack. Retry the same slot if a write fails.
    const auto f=CreateFileA(paths[(bank.generation+1)&1],GENERIC_WRITE,0,nullptr,
                             CREATE_ALWAYS,FILE_FLAG_WRITE_THROUGH,nullptr);
    if (f==INVALID_HANDLE_VALUE) return false;
    ++bank.generation;
    bank.checksum=bank.digest();
    DWORD bytes=0;
    IO_STATUS_BLOCK io{};
    const bool written=WriteFile(f,&bank,sizeof bank,&bytes,nullptr) && bytes==sizeof bank &&
                       NT_SUCCESS(NtFlushBuffersFile(f,&io));
    if (!CloseHandle(f) || !written) {
        --bank.generation;
        return false;
    }
    dirty=false;
    return true;
}

void SignOn::reset()
{
    // Declined updates remain playable until sign-out. Re-selecting the
    // name starts from its last confirmed results.
    for (unsigned i=0;i<16;++i) if (prior[i]) {
        prior[i]->exchange(bank,i);
        prior[i].reset();
    }
    prompts=0;
    for (auto &s:seat) {
        s=Seat{};
        while (s.index<create && !bank.entries[s.index].base.name[0]) ++s.index;
    }
}

bool SignOn::taken(unsigned index) const
{
    for (auto &s:seat)
        if (s.page!=List && s.page!=Edit && s.index==index) return true;
    return false;
}

void SignOn::input(Seat &s,unsigned k,const Menu &menu)
{
    if (!k) return;
    s.error=nullptr;
    const bool back=k&(Y|B|BackButton);
    if (back && s.page!=Settings) { s.page=List; return; }
    if (s.page==Ready) return;
    if (s.page==Remove) {
        if (k&A) {
            bank.entries[s.index]=Profile{};
            std::memset(bank.names[s.index],0,sizeof bank.names[s.index]);
            bank.handicaps[s.index]=3;
            for (auto &stats:bank.history[s.index]) stats={};
            for (auto &entry:bank.challenges[s.index]) entry={};
            std::memset(bank.solo[s.index],0,sizeof bank.solo[s.index]);
            std::memset(bank.coop[s.index],0,sizeof bank.coop[s.index]);
            bank.legacyCoop&=~(1u<<s.index);
            save();
            s.page=List;
        }
        return;
    }
    if (s.page==Options) {
        if (k&(Up|Down)) s.key^=1;
        else if (k&A) {
            s.editor=Editor{};
            s.editor.draft=bank.entries[s.index];
            s.editor.preferences=s.key!=0;
            s.page=Settings;
        }
        return;
    }
    if (s.page==Settings) {
        const auto result=s.editor.input(k);
        if (result==Editor::Accept) {
            bank.entries[s.index]=s.editor.draft;
            if (!save()) s.error="Changes unsaved";
        }
        if (result!=Editor::Editing) s.page=Options;
        return;
    }
    if (s.page==Edit) {
        const unsigned selected=command(s.key);
        if (k&(Left|Right)) {
            const unsigned row=s.key/11*11;
            do { s.key=row+(s.key+(k&Left ? 10 : 1))%11; }
            while (command(s.key)==selected);
            return;
        }
        if (k&(Up|Down)) { s.key=(s.key+(k&Up ? 44 : 11))%55; return; }
        unsigned n=std::strlen(s.name);
        if ((k&X) || ((k&A) && selected==51)) {
            if (n) s.name[n-1]=0;
            return;
        }
        if (!(k&A)) return;
        if (selected==44) { s.lower=!s.lower; return; }
        if (selected!=53) {
            if (n==30) { s.error="Name too long"; return; }
            s.name[n]=selected==47 ? ' ' : keys[s.lower][selected];
            s.name[n+1]=0;
            Hud::Line<30> line;
            if (!line.layout(*menu.fonts,*menu.art,1,s.name) || line.width>174) {
                s.name[n]=0;
                s.error="Name too long";
            }
            return;
        }
        while (n && s.name[n-1]==' ') s.name[--n]=0;
        if (!n) { s.error="Enter a name"; return; }
        unsigned free=create;
        for (unsigned i=0;i<create;++i) {
            if (!std::strcmp(bank.names[i],s.name)) { s.error="Name already used"; return; }
            if (!bank.entries[i].base.name[0] && free==create) free=i;
        }
        if (free==create) { s.error="16 Sign Ons reached"; return; }
        s.index=free;
        std::memcpy(bank.names[free],s.name,sizeof s.name);
        std::memcpy(bank.entries[free].base.name,s.name,15);
        save();
        s.page=Ready;
        return;
    }
    if (k&(Up|Down)) {
        do { s.index=(s.index+((k&Up)?16:1))%17; }
        while (s.index<create && !bank.entries[s.index].base.name[0]);
        return;
    }
    if (s.index==create) {
        if (k&A) {
            s.page=Edit;
            s.lower=false;
            logStage("sign on keyboard opened");
            s.key=0;
            std::memset(s.name,0,sizeof s.name);
        }
    } else if (taken(s.index)) s.error="Already in use";
    else if (k&X) s.page=Remove;
    else if (k&White) {
        s.key=0;
        s.page=Options;
    } else if (k&A) s.page=Ready;
}

bool SignOn::tick(const unsigned *keys,const unsigned *ports,unsigned count,bool &cancel,const Menu &menu)
{
    unsigned ready=0;
    for (unsigned i=0;i<count;++i) {
        auto &s=seat[i];
        const auto k=keys[ports[i]];
        if (s.page==List && (k&(Y|B|BackButton))) { cancel=true; return false; }
        if (s.index<create && !bank.entries[s.index].base.name[0]) s.index=create;
        input(s,k,menu);
        if (s.page==Ready) ++ready;
    }
    return ready==count;
}

const char *SignOn::name(unsigned player) const
{
    const auto &s=seat[player];
    return s.page==Ready ? bank.names[s.index] : "";
}

unsigned SignOn::character(unsigned player) const
{
    const auto &s=seat[player];
    return s.page==Ready ? bank.entries[s.index].character : 255;
}

unsigned SignOn::handicap(unsigned player) const
{
    const auto &s=seat[player];
    return s.page==Ready ? bank.handicaps[s.index] : 3;
}

bool SignOn::rememberCharacters(const unsigned *choices,const unsigned *handicaps,unsigned count)
{
    for (unsigned i=0;i<count;++i) {
        const auto &s=seat[i];
        if (s.page!=Ready || choices[i]>=80 || handicaps[i]>6) return false;
        auto &h=bank.handicaps[s.index];
        if (h!=handicaps[i]) { h=uint8_t(handicaps[i]); dirty=true; }
        auto &id=bank.entries[s.index].character;
        if (id!=choices[i]) { id=uint8_t(choices[i]); dirty=true; }
    }
    return !dirty || save();
}

SignOn::Editor SignOn::edit(unsigned player,bool preferences) const
{
    Editor editor{};
    editor.preferences=preferences;
    if (seat[player].page==Ready) {
        editor.profile=seat[player].index;
        editor.draft=bank.entries[editor.profile];
    }
    return editor;
}

bool SignOn::apply(unsigned player,const Editor &editor)
{
    const auto &s=seat[player];
    if (s.page!=Ready || s.index!=editor.profile || !editor.draft.valid()) return false;
    auto &p=bank.entries[s.index];
    if (std::strcmp(p.base.name,editor.draft.base.name)) return false;
    p=editor.draft;
    return save();
}

bool SignOn::Profile::valid() const
{
    if (character!=255 && character>=80) return false;
    if (base.name[15] || base.preset>3 || base.invert>1 || base.toggleAim>1 ||
        base.toggleCrouch>1 || centre>1 || autoSwitch>2 || motors>1 || vibration>3 || autoAim>1) return false;
    for (char c:base.name) if (c && !validCharacter(c)) return false;
    for (auto axis:axes) if (axis>1) return false;
    for (auto button:buttons) if (button>=bindingCount) return false;
    return true;
}

ControlProfile SignOn::Profile::controls() const
{
    ControlProfile c{};
    c.invert=base.invert;
    c.toggleAim=base.toggleAim;
    c.toggleCrouch=base.toggleCrouch;
    c.centre=centre;
    c.autoSwitch=autoSwitch;
    c.motors=motors;
    c.autoAim=autoAim;
    c.vibration=vibration;
    using Axis=StickAxis;
    if (base.preset==1) c.normal={Axis::RightY,Axis::LeftX,Axis::LeftY,Axis::RightX};
    if (base.preset==2) {
        c.normal=c.sight={Axis::RightY,Axis::RightX,Axis::LeftY,Axis::LeftX};
        c.primary=LeftTrigger; c.secondary=White; c.interact=Left; c.reload=Up;
        c.aim=RightTrigger; c.zoomIn=Black; c.zoomOut=A; c.crouch=Y;
        c.next=B; c.previous=X;
    }
    if (base.preset==3) {
        auto sticks=[&](unsigned i) -> StickLayout {
            return {axes[i] ? Axis::RightY : Axis::LeftY,
                    axes[i+2] ? Axis::RightX : Axis::LeftX,
                    axes[i+3] ? Axis::RightY : Axis::LeftY,
                    axes[i+1] ? Axis::RightX : Axis::LeftX};
        };
        c.normal=sticks(0);
        c.sight=sticks(4);
        for (unsigned i=0;i<10;++i) c.*actions[i]=bindings[buttons[i]].button;
    }
    return c;
}

ControlProfile SignOn::controls(unsigned player) const
{
    const auto &s=seat[player];
    return s.page==Ready ? bank.entries[s.index].controls() : ControlProfile{};
}

constexpr SignOn::Editor::Result SignOn::Editor::change(unsigned k)
{
    const bool back=k&(Y|B|BackButton|StartButton);
    const unsigned last=bindingsOpen ? 18 : preferences ? (draft.motors ? 3 : 2) : 4;
    auto step=[&](uint8_t &value,unsigned count) {
        value=(value+((k&Left) ? count-1 : 1))%count;
    };
    if (back) {
        if (!bindingsOpen) return changed ? Accept : Cancel;
        // setupcontrols_pageTick restores the snapshot taken by setup_pageTick.
        draft=beforeBindings;
        bindingsOpen=false;
        row=0;
    } else if (k&Up) row=row ? row-1 : last;
    else if (k&Down) row=row==last ? 0 : row+1;
    else if (bindingsOpen) {
        if (row==18) {
            if (k&A) {
                bindingsOpen=false;
                changed=true;
                row=0;
            }
        } else if (k&(Left|Right|A)) {
            if (row<8) draft.axes[row]^=1;
            else step(draft.buttons[row-8],bindingCount);
        }
    } else if (!preferences && !row && (k&A)) {
        if (draft.base.preset==3) {
            beforeBindings=draft;
            bindingsOpen=true;
        }
    } else if (k&(Left|Right|A)) {
        changed=true;
        if (preferences) {
            switch (row) {
            case 0: draft.autoAim^=1; break;
            case 1: step(draft.autoSwitch,3); break;
            case 2: draft.motors^=1; break;
            case 3: step(draft.vibration,4); break;
            }
        } else {
            switch (row) {
            case 0: step(draft.base.preset,4); break;
            case 1: draft.base.invert^=1; break;
            case 2: draft.base.toggleAim^=1; break;
            case 3: draft.base.toggleCrouch^=1; break;
            case 4: draft.centre^=1; break;
            }
        }
    }
    return Editing;
}

SignOn::Editor::Result SignOn::Editor::input(unsigned k)
{
    static_assert([] {
        Editor e{};
        if (!e.draft.base.invert || e.draft.base.preset!=3) return false;
        e.change(Down); e.change(A); e.change(Up);
        e.change(A); e.change(Right); e.change(Y);
        if (e.bindingsOpen || e.draft.axes[0] || e.draft.base.invert) return false;
        e.change(A); e.change(Right); e.change(Up); e.change(A);
        if (e.bindingsOpen || !e.draft.axes[0] || e.change(Y)!=Accept) return false;
        e.preferences=true;
        e.change(Up); e.change(Left);
        e.change(Up); e.change(A); e.change(Down);
        if (e.row || e.draft.motors || e.draft.vibration!=2) return false;
        e.change(Up); e.change(A); e.change(Down);
        return e.row==3 && e.draft.motors && e.draft.vibration==2 && e.draft.axes[0];
    }());
    return change(k);
}

void SignOn::Editor::draw(char (&lines)[6][40],int &highlight) const
{
    if (bindingsOpen) {
        constexpr const char *labels[]={
            "Run","Turn","Side step","Look","Run (Aiming)","Turn (Aiming)",
            "Side step (Aiming)","Look (Aiming)","Aim","Zoom In","Zoom Out",
            "Fire","Alternate Fire","Manual Reload","Crouch","Activate","Prev. Weapon","Next Weapon"
        };
        const unsigned first=row<2 ? 0 : row>16 ? 14 : row-2;
        highlight=1+row-first;
        std::snprintf(lines[0],40,"Custom   %u/19   Y Cancel",row+1);
        for (unsigned j=0;j<5;++j) {
            const unsigned i=first+j;
            if (i==18) std::snprintf(lines[j+1],40,"Accept Changes");
            else {
                const auto value=i<8 ? (draft.axes[i] ? "Right Stick" : "Left Stick")
                                     : bindings[draft.buttons[i-8]].label;
                std::snprintf(lines[j+1],40,"%s  %s",labels[i],value);
            }
        }
        return;
    }
    highlight=1+row;
    if (preferences) {
        constexpr const char *modes[]={"Off","Fire","Hit","Fire&Hit"};
        constexpr const char *pickup[]={"Always","Never","Best"};
        std::snprintf(lines[0],40,"Preferences    Y Back");
        std::snprintf(lines[1],40,"Auto Aim  %s",draft.autoAim ? "Yes" : "No");
        std::snprintf(lines[2],40,"Weapon Change  %s",pickup[draft.autoSwitch]);
        std::snprintf(lines[3],40,"Vibration  %s",draft.motors ? "Yes" : "No");
        if (draft.motors) std::snprintf(lines[4],40,"Vibration mode  %s",modes[draft.vibration]);
        return;
    }
    constexpr const char *layouts[]={"Preset A","Preset B","Preset C","Custom"};
    std::snprintf(lines[0],40,"Setup Controls   Y Back%s",
                  !row && draft.base.preset==3 ? "   A Edit" : "");
    std::snprintf(lines[1],40,"Configuration  < %s >",layouts[draft.base.preset]);
    std::snprintf(lines[2],40,"Inverse Look  %s",draft.base.invert ? "Yes" : "No");
    std::snprintf(lines[3],40,"Aim Mode  %s",draft.base.toggleAim ? "Toggle" : "Hold");
    std::snprintf(lines[4],40,"Crouch Mode  %s",draft.base.toggleCrouch ? "Toggle" : "Hold");
    std::snprintf(lines[5],40,"Auto Lookahead  %s",draft.centre ? "Yes" : "No");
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
        const auto name=s.index==create ? "New Player..." : bank.names[s.index];
        if (s.page==Ready) {
            line(2,name);
            line(3,"Awaiting other players");
            line(5,"Y Back");
        } else if (s.page==Remove) {
            line(2,"Delete Sign On?");
            line(3,name);
            line(5,"A Yes    Y No");
        } else if (s.page==Options) {
            line(0,name);
            line(2,"Setup Controls...");
            line(3,"Preferences...");
            p.highlight=2+s.key;
            line(5,"A Select    Y Back");
        } else if (s.page==Settings) {
            s.editor.draw(p.lines,p.highlight);
        } else if (s.page==Edit) {
            p.key=command(s.key);
            if (s.name[0]) line(0,s.name);
            for (unsigned j=0;j<4;++j) std::memcpy(p.lines[j+1],keys[s.lower]+j*11,11);
            line(5,s.lower ? "ABC" : "abc");
        } else {
            unsigned items[17],n=0,pos=0;
            for (unsigned j=0;j<=create;++j) {
                if (j<create && !bank.entries[j].base.name[0]) continue;
                if (j==s.index) pos=n;
                items[n++]=j;
            }
            const unsigned start=pos/3*3;
            for (unsigned j=start;j<n && j<start+3;++j)
                line(1+j-start,items[j]==create ? "New Player..." : bank.names[items[j]]);
            p.highlight=1+pos-start;
            if (s.index!=create) line(4,"White Controls  X Delete");
            line(5,"A Select   Y Back");
        }
        if (s.page==Edit) {
            if (s.error) line(0,s.error);
        } else {
            if (dirty) line(0,"Changes unsaved");
            if (s.error) line(5,s.error);
        }
    }
}
}
