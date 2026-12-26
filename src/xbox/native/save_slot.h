#pragma once
#include <cstdio>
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

// Both save families alternate slots. Publish the new generation only
// after the complete record has reached the drive and the handle closes.
template<class Record>
bool writeSaveSlot(const char *path,const Record &data)
{
    CreateDirectoryA("E:\\UDATA",nullptr);
    CreateDirectoryA("E:\\UDATA\\54530001",nullptr);
    const auto file=CreateFileA(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,
                                FILE_FLAG_WRITE_THROUGH,nullptr);
    if (file==INVALID_HANDLE_VALUE) return false;
    DWORD bytes=0;
    IO_STATUS_BLOCK io{};
    const bool written=WriteFile(file,&data,sizeof data,&bytes,nullptr) && bytes==sizeof data &&
                       NT_SUCCESS(NtFlushBuffersFile(file,&io));
    return CloseHandle(file) && written;
}
}
