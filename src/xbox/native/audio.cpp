#include "audio.h"
#include "audio_device.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <windows.h>

namespace tsx {
using namespace apu;
namespace {
constexpr unsigned CueCount = 1215, VoiceCount = 48, Depth = 6, Chunk = 32768;
constexpr unsigned Pending = 0x8000000au, NoLoop = 0xffffffffu;
struct Cue {
    uint32_t offset, samples, loop, rate;
    uint16_t gain, flags, envelope[5], reserved;
};
static_assert(sizeof(Cue) == 32);
struct Header { char magic[4]; uint32_t a,b,c; };
int volume(float gain)
{
    if (!(gain > 0.000631f)) return -10000;
    return gain >= 1 ? 0 : int(2000 * std::log10(gain));
}
struct Voice {
    Buffer *buffer = nullptr;
    unsigned handle = 0, priority = 0;
    const Cue *cue = nullptr;

    bool reserve()
    {
        Format fmt{1,1,48000,96000,2,16,0};
        Gain bins[] = {{0,0},{1,0}};
        Route stereo{2,bins};
        BufferDesc desc{sizeof(BufferDesc),0xa0,0,&fmt,&stereo,0};
        return DirectSoundCreateBuffer(&desc,&buffer)>=0 && buffer;
    }
    void release()
    {
        if (!buffer) return;
        if (handle) IDirectSoundBuffer_Stop(buffer);
        IDirectSoundBuffer_Release(buffer);
        *this = {};
    }
    bool stop()
    {
        if (IDirectSoundBuffer_Stop(buffer)<0) return false;
        handle = 0;
        return true;
    }
    bool apply(SoundLevel level)
    {
        float scale = cue->gain * 0.01f;
        Gain stereo[] = {{0,volume(level.left * scale)}, {1,volume(level.right * scale)}};
        Route route{2,stereo};
        float hz = cue->rate * level.pitch;
        return hz >= 188 && hz <= 191983 &&
               IDirectSoundBuffer_SetFrequency(buffer, unsigned(hz + 0.5f)) >= 0 &&
               IDirectSoundBuffer_SetMixBinVolumes(buffer,&route) >= 0;
    }
};

struct Music {
    std::FILE *file = nullptr;
    Stream *stream = nullptr;
    HANDLE worker = nullptr;
    std::atomic<bool> quit{false};
    std::atomic<unsigned> packets{0}, starved{0}, errors{0};
    unsigned length = 0, left = 0;
    volatile unsigned status[Depth]{};
    alignas(16) unsigned char pcm[Depth][Chunk];

    ~Music()
    {
        quit.store(true);
        if (worker) {
            WaitForSingleObject(worker, INFINITE);
            CloseHandle(worker);
        }
        if (stream) {
            stream->ops->flush(stream);
            stream->ops->release(stream);
        }
        if (file) std::fclose(file);
    }

    bool queue(unsigned slot)
    {
        unsigned used = 0;
        while (used < Chunk) {
            if (!left) {
                if (std::fseek(file, sizeof(Header), SEEK_SET)) return false;
                left = length;
            }
            unsigned take = Chunk - used;
            if (take > left) take = left;
            if (std::fread(pcm[slot]+used,1,take,file) != take) return false;
            left -= take;
            used += take;
        }
        Packet packet{pcm[slot], Chunk, nullptr, &status[slot], nullptr, nullptr};
        status[slot] = Pending;
        if (stream->ops->process(stream,&packet,nullptr) < 0) return false;
        ++packets;
        return true;
    }

    static DWORD WINAPI feed(LPVOID context)
    {
        auto &music = *static_cast<Music *>(context);
        unsigned slot = 0;
        bool dry = false;
        while (!music.quit.load()) {
            unsigned state = 0;
            if (music.stream->ops->status(music.stream,&state) < 0) {
                ++music.errors;
                break;
            }
            if (!dry && (state & 0x40000)) ++music.starved;
            dry = (state & 0x40000) != 0;
            // Only reuse PCM after the device has returned the packet.
            if (music.status[slot] == Pending) {
                Sleep(12);
                continue;
            }
            if (music.status[slot] != 0 || !music.queue(slot)) {
                ++music.errors;
                break;
            }
            slot = (slot+1) % Depth;
        }
        return 0;
    }

