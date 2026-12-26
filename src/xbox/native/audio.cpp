#include "run_log.h"
#include "audio.h"
#include "audio_device.h"
#include "../xbox_log.h"
#include "level.h"
#include <algorithm>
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
constexpr uint64_t cpuHz=733333333;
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
    Voice *next=nullptr;
    uint64_t due=0;
    unsigned frequency=0;

    bool reserve()
    {
        Format fmt{1,1,48000,96000,2,16,0};
        Gain bins[] = {{0,0},{1,0}};
        apu::Route stereo{2,bins};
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
        // Default one-shots retain a minimum level even beyond 50 units.
        // Quantize before panning, then let the APU mix the stereo bins.
        constexpr float full=8191;
        const float floor=level.ambient ? 0.f : 1024.f;
        const int base=int(floor)+int((cue->gain/100.f)*(full-floor)*level.reach);
        const int left=level.pan>0 ? int(base*(1-level.pan)) : base;
        const int right=level.pan<0 ? int(base+base*level.pan) : base;
        Gain stereo[] = {{0,volume(level.left*(left/full))},{1,volume(level.right*(right/full))}};
        apu::Route route{2,stereo};
        float hz = cue->rate * level.pitch;
        if (!(hz>=188 && hz<=191983)) return false;
        const unsigned rate=unsigned(hz+.5f);
        if (frequency!=rate && IDirectSoundBuffer_SetFrequency(buffer,rate)<0) return false;
        frequency=rate;
        return IDirectSoundBuffer_SetMixBinVolumes(buffer,&route)>=0;
    }
};

// Delayed character cues have a 20-tick lead. Keep the sample alive
// until its DirectSound handle retires, including across a pause.
struct Dialogue {
    static constexpr unsigned maxSamples=43568;
    enum State : unsigned { Idle, Requested, Ready, Failed, Playing };
    struct Slot {
        std::atomic<unsigned> state{Idle};
        unsigned cue,offset,count,handle;
        uint32_t due;
        Point position;
        unsigned char bytes[2*maxSamples+127];
        unsigned char *samples() {
            return reinterpret_cast<unsigned char *>((uintptr_t(bytes)+127)&~uintptr_t(127));
        }
    } slots[10];
    HANDLE wake=nullptr,worker=nullptr;
    std::atomic<bool> stopping{false};
    std::FILE *file=nullptr;
    ~Dialogue()
    {
        if (worker) {
            stopping.store(true);
            SetEvent(wake);
            WaitForSingleObject(worker,INFINITE);
            CloseHandle(worker);
        }
        if (wake) CloseHandle(wake);
        if (file) std::fclose(file);
    }
    static DWORD WINAPI feed(LPVOID context)
    {
        auto &d=*static_cast<Dialogue *>(context);
        while (WaitForSingleObject(d.wake,INFINITE)==WAIT_OBJECT_0) {
            for (auto &s:d.slots) {
                if (d.stopping.load()) return 0;
                if (s.state.load()!=Requested) continue;
                const bool ok=!std::fseek(d.file,s.offset,SEEK_SET) &&
                    std::fread(s.samples(),2,s.count,d.file)==s.count;
                s.state.store(ok ? Ready : Failed);
            }
        }
        return 1;
    }
    static DWORD WINAPI guardedFeed(LPVOID context) { return guardDialogue(feed,context); }
    bool start()
    {
        file=std::fopen("D:\\effects.xsb","rb");
        wake=CreateEventA(nullptr,FALSE,FALSE,nullptr);
        if (!file || !wake) return false;
        worker=CreateThread(nullptr,32768,guardedFeed,this,0,nullptr);
        return worker!=nullptr;
    }
};

struct Music {
    std::FILE *file = nullptr;
    Stream *stream = nullptr;
    HANDLE worker = nullptr;
    HANDLE shutdown=nullptr, returned[Depth]{};
    std::atomic<unsigned> packets{0}, starved{0}, errors{0};
    unsigned pauseBaseline=0;
    std::atomic<unsigned> completions{0}, worstReadUs{0};
    std::atomic<unsigned> firstDryPacket{0},peakLeft{0},peakRight{0};
    unsigned length = 0, left = 0;
    volatile unsigned status[Depth]{};
    alignas(16) unsigned char pcm[Depth][Chunk];

