#include "motion.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace tsx {
namespace {
constexpr unsigned maxBones = 24;
Float4 slerp(Float4 a, Float4 b, float t)
{
    if (t<=0) return a;
    if (t>=1) return b;
    float dot = a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;
    const float sign = dot<0 ? -1.f : 1.f;
    dot *= sign;
    float left = 1-t, right = t;
    if (1-dot>0x1p-23f) {
        const float angle = std::acos(dot), divisor = std::sin(angle);
        left = std::sin(left*angle)/divisor;
        right = std::sin(right*angle)/divisor;
    }
    right *= sign;
    return {a.x*left+b.x*right,a.y*left+b.y*right,
            a.z*left+b.z*right,a.w*left+b.w*right};
}

BoneSample interpolate(const BoneSample &a, const BoneSample &b, float t)
{
    return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,
            slerp(a.rotation,b.rotation,t)};
}

// animHitReactUpdate subtracts a tick before generating both local Z
// rotations. The second joint reverses direction, then eases out cubically.
constexpr float reactionAngle(unsigned channel,float seconds)
{
    if (channel==2) return .34906587f*(seconds/.30f);
    if (seconds>.18f) return .29670599f*(2*((seconds-.18f)/.12f)-1);
    const float t=seconds/.18f;
    return -.29670599f*t*t*t;
}
static_assert(reactionAngle(2,.30f)>.349f && reactionAngle(11,.30f)>.296f &&
              reactionAngle(11,.18f)<-.296f && reactionAngle(11,.09f)<-.037f &&
              reactionAngle(11,0)==0);

void rotateLocalZ(Matrix &joint,float angle)
{
    // Rotating the two basis rows before evaluating the children preserves
    // the pivot and passes the rotation down the rig, including attachments.
    const float s=std::sin(angle),c=std::cos(angle);
    const auto x=joint.rows[0],y=joint.rows[1];
    joint.rows[0]={c*x.x+s*y.x,c*x.y+s*y.y,c*x.z+s*y.z,0};
    joint.rows[1]={c*y.x-s*x.x,c*y.y-s*x.y,c*y.z-s*x.z,0};
}

Matrix transform(const BoneSample &s, const Matrix &parent)
{
    const auto q = s.rotation;
    const float factor = 2.f/(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    const float x=q.x*factor, y=q.y*factor, z=q.z*factor;
    Matrix local{{{1-(q.y*y+q.z*z),q.x*y+q.w*z,q.x*z-q.w*y,0},
                  {q.x*y-q.w*z,1-(q.x*x+q.z*z),q.y*z+q.w*x,0},
                  {q.x*z+q.w*y,q.y*z-q.w*x,1-(q.x*x+q.y*y),0},
                  {s.x,s.y,s.z,1}}};
    const auto &r = parent.rows;
    for (auto &v : local.rows) {
        v = {v.x*r[0].x+v.y*r[1].x+v.z*r[2].x+v.w*r[3].x,
             v.x*r[0].y+v.y*r[1].y+v.z*r[2].y+v.w*r[3].y,
             v.x*r[0].z+v.y*r[1].z+v.z*r[2].z+v.w*r[3].z,v.w};
    }
    return local;
}
}

bool MotionClip::valid(unsigned bytes) const
{
    static_assert(sizeof(BoneSample)==28 && sizeof(Track)==4 && sizeof(MotionClip)==28);
    if (!std::isfinite(rootLow) || !std::isfinite(rootHigh) || !std::isfinite(reach) ||
        rootLow>rootHigh || reach<0) return false;
    if (!bones || bones>maxBones || !keys || keys>65535 || sharedBytes>bones*28 ||
        sizeof(*this)+bones*4+keys*4+sharedBytes+(bones*28-sharedBytes)*keys!=bytes)
        return false;
    const auto *times = timeline();
    if (times[0]!=0) return false;
    for (unsigned i=1; i<keys; ++i)
        if (!(times[i]>times[i-1]) || !std::isfinite(times[i])) return false;
    unsigned cursors[2]{};
    for (unsigned i=0; i<bones; ++i) {
        const Track track = tracks()[i];
        auto accept = [&](unsigned code, unsigned size) {
            auto &pos = cursors[code>>15];
            if (pos!=(code & 32767)) return false;
            pos += size;
            return true;
        };
        if (!accept(track.position,12) || !accept(track.rotation,16)) return false;
    }
    return cursors[0]==sharedBytes;
}

// Selection props animate the entire object with one channel, even when
// the converted mesh has multiple parts. Preserve authored root travel.
bool MotionClip::rigid(float seconds,float scale,const Matrix &base,Matrix &world) const
{
    if (bones!=1) return false;
    BoneSample s;
    sample(seconds,&s);
    s.x*=scale;
    s.y*=scale;
    s.z*=scale;
    world=transform(s,base);
    return true;
}