    bool start(unsigned id, float gain, bool paused)
    {
        char path[48];
        std::snprintf(path,sizeof path,"D:\\music\\%u.xmu",id);
        file = std::fopen(path,"rb");
        Header h;
        if (!file || std::fread(&h,1,sizeof h,file)!=sizeof h || std::memcmp(h.magic,"XMU1",4) ||
            h.a != 44100 || !h.b || h.b > 0x1ffffff0 || h.c != 2 ||
            std::fseek(file,0,SEEK_END) || std::ftell(file) != long(16+h.b*4)) return false;
        length = h.b*4;
        Format fmt{1,2,h.a,h.a*4,4,16,0};
        StreamDesc desc{0x80,Depth,&fmt,nullptr,nullptr,nullptr};
        if (DirectSoundCreateStream(&desc,&stream)<0 ||
            IDirectSoundStream_Pause(stream,1)<0 ||
            IDirectSoundStream_SetVolume(stream,volume(gain))<0) return false;
        for (unsigned i=0; i<Depth; ++i) if (!queue(i)) return false;
        worker = CreateThread(nullptr,32768,feed,this,0,nullptr);
        return worker && (paused || IDirectSoundStream_Pause(stream,0)>=0);
    }
};
}

struct Audio::Mixer {
    Device *device = nullptr;
    std::FILE *bank = nullptr;
    Cue table[CueCount];
    unsigned char *data[CueCount]{};
    std::unique_ptr<unsigned char[]> storage;
    std::unique_ptr<Music> song;
    Voice voices[VoiceCount];
    AudioStats stats{};
    bool paused = false;
    unsigned serial = 0;

