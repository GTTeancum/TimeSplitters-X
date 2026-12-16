#pragma once
#include <cstdint>

// Xbox DirectSound ABI. Keep the console SDK's platform headers isolated
// from nxdk, which supplies the kernel imports and thread implementation.
namespace tsx::apu {
struct Device;
struct Buffer;
#pragma pack(push, 1)
struct Format {
    uint16_t type, channels;
    uint32_t rate, throughput;
    uint16_t alignment, bits, extra;
};
#pragma pack(pop)
struct Gain { unsigned output; int volume; };
struct Route { unsigned count; const Gain *gains; };
struct BufferDesc {
    unsigned size, capabilities, bytes;
    Format *format;
    const Route *route;
    unsigned input;
};
struct StreamDesc {
    unsigned capabilities, depth;
    Format *format;
    void *callback, *context;
    const Route *route;
};
struct Packet {
    void *data;
    unsigned bytes;
    unsigned *completed;
    volatile unsigned *status;
    void *event;
    int64_t *time;
};
static_assert(sizeof(Format)==18 && sizeof(BufferDesc)==24 && sizeof(StreamDesc)==24 &&
              sizeof(Packet)==24 && sizeof(Route)==8);
struct Stream;
struct Operations {
    unsigned (__stdcall *retain)(Stream *);
    unsigned (__stdcall *release)(Stream *);
    int (__stdcall *info)(Stream *, void *);
    int (__stdcall *status)(Stream *, unsigned *);
    int (__stdcall *process)(Stream *, const Packet *, const Packet *);
    int (__stdcall *discontinuity)(Stream *);
    int (__stdcall *flush)(Stream *);
};
struct Stream { const Operations *ops; };
extern "C" {
int __stdcall DirectSoundCreate(void *, Device **, void *);
void __stdcall DirectSoundDoWork();
int __stdcall DirectSoundCreateBuffer(const BufferDesc *, Buffer **);
int __stdcall DirectSoundCreateStream(const StreamDesc *, Stream **);
unsigned __stdcall IDirectSound_Release(Device *);
unsigned __stdcall IDirectSoundBuffer_Release(Buffer *);
int __stdcall IDirectSoundBuffer_SetBufferData(Buffer *, void *, unsigned);
int __stdcall IDirectSoundBuffer_SetCurrentPosition(Buffer *, unsigned);
int __stdcall IDirectSoundBuffer_SetFrequency(Buffer *, unsigned);
int __stdcall IDirectSoundBuffer_SetLoopRegion(Buffer *, unsigned, unsigned);
int __stdcall IDirectSoundBuffer_SetMixBinVolumes(Buffer *, const Route *);
int __stdcall IDirectSoundBuffer_GetStatus(Buffer *, unsigned *);
int __stdcall IDirectSoundBuffer_Play(Buffer *, unsigned, unsigned, unsigned);
int __stdcall IDirectSoundBuffer_Pause(Buffer *, unsigned);
int __stdcall IDirectSoundBuffer_Stop(Buffer *);
int __stdcall IDirectSoundStream_Pause(Stream *, unsigned);
int __stdcall IDirectSoundStream_SetVolume(Stream *, int);
}
}
