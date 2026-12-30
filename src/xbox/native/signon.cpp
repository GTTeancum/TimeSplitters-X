#include "signon.h"
#include "hud.h"
#include "run_log.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <nxdk/mount.h>
#include "save_slot.h"
#include <algorithm>
#include <new>

namespace tsx {
namespace {
constexpr const char *paths[]={
    "E:\\UDATA\\54530001\\players0.dat",
    "E:\\UDATA\\54530001\\players1.dat"
};
using TextKeys::command;
using TextKeys::keys;
bool validCharacter(char c)
{
    return c==' ' || std::strchr(keys[0],c) || std::strchr(keys[1],c);
}
constexpr unsigned create=16,reload=17;
enum class Creation { Wait, Revise, Retry, Continue };
constexpr Creation creationChoice(unsigned keys)
{
    if (keys&(Y|B|BackButton)) return Creation::Revise;
    if (keys&A) return Creation::Retry;
    if (keys&StartButton) return Creation::Continue;
    return Creation::Wait;
}
static_assert(creationChoice(0)==Creation::Wait && creationChoice(Left|X)==Creation::Wait &&
              creationChoice(StartButton)==Creation::Continue && creationChoice(A)==Creation::Retry &&
              creationChoice(A|StartButton)==Creation::Retry &&
              creationChoice(Y|A)==Creation::Revise && creationChoice(B|StartButton)==Creation::Revise &&
              creationChoice(BackButton)==Creation::Revise);
// makesignonmenu links the last name to New Player, then Load Sign Ons.
constexpr unsigned moveIndex(unsigned index,bool up,unsigned occupied)
{
    do index=(index+(up ? 17 : 1))%18;
    while (index<create && !(occupied&(1u<<index)));
    return index;
}
constexpr unsigned firstVisible(unsigned first,unsigned focus,unsigned total,unsigned limit)
{
    if (total<=limit) return 0;
    return std::min(total-limit,std::clamp(first,focus>=limit ? focus+1-limit : 0u,focus));
}
static_assert([] {
    for (unsigned mask:{0u,1u,0x8421u,0xffffu}) {
        unsigned id=create,seen=0;
        do {
            if (seen&(1u<<id)) return false;
            seen|=1u<<id;
            auto next=moveIndex(id,false,mask);
            if (moveIndex(next,true,mask)!=id) return false;
            id=next;
        } while (id!=create);
        if (seen!=(mask|0x30000)) return false;
    }
    for (unsigned limit:{5u,6u,8u}) for (unsigned n=2;n<=18;++n)
        for (unsigned pos=0;pos<n;++pos) for (unsigned first=0;first<18;++first) {
            unsigned start=firstVisible(first,pos,n,limit);
            if (start>pos || start+limit<=pos || start+std::min(n,limit)>n) return false;
        }
    return true;
}());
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

bool SignOn::load()
{
    // A damaged settings record must not hide a valid player bank.
    if (!nxIsDriveMounted('E')) return false;
    readBank();
    return writable;
}

bool SignOn::readBank(bool retry)
{
    bool conflict=false;
    SaveScan scan;
    bool current=false;
    unsigned validMask=0, lengths[2]{};
    for (unsigned slot=0;slot<2;++slot) {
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
                      offsetof(Bank,legacyCoop)==33288 && offsetof(Bank,teams)==33292 && offsetof(Bank,combat)==33308 &&
                      sizeof(LifetimeCombat)==12 && offsetof(Bank,visits)==33884 && offsetof(Bank,look)==37724 && sizeof(Bank)==37776);
        Bank b{};
        const auto size=scan.readRecord(paths[slot],b);
        lengths[slot]=size;
        if (!size) continue;
        bool valid=size==sizeof b && b.format==bank.format && b.checksum==b.digest();
        if (size==offsetof(Bank,look)+4 && b.format==0x454e5354) {
            uint32_t checksum;
            std::memcpy(&checksum,b.look,4);
            valid=checksum==checksumOf(&b,offsetof(Bank,look));
            for (auto &v:b.look) v=LookOptions{};
            b.format=bank.format;
        }
        // TSND had no per-level counts. Do not infer them from best times.
        if (size==offsetof(Bank,visits)+4 && b.format==0x444e5354) {
            valid=b.visits[0].story[0]==checksumOf(&b,offsetof(Bank,visits));
            b.visits[0]={};
            b.format=bank.format;
        }
        if (size==offsetof(Bank,combat)+4 && b.format==0x434e5354) {
            valid=b.combat[0][0].shotOff==checksumOf(&b,offsetof(Bank,combat));
            b.combat[0][0]={};
            b.format=bank.format;
        }
        if (size==offsetof(Bank,teams)+4 && b.format==0x424e5354) {
            uint32_t checksum;
            std::memcpy(&checksum,b.teams,4);
            valid=checksum==checksumOf(&b,offsetof(Bank,teams));
            std::memset(b.teams,1,sizeof b.teams);
            b.format=bank.format;
        }
        if (size==offsetof(Bank,coop)+4 && b.format==0x414e5354) {
            valid=b.coop[0][0][0]==checksumOf(&b,offsetof(Bank,coop));
            b.coop[0][0][0]=0;
            b.format=bank.format;
        }
        if (size==offsetof(Bank,names)+4 && b.format==0x394e5354) {
            uint32_t checksum;
            std::memcpy(&checksum,b.names,4);
            valid=checksum==checksumOf(&b,offsetof(Bank,names));
            std::memset(b.names,0,sizeof b.names);
            b.format=bank.format;
        }
        // TSN8 only saved shared Challenge records. Leave personal wins
        // empty until that profile actually completes the challenge.
        if (size==offsetof(Bank,challenges)+4 && b.format==0x384e5354) {
            valid=b.challenges[0][0].wins==checksumOf(&b,offsetof(Bank,challenges));
            b.challenges[0][0]={};
            b.format=bank.format;
            b.checksum=b.digest();
        }
        // TSN7 had only shared campaign times. No individual can be
        // credited for those clears. Keep the existing shared records.
        if (size==offsetof(Bank,solo)+4 && b.format==0x374e5354) {
            valid=b.solo[0][0][0]==checksumOf(&b,offsetof(Bank,solo));
            b.solo[0][0][0]=0;
            b.format=bank.format;
            b.checksum=b.digest();
        }
        // TSN6 ends with its checksum in the first four bytes of the new
        // handicap array. Validate that prefix in place before replacing it.
        if (size==offsetof(Bank,handicaps)+4 && b.format==0x364e5354) {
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
        if (size==sizeof(CharacterBank) && b.format==0x354e5354) {
            CharacterBank old{};
            migrate(old);
        } else if (size==sizeof(SightBank) && b.format==0x344e5354) {
            SightBank old{};
            migrate(old);
        } else if (size==sizeof(FeedbackBank) && b.format==0x334e5354) {
            FeedbackBank old{};
            migrate(old);
        } else if (size==sizeof(CustomBank) && b.format==0x324e5354) {
            CustomBank old{};
            migrate(old);
        }
        if (size==sizeof(LegacyBank) && b.format==0x314e5354) {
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
        for (auto v:b.look) if (!v.valid()) valid=false;
        for (auto t:b.teams) if (t<1 || t>4) valid=false;
        for (auto h:b.handicaps) if (h>6) valid=false;
        for (const auto &p:b.entries) if (!p.valid()) valid=false;
        if (!valid) continue;
        for (unsigned i=0;i<16;++i) {
            auto &name=b.names[i];
            const auto &prefix=b.entries[i].base.name;
            if (size<=offsetof(Bank,names)+4) std::memcpy(name,prefix,sizeof prefix);
            if (size<=offsetof(Bank,coop)+4 && prefix[0]) b.legacyCoop|=1u<<i;
            if (name[30] || std::strncmp(name,prefix,15)) valid=false;
            for (char c:name) if (c && !validCharacter(c)) valid=false;
        }
        if (!valid || !b.generation) continue;
        validMask|=1u<<slot;
        // A retry owns unsaved changes, including the approved result.
        // Compare against the last committed checksum, never the live draft.
        if (retry && (b.generation>bank.generation ||
            (b.generation==bank.generation && b.digest()!=bank.checksum))) {
            conflict=true;
            continue;
        }
        if (b.generation<bank.generation || (current && b.generation==bank.generation)) continue;
        // Backups can be restored under either filename. Protect the
        // actual current file, even on a reload of the same generation.
        current=true;
        nextSlot=slot^1u;
        if (b.generation>bank.generation) {
            b.checksum=b.digest();
            bank=b;
        }
    }
    // A stale reload must not turn an older disk copy into a write target.
    writable=!conflict && scan.writable(current) && (current || !bank.generation);
    if (conflict) logStage("profile retry refused changed disk record");
    char line[160];
    const int n=std::snprintf(line,sizeof line,
        "[TS:profileBanks] validMask=%x generation=%u current=%u nextSlot=%u writable=%u readBytes=%u,%u ioError=%u\n",
        validMask,bank.generation,unsigned(current),nextSlot,unsigned(writable),lengths[0],lengths[1],unsigned(scan.failed));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    logStage(scan.failed ? "sign on read error, protecting save slots" :
             writable ? "sign on storage ready" : "invalid sign on storage preserved");
    return current && writable;
}

void SignOn::Snapshot::exchange(Bank &b,unsigned id)
{
    std::swap(history,b.history[id]);
    std::swap(combat,b.combat[id]);
    std::swap(visits,b.visits[id]);
    std::swap(solo,b.solo[id]);
    std::swap(coop,b.coop[id]);
    std::swap(challenges,b.challenges[id]);
}

// Reserve space before loading the level. The result screen can then
// capture every signed-in player's records without allocating under load.
bool SignOn::reserveResults(unsigned players)
{
    if (!players || players>4) return false;
    unsigned members=0;
    for (unsigned i=0;i<players;++i) {
        const auto id=seat[i].index;
        if (seat[i].page!=Ready || id>=16 || (members&(1u<<id))) return false;
        members|=1u<<id;
        if (!prior[id]) prior[id].reset(new(std::nothrow) Snapshot);
        if (!prior[id]) return false;
    }
    return true;
}

bool SignOn::stageResults(unsigned players)
{
    if (!players || players>4) return false;
    for (unsigned i=0;i<players;++i)
        if (seat[i].page!=Ready || seat[i].index>=16 || !prior[seat[i].index]) return false;
    for (unsigned i=0;i<players;++i) {
        const auto id=seat[i].index;
        auto *p=prior[id].get();
        // Keep the last confirmed baseline across retries and declined saves.
        if (p->staged) continue;
        std::memcpy(p->history,bank.history[id],sizeof p->history);
        std::memcpy(p->combat,bank.combat[id],sizeof p->combat);
        std::memcpy(p->solo,bank.solo[id],sizeof p->solo);
        std::memcpy(p->coop,bank.coop[id],sizeof p->coop);
        std::memcpy(p->challenges,bank.challenges[id],sizeof p->challenges);
        p->visits=bank.visits[id];
        p->staged=true;
    }
    prompts=(1u<<players)-1;
    return true;
}

bool SignOn::update(unsigned player,bool accept)
{
    if (player>=4 || player!=nextUpdate()) return false;
    const unsigned id=seat[player].index;
    if (id>=16 || !prior[id] || !prior[id]->staged) return false;
    const bool wasDirty=dirty;
    const bool ok=!accept || save(id);
    // A failed result write remains pending in prompts. It must not mark
    // unchanged profile settings dirty or prevent reloading after sign-out.
    if (!ok) dirty=wasDirty;
    char line[112];
    const int n=std::snprintf(line,sizeof line,
        "[TS:update] seat=%u accept=%u success=%u generation=%u\n",
        player+1,unsigned(accept),unsigned(ok),unsigned(bank.generation));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    if (!ok) return false;
    if (accept) prior[id]->staged=false;
    prompts&=~(1u<<player);
    return true;
}

bool SignOn::save(unsigned approved)
{
    // The bank contains all 16 profiles. Exclude every unapproved result
    // for the duration of the synchronous write, even on a controls save.
    auto exchange=[&]() {
        for (unsigned id=0;id<16;++id)
            if (prior[id] && prior[id]->staged && id!=approved) prior[id]->exchange(bank,id);
    };
    exchange();
    const bool ok=writeBank();
    exchange();
    return ok;
}

bool SignOn::writeBank()
{
    dirty=true;
    if (!writable) {
        if (!nxIsDriveMounted('E') && !nxMountDrive('E',"\\Device\\Harddisk0\\Partition1\\")) {
            logStage("profile retry could not mount E");
            return false;
        }
        readBank(true);
        if (!writable) return false;
    }
    if (bank.generation==UINT32_MAX) {
        logStage("profile generation exhausted");
        return false;
    }
    // Avoid a second 37 KiB bank on the game stack. A failed attempt
    // must retry the same slot with the same generation.
    const auto previous=bank.checksum;
    ++bank.generation;
    bank.checksum=bank.digest();
    if (!writeSaveSlot(paths[nextSlot],bank)) {
        --bank.generation;
        bank.checksum=previous;
        return false;
    }
    nextSlot^=1u;
    dirty=false;
    return true;
}

void SignOn::reset()
{
    // Declined updates remain playable until sign-out. Re-selecting the
    // name starts from its last confirmed results.
    for (unsigned i=0;i<16;++i) if (prior[i]) {
        if (prior[i]->staged) prior[i]->exchange(bank,i);
        prior[i].reset();
    }
    prompts=dialog=0;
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
    bool temporary=false;
    if (s.page==SaveFailed) {
        const auto decision=creationChoice(k);
        if (decision==Creation::Revise) { s.page=Edit; return; }
        if (decision==Creation::Wait) return;
        temporary=decision==Creation::Continue;
        // Another player may have claimed a name or filled the last
        // slot since the failure. Recheck both before committing.
        s.page=Edit;
        k=A;
    }
    if (back && s.page!=Settings) { s.page=List; return; }
    if (s.page==Ready) return;
    if (s.page==Remove) {
        if (k&A) {
            // Keep the live slot intact if the bank write fails. A
            // later preference save must not silently repeat a deletion.
            const unsigned id=s.index;
            const auto profile=bank.entries[id];
            const auto handicap=bank.handicaps[id];
            const auto team=bank.teams[id];
            const auto look=bank.look[id];
            const auto legacy=bank.legacyCoop;
            const bool wasDirty=dirty;
            char name[31];
            std::memcpy(name,bank.names[id],sizeof name);
            Snapshot records{};
            records.exchange(bank,id);
            bank.entries[id]=Profile{};
            bank.handicaps[id]=3;
            bank.teams[id]=1;
            bank.look[id]={};
            bank.legacyCoop&=~(1u<<id);
            std::memset(bank.names[id],0,sizeof name);
            if (save()) {
                for (auto &other:seat) if (other.index==id && other.page==List) other.index=create;
                s.index=create;
                logStage("sign on deletion saved");
            } else {
                records.exchange(bank,id);
                bank.entries[id]=profile;
                bank.handicaps[id]=handicap;
                bank.teams[id]=team;
                bank.look[id]=look;
                bank.legacyCoop=legacy;
                std::memcpy(bank.names[id],name,sizeof name);
                dirty=wasDirty;
                s.error="Delete failed";
                logStage("sign on deletion rolled back");
            }
            s.page=List;
        }
        return;
    }
    if (s.page==Options) {
        if (k&(Up|Down)) s.key^=1;
        else if (k&A) {
            s.editor=Editor{};
            s.editor.draft=bank.entries[s.index];
            s.editor.look=bank.look[s.index];
            s.editor.preferences=s.key!=0;
            s.page=Settings;
        }
        return;
    }
    if (s.page==Settings) {
        const auto result=s.editor.input(k);
        if (result==Editor::Accept) {
            bank.entries[s.index]=s.editor.draft;
            bank.look[s.index]=s.editor.look;
            if (!save()) s.error="Changes unsaved";
        }
        if (result!=Editor::Editing) s.page=Options;
        return;
    }
    if (s.page==Edit) {
        TextKeys::move(s.key,k);
        const unsigned selected=command(s.key);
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
        if (!TextKeys::trim(s.name,n)) {
            s.page=List;
            logStage("sign on blank draft canceled");
            return;
        }
        unsigned free=create;
        for (unsigned i=0;i<create;++i) {
            if (!std::strcmp(bank.names[i],s.name)) { s.error="Name already used"; return; }
            if (!bank.entries[i].base.name[0] && free==create) free=i;
        }
        if (free==create) { s.error="16 Sign Ons reached"; return; }
        const auto profile=bank.entries[free];
        const bool wasDirty=dirty;
        char previous[31];
        std::memcpy(previous,bank.names[free],sizeof previous);
        std::memcpy(bank.names[free],s.name,sizeof s.name);
        std::memcpy(bank.entries[free].base.name,s.name,15);
        if (!temporary && !save()) {
            // Leave only the keyboard draft. Another seat's save must
            // not include this failed creation while a decision is open.
            bank.entries[free]=profile;
            std::memcpy(bank.names[free],previous,sizeof previous);
            dirty=wasDirty;
            s.page=SaveFailed;
            s.error="Sign On save failed";
            logStage("sign on creation pending retry");
            return;
        }
        if (temporary) {
            dirty=true;
            logStage("sign on continuing unsaved");
        }
        s.index=free;
        s.page=Ready;
        return;
    }
    if (k&(Up|Down)) {
        unsigned occupied=0;
        for (unsigned i=0;i<create;++i) if (bank.entries[i].base.name[0]) occupied|=1u<<i;
        s.index=moveIndex(s.index,k&Up,occupied);
        return;
    }
    if (s.index==reload) return;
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

bool SignOn::freeToLeave(unsigned count) const
{
    for (unsigned i=0;i<count;++i)
        if (seat[i].page!=List && seat[i].page!=Ready) return false;
    return true;
}

bool SignOn::tick(const unsigned *keys,const unsigned *ports,unsigned count,bool &cancel,
                  const Menu &menu,unsigned &cue)
{
    constexpr unsigned back=Y|B|BackButton;
    if (dialog) {
        // Consume all input during expansion, including a press on
        // the first tick that can actually draw the full question.
        if (!dialogShown) return false;
        const unsigned i=dialog-1;
        auto &s=seat[i];
        if (s.index==reload) {
            const bool ok=nxIsDriveMounted('E') && readBank();
            s.error=ok ? "Sign Ons loaded" : "No current save found";
            cue=ok ? 140 : 142;
            logStage(ok ? "sign on reload complete" : "sign on reload unavailable");
        } else {
            const unsigned k=keys[ports[i]];
            if (!(k&(back|A))) return false;
            input(s,k,menu);
            cue=(k&back) || s.error ? 142 : 140;
        }
        dialog=0;
        return false;
    }
    // signonplr_pageTick allows only player one to exit. Check before
    // processing any other changes so simultaneous inputs are atomic.
    if (seat[0].page==List && (keys[ports[0]]&back) && freeToLeave(count)) {
        cancel=true;
        cue=142;
        return false;
    }
    unsigned ready=0;
    for (unsigned i=0;i<count;++i) {
        auto &s=seat[i];
        const auto k=keys[ports[i]];
        if (s.index<create && !bank.entries[s.index].base.name[0]) s.index=create;
        if (s.page==List && (k&back)) {
            s.error=i ? "Player 1 can go back" : "Finish editing first";
            cue=142;
            continue;
        }
        const auto before=s.page;
        if (before==List && s.index==reload && (k&A) && !(k&(Up|Down))) {
            // Never replace another player's live draft or reserved name.
            bool idle=true;
            for (unsigned j=0;j<count;++j) idle&=seat[j].page==List;
            if (dirty || !idle) {
                s.error=dirty ? "Changes unsaved" : "Return all players to list";
                cue=142;
                continue;
            }
            s.error=nullptr;
            dialog=i+1;
            dialogShown=false;
            opened=menu.ticks;
            cue=141;
            logStage("sign on reload opened");
            return false;
        }
        const unsigned length=before==Edit && k ? std::strlen(s.name) : 0;
        input(s,k,menu);
        if (s.page==Remove) {
            dialog=i+1;
            dialogShown=false;
            opened=menu.ticks;
            cue=140;
            logStage("sign on delete opened");
            return false;
        }
        if (before==Edit) {
            const unsigned feedback=TextKeys::feedback(s.key,k,length,s.error!=nullptr);
            if (feedback) cue=feedback;
        } else if (before==Settings) {
            if (k && s.editor.cue) cue=s.editor.cue;
        } else if (before==Options && s.page==Settings) cue=140;
        else if ((k&back) || (k && s.error)) cue=142;
        else if (before!=Ready && (k&(Up|Down|Left|Right|A|X|White)))
            cue=before==List && s.page==Ready ? 140 : k&(A|X|White) ? 141 : 140;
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

unsigned SignOn::team(unsigned player) const
{
    const auto &s=seat[player];
    return s.page==Ready ? bank.teams[s.index] : 1;
}

bool SignOn::rememberCharacters(const unsigned *choices,const unsigned *handicaps,const unsigned *teams,unsigned count)
{
    for (unsigned i=0;i<count;++i) {
        const auto &s=seat[i];
        if (s.page!=Ready || choices[i]>=80 || handicaps[i]>6) return false;
        if (teams && (teams[i]<1 || teams[i]>4)) return false;
    }
    for (unsigned i=0;i<count;++i) {
        const auto &s=seat[i];
        auto &t=bank.teams[s.index];
        if (teams && t!=teams[i]) { t=uint8_t(teams[i]); dirty=true; }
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
        editor.look=bank.look[editor.profile];
    }
    return editor;
}

bool SignOn::stageControls(unsigned player,const Editor &editor)
{
    const auto &s=seat[player];
    if (s.page!=Ready || s.index!=editor.profile || !editor.draft.valid()) return false;
    auto &p=bank.entries[s.index];
    if (std::strcmp(p.base.name,editor.draft.base.name)) return false;
    p=editor.draft;
    bank.look[s.index]=editor.look;
    dirty=true;
    return true;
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
    if (base.preset==1) c.normal=ControlProfile::presetB();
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
    if (s.page!=Ready) return ControlProfile{};
    auto profile=bank.entries[s.index].controls();
    profile.look=bank.look[s.index];
    return profile;
}

constexpr SignOn::Editor::Result SignOn::Editor::change(unsigned k)
{
    // ingame_menutick changes list values with horizontal input only.
    // Confirm follows a page link or the final Accept Changes row.
    cue=0;
    const unsigned last=bindingsOpen ? 18 : preferences ? (draft.motors ? 3 : 2) : 7;
    if (k&(Y|B|BackButton|StartButton)) {
        cue=142;
        if (!bindingsOpen) return changed ? Accept : Cancel;
        draft=beforeBindings;
        bindingsOpen=false;
        first=row=0;
    } else if (k&(Up|Down)) {
        cue=140;
        row=(row+(k&Up ? last : 1))%(last+1);
        if (bindingsOpen) first=firstVisible(first,row,19,3);
        else if (!preferences) first=firstVisible(first,row,8,5);
    } else if (bindingsOpen && row==18) {
        if (k&A) {
            cue=142;
            bindingsOpen=false;
            changed=true;
            first=row=0;
        }
    } else if (k&(Left|Right)) {
        cue=141;
        auto step=[&](uint8_t &value,unsigned count) {
            value=(value+((k&Left) ? count-1 : 1))%count;
        };
        if (bindingsOpen) {
            if (row<8) draft.axes[row]^=1;
            else step(draft.buttons[row-8],bindingCount);
            return Editing;
        }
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
            case 5: step(look.normal,4); break;
            case 6: step(look.aim,4); break;
            case 7: look.crosshair^=1; break;
            }
        }
    } else if (!bindingsOpen && !preferences && !row && draft.base.preset==3 && (k&A)) {
        cue=140;
        beforeBindings=draft;
        bindingsOpen=true;
        first=0;
    }
    return Editing;
}

SignOn::Editor::Result SignOn::Editor::input(unsigned k)
{
    static_assert([] {
        Editor e{};
        e.change(A);
        if (!e.bindingsOpen || e.cue!=140) return false;
        for (unsigned i=0;i<18;++i) {
            if (e.row!=i || e.first>i || i-e.first>=3) return false;
            e.change(A);
            if (e.cue || !e.bindingsOpen || e.changed) return false;
            const auto before=i<8 ? e.draft.axes[i] : e.draft.buttons[i-8];
            e.change(Right);
            if (e.cue!=141 || (i<8 ? e.draft.axes[i] : e.draft.buttons[i-8])==before) return false;
            e.change(Left);
            if ((i<8 ? e.draft.axes[i] : e.draft.buttons[i-8])!=before) return false;
            e.change(Down);
        }
        if (e.row!=18 || e.first!=16) return false;
        e.change(Down);
        if (e.row || e.first) return false;
        e.change(Y);
        return !e.bindingsOpen && e.cue==142 && e.change(Y)==Cancel;
    }());
    static_assert([] {
        Editor e{};
        if (!e.draft.base.invert || e.draft.base.preset!=3) return false;
        e.change(Down); e.change(A);
        if (e.cue || e.changed || !e.draft.base.invert) return false;
        e.change(Right);
        if (e.cue!=141 || e.draft.base.invert) return false;
        e.change(Up);
        e.change(A); e.change(Right); e.change(Y);
        if (e.bindingsOpen || e.draft.axes[0] || e.draft.base.invert) return false;
        e.change(A); e.change(Right); e.change(Up); e.change(A);
        if (e.bindingsOpen || !e.draft.axes[0] || e.change(Y)!=Accept) return false;
        e.preferences=true;
        e.change(Up); e.change(Left);
        e.change(Up); e.change(Right); e.change(Down);
        if (e.row || e.draft.motors || e.draft.vibration!=2) return false;
        e.change(Up); e.change(Right); e.change(Down);
        return e.row==3 && e.draft.motors && e.draft.vibration==2 && e.draft.axes[0];
    }());
    static_assert([] {
        Editor e{};
        e.change(Up);
        if (e.row!=7 || e.first!=3 || !e.look.crosshair) return false;
        e.change(Left);
        e.change(Up); e.change(Right);
        e.change(Up); e.change(Left);
        return e.look.valid() && !e.look.crosshair && e.look.gain(true)==1 &&
               e.look.gain(false)==.5f && e.change(Y)==Accept;
    }());
    return change(k);
}

void SignOn::Editor::draw(char (&lines)[6][40],int &highlight) const
{
    // A pause panel can still contain the parent page's resume hint.
    for (auto &line:lines) line[0]=0;
    if (bindingsOpen) {
        constexpr const char *labels[]={
            "Run","Turn","Side step","Look","Run (Aiming)","Turn (Aiming)",
            "Side step (Aiming)","Look (Aiming)","Aim","Zoom In","Zoom Out",
            "Fire","Alternate Fire","Manual Reload","Crouch","Activate","Prev. Weapon","Next Weapon"
        };
        highlight=1+row-first;
        std::snprintf(lines[0],40,"Custom   %u/19   Y Cancel",row+1);
        std::snprintf(lines[5],40,"%s",row==18 ? "A   Accept Changes" : "Left / Right   Change");
        for (unsigned j=0;j<3;++j) {
            const unsigned i=first+j;
            if (i==18) std::snprintf(lines[j+1],40,"Accept Changes");
            else {
                const auto value=i<8 ? (draft.axes[i] ? "Right Stick" : "Left Stick")
                                     : bindings[draft.buttons[i-8]].label;
                std::snprintf(lines[j+1],40,"%s  < %s >",labels[i],value);
            }
        }
        return;
    }
    highlight=1+row;
    if (preferences) {
        constexpr const char *modes[]={"Off","Fire","Hit","Fire&Hit"};
        constexpr const char *pickup[]={"Always","Never","Best"};
        std::snprintf(lines[0],40,"Preferences    Y Back");
        std::snprintf(lines[5],40,"Left / Right   Change");
        std::snprintf(lines[1],40,"Auto Aim  %s",draft.autoAim ? "Yes" : "No");
        std::snprintf(lines[2],40,"Weapon Change  %s",pickup[draft.autoSwitch]);
        std::snprintf(lines[3],40,"Vibration  %s",draft.motors ? "Yes" : "No");
        if (draft.motors) std::snprintf(lines[4],40,"Vibration mode  %s",modes[draft.vibration]);
        return;
    }
    constexpr const char *layouts[]={"Preset A","Preset B","Preset C","Custom"};
    highlight=1+row-first;
    std::snprintf(lines[0],40,"Controls %u/8   Y Back%s",row+1,
                  !row && draft.base.preset==3 ? "   A Edit" : "");
    char options[8][40]{};
    std::snprintf(options[0],40,"Configuration  < %s >",layouts[draft.base.preset]);
    std::snprintf(options[1],40,"Inverse Look  %s",draft.base.invert ? "Yes" : "No");
    std::snprintf(options[2],40,"Aim Mode  %s",draft.base.toggleAim ? "Toggle" : "Hold");
    std::snprintf(options[3],40,"Crouch Mode  %s",draft.base.toggleCrouch ? "Toggle" : "Hold");
    std::snprintf(options[4],40,"Auto Lookahead  %s",draft.centre ? "Yes" : "No");
    // This font maps the percent sign to the exclamation glyph.
    constexpr const char *speeds[]={"0.25x","0.50x","0.75x","Original"};
    std::snprintf(options[5],40,"Look Speed  < %s >",speeds[look.normal]);
    std::snprintf(options[6],40,"Aim Speed  < %s >",speeds[look.aim]);
    std::snprintf(options[7],40,"Crosshair  < %s >",look.crosshair ? "On" : "Off");
    for (unsigned i=0;i<5;++i) std::memcpy(lines[i+1],options[first+i],40);
}

void SignOn::draw(Menu &menu,unsigned count)
{
    menu.seats=count;
    menu.zoomSeat=dialog;
    menu.zoomTick=std::min(menu.ticks-opened,10u);
    menu.deleting=dialog && seat[dialog-1].page==Remove;
    dialogShown=dialog && menu.zoomTick==10;
    for (unsigned i=0;i<count;++i) {
        auto &s=seat[i];
        auto &p=menu.panels[i];
        p={};
        p.highlight=p.key=-1;
        auto line=[&](int row,const char *text) {
            std::snprintf(p.lines[row],sizeof p.lines[row],"%s",text);
        };
        std::snprintf(p.lines[0],40,"Player %u",i+1);
        const auto name=s.index==reload ? "Load Sign Ons..." : s.index==create ? "New Player..." : bank.names[s.index];
        if (s.page==SaveFailed) {
            line(1,s.name);
            line(2,"Sign On save failed");
            p.promptRows=1u<<3;
            line(3,"A Retry    Y Edit");
            line(4,"Start   Continue unsaved");
            line(5,"Later saves may include it");
            continue;
        }
        if (s.page==Ready) {
            line(2,name);
            line(3,"Awaiting other players");
            p.promptRows=1u<<5;
            line(5,"Y Back");
        } else if (s.page==Options) {
            line(0,name);
            line(2,"Setup Controls...");
            line(3,"Preferences...");
            p.highlight=2+s.key;
            p.promptRows=1u<<5;
            line(5,"A Select    Y Back");
        } else if (s.page==Settings) {
            s.editor.draw(p.lines,p.highlight);
            p.promptRows=s.editor.promptRows();
        } else if (s.page==Edit) {
            p.key=command(s.key);
            if (s.name[0]) line(0,s.name);
            p.lower=s.lower;
        } else {
            if (s.page==Remove) line(3,name);
            unsigned items[18]={create,reload},n=2,pos=s.index==reload;
            for (unsigned j=0;j<create;++j) {
                if (!bank.entries[j].base.name[0]) continue;
                if (j==s.index) pos=n;
                items[n++]=j;
            }
            auto &list=menu.signOns[i];
            list={};
            list.total=n;
            list.rows=std::min(n,count==1 ? 5u : count==2 ? 8u : 6u);
            s.first=firstVisible(s.first,pos,n,list.rows);
            list.first=s.first;
            list.focus=pos-s.first;
            for (unsigned j=0;j<list.rows;++j) {
                const unsigned id=items[s.first+j];
                list.names[j]=id==create ? "New Player..." : id==reload ? "Load Sign Ons..." : bank.names[id];
                if (id<create && taken(id)) list.disabled|=1u<<j;
            }
            if (s.index<create && !taken(s.index)) line(5,"White Controls   X Delete");
            else if (s.index<create) line(5,"Already in use");
            else line(5,i ? "A Select" : "A Select   Y Back");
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