    ~Mixer()
    {
        song.reset();
        reset();
        if (bank) std::fclose(bank);
        if (device) IDirectSound_Release(device);
    }
    void reset()
    {
        // Destroy all external PCM bindings before returning the sample pool.
        for (auto &v : voices) v.release();
        std::memset(data,0,sizeof data);
        storage.reset();
        stats.active = stats.sampleBytes = 0;
    }
    Voice *lookup(unsigned handle)
    {
        unsigned slot = handle & 63;
        return handle && slot < VoiceCount && voices[slot].handle == handle ? voices+slot : nullptr;
    }
    void retire()
    {
        for (auto &v : voices) {
            if (!v.handle) continue;
            unsigned state = 0;
            if (IDirectSoundBuffer_GetStatus(v.buffer,&state)<0) {
                ++stats.deviceErrors;
                continue;
            }
            if (!(state & 3)) {
                v.handle = 0;
                --stats.active;
            }
        }
    }
};

Audio::Audio() = default;
Audio::~Audio() = default;
bool Audio::open()
{
    if (mixer) return true;
    std::unique_ptr<Mixer> m(new(std::nothrow) Mixer);
    if (!m) return false;
    m->bank = std::fopen("D:\\effects.xsb","rb");
    Header h;
    if (!m->bank || std::fread(&h,1,sizeof h,m->bank)!=sizeof h ||
        std::memcmp(h.magic,"XSB1",4) || h.a!=CueCount || h.b!=sizeof(Cue) || h.c!=sizeof h ||
        std::fread(m->table,sizeof(Cue),CueCount,m->bank)!=CueCount ||
        std::fseek(m->bank,0,SEEK_END)) return false;
    long size = std::ftell(m->bank);
    for (const auto &c : m->table)
        if (size < 0 || c.offset < sizeof h+sizeof m->table || (c.offset&127) ||
            c.offset >= unsigned(size) || c.samples < 2 || c.samples > (unsigned(size)-c.offset)/2 ||
            (c.loop != NoLoop && c.loop >= c.samples)) return false;
    if (DirectSoundCreate(nullptr,&m->device,nullptr)<0) return false;
    mixer = std::move(m);
    return true;
}

bool Audio::preload(const uint16_t *ids, unsigned count, unsigned budget)
{
    if (!mixer || (count && !ids)) return false;
    auto &m = *mixer;
    m.reset();
    if (count) m.stats = {};
    // Count each shared sample once before reserving memory.
    unsigned bytes = 0;
    for (unsigned i=0; i<count; ++i) {
        if (ids[i]>=CueCount) return false;
        const auto &c = m.table[ids[i]];
        bool seen = false;
        for (unsigned j=0; j<i; ++j) {
            auto &other = m.table[ids[j]];
            if (other.offset == c.offset) {
                if (other.samples != c.samples) return false;
                seen = true;
                break;
            }
        }
        if (seen) continue;
        unsigned padded = (c.samples*2+127)&~127u;
        if (padded > budget-bytes) return false;
        bytes += padded;
    }
    if (!bytes) return true;
    m.storage.reset(new(std::nothrow) unsigned char[bytes+127]);
    if (!m.storage) return false;
    auto *next = reinterpret_cast<unsigned char *>((uintptr_t(m.storage.get())+127)&~uintptr_t(127));
    for (unsigned i=0; i<count; ++i) {
        unsigned id = ids[i];
        auto &c = m.table[id];
        for (unsigned j=0; j<i; ++j)
            if (m.table[ids[j]].offset == c.offset) { m.data[id] = m.data[ids[j]]; break; }
        if (m.data[id]) continue;
        if (std::fseek(m.bank,c.offset,SEEK_SET) || std::fread(next,2,c.samples,m.bank)!=c.samples) {
            m.reset();
            return false;
        }
        m.data[id] = next;
        next += (c.samples*2+127)&~127u;
    }
    for (auto &voice : m.voices) {
        if (!voice.reserve()) {
            ++m.stats.deviceErrors;
            m.reset();
            return false;
        }
    }
    m.stats.sampleBytes = bytes;
    return true;
}

Audio::Handle Audio::play(unsigned cue, SoundLevel level, unsigned priority)
{
    if (!mixer) return 0;
    auto &m = *mixer;
    if (cue>=CueCount || !m.data[cue]) { ++m.stats.missing; return 0; }
    if (m.paused) return 0;
    if (m.stats.active == VoiceCount) m.retire();
    Voice *best = nullptr;
    for (auto &v : m.voices) {
        if (!v.handle) { best = &v; break; }
        if (v.priority <= priority && (!best || v.priority < best->priority ||
            (v.priority == best->priority && int(v.handle-best->handle)<0))) best = &v;
    }
    if (!best) { ++m.stats.rejected; return 0; }
    if (best->handle) {
        if (!best->stop()) { ++m.stats.deviceErrors; return 0; }
        ++m.stats.stolen;
        --m.stats.active;
    }
    auto &c = m.table[cue];
    best->cue = &c;
    auto &b = best->buffer;
    if (IDirectSoundBuffer_SetBufferData(b,m.data[cue],c.samples*2)<0 ||
        (c.loop!=NoLoop && IDirectSoundBuffer_SetLoopRegion(b,c.loop*2,(c.samples-c.loop)*2)<0) ||
        !best->apply(level) || IDirectSoundBuffer_SetCurrentPosition(b,0)<0 ||
        IDirectSoundBuffer_Play(b,0,0,c.loop!=NoLoop)<0) {
        ++m.stats.deviceErrors;
        return 0;
    }
    if (!(m.serial += 64)) m.serial = 64;
    best->handle = m.serial | unsigned(best-m.voices);
    best->priority = priority;
    if (++m.stats.active > m.stats.peak) m.stats.peak = m.stats.active;
    return best->handle;
}

bool Audio::update(Handle sound, SoundLevel level)
{
    Voice *v = mixer ? mixer->lookup(sound) : nullptr;
    if (!v) return false;
    if (v->apply(level)) return true;
    ++mixer->stats.deviceErrors;
    return false;
}

void Audio::stop(Handle sound)
{
    if (auto *v = mixer ? mixer->lookup(sound) : nullptr) {
        if (v->stop()) --mixer->stats.active;
        else ++mixer->stats.deviceErrors;
    }
}

void Audio::pause(bool paused)
{
    if (!mixer || mixer->paused==paused) return;
    mixer->paused = paused;
    for (auto &v : mixer->voices)
        if (v.handle && IDirectSoundBuffer_Pause(v.buffer,paused)<0) ++mixer->stats.deviceErrors;
    if (mixer->song && IDirectSoundStream_Pause(mixer->song->stream,paused)<0)
        ++mixer->stats.deviceErrors;
}

bool Audio::music(unsigned track, float level)
{
    if (!mixer) return false;
    stopMusic();
    std::unique_ptr<Music> song(new(std::nothrow) Music);
    if (!song || !song->start(track,level,mixer->paused)) {
        ++mixer->stats.streamErrors;
        return false;
    }
    mixer->song = std::move(song);
    return true;
}

void Audio::musicLevel(float level)
{
    if (mixer && mixer->song && IDirectSoundStream_SetVolume(mixer->song->stream,volume(level))<0)
        ++mixer->stats.deviceErrors;
}

void Audio::stopMusic()
{
    if (!mixer || !mixer->song) return;
    auto &s = *mixer->song;
    s.quit.store(true);
    WaitForSingleObject(s.worker, INFINITE);
    mixer->stats.packets += s.packets.load();
    mixer->stats.starved += s.starved.load();
    mixer->stats.streamErrors += s.errors.load();
    mixer->song.reset();
}

AudioStats Audio::service()
{
    if (!mixer) return {};
    DirectSoundDoWork();
    mixer->retire();
    auto snapshot = mixer->stats;
    if (auto *s = mixer->song.get()) {
        snapshot.packets += s->packets.load();
        snapshot.starved += s->starved.load();
        snapshot.streamErrors += s->errors.load();
    }
    return snapshot;
}
}