    void join()
    {
        if (worker) {
            SetEvent(shutdown);
            WaitForSingleObject(worker, INFINITE);
            CloseHandle(worker);
            worker=nullptr;
        }
    }

    ~Music()
    {
        join();
        if (stream) {
            stream->ops->flush(stream);
            stream->ops->release(stream);
        }
        // The stream owns the packet destinations through flush and release.
        for (auto event:returned) if (event) CloseHandle(event);
        if (shutdown) CloseHandle(shutdown);
        if (file) std::fclose(file);
    }

    bool queue(unsigned slot)
    {
        const auto begin=__builtin_ia32_rdtsc();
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
        const unsigned us=unsigned((__builtin_ia32_rdtsc()-begin)*3/2200);
        if (us>worstReadUs.load()) worstReadUs.store(us);
        Packet packet{pcm[slot], Chunk, nullptr, &status[slot], returned[slot], nullptr};
        status[slot] = Pending;
        if (stream->ops->process(stream,&packet,nullptr) < 0) return false;
        ++packets;
        return true;
    }

    static DWORD WINAPI guardedFeed(LPVOID context)
    {
        return guardMusic(feed,context);
    }

    static DWORD WINAPI feed(LPVOID context)
    {
        auto &music = *static_cast<Music *>(context);
        unsigned slot = 0;
        bool dry = false;
        for (;;) {
            // One completion event per PCM slot keeps consecutive returns
            // distinct while the worker reads the previous chunk from disk.
            const HANDLE events[]={music.shutdown,music.returned[slot]};
            const DWORD wake=WaitForMultipleObjects(2,events,FALSE,INFINITE);
            if (wake==WAIT_OBJECT_0) break;
            if (wake!=WAIT_OBJECT_0+1 || music.status[slot]!=0) {
                ++music.errors;
                break;
            }
            // Observe only PCM blocks DirectSound successfully returned.
            // Sample each channel before the slot is reused by the reader.
            const auto *pcm=reinterpret_cast<const int16_t *>(music.pcm[slot]);
            unsigned l=music.peakLeft.load(),r=music.peakRight.load();
            for (unsigned i=0;i<Chunk/2;i+=2) {
                const auto a=unsigned(pcm[i]<0 ? -int(pcm[i]) : pcm[i]);
                const auto b=unsigned(pcm[i+1]<0 ? -int(pcm[i+1]) : pcm[i+1]);
                if (a>l) l=a;
                if (b>r) r=b;
            }
            music.peakLeft.store(l);
            music.peakRight.store(r);
            ++music.completions;
            unsigned state = 0;
            if (music.stream->ops->status(music.stream,&state) < 0) {
                ++music.errors;
                break;
            }
            if (!dry && (state & 0x40000)) {
                if (!music.starved.load()) music.firstDryPacket.store(music.completions.load());
                ++music.starved;
            }
            dry = (state & 0x40000) != 0;
            if (!music.queue(slot)) {
                ++music.errors;
                break;
            }
            slot = (slot+1) % Depth;
        }
        return 0;
    }

