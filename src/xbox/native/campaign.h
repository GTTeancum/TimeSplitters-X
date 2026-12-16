#pragma once
#include <cstdint>

namespace tsx {
struct Mission {
    uint16_t number;
    uint8_t character[2];
    char name[32];
};
struct Campaign {
    Mission missions[9]{};
    unsigned index=0, difficulty=0, lead=0;
    bool readProgress();
    bool complete(unsigned players,unsigned ticks);
    bool unlocked(unsigned players,unsigned mission,unsigned setting) const;
    unsigned best(unsigned players) const { return record.times[players-1][index][difficulty]; }
private:
    struct Record {
        uint32_t format=0x31535354, generation=0;
        uint32_t times[2][9][3]{};
        uint32_t checksum=0;
        uint32_t digest() const;
    } record;
    bool mounted=false;
};
}
