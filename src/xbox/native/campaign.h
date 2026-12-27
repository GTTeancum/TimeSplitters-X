#pragma once
#include <cstdint>

namespace tsx {
struct Mission {
    uint16_t number;
    uint8_t character[2];
    char name[32];
    char objective[2][40];
};
struct Playable {
    uint8_t id,kind,key,difficulty;
    uint32_t ticks;
    char name[24];
};
struct BotSettings {
    struct Slot { uint8_t team,skill,enabled; };
    uint8_t custom[3][10]{};
    Slot slots[10]{};
    uint8_t selected=0, reserved[3]{};
    constexpr BotSettings() {
        for (auto &set:custom) for (auto &id:set) id=255;
        for (unsigned i=0;i<10;++i) slots[i]={uint8_t(1+i%2),2,uint8_t(i<6)};
    }
    bool valid() const;
};
struct WeaponSettings {
    uint8_t selected=1, custom[5]{}, armed=1, reserved=0;
    bool valid() const;
};
struct AVSettings {
    uint8_t music=1, musicVolume=16, sound=1, soundVolume=16;
    int8_t screenX=0;
    uint8_t reserved[3]{};
    bool valid() const {
        return music<=1 && sound<=1 && musicVolume<=16 && soundVolume<=16 &&
               screenX>=-64 && screenX<=64;
    }
    float musicGain() const { return music ? musicVolume/16.f : 0.f; }
    float effectsGain() const { return sound ? soundVolume/16.f : 0.f; }
    bool operator==(const AVSettings &) const = default;
};

struct Campaign {
    Mission missions[9]{};
    uint8_t challengeComparisons[27]{};
    unsigned index=0, difficulty=0;
    const AVSettings &av() const { return record.av; }
    bool saveAV(const AVSettings &settings);
    const BotSettings &bots() const { return record.bots; }
    const WeaponSettings &weapons() const { return record.weapons; }
    bool saveWeapons(const WeaponSettings &settings);
    bool saveBots(const BotSettings &settings);
    bool readProgress();
    bool unlocked(unsigned players,unsigned mission,unsigned setting) const;
    bool playable(const Playable &entry) const;
    bool challengeUnlocked(unsigned index) const;
    constexpr bool challengeQualified(unsigned index) const { return index<27 && combined.scores[index]!=0; }
    constexpr bool challengePassed(unsigned index) const { return index<27 && (combined.passed&(1u<<index)); }
    unsigned best(unsigned players,unsigned setting) const { return combined.times[players-1][index][setting]; }
    unsigned best(unsigned players) const { return best(players,difficulty); }
private:
    friend class SignOn;
    // statsCombine recomputes eligibility from the seats in this game.
    // Never persist this union to any player's individual records.
    struct Progress {
        uint32_t times[2][9][3]{};
        uint32_t passed=0;
        int32_t scores[27]{};
        constexpr void include(unsigned mode,unsigned level,unsigned difficulty,uint32_t ticks) {
            auto &best=times[mode][level][difficulty];
            if (ticks && (!best || ticks<best)) best=ticks;
        }
    } combined;
    // Preserve old campaign records alongside the console settings.
    struct Record {
        uint32_t format=0x35535354, generation=0;
        uint32_t times[2][9][3]{};
        uint32_t passed=0;
        int32_t scores[27]{};
        BotSettings bots{};
        WeaponSettings weapons{};
        AVSettings av{};
        uint32_t checksum=0;
        uint32_t digest() const;
    } record;
    unsigned nextSlot=1;
    bool writable=false, avDirty=false;
    bool scanProgress(bool retry);
    bool save();
};
}