Float4 MotionClip::root(float seconds) const
{
    const unsigned offset = tracks()[0].position;
    const float *times = timeline();
    const auto *common = reinterpret_cast<const uint8_t *>(times+keys);
    const unsigned stride = bones*28-sharedBytes;
    auto read = [&](unsigned index) {
        const auto *p = common+(offset&32767);
        if (offset&32768) p += sharedBytes+stride*index;
        Float4 value{};
        std::memcpy(&value,p,12);
        return value;
    };
    if (!(offset&32768) || seconds<=0) return read(0);
    if (seconds>=duration()) return read(keys-1);
    const unsigned hi = unsigned(std::lower_bound(times,times+keys,seconds)-times);
    const auto a = read(hi-1), b = read(hi);
    const float t = (seconds-times[hi-1])/(times[hi]-times[hi-1]);
    return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,0};
}

void MotionClip::sample(float seconds, BoneSample *out) const
{
    const float *times = timeline();
    const auto *common = reinterpret_cast<const uint8_t *>(times+keys);
    const unsigned stride = bones*28-sharedBytes;
    unsigned hi = unsigned(std::lower_bound(times,times+keys,seconds)-times);
    if (hi==keys) hi=keys-1;
    const unsigned lo = hi && seconds<times[hi] ? hi-1 : hi;
    const float t = lo==hi ? 0 : (seconds-times[lo])/(times[hi]-times[lo]);
    const auto *frame = common+sharedBytes+stride*lo;
    for (unsigned i=0; i<bones; ++i) {
        const Track track = tracks()[i];
        auto read = [&](const uint8_t *key) {
            BoneSample result;
            auto data = [&](unsigned code) { return ((code & 32768) ? key : common)+(code & 32767); };
            std::memcpy(&result,data(track.position),12);
            std::memcpy(&result.rotation,data(track.rotation),16);
            return result;
        };
        out[i] = read(frame);
        if (lo!=hi && ((track.position|track.rotation)&32768))
            out[i] = interpolate(out[i],read(frame+stride),t);
    }
}

int MotionLayer::advance(float elapsed, float speed, bool loop)
{
    if (!clip || !clip->duration()) { seconds = 0; return 0; }
    const float end = clip->duration();
    seconds += elapsed*speed;
    if (!loop) {
        seconds = std::clamp(seconds,0.f,end);
        return 0;
    }
    if (seconds>=0 && seconds<=end) return 0;
    int wraps = int(std::floor(seconds/end));
    seconds -= wraps*end;
    return wraps;
}

Float4 MotionLayer::travel(float elapsed, float speed, bool loop)
{
    if (!clip || !clip->duration()) return {};
    const auto before = clip->root(seconds);
    const int wraps = advance(elapsed,speed,loop);
    const auto after = clip->root(seconds);
    Float4 delta{after.x-before.x,0,after.z-before.z,0};
    if (wraps) {
        const auto start = clip->root(0), end = clip->root(clip->duration());
        delta.x += wraps*(end.x-start.x);
        delta.z += wraps*(end.z-start.z);
    }
    delta.x *= scale;
    delta.z *= scale;
    return delta;
}

bool MotionPose::evaluate(const Mesh &mesh, Joint *dst, unsigned capacity) const
{
    const RigBone *rig = mesh.rig();
    const unsigned count = *mesh.rigCount();
    if (!dst || !current.clip || count!=capacity || !count || count>128 ||
        !(blend>=0 && blend<=1)) return false;
    BoneSample a[maxBones], b[maxBones], upper[maxBones];
    if (strike.clip) {
        if (strike.clip->bones<12) return false;
        strike.clip->sample(strike.seconds,upper);
    }
    current.clip->sample(current.seconds,a);
    if (blend>0) {
        if (!incoming.clip) return false;
        incoming.clip->sample(incoming.seconds,b);
    }
    bool assigned[128]{};
    auto scaled = [](BoneSample s,float k) {
        s.x *= k; s.y *= k; s.z *= k;
        return s;
    };
    for (unsigned i=0; i<count; ++i) {
        const auto &r = rig[i];
        if (r.channel==255) {
            if (r.output>=capacity || assigned[r.output] || r.parent<0 ||
                unsigned(r.parent)>=capacity || !assigned[r.parent]) return false;
            dst[r.output].world = dst[r.parent].world;
            assigned[r.output] = true;
            continue;
        }
        if (r.output>=capacity || assigned[r.output] || r.parent < -1 || r.parent>=int(i) ||
            r.channel>=current.clip->bones) return false;
        BoneSample s = scaled(a[r.channel],current.scale);
        if (blend>0) {
            if (r.channel>=incoming.clip->bones) return false;
            s = interpolate(s,scaled(b[r.channel],incoming.scale),blend);
        }
        // Preserve the locomotion root and legs under the swipe.
        if (strike.clip && r.channel>=1 && r.channel<=11)
            s=scaled(upper[r.channel],strike.scale);
        if (consumeTravel && !r.channel && r.parent<0) s.x = s.z = 0;
        const auto &parent = r.parent<0 ? base : dst[rig[r.parent].output].world;
        auto &world=dst[r.output].world;
        world=transform(s,parent);
        if (reactionTicks>1 && (r.channel==2 || r.channel==11))
            rotateLocalZ(world,reactionAngle(r.channel,(reactionTicks-1)/60.f));
        assigned[r.output] = true;
    }
    return true;
}