    bool start(unsigned id, float gain)
    {
        char path[48];
        std::snprintf(path,sizeof path,"D:\\music\\%u.xmu",id);
        file = std::fopen(path,"rb");
        Header h;
        if (!file || std::fread(&h,1,sizeof h,file)!=sizeof h || std::memcmp(h.magic,"XMU1",4) ||
            h.a != 44100 || !h.b || h.b > 0x1ffffff0 || h.c != 2 ||
            std::fseek(file,0,SEEK_END) || std::ftell(file) != long(16+h.b*4)) return false;
        length = h.b*4;
        shutdown=CreateEventA(nullptr,TRUE,FALSE,nullptr);
        if (!shutdown) return false;
        for (auto &event:returned) {
            event=CreateEventA(nullptr,FALSE,FALSE,nullptr);
            if (!event) return false;
        }
        Format fmt{1,2,h.a,h.a*4,4,16,0};
        StreamDesc desc{0x80,Depth,&fmt,nullptr,nullptr,nullptr};
        if (DirectSoundCreateStream(&desc,&stream)<0 ||
            IDirectSoundStream_Pause(stream,1)<0 ||
            IDirectSoundStream_SetVolume(stream,volume(gain))<0) return false;
        for (unsigned i=0; i<Depth; ++i) if (!queue(i)) return false;
        worker = CreateThread(nullptr,32768,guardedFeed,this,0,nullptr);
        return worker && IDirectSoundStream_Pause(stream,0)>=0;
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
    std::unique_ptr<Dialogue> dialogue;
    Voice voices[VoiceCount], menu;
    struct Acting {
        Voice voice;
        std::unique_ptr<unsigned char[]> samples;
        unsigned char *aligned() const {
            return reinterpret_cast<unsigned char *>((uintptr_t(samples.get())+127)&~uintptr_t(127));
        }
        void clear() {
            voice.release();
            samples.reset();
        }
        bool load(std::FILE *bank,Cue &c) {
            clear();
            if (!c.samples || c.samples>327680 || c.loop!=NoLoop) return false;
            samples.reset(new(std::nothrow) unsigned char[c.samples*2+127]);
            if (!samples || std::fseek(bank,c.offset,SEEK_SET) ||
                std::fread(aligned(),2,c.samples,bank)!=c.samples) {
                clear();
                return false;
            }
            voice.cue=&c;
            return true;
        }
    } acting[4], transition;
    struct Emitter {
        Handle voice;
        Point source;
        float gain,range;
        SoundLevel last;
        const Point *tracked;
    } emitters[sourceLimit]{};
    unsigned emitterCount=0;
    uint32_t started[(CueCount+31)/32]{};
    unsigned distinct=0;
    Point forward{},right{};
    float heading=0,tilt=0;
    bool hasBasis=false;
    Voice *firstDue=nullptr;
    AudioStats stats{};
    bool paused = false;
    unsigned serial = 0;

    ~Mixer()
    {
        logStage("releasing mixer");
        song.reset();
        transition.clear();
        reset();
        if (bank) std::fclose(bank);
        logStage("releasing DirectSound");
        if (device) IDirectSound_Release(device);
        logStage("mixer released");
    }
    void reset()
    {
        distinct=0;
        emitterCount=0;
        std::memset(started,0,sizeof started);
        hasBasis=false;
        // Destroy all external PCM bindings before returning the sample pool.
        firstDue=nullptr;
        menu.release();
        for (auto &a:acting) a.clear();
        for (auto &v : voices) v.release();
        dialogue.reset();
        std::memset(data,0,sizeof data);
        storage.reset();
        stats.active = stats.sampleBytes = 0;
    }
    Voice *lookup(unsigned handle)
    {
        unsigned slot = handle & 63;
        return handle && slot < VoiceCount && voices[slot].handle == handle ? voices+slot : nullptr;
    }
    void unschedule(Voice &v)
    {
        if (!v.due) return;
        Voice **link=&firstDue;
        while (*link && *link!=&v) link=&(*link)->next;
        if (*link) *link=v.next;
        v.next=nullptr;
        v.due=0;
    }
    void schedule(Voice &v,uint64_t when)
    {
        Voice **link=&firstDue;
        while (*link && (*link)->due<=when) link=&(*link)->next;
        v.next=*link;
        v.due=when;
        *link=&v;
    }
    // A predicted end is only the first opportunity to ask the APU.
    // The device alone authorizes reclaiming a playing buffer.
    bool finished(Voice &v)
    {
        unsigned state=0;
        ++stats.statusChecks;
        if (IDirectSoundBuffer_GetStatus(v.buffer,&state)<0) {
            ++stats.deviceErrors;
            return false;
        }
        if (state&3) return false;
        unschedule(v);
        v.handle=0;
        --stats.active;
        return true;
    }
    void retire()
    {
        if (!firstDue) return;
        const uint64_t now=__builtin_ia32_rdtsc();
        while (firstDue && firstDue->due<=now) {
            Voice &v=*firstDue;
            if (finished(v)) continue;
            ++stats.retries;
            unschedule(v);
            schedule(v,now+cpuHz/1000);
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
    // A muted level starts a fresh report with an empty cue list.
    // Only the null release call preserves the outgoing segment totals.
    if (ids) m.stats = {};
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
        if (padded > budget-bytes) {
            char line[128];
            const int n=std::snprintf(line,sizeof line,
                "[TS:samples] limit=%u resident=%u next=%u cue=%u requested=%u\n",
                budget,bytes,padded,unsigned(ids[i]),count);
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
            return false;
        }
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

bool Audio::openDialogue()
{
    if (!mixer || mixer->dialogue) return false;
    std::unique_ptr<Dialogue> d(new(std::nothrow) Dialogue);
    if (!d || !d->start()) return false;
    mixer->dialogue=std::move(d);
    return true;
}

void Audio::queueLine(unsigned cue,Point position,uint32_t tick)
{
    if (!mixer || !mixer->dialogue) return;
    auto &m=*mixer;
    if (cue>=CueCount || m.table[cue].samples>Dialogue::maxSamples || m.table[cue].loop!=NoLoop) {
        ++m.stats.missing;
        return;
    }
    for (auto &s:m.dialogue->slots) if (s.state.load()==Dialogue::Idle) {
        s.cue=cue;
        s.offset=m.table[cue].offset;
        s.count=m.table[cue].samples;
        s.position=position;
        s.due=tick+20;
        s.state.store(Dialogue::Requested);
        SetEvent(m.dialogue->wake);
        ++m.stats.linesQueued;
        return;
    }
    ++m.stats.linesDropped;
}

void Audio::advanceDialogue(uint32_t tick,float gain,const LocalPlayers &players)
{
    if (!mixer || !mixer->dialogue || mixer->paused) return;
    auto &m=*mixer;
    for (auto &s:m.dialogue->slots) {
        const unsigned state=s.state.load();
        if (state==Dialogue::Playing) {
            if (!m.lookup(s.handle)) s.state.store(Dialogue::Idle);
        } else if (state==Dialogue::Failed) {
            ++m.stats.lineReadErrors;
            s.state.store(Dialogue::Idle);
        } else if (state==Dialogue::Ready && int32_t(tick-s.due)>=0) {
            if (tick!=s.due) ++m.stats.linesLate;
            const auto level=spatial(gain,players,s.position,50,false);
            s.handle=playSample(s.cue,level,1,s.samples());
            if (s.handle) ++m.stats.linesPlayed;
            else ++m.stats.linesDropped;
            s.state.store(s.handle ? Dialogue::Playing : Dialogue::Idle);
        }
    }
}

void Audio::beginFrame()
{
    if (!mixer || !mixer->distinct) return;
    std::memset(mixer->started,0,sizeof mixer->started);
    mixer->distinct=0;
}

bool Audio::event(unsigned cue,float gain,const LocalPlayers &players,const Point *source,float range)
{
    if (!mixer || mixer->paused) return false;
    auto &m=*mixer;
    struct Measure {
        AudioStats &stats;
        uint64_t start=__builtin_ia32_rdtsc();
        ~Measure() {
            const uint64_t elapsed=__builtin_ia32_rdtsc()-start;
            stats.eventCycles+=elapsed;
            if (elapsed>stats.peakEventCycles) stats.peakEventCycles=elapsed;
        }
    } measure{m.stats};
    ++m.stats.events;
    if (cue>=CueCount) { ++m.stats.missing; return false; }
    // The first occurrence wins, including its position. The original
    // tracks up to 100 distinct cue IDs for one displayed update.
    auto &word=m.started[cue/32];
    const uint32_t bit=1u<<(cue%32);
    if (word&bit) { ++m.stats.duplicates; return true; }
    if (m.distinct<100) { word|=bit; ++m.distinct; }
    const auto level=source ? spatial(gain,players,*source,range,false) : SoundLevel{gain,gain,1};
    const bool started=play(cue,level,1)!=0;
    if (started && source && (cue==171 || cue==172)) {
        ++m.stats.meleeStarts;
        if (level.pan!=0) ++m.stats.meleePanned;
    }
    return started;
}

SoundLevel Audio::spatial(float gain,const LocalPlayers &players,const Point &position,
                          float range,bool ambient)
{
    auto &m=*mixer;
    const Point *source=&position;
    SoundLevel level{gain,gain,1};
    level.ambient=ambient;
    if (players.count) {
        if (!ambient) ++m.stats.positioned;
        float nearest=range*range;
        for (unsigned i=0;i<players.count;++i) {
            const auto &p=players.views[i].eye;
            const float x=source->x-p.x,y=source->y-p.y,z=source->z-p.z;
            nearest=(std::min)(nearest,x*x+y*y+z*z);
        }
        if (nearest==range*range && !ambient) ++m.stats.beyondRange;
        level.reach=(range-std::sqrt(nearest))/range;
        // Split screens share a centered mix. A single listener uses
        // the camera's right and back axes, including its current tilt.
        if (players.count==1 && (!ambient || level.reach>0)) {
            const auto &v=players.views[0];
            const float heading=v.yaw+v.yawOffset,tilt=v.pitch+v.pitchOffset;
            if (!m.hasBasis || m.heading!=heading || m.tilt!=tilt) {
                m.forward=v.direction();
                const auto d=m.forward;
                const float length=std::sqrt(d.x*d.x+d.z*d.z);
                m.right=length>0 ? Point{-d.z/length,0,d.x/length} : Point{};
                m.heading=heading;
                m.tilt=tilt;
                m.hasBasis=true;
            }
            const float x=source->x-v.eye.x,y=source->y-v.eye.y,z=source->z-v.eye.z;
            const float right=m.right.x*x+m.right.z*z;
            const float back=-(m.forward.x*x+m.forward.y*y+m.forward.z*z);
            const float square=right*right+back*back;
            if (square>0) {
                level.pan=std::clamp(right/std::sqrt(square),-1.f,1.f);
                if (level.pan!=0 && !ambient) ++m.stats.panned;
            }
        }
    }
    return level;
}

bool Audio::ambience(unsigned cue,float gain,const LocalPlayers &players,const Point &source,float range,
                     const Point *tracked)
{
    if (!mixer || mixer->emitterCount>=sourceLimit || !(range>0)) return false;
    auto &m=*mixer;
    const auto level=spatial(gain,players,source,range,true);
    const Handle voice=play(cue,level,2);
    if (!voice) { ++m.stats.loopErrors; return false; }
    // Some authored sources use a short blank sample with a normal end.
    // Let it expire. Only the bank's actual repeating regions stay resident.
    if (m.table[cue].loop!=NoLoop) {
        m.emitters[m.emitterCount++]={voice,source,gain,range,level,tracked};
        ++m.stats.loops;
    }
    return true;
}

void Audio::listeners(const LocalPlayers &players)
{
    if (!mixer || mixer->paused) return;
    auto &m=*mixer;
    for (unsigned i=0;i<m.emitterCount;++i) {
        auto &e=m.emitters[i];
        const auto level=spatial(e.gain,players,e.tracked ? *e.tracked : e.source,e.range,true);
        if (!level.reach) ++m.stats.loopSilent;
        // The APU keeps sample phase even while the listener is out of range.
        if (level.reach==e.last.reach && level.pan==e.last.pan) continue;
        if (update(e.voice,level)) {
            e.last=level;
            ++m.stats.loopUpdates;
        } else ++m.stats.loopErrors;
    }
}

Audio::Handle Audio::play(unsigned cue, SoundLevel level, unsigned priority)
{
    if (!mixer) return 0;
    auto &m = *mixer;
    if (cue>=CueCount || !m.data[cue]) { ++m.stats.missing; return 0; }
    return playSample(cue,level,priority,m.data[cue]);
}

Audio::Handle Audio::playSample(unsigned cue,SoundLevel level,unsigned priority,unsigned char *samples)
{
    auto &m=*mixer;
    if (m.paused) return 0;
    if (m.stats.active == VoiceCount) {
        // Reclaim any completed voice before priority-based stealing, even
        // if hardware pitch rounding finished it ahead of its deadline.
        ++m.stats.pressureChecks;
        for (auto &v:m.voices) if (m.finished(v)) break;
    }
    Voice *best = nullptr;
    for (auto &v : m.voices) {
        if (!v.handle) { best = &v; break; }
        if (v.priority <= priority && (!best || v.priority < best->priority ||
            (v.priority == best->priority && int(v.handle-best->handle)<0))) best = &v;
    }
    if (!best) { ++m.stats.rejected; return 0; }
    if (best->handle) {
        if (!best->stop()) { ++m.stats.deviceErrors; return 0; }
        m.unschedule(*best);
        ++m.stats.stolen;
        --m.stats.active;
    }
    auto &c = m.table[cue];
    best->cue = &c;
    best->frequency=0;
    auto &b = best->buffer;
    if (IDirectSoundBuffer_SetBufferData(b,samples,c.samples*2)<0 ||
        (c.loop!=NoLoop && IDirectSoundBuffer_SetLoopRegion(b,c.loop*2,(c.samples-c.loop)*2)<0) ||
        !best->apply(level) || IDirectSoundBuffer_SetCurrentPosition(b,0)<0 ||
        IDirectSoundBuffer_Play(b,0,0,c.loop!=NoLoop)<0) {
        ++m.stats.deviceErrors;
        return 0;
    }
    if (!(m.serial += 64)) m.serial = 64;
    best->handle = m.serial | unsigned(best-m.voices);
    best->priority = priority;
    if (c.loop==NoLoop) {
        const uint64_t duration=(cpuHz*c.samples+best->frequency-1)/best->frequency;
        m.schedule(*best,__builtin_ia32_rdtsc()+duration);
    }
    if (++m.stats.active > m.stats.peak) m.stats.peak = m.stats.active;
    return best->handle;
}

bool Audio::update(Handle sound, SoundLevel level)
{
    Voice *v = mixer ? mixer->lookup(sound) : nullptr;
    if (!v) return false;
    const unsigned old=v->frequency;
    const bool ok=v->apply(level);
    if (old!=v->frequency && v->due) {
        const uint64_t now=__builtin_ia32_rdtsc();
        const uint64_t left=v->due>now ? v->due-now : 0;
        mixer->unschedule(*v);
        mixer->schedule(*v,now+left*old/v->frequency);
    }
    if (ok) return true;
    ++mixer->stats.deviceErrors;
    return false;
}

void Audio::stop(Handle sound)
{
    if (auto *v = mixer ? mixer->lookup(sound) : nullptr) {
        if (v->stop()) {
            mixer->unschedule(*v);
            --mixer->stats.active;
        }
        else ++mixer->stats.deviceErrors;
    }
}

// Menu cues own a separate buffer and can start while simulation is paused.
static bool playMenuSample(Voice &v,Cue &c,unsigned char *data,float gain,AudioStats &stats)
{
    if ((!v.buffer && !v.reserve()) || (v.handle && !v.stop())) return false;
    v.cue=&c;
    if (IDirectSoundBuffer_SetBufferData(v.buffer,data,c.samples*2)<0 ||
        !v.apply({gain,gain,1}) || IDirectSoundBuffer_SetCurrentPosition(v.buffer,0)<0 ||
        IDirectSoundBuffer_Play(v.buffer,0,0,0)<0) {
        ++stats.deviceErrors;
        return false;
    }
    v.handle=1;
    return true;
}

bool Audio::menuCue(unsigned cue,float gain,bool throughLoad)
{
    if (!mixer || cue>=CueCount || !mixer->data[cue]) return false;
    if (throughLoad) {
        // The front end retires its entire sample pool as soon as the
        // host confirms. Keep this final one-shot alive through level load.
        auto &tail=mixer->transition;
        tail.clear();
        auto &c=mixer->table[cue];
        const unsigned bytes=c.samples*2;
        tail.samples.reset(new(std::nothrow) unsigned char[bytes+127]);
        if (!tail.samples) return false;
        auto *data=tail.aligned();
        std::memcpy(data,mixer->data[cue],bytes);
        if (playMenuSample(tail.voice,c,data,gain,mixer->stats)) return true;
        tail.clear();
        return false;
    }
    return playMenuSample(mixer->menu,mixer->table[cue],mixer->data[cue],gain,mixer->stats);
}

bool Audio::selectionVoice(unsigned seat,unsigned cue,float gain)
{
    if (!mixer || seat>=4 || cue>=CueCount) return false;
    auto &a=mixer->acting[seat];
    if (!cue) { a.clear(); return true; }
    auto &c=mixer->table[cue];
    if (!a.load(mixer->bank,c) || !playMenuSample(a.voice,c,a.aligned(),gain,mixer->stats)) {
        a.clear();
        return false;
    }
    return true;
}

// Character previews and the results screen never overlap. Use their
// independent voice so tab clicks cannot cut off a victory or defeat cue.
bool Audio::prepareResult(unsigned cue)
{
    if (!mixer || cue>=CueCount) return false;
    return mixer->acting[0].load(mixer->bank,mixer->table[cue]);
}

bool Audio::playResult(unsigned cue,float gain)
{
    if (!mixer || cue>=CueCount) return false;
    auto &a=mixer->acting[0];
    auto &c=mixer->table[cue];
    return a.samples && a.voice.cue==&c && playMenuSample(a.voice,c,a.aligned(),gain,mixer->stats);
}

// timeTickStart freezes simulation only. lvTickAfter keeps servicing
// sound and music on the real clock, including tails of shots and dialogue.
void Audio::pause(bool paused)
{
    if (!mixer || mixer->paused==paused) return;
    if (auto *song=mixer->song.get()) {
        const auto completed=song->completions.load();
        if (paused) song->pauseBaseline=completed;
        else mixer->stats.pausedPackets+=completed-song->pauseBaseline;
    }
    mixer->paused=paused;
}

bool Audio::music(unsigned track, float level)
{
    if (!mixer) return false;
    stopMusic();
    std::unique_ptr<Music> song(new(std::nothrow) Music);
    if (!song || !song->start(track,level)) {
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
    s.join();
    mixer->stats.packets += s.packets.load();
    mixer->stats.starved += s.starved.load();
    mixer->stats.firstDryPacket=s.firstDryPacket.load();
    mixer->stats.peakLeft=s.peakLeft.load();
    mixer->stats.peakRight=s.peakRight.load();
    mixer->stats.streamErrors += s.errors.load();
    const auto completed=s.completions.load();
    mixer->stats.completions += completed;
    if (mixer->paused) mixer->stats.pausedPackets+=completed-s.pauseBaseline;
    if (s.worstReadUs.load()>mixer->stats.worstReadUs) mixer->stats.worstReadUs=s.worstReadUs.load();
    mixer->song.reset();
}

AudioStats Audio::service()
{
    if (!mixer) return {};
    const auto start=__builtin_ia32_rdtsc();
    DirectSoundDoWork();
    const auto before=mixer->stats.active;
    mixer->retire();
    if (mixer->paused) mixer->stats.pausedRetired+=before-mixer->stats.active;
    auto &tail=mixer->transition;
    if (tail.voice.handle) {
        unsigned state=0;
        if (IDirectSoundBuffer_GetStatus(tail.voice.buffer,&state)>=0 && !(state&3)) tail.clear();
    }
    const uint64_t cycles=__builtin_ia32_rdtsc()-start;
    auto &stats=mixer->stats;
    stats.serviceCycles+=cycles;
    ++stats.services;
    const unsigned serviceUs=unsigned(cycles*3/2200);
    if (serviceUs>stats.peakServiceUs) stats.peakServiceUs=serviceUs;
    auto snapshot = mixer->stats;
    if (auto *s = mixer->song.get()) {
        snapshot.packets += s->packets.load();
        snapshot.starved += s->starved.load();
        snapshot.firstDryPacket=s->firstDryPacket.load();
        snapshot.peakLeft=s->peakLeft.load();
        snapshot.peakRight=s->peakRight.load();
        snapshot.streamErrors += s->errors.load();
        const auto completed=s->completions.load();
        snapshot.completions += completed;
        if (mixer->paused) snapshot.pausedPackets+=completed-s->pauseBaseline;
        const unsigned us=s->worstReadUs.load();
        if (us>snapshot.worstReadUs) snapshot.worstReadUs=us;
    }
    return snapshot;
}
}
