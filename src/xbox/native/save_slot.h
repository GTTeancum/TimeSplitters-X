#pragma once
#include <cstdio>
#include <cstring>
#include "run_log.h"
#define NOMINMAX
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

namespace tsx {
// An open failure alone does not establish that a slot is empty. Preserve
// both copies on I/O errors, even when an older record is still playable.
struct SaveScan {
    bool found=false, failed=false;

    // A complete read of a truncated record is a format failure, not a
    // drive failure. Never probe past EOF to determine record length.
    struct Reader {
        SaveScan &scan;
        HANDLE file;
        unsigned left=0;
        Reader(SaveScan &owner,const char *path) : scan(owner),
            file(CreateFileA(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr))
        {
            if (file==INVALID_HANDLE_VALUE) {
                const auto attrs=GetFileAttributesA(path);
                const auto error=GetLastError();
                if (attrs!=INVALID_FILE_ATTRIBUTES ||
                    (error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND)) scan.failed=true;
                return;
            }
            scan.found=true;
            LARGE_INTEGER size{};
            if (!GetFileSizeEx(file,&size) || size.QuadPart<0 || size.QuadPart>0xffffffffLL)
                scan.failed=true;
            else left=unsigned(size.QuadPart);
        }
        Reader(const Reader &)=delete;
        Reader &operator=(const Reader &)=delete;
        ~Reader() {
            if (file!=INVALID_HANDLE_VALUE && !CloseHandle(file)) scan.failed=true;
        }
        bool read(void *dest,unsigned bytes) {
            if (bytes>left) return false;
            if (!bytes) return true;
            DWORD done=0;
            if (!ReadFile(file,dest,bytes,&done,nullptr) || done!=bytes) {
                scan.failed=true;
                return false;
            }
            left-=bytes;
            return true;
        }
    };
    template<class Record>
    unsigned readRecord(const char *path,Record &data) {
        Reader input(*this,path);
        const unsigned bytes=input.left;
        return bytes && bytes<=sizeof data && input.read(&data,bytes) ? bytes : 0;
    }
    constexpr bool writable(bool valid) const {
        return !failed && (!found || valid);
    }
};
static_assert(SaveScan{}.writable(false) && !SaveScan{true,false}.writable(false) &&
              SaveScan{true,false}.writable(true) && !SaveScan{true,true}.writable(true) &&
              !SaveScan{false,true}.writable(false));

// Publish the new generation only after a flushed, byte-verified write.
// MapMaker records have variable-length tile and item arrays.
inline bool writeSaveBytes(const char *path,const void *data,unsigned length)
{
    CreateDirectoryA("E:\\UDATA",nullptr);
    CreateDirectoryA("E:\\UDATA\\54530001",nullptr);
    const auto file=CreateFileA(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,
                                FILE_FLAG_WRITE_THROUGH,nullptr);
    auto failure=[&](const char *step,unsigned code,unsigned bytes) {
        char line[144];
        const int n=std::snprintf(line,sizeof line,
            "[TS:saveError] path=%s step=%s code=0x%x bytes=%u expected=%u\n",
            path,step,code,bytes,length);
        if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
        return false;
    };
    if (file==INVALID_HANDLE_VALUE) return failure("open",GetLastError(),0);
    DWORD bytes=0;
    IO_STATUS_BLOCK io{};
    const bool ok=WriteFile(file,data,length,&bytes,nullptr);
    const unsigned error=ok ? 0 : GetLastError();
    const bool written=ok && bytes==length;
    const auto status=written ? NtFlushBuffersFile(file,&io) : 0;
    const bool closed=CloseHandle(file);
    const unsigned closeError=closed ? 0 : GetLastError();
    if (!written) return failure(ok ? "short" : "write",error,bytes);
    if (!NT_SUCCESS(status)) return failure("flush",status,bytes);
    if (!closed) return failure("close",closeError,bytes);
    // Read from a fresh handle before advancing the generation. Keep
    // the prior slot intact even if the new file was truncated on disk.
    SaveScan check;
    unsigned verified=0;
    {
        SaveScan::Reader input(check,path);
        if (!check.failed && input.left==length) {
            const auto *expected=reinterpret_cast<const unsigned char *>(data);
            unsigned char block[2048];
            while (input.left) {
                const unsigned count=input.left<sizeof block ? input.left : sizeof block;
                if (!input.read(block,count) || std::memcmp(block,expected+verified,count)) break;
                verified+=count;
            }
        }
    }
    if (check.failed || verified!=length)
        return failure(check.failed ? "readback" : "mismatch",0,verified);
    return true;
}

template<class Record>
bool writeSaveSlot(const char *path,const Record &data)
{
    return writeSaveBytes(path,&data,sizeof data);
}
}
