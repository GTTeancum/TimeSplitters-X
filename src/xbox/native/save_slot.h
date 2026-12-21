#pragma once
#define NOMINMAX
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

namespace tsx {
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
