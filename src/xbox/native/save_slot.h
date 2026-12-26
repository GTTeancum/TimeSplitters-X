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

    std::FILE *open(const char *path) {
        auto file=std::fopen(path,"rb");
        if (file) found=true;
        else {
            const auto attrs=GetFileAttributesA(path);
            const auto error=GetLastError();
            if (attrs!=INVALID_FILE_ATTRIBUTES ||
                (error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND)) failed=true;
        }
        return file;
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
