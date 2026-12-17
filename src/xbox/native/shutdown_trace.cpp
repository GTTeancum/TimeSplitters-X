#include "shutdown_trace.h"
#include <cstdlib>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

namespace tsx {
namespace {
HANDLE journal=INVALID_HANDLE_VALUE;
unsigned started;

// The runtime destroys its stdio locks before invoking exit callbacks.
// Keep this path independent of stdio, the game logger and the GPU.
void runtimeExit()
{
    shutdownStep("runtime exit callback");
    if (journal!=INVALID_HANDLE_VALUE) CloseHandle(journal);
    journal=INVALID_HANDLE_VALUE;
}
}

void shutdownStep(const char *stage)
{
    if (journal==INVALID_HANDLE_VALUE) return;
    constexpr char prefix[]="[TS:exit] +";
    char line[128]="[TS:exit] +0000000000ms ";
    unsigned elapsed=GetTickCount()-started;
    constexpr unsigned digitsEnd=sizeof(prefix)-1+10;
    for (unsigned i=digitsEnd;i>sizeof(prefix)-1;) {
        line[--i]=char('0'+elapsed%10);
        elapsed/=10;
    }
    unsigned n=digitsEnd+3;
    while (*stage && n<sizeof line-2) line[n++]=*stage++;
    line[n++]='\r';
    line[n++]='\n';
    DWORD written=0;
    IO_STATUS_BLOCK io{};
    if (!WriteFile(journal,line,n,&written,nullptr) || written!=n ||
        !NT_SUCCESS(NtFlushBuffersFile(journal,&io)))
        DbgPrint("[TS:exit] journal write failed\n");
}

void beginShutdownTrace()
{
    // Preserve the previous attempt if a reboot relaunches the title.
    journal=CreateFileA("D:\\shutdown.log",GENERIC_WRITE,FILE_SHARE_READ,
                        nullptr,OPEN_ALWAYS,FILE_FLAG_WRITE_THROUGH,nullptr);
    if (journal==INVALID_HANDLE_VALUE ||
        SetFilePointer(journal,0,nullptr,FILE_END)==INVALID_SET_FILE_POINTER) {
        if (journal!=INVALID_HANDLE_VALUE) CloseHandle(journal);
        journal=INVALID_HANDLE_VALUE;
        DbgPrint("[TS:exit] journal unavailable\n");
        return;
    }
    started=GetTickCount();
    shutdownStep("begin measurement");
    if (std::atexit(runtimeExit)!=0) shutdownStep("exit callback registration failed");
}
}
