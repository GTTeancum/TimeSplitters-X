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
    uint32_t game, scriptRead, vblank, cyclesLo, cyclesHi, submitToReady, readyToScan;
} TsScanSample;

extern volatile TsScanSample ts60_scan_samples[TS_SCAN_COUNT];
extern volatile uint32_t ts60_scan_next;
extern volatile uint32_t ts60_scan_deferrals[TS_SCAN_COUNT];
extern volatile unsigned int g_tsPbkitDeferredSwaps;
unsigned int pb_vbl_count(void);
uint32_t pb_ts_wait_after(uint32_t observed);
int pb_ts_finished(uint32_t game, uint32_t scriptRead);

// Only between closed command blocks. Returning the software PUT does
// not open a block or access device registers.
uint32_t *pb_ts_put(void);
void pb_ts_native_targets(int enabled);
unsigned pb_ts_window(unsigned minimum, uint32_t **end);
enum { TS_PUSH_QUEUED = 1, TS_PUSH_RENDERING = 2, TS_PUSH_LATE = 4, TS_PUSH_WRAPPED = 8 };
unsigned pb_ts_rewind(int observe_graphics);

#ifdef __cplusplus
}
#endif
