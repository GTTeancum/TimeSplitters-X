#pragma once

namespace tsx {
void beginRunLog();
bool writeRunLog(const char *data,unsigned length);
void logStage(const char *stage);
void setRunPhase(const char *phase,unsigned frame);
#ifdef TSX_HARNESS
[[noreturn]] void waitForWarmReboot();
#endif
int guardTitle(int (*entry)());
using MusicEntry=unsigned long (__stdcall *)(void *);
unsigned long guardMusic(MusicEntry entry,void *context);
unsigned long guardDialogue(MusicEntry entry,void *context);
}
