#include "run_log.h"
#include "../pbkit/ts_scan.h"
#include <atomic>
#include <cstdlib>
#include <windows.h>
#include <excpt.h>
#include <xboxkrnl/xboxkrnl.h>

namespace tsx {
namespace {
HANDLE journal=INVALID_HANDLE_VALUE;
unsigned started;
HANDLE stopEvent=nullptr,observer=nullptr;
std::atomic<unsigned> progress{0};
std::atomic<const char *> phase{"startup"};
std::atomic<unsigned> frame{0};
std::atomic_flag handling=ATOMIC_FLAG_INIT;

// Keep even the exception path independent of stdio, heap allocations,
// the regular log mutex and the display. Never consume the exception.
struct Record {
    char data[384];
    unsigned n=0;
    void append(const char *s) {
        while (*s && n<sizeof data-2) data[n++]=*s++;
    }
    void hex(unsigned value) {
        append("0x");
        for (int shift=28;shift>=0 && n<sizeof data-2;shift-=4)
            data[n++]="0123456789abcdef"[(value>>shift)&15];
    }
    void number(unsigned value) {
        char digits[10];
        unsigned len=0;
        do { digits[len++]=char('0'+value%10); value/=10; } while (value);
        while (len && n<sizeof data-2) data[n++]=digits[--len];
    }
    void finish() {
        data[n++]='\r';
        data[n++]='\n';
        writeRunLog(data,n);
    }
};

int fault(EXCEPTION_POINTERS *p,const char *thread)
{
    if (!p || !p->ExceptionRecord || journal==INVALID_HANDLE_VALUE ||
        KeGetCurrentIrql()!=0 || handling.test_and_set()) return EXCEPTION_CONTINUE_SEARCH;
    const auto &e=*p->ExceptionRecord;
    Record line;
    line.append("[TS:exception] thread="); line.append(thread);
    line.append(" code="); line.hex(e.ExceptionCode);
    line.append(" address="); line.hex(reinterpret_cast<unsigned>(e.ExceptionAddress));
    if (p->ContextRecord) {
        line.append(" eip="); line.hex(p->ContextRecord->Eip);
        line.append(" esp="); line.hex(p->ContextRecord->Esp);
        line.append(" ebp="); line.hex(p->ContextRecord->Ebp);
    }
    if (e.NumberParameters>=2 && unsigned(e.ExceptionCode)==0xc0000005u) {
        line.append(" access="); line.number(e.ExceptionInformation[0]);
        line.append(" target="); line.hex(e.ExceptionInformation[1]);
    }
    line.append(" phase="); line.append(phase.load(std::memory_order_relaxed));
    line.append(" frame="); line.number(frame.load(std::memory_order_relaxed));
    line.append(" ms="); line.number(GetTickCount()-started);
    line.finish();
    handling.clear();
    return EXCEPTION_CONTINUE_SEARCH;
}

// Observe progress without a graphics call or a periodic file write.
// A scheduled thread can report a blocked main thread, not a kernel lockup.
DWORD WINAPI observeProgress(void *)
{
    unsigned last=progress.load(),since=GetTickCount();
    bool reported=false;
    while (WaitForSingleObject(stopEvent,1000)==WAIT_TIMEOUT) {
        const unsigned current=progress.load(),now=GetTickCount();
        if (current!=last) {
            last=current;
            since=now;
            reported=false;
        } else if (!reported && now-since>=5000) {
            Record line;
            line.append("[TS:stall] ms="); line.number(now-started);
            line.append(" phase="); line.append(phase.load());
            line.append(" frame="); line.number(frame.load());
            line.append(" scans="); line.number(ts60_scan_next);
            line.append(" unchangedMs="); line.number(now-since);
            line.finish();
            reported=true;
        }
    }
    return 0;
}

void runtimeExit()
{
    if (observer) {
        SetEvent(stopEvent);
        if (WaitForSingleObject(observer,2000)!=WAIT_OBJECT_0) return;
        CloseHandle(observer);
    }
    if (stopEvent) CloseHandle(stopEvent);
    logStage("runtime exit callback");
    if (journal!=INVALID_HANDLE_VALUE) CloseHandle(journal);
    journal=INVALID_HANDLE_VALUE;
}
}

#ifdef TSX_HARNESS
[[noreturn]] void waitForWarmReboot()
{
    // Early exits can arrive before display or controller initialization.
    // Leave the machine idle for XBDM without requiring vblank or polling.
    logStage("waiting for XBDM warm reboot");
    for (;;) {
        Sleep(500);
        progress.fetch_add(1,std::memory_order_relaxed);
    }
}
#endif

int guardTitle(int (*entry)())
{
    __try { return entry(); }
    __except (fault(GetExceptionInformation(),"main")) { return 1; }
}

unsigned long guardMusic(MusicEntry entry,void *context)
{
    __try { return entry(context); }
    __except (fault(GetExceptionInformation(),"music")) { return 1; }
}

unsigned long guardDialogue(MusicEntry entry,void *context)
{
    __try { return entry(context); }
    __except (fault(GetExceptionInformation(),"dialogue")) { return 1; }
}

bool writeRunLog(const char *data,unsigned length)
{
    if (journal==INVALID_HANDLE_VALUE) return false;
    DWORD written=0;
    IO_STATUS_BLOCK io{};
    return WriteFile(journal,data,length,&written,nullptr) && written==length &&
           NT_SUCCESS(NtFlushBuffersFile(journal,&io));
}

void setRunPhase(const char *stage,unsigned current)
{
    frame.store(current,std::memory_order_relaxed);
    phase.store(stage,std::memory_order_relaxed);
    progress.fetch_add(1,std::memory_order_relaxed);
}

void logStage(const char *stage)
{
    phase.store(stage,std::memory_order_relaxed);
    progress.fetch_add(1,std::memory_order_relaxed);
    if (journal==INVALID_HANDLE_VALUE) return;
    Record line;
    line.append("[TS:stage] ms="); line.number(GetTickCount()-started);
    line.append(" frame="); line.number(frame.load(std::memory_order_relaxed));
    line.append(" "); line.append(stage);
    line.finish();
}

void beginRunLog()
{
    // Keep the last attempt available if the dashboard relaunches the game.
    journal=CreateFileA("D:\\Timesplitters.log",GENERIC_WRITE,FILE_SHARE_READ,
                        nullptr,OPEN_ALWAYS,FILE_FLAG_WRITE_THROUGH,nullptr);
    if (journal==INVALID_HANDLE_VALUE ||
        SetFilePointer(journal,0,nullptr,FILE_END)==INVALID_SET_FILE_POINTER) {
        if (journal!=INVALID_HANDLE_VALUE) CloseHandle(journal);
        journal=INVALID_HANDLE_VALUE;
        DbgPrint("[TS:log] Timesplitters.log unavailable\n");
        return;
    }
    started=GetTickCount();
    logStage("begin run");
    if (std::atexit(runtimeExit)!=0) {
        logStage("exit callback registration failed");
        return;
    }
    stopEvent=CreateEventA(nullptr,TRUE,FALSE,nullptr);
    if (stopEvent) observer=CreateThread(nullptr,16384,observeProgress,nullptr,0,nullptr);
    if (!observer) logStage("stall observer unavailable");
}
}
