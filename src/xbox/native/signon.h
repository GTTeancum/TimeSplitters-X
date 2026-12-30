#pragma once
#include "controls.h"
#include <memory>

namespace tsx {
struct Menu;
class Roster;
struct Campaign;

// Per-mode totals, never saved as percentages. Overall combines the three
// records before dividing, keeping short and long sessions weighted correctly.
struct Lifetime {
    uint32_t games=0, ticks=0, kills=0, losses=0, bestLife=0, bestThree=0, bestSpree=0;
    uint32_t completed=0, fired=0, connected=0, head=0, body=0, arms=0, legs=0;
    uint32_t glass=0, centimetres=0, held[33]{}, character[80]{}, earned[2]{};
    void merge(const Lifetime &other);
};

struct LifetimeCombat {
    uint32_t shotOff=0, punchedOff=0, dispatched=0;
    void merge(const LifetimeCombat &other);
};

struct LevelVisits {
    uint32_t story[30]{}, arcade[30]{};
    constexpr unsigned favourite(unsigned category) const {
        unsigned level=30;
        uint64_t most=0;
        for (unsigned i=0;i<30;++i) {
            uint64_t plays=category<=1 ? story[i] : 0;
            if (!category || category==2) plays+=arcade[i];
            if (plays>most) { most=plays; level=i; }
        }
        return level;
    }
};

struct ChallengeRecord {
    uint32_t wins=0;
    int32_t best=0;
};

class SignOn {
    struct LegacyProfile {
        char name[16]{};
        uint8_t preset=3, invert=1, toggleAim=0, toggleCrouch=1;
    };
    struct Profile {
        LegacyProfile base{};
        uint8_t centre=1, autoSwitch=2;
        // One stick selector for each of Run, Turn, Side step and Look,
        // followed by the same four selectors while aiming.
        uint8_t axes[8]{0,1,0,1,0,1,0,1};
        uint8_t buttons[10]{10,0,1,11,9,4,8,5,2,3};
        uint8_t motors=1, vibration=3, autoAim=1, character=255;
        bool valid() const;
        ControlProfile controls() const;
    };
public:
    struct Editor {
        enum Result { Editing, Cancel, Accept };
        Result input(unsigned buttons);
        unsigned cue=0;
        bool editingBindings() const { return bindingsOpen; }
        unsigned promptRows() const { return bindingsOpen ? 1u|(1u<<5) : 1u; }
        void draw(char (&lines)[6][40],int &highlight) const;
    private:
        friend class SignOn;
        constexpr Result change(unsigned buttons);
        Profile draft{}, beforeBindings{};
        LookOptions look{};
        bool preferences=false, bindingsOpen=false, changed=false;
        unsigned row=0, first=0, profile=16;
    };
    Editor edit(unsigned player,bool preferences) const;
    bool stageControls(unsigned player,const Editor &editor);
    bool flushControls() { return !dirty || save(); }
private:
    struct Bank {
        uint32_t format=0x464e5354, generation=0;
        Profile entries[16]{};
        Lifetime history[16][3]{};
        uint8_t handicaps[16]{3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3};
        uint32_t solo[16][9][3]{};
        ChallengeRecord challenges[16][27]{};
        // Preserve the TSN9 prefix for migration. Profiles retain the
        // first 15 bytes for old editors, but identity uses the whole name.
        char names[16][31]{};
        uint32_t coop[16][9][3]{};
        uint32_t legacyCoop=0;
        // TSNC appends the preferred team without changing the TSNB prefix.
        uint8_t teams[16]{1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1};
        // TSND retains the TSNC prefix and stores one set per category.
        LifetimeCombat combat[16][3]{};
        LevelVisits visits[16]{};
        // TSNF keeps the TSNE records at their original offsets.
        LookOptions look[16]{};
        uint32_t checksum=0;
        uint32_t digest() const;
    } bank;
    enum Page { List, Edit, Remove, Ready, Settings, Options, SaveFailed };
    struct Seat {
        Page page=List;
        unsigned index=0, key=0, first=0;
        char name[31]{};
        bool lower=false;
        const char *error=nullptr;
        Editor editor{};
    } seat[4];
    // One snapshot for each active sign-on with unsaved results. Settings
    // and newly created profiles still save independently of round data.
    struct Snapshot {
        Lifetime history[3];
        LifetimeCombat combat[3];
        LevelVisits visits;
        uint32_t solo[9][3],coop[9][3];
        ChallengeRecord challenges[27];
        bool staged=false;
        void exchange(Bank &bank,unsigned id);
    };
    std::unique_ptr<Snapshot> prior[16];
    unsigned prompts=0;
    unsigned nextSlot=1;
    bool writable=false, dirty=false;
    unsigned dialog=0,opened=0;
    bool dialogShown=false;
    bool readBank(bool retry=false);
    bool freeToLeave(unsigned count) const;
    bool taken(unsigned index) const;
    bool save(unsigned approved=16);
    bool writeBank();
    void input(Seat &s,unsigned buttons,const Menu &menu);
public:
    const char *name(unsigned player) const;
    unsigned character(unsigned player) const;
    ChallengeRecord challengeRecord(unsigned index) const;
    bool reserveResults(unsigned players);
    bool stageResults(unsigned players);
    unsigned nextUpdate() const { return prompts ? __builtin_ctz(prompts) : 4; }
    bool update(unsigned player,bool accept);
    bool challengeWin(unsigned index,int score,unsigned comparison);
    bool combine(Campaign &campaign,unsigned players) const;
    unsigned soloBest(unsigned mission,unsigned difficulty) const;
    bool record(Roster &roster,unsigned mode,unsigned mission,unsigned difficulty,unsigned level,unsigned &storyBests);
    unsigned favouriteLevel(unsigned player,unsigned category) const;
    Lifetime totals(unsigned player,unsigned category) const;
    LifetimeCombat combatTotals(unsigned player,unsigned category) const;
    unsigned handicap(unsigned player) const;
    unsigned team(unsigned player) const;
    bool rememberCharacters(const unsigned *choices,const unsigned *handicaps,const unsigned *teams,unsigned count);
    bool load();
    void reset();
    bool tick(const unsigned *keys,const unsigned *ports,unsigned count,bool &cancel,const Menu &menu,unsigned &cue);
    void draw(Menu &menu,unsigned count);
    ControlProfile controls(unsigned player) const;
};
}
