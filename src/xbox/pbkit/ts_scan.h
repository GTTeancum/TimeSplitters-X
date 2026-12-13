#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One record for each buffer selected for scanout. Zero game ID marks
// an unassociated flip (e.g. a CPU loading screen).
enum { TS_SCAN_COUNT = 512 };
typedef struct TsScanSample
{
    uint32_t game, scriptRead, vblank, cyclesLo, cyclesHi;
} TsScanSample;

extern volatile TsScanSample ts60_scan_samples[TS_SCAN_COUNT];
extern volatile uint32_t ts60_scan_next;
int pb_ts_finished(uint32_t game, uint32_t scriptRead);

#ifdef __cplusplus
}
#endif
