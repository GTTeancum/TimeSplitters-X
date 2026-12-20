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
struct Campaign {
    Mission missions[9]{};
    unsigned index=0, difficulty=0, lead=0;
    bool readProgress();
    bool complete(unsigned players,unsigned ticks);
    bool unlocked(unsigned players,unsigned mission,unsigned setting) const;
    bool playable(const Playable &entry) const;
    bool challengeUnlocked(unsigned index) const;
    bool challengePassed(unsigned index) const { return index<27 && (record.passed&(1u<<index)); }
    int challengeBest(unsigned index) const { return record.scores[index]; }
    bool passChallenge(unsigned index,int score,unsigned comparison);
    unsigned best(unsigned players) const { return record.times[players-1][index][difficulty]; }
private:
    struct Record {
        uint32_t format=0x32535354, generation=0;
        uint32_t times[2][9][3]{};
        uint32_t passed=0;
        int32_t scores[27]{};
        uint32_t checksum=0;
        uint32_t digest() const;
    } record;
    bool mounted=false;
    bool save();
};
}