MotionBank::~MotionBank() { if (file) std::fclose(file); }

bool MotionBank::open()
{
    if (file) return true;
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen("D:\\motion.xan","rb"),std::fclose);
    struct Header { char magic[4]; uint32_t count,stride,start; } h;
    if (!f || std::fread(&h,sizeof h,1,f.get())!=1 || std::memcmp(h.magic,"XAN2",4) ||
        !h.count || h.count>2048 || h.stride!=sizeof(Entry) || h.start!=sizeof h) return false;
    directory.reset(new(std::nothrow) Entry[h.count]);
    if (!directory || std::fread(directory.get(),sizeof(Entry),h.count,f.get())!=h.count ||
        std::fseek(f.get(),0,SEEK_END)) return false;
    const long length = std::ftell(f.get());
    for (unsigned i=0; i<h.count; ++i) {
        const Entry &e = directory[i];
        if (length<=0 || e.offset<h.start+h.count*h.stride || e.offset>unsigned(length) ||
            e.offset%64 || e.size<sizeof(MotionClip) || e.size>unsigned(length)-e.offset ||
            e.name[51] || e.id>65535 || (i && e.id<=directory[i-1].id)) return false;
    }
    count = h.count;
    file = f.release();
    return true;
}

unsigned MotionBank::find(unsigned id) const
{
    unsigned lo=0, hi=count;
    while (lo<hi) {
        unsigned mid = (lo+hi)/2;
        if (directory[mid].id<id) lo=mid+1;
        else hi=mid;
    }
    return lo<count && directory[lo].id==id ? lo : count;
}

int MotionBank::id(const char *name) const
{
    if (name)
        for (unsigned i=0; i<count; ++i)
            if (!std::strcmp(name,directory[i].name)) return int(directory[i].id);
    return -1;
}

const MotionClip *MotionBank::get(unsigned id) const
{
    unsigned i = find(id);
    return clips && i<count ? clips[i] : nullptr;
}

bool MotionBank::select(const uint16_t *ids, unsigned number, unsigned budget)
{
    if (!file || (number && !ids)) return false;
    std::unique_ptr<unsigned[]> offsets(new(std::nothrow) unsigned[count]);
    if (!offsets) return false;
    std::fill_n(offsets.get(),count,~0u);
    unsigned total = 0;
    for (unsigned i=0; i<number; ++i) {
        unsigned index = find(ids[i]);
        if (index==count) return false;
        if (offsets[index]!=~0u) continue;
        auto &entry = directory[index];
        unsigned bytes = (entry.size+15)&~15u;
        if (bytes>budget-total) return false;
        for (unsigned j=0; j<count; ++j)
            if (directory[j].offset==entry.offset && directory[j].size==entry.size)
                offsets[j] = total;
        total += bytes;
    }
    // Release the old set first so a level change never needs two banks.
    used = 0;
    clips.reset();
    memory.reset();
    if (!total) return true;
    std::unique_ptr<const MotionClip *[]> selected(new(std::nothrow) const MotionClip *[count]{});
    std::unique_ptr<uint8_t[]> block(new(std::nothrow) uint8_t[total]);
    if (!selected || !block) return false;
    for (unsigned i=0; i<count; ++i) {
        if (offsets[i]==~0u || selected[i]) continue;
        const auto &e = directory[i];
        auto *clip = reinterpret_cast<MotionClip *>(block.get()+offsets[i]);
        if (std::fseek(file,e.offset,SEEK_SET) || std::fread(clip,1,e.size,file)!=e.size ||
            !clip->valid(e.size)) return false;
        for (unsigned j=i; j<count; ++j)
            if (offsets[j]==offsets[i]) selected[j] = clip;
    }
    memory.swap(block);
    clips.swap(selected);
    used = total;
    return true;
}
}
