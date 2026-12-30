#include "run_log.h"
#include "display.h"
#include "audio.h"
#include "../pbkit/ts_scan.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <xmmintrin.h>
#include <xboxkrnl/xboxkrnl.h>
#include <hal/video.h>
#include <pbkit/pbkit.h>
#include <windows.h>

extern "C" void pb_ts_set_depth_format(unsigned int);
extern "C" int pb_ts_back_buffer_on_screen();

namespace tsx {
namespace {
// The four-player run lasts 1800 ticks. Retain every scanout event until
// the run has drained, keeping file and debugger traffic out of gameplay.
TsScanSample samples[1800];
unsigned sampleCount, deferredStart;
bool tracing;
// Two crops of the same viewport, copied after scanout releases each target.
// Keep disk traffic outside gameplay and retain the exact submitted frame IDs.
struct FlashSample {
    const void *buffer;
    unsigned frame,tick;
    Display::GunSample gun;
    uint16_t pixels[144][192];
};
FlashSample flash[2];
unsigned flashCount,flashSeat,flashHands,flashRejected;
unsigned flashCopyUs[2];
int flashX,flashY;
bool flashEnabled,routePending,spawnCapture;
struct SpawnTarget {
    unsigned seat,style,age;
    int left,top,x,y;
};
SpawnTarget spawnTarget;

void retireFlash(bool drained=false)
{
    for (unsigned i=0;i<flashCount;++i) {
        auto &s=flash[i];
        if (!s.buffer || (!drained && s.buffer!=pb_back_buffer())) continue;
        // Scanout memory is write-combined. Read aligned vectors into
        // cached storage before cropping an unaligned muzzle rectangle.
        // Both supported pitches are multiples of 16, so rounding the
        // right edge up to a vector boundary stays inside the same row.
        const auto start=__builtin_ia32_rdtsc();
        const unsigned pitch=pb_back_buffer_pitch(),skip=(2*flashX)&15;
        const unsigned top=flashY+(routePending ? i*144 : 0);
        const auto *row=static_cast<const uint8_t *>(s.buffer)+top*pitch+2*flashX-skip;
        constexpr unsigned width=sizeof s.pixels[0];
        static_assert(width%16==0);
        alignas(16) __m128 cache[width/16+1];
        const unsigned vectors=width/16+(skip!=0);
        for (auto &line:s.pixels) {
            const auto *source=reinterpret_cast<const volatile __m128 *>(row);
            for (unsigned v=0;v<vectors;++v) cache[v]=source[v];
            std::memcpy(line,reinterpret_cast<const uint8_t *>(cache)+skip,width);
            row+=pitch;
        }
        flashCopyUs[i]=unsigned((__builtin_ia32_rdtsc()-start)*3/2200);
        s.buffer=nullptr;
    }
}
// The display can own two queued targets plus the one being built.
// Build 284 averaged 61,370 expanded words per four-seat frame and
// stalled 13.55 ms when the 512 KiB ring caught the GPU. Budget a
// full 256 KiB of linear methods per target plus wrap/headroom.
constexpr unsigned pushBytes = 1024*1024;
constexpr unsigned planBytes = 256*1024;
static_assert(pushBytes>=3*planBytes && !(pushBytes&(pushBytes-1)));
constexpr unsigned tailWords = 512; // jump and pbkit's flip/target commands
constexpr uint64_t cpuHz = 733333333; // stock Xbox
uint64_t cycles() { return __builtin_ia32_rdtsc(); }
// The console C library lacks floating point printf conversions.
struct Decimal {
    char text[32];
    explicit Decimal(double value)
    {
        const uint64_t scaled = uint64_t(value*1000+0.5);
        std::snprintf(text,sizeof text,"%u.%03u",unsigned(scaled/1000),unsigned(scaled%1000));
    }
};
void method(uint32_t *&p, unsigned reg, unsigned count)
{
    *p++ = (count<<18) | (uint32_t(SUBCH_3D)<<13) | reg;
}
void set(uint32_t *&p, unsigned reg, uint32_t value)
{
    method(p,reg,1);
    *p++ = value;
}
}

double ScanStats::fps() const
{
    return totalCycles ? double(intervals)*cpuHz/totalCycles : 0;
}
double ScanStats::averageMs() const
{
    return intervals ? double(totalCycles)*1000/(double(cpuHz)*intervals) : 0;
}
double ScanStats::worstMs() const { return double(worstCycles)*1000/cpuHz; }

static constexpr void interval(ScanStats &scans,unsigned previous,unsigned frame,
                               unsigned blanks,uint64_t dt)
{
    ++scans.intervals;
    scans.totalCycles += dt;
    if (frame>previous && frame-previous>1) scans.skipped += frame-previous-1;
    if (blanks>1) {
        ++scans.missedRefresh;
        scans.heldRefreshes += blanks-1;
    }
    if (blanks>2) ++scans.overTwoRefreshes;
    if (dt>cpuHz/30) ++scans.over33ms;
    if (blanks>scans.worstBlanks) scans.worstBlanks = blanks;
    if (dt>scans.worstCycles) {
        scans.worstCycles = dt;
        scans.worstFrame = frame;
    }
}

static_assert([] {
    ScanStats s{};
    interval(s,10,11,1,cpuHz/60);
    interval(s,11,12,2,cpuHz/30);
    interval(s,12,13,2,cpuHz/30+1);
    interval(s,13,15,3,cpuHz/20);
    return s.intervals==4 && s.over33ms==2 && s.missedRefresh==3 &&
           s.overTwoRefreshes==1 && s.heldRefreshes==4 && s.skipped==1 &&
           s.worstFrame==15 && s.worstBlanks==3;
}());

void Display::collect()
{
    if (!active) return;
    const unsigned end = ts60_scan_next;
    while (scanIndex!=end) {
        const volatile TsScanSample &s = ts60_scan_samples[scanIndex%TS_SCAN_COUNT];
        const unsigned deferrals=ts60_scan_deferrals[scanIndex%TS_SCAN_COUNT];
        const uint32_t frame = s.game, blank = s.vblank;
        const uint32_t tick=s.scriptRead,tail=s.submitToReady,ready=s.readyToScan;
        const uint64_t now = s.cyclesLo | (uint64_t(s.cyclesHi)<<32);
        __asm__ volatile("" ::: "memory");
        const unsigned distance = ts60_scan_next-scanIndex;
        if (distance>TS_SCAN_COUNT) {
            unsigned dropped = distance-TS_SCAN_COUNT;
            if (dropped>end-scanIndex) dropped=end-scanIndex;
            scanIndex += dropped;
            scans.lost += dropped;
            if (inMatch) gameplay.lost+=dropped;
            previousPlaying=false;
            previous = queued = 0;
            continue;
        }
        if (tracing && sampleCount<1800)
            samples[sampleCount++]={frame,tick,blank,uint32_t(now),uint32_t(now>>32),tail,ready};
        ++scanIndex;
        if (!frame) {
            ++scans.untagged;
            if (inMatch) ++gameplay.untagged;
            previousPlaying=false;
            previous = 0;
            continue;
        }
        if (queued) --queued;
        if (frame==previous) { ++scans.repeated; continue; }
        const bool playing=inMatch && gameTags[frame&7].id==frame;
        if (playing) {
            ++gameplay.distinct;
            const auto &cost=gameTags[frame&7];
            if (cost.closeFans>mostCloseFans.closeFans) mostCloseFans=cost;
            if (cost.particleArea()>mostParticles.particleArea())
                mostParticles=cost;
            if (!previousPlaying) ++gameplayRuns;
        }
        ++scans.distinct;
        if (previous) {
            const unsigned blanks = blank-lastBlank;
            const uint64_t dt = now-lastCycles;
            interval(scans,previous,frame,blanks,dt);
            if (playing && previousPlaying) {
                if (dt>gameplay.worstCycles)
                    worst={gameTags[frame&7],dt,tick,blanks,tail,ready,previousTail,previousReady,deferrals};
                if (dt>cpuHz/30 && sampled<sampleLimit)
                    misses[sampled++]={gameTags[frame&7],dt,tick,blanks,tail,ready,previousTail,previousReady,deferrals};
                interval(gameplay,previous,frame,blanks,dt);
            }
        }
        previousPlaying=playing;
        previous = frame;
        lastCycles = now;
        lastBlank = blank;
        previousTail=tail;
        previousReady=ready;
    }
}

void Display::beginTrace()
{
    collect();
    sampleCount=0;
    deferredStart=g_tsPbkitDeferredSwaps;
    tracing=true;
}

bool Display::particleDiagnostics()
{
    return flashEnabled || spawnCapture;
}

bool Display::needsSpawnSample()
{
    return spawnCapture && !flashCount && !spawnTarget.style;
}

void Display::targetSpawn(unsigned seat,unsigned style,unsigned age,int x,int y,Clip bounds)
{
    if (!needsSpawnSample() || bounds.left<0 || bounds.top<0 ||
        bounds.right>int(outputMode.width) || bounds.bottom>int(outputMode.height) ||
        bounds.right-bounds.left<192 || bounds.bottom-bounds.top<144) return;
    spawnTarget={seat,style,age,std::clamp(x-96,bounds.left,bounds.right-192),
                 std::clamp(y-72,bounds.top,bounds.bottom-144),x,y};
}

bool Display::needsGunSample(unsigned hand,bool pulse)
{
    return flashEnabled && (!flashCount ? pulse : flashCount==1 && hand==flash[0].gun.hand);
}

void Display::beginFlashCapture(bool harness)
{
    flashCount=flashRejected=0;
    flashCopyUs[0]=flashCopyUs[1]=0;
    spawnCapture=false;
    spawnTarget={};
    flashEnabled=harness;
    if (!harness) {
        if (auto *request=std::fopen("D:\\capture.spawn","rb")) {
            std::fclose(request);
            spawnCapture=true;
            return;
        }
    }
    if (!harness) {
        if (auto *request=std::fopen("D:\\capture.flash","rb")) {
            std::fclose(request);
            flashEnabled=true;
        }
    }
}

static constexpr bool matchingGun(const Display::GunSample &shot,const Display::GunSample &next)
{
    return next.choice && next.choice==shot.choice && next.hand==shot.hand &&
           next.x>=shot.left && next.x<shot.left+192 && next.y>=shot.top && next.y<shot.top+144;
}
static_assert([] {
    for (unsigned hand=0;hand<8;++hand) {
        Display::GunSample shot{hand,3,116,94,20,22};
        if (!matchingGun(shot,shot) || matchingGun(shot,{})) return false;
        auto moved=shot;
        moved.x=211; moved.y=165;
        if (!matchingGun(shot,moved)) return false;
        moved.x=212;
        if (matchingGun(shot,moved)) return false;
        moved=shot; moved.hand^=1;
        if (matchingGun(shot,moved)) return false;
        moved=shot; ++moved.choice;
        if (matchingGun(shot,moved)) return false;
    }
    return true;
}());

void Display::observeFlash(unsigned hands,unsigned tick,const GunSample &gun)
{
    // Capture the actual submitted target, then the same viewport region
    // 24 simulation ticks later. Do not read scanout or write files here.
    if (spawnCapture) {
        if (!spawnTarget.style || flashCount>=2 || !submittedPixels ||
            pb_back_buffer_pitch()<2*outputMode.width ||
            (flashCount && tick-flash[0].tick<24)) return;
        flashX=spawnTarget.left;
        flashY=spawnTarget.top;
        auto &s=flash[flashCount++];
        s.buffer=submittedPixels;
        s.frame=lastSubmitted;
        s.tick=tick;
        return;
    }
    if (!flashEnabled || flashCount>=2 || !submittedPixels) return;
    if (!flashCount) {
        if (!gun.choice || !(hands&(1u<<gun.hand)) || gun.left<0 || gun.top<0 ||
            unsigned(gun.left)+192>outputMode.width || unsigned(gun.top)+144>outputMode.height ||
            pb_back_buffer_pitch()<2*outputMode.width) return;
        flashSeat=gun.hand/2;
        flashHands=hands;
        flashX=gun.left;
        flashY=gun.top;
    } else {
        // Zoom, death and weapon exchange do not demonstrate flash removal.
        if (!matchingGun(flash[0].gun,gun)) {
            flash[0].buffer=nullptr;
            flashCount=0;
            ++flashRejected;
            return;
        }
        if (hands&(3u<<(2*flashSeat))) return;
    }
    auto &s=flash[flashCount++];
    flashCopyUs[flashCount-1]=0;
    s.gun=gun;
    s.buffer=submittedPixels;
    s.frame=lastSubmitted;
    s.tick=tick;
}

// Demo and player captures are mutually exclusive. Reuse the two cached
// rectangles for one vertical slice without draining the GPU mid-match.
void Display::observeRoute(unsigned tick)
{
    if (flashEnabled || spawnCapture || routePending || !submittedPixels ||
        outputMode.width<192 || outputMode.height<288 ||
        pb_back_buffer_pitch()<2*outputMode.width) return;
    flashX=(outputMode.width-192)/2;
    flashY=0;
    flashCount=2;
    routePending=true;
    for (auto &s:flash) {
        s.buffer=submittedPixels;
        s.frame=lastSubmitted;
        s.tick=tick;
    }
}

void Display::saveRoute()
{
    if (!routePending) return;
    drain();
    retireFlash(true);
    bool saved=false;
    if (auto *file=std::fopen("D:\\route.565","wb")) {
        saved=std::fwrite(flash[0].pixels,sizeof flash[0].pixels,1,file)==1 &&
              std::fwrite(flash[1].pixels,sizeof flash[1].pixels,1,file)==1;
        if (std::fclose(file)) saved=false;
    }
    char line[160];
    const int n=std::snprintf(line,sizeof line,
        "[TS:route] frame=%u tick=%u origin=%d,0 size=192x288 copyUs=%u saved=%u\n",
        flash[0].frame,flash[0].tick,flashX,flashCopyUs[0]+flashCopyUs[1],unsigned(saved));
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
    routePending=false;
    flashCount=0;
}

void Display::saveFlashCapture()
{
    if (!flashEnabled && !spawnCapture) return;
    // A final shot can reach results before either target cycles back.
    // No further draws can overwrite the two targets after this fence.
    if (flashCount && (flash[0].buffer || (flashCount==2 && flash[1].buffer))) {
        drain();
        retireFlash(true);
    }
    flashEnabled=false;
    bool written=false;
    if (flashCount==2 && !flash[0].buffer && !flash[1].buffer) {
        if (auto *file=std::fopen(spawnCapture ? "D:\\spawn.565" : "D:\\flash.565","wb")) {
            written=std::fwrite(flash[0].pixels,sizeof flash[0].pixels,1,file)==1 &&
                    std::fwrite(flash[1].pixels,sizeof flash[1].pixels,1,file)==1;
            if (std::fclose(file)) written=false;
        }
    }
    char line[224];
    if (spawnCapture) {
        const int n=std::snprintf(line,sizeof line,
            "[TS:spawnCapture] samples=%u saved=%u seat=%u group=%u age=%u center=%d,%d origin=%d,%d "
            "frames=%u,%u ticks=%u,%u copyUs=%u,%u\n",
            flashCount,unsigned(written),spawnTarget.seat+1,spawnTarget.style,spawnTarget.age,spawnTarget.x,spawnTarget.y,
            spawnTarget.left,spawnTarget.top,flashCount ? flash[0].frame : 0,flashCount==2 ? flash[1].frame : 0,
            flashCount ? flash[0].tick : 0,flashCount==2 ? flash[1].tick : 0,flashCopyUs[0],flashCopyUs[1]);
        if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
        spawnCapture=false;
        flashCount=0;
        return;
    }
    for (unsigned i=0;i<flashCount;++i) {
        const auto &s=flash[i];
        const auto &g=s.gun;
        const int count=std::snprintf(line,sizeof line,
            "[TS:gunPose] frame=%u tick=%u seat=%u hand=%u choice=%u socket=%d,%d "
            "kickMilli=%d pitchMilliDeg=%d slideMilli=%d rejected=%u copyUs=%u\n",
            s.frame,s.tick,g.hand/2+1,g.hand%2,g.choice,g.x,g.y,
            int(g.kick*1000),int(g.pitch*1000),int(g.slide*1000),flashRejected,flashCopyUs[i]);
        if (count>0 && unsigned(count)<sizeof line) writeRunLog(line,unsigned(count));
    }
    const int n=written ? std::snprintf(line,sizeof line,
        "[TS:flash] shot=%u off=%u crops=192x144 seat=%u hands=%x origin=%d,%d ticks=%u,%u\n",
        flash[0].frame,flash[1].frame,flashSeat+1,flashHands,flashX,flashY,flash[0].tick,flash[1].tick) :
        std::snprintf(line,sizeof line,"[TS:flash] incomplete samples=%u\n",flashCount);
    if (n>0 && unsigned(n)<sizeof line) writeRunLog(line,unsigned(n));
}

bool Display::saveTrace()
{
    drain();
    tracing=false;
    // One text log. Batch the raw samples after timing ends, bypassing
    // the on-screen overlay and the debugger's short message ring.
    char block[4096];
    unsigned used=0;
    saveFlashCapture();
    for (unsigned i=0;i<sampleCount;++i) {
        const auto &s=samples[i];
        if (sizeof block-used<160) {
            if (!writeRunLog(block,used)) return false;
            used=0;
        }
        const int n=std::snprintf(block+used,sizeof block-used,
            "[TS:scan] frame=%u tick=%u blank=%u cycles=%08x%08x tailCycles=%u readyCycles=%u\n",
            s.game,s.scriptRead,s.vblank,s.cyclesHi,s.cyclesLo,s.submitToReady,s.readyToScan);
        if (n<=0 || unsigned(n)>=sizeof block-used) return false;
        used+=unsigned(n);
    }
    return used && writeRunLog(block,used) &&
           sampleCount==scans.distinct+scans.repeated+scans.untagged && !scans.lost;
}

void Display::resetMeasurements()
{
    report();
    deferredStart=g_tsPbkitDeferredSwaps;
    previousPlaying=false;
    scans = {};
    submits = {};
    for (auto &bucket : simulation) bucket={};
    previous = 0;
}

void Display::beginMatch()
{
    drain();
    char line[64];
    const int n=std::snprintf(line,sizeof line,"[TS:loading] wheelFrames=%u\n",wheelFrames);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    gameplay={};
    gameplaySubmitted=gameplayRuns=0;
    earlyClears=busyClears=0;
    clearLead=0;
    cleared={};
    previousPlaying=false;
    for (auto &tag:gameTags) tag={};
    worst={};
    mostCloseFans=mostParticles={};
    sampled=0;
    inMatch=true;
}

void Display::endMatch(unsigned level,unsigned mode,unsigned players,const char *source)
{
    if (!inMatch) return;
    drain();
    // Dashboard reset can unwind the session before the results path.
    // Save only an armed capture. A normal finish already disarmed it.
    saveFlashCapture();
    saveRoute();
    inMatch=previousPlaying=false;
    const auto &s=gameplay;
    char line[448];
    const int n=std::snprintf(line,sizeof line,
        "[TS:matchDisplay] source=%s level=%u mode=%u players=%u size=%ux%u "
        "submitted=%u distinct=%u runs=%u intervals=%u fps=%s averageMs=%s worstMs=%s "
        "worstFrame=%u missed60=%u over33.333ms=%u over2blanks=%u skipped=%u lost=%u untagged=%u\n",
        source,level,mode,players,unsigned(outputMode.width),unsigned(outputMode.height),
        gameplaySubmitted,s.distinct,gameplayRuns,s.intervals,Decimal(s.fps()).text,
        Decimal(s.averageMs()).text,Decimal(s.worstMs()).text,s.worstFrame,s.missedRefresh,
        s.over33ms,s.overTwoRefreshes,s.skipped,s.lost,s.untagged);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    const int clears=std::snprintf(line,sizeof line,
        "[TS:earlyClear] reused=%u busy=%u averageLeadMs=%s\n",
        earlyClears,busyClears,Decimal(earlyClears ? clearLead*(1000.0/cpuHz)/earlyClears : 0).text);
    if (clears>0 && unsigned(clears)<sizeof line) xboxLogWrite(line,unsigned(clears));
    if (mostCloseFans.id) {
        const int count=std::snprintf(line,sizeof line,
            "[TS:nearMarks] frame=%u fans=%u withinOneUnit=%u smokeQuads=%u\n",
            mostCloseFans.id,mostCloseFans.decalFans,mostCloseFans.closeFans,mostCloseFans.smoke);
        if (count>0 && unsigned(count)<sizeof line) xboxLogWrite(line,unsigned(count));
    }
    auto reportParticles=[&](const FrameCost &c) {
        const int n=std::snprintf(line,sizeof line,
            "[TS:particleArea] frame=%u spherePixels=%u impactBounds=%u sphereClips=%u ringPixels=%u starPixels=%u "
            "trailBounds=%u explosionPixels=%u linearWords=%u readerWaits=%u ringKiB=%u\n",
            c.id,c.spherePixels,c.impactBounds,c.sphereClips,c.ringPixels,c.starPixels,
            c.trailBounds,c.explosionPixels,c.linearWords,c.readerWaits,pushBytes/1024);
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    };
    if (mostParticles.id) reportParticles(mostParticles);
    // Attach costs to the frame actually displayed after the longest gap.
    // Ring waits are inside draw. Submit-to-ready overlaps CPU work and
    // can also include older queued work. These times are not additive.
    auto reportGap=[&](const char *name,const DisplayGap &gap) {
        const auto &c=gap.cost;
        reportParticles(c);
        constexpr double ms=1000.0/cpuHz;
        const int length=std::snprintf(line,sizeof line,
            "[TS:%s] frame=%u tick=%u ticks=%u blanks=%u gapMs=%s "
            "simulationMs=%s prepareMs=%s drawMs=%s ringMs=%s targetMs=%s presentMs=%s "
            "submitToReadyMs=%s readyToScanMs=%s smokeQuads=%u explosionQuads=%u\n",
            name,c.id,gap.tick,c.ticks,gap.blanks,Decimal(gap.cycles*ms).text,
            Decimal(c.simulation*ms).text,Decimal(c.prepare*ms).text,Decimal(c.draw*ms).text,
            Decimal(c.ring*ms).text,Decimal(c.target*ms).text,Decimal(c.present*ms).text,
            Decimal(gap.tail*ms).text,Decimal(gap.ready*ms).text,c.smoke,c.explosions);
        if (length>0 && unsigned(length)<sizeof line) xboxLogWrite(line,unsigned(length));
        const int stages=std::snprintf(line,sizeof line,
            "[TS:drawStages] frame=%u worldMs=%s effectsMs=%s overlayMs=%s fans=%u withinOneUnit=%u clearLeadMs=%s\n",
            c.id,Decimal(c.worldCycles*ms).text,Decimal(c.effectsCycles*ms).text,
            Decimal((c.draw-c.worldCycles-c.effectsCycles)*ms).text,c.decalFans,c.closeFans,Decimal(c.clearLead*ms).text);
        if (stages>0 && unsigned(stages)<sizeof line) xboxLogWrite(line,unsigned(stages));
        // Both ready timestamps precede their scans. Subtract the two
        // queue ages to recover spacing between PB_FINISHED callbacks.
        const uint64_t readyDelta=gap.cycles+gap.priorReady-gap.ready;
        const uint64_t submitDelta=readyDelta+gap.priorTail-gap.tail;
        const int window=std::snprintf(line,sizeof line,
            "[TS:queue] frame=%u submitIntervalMs=%s readyIntervalMs=%s "
            "priorSubmitToReadyMs=%s priorReadyToScanMs=%s deferredSwaps=%u\n",
            c.id,Decimal(submitDelta*ms).text,Decimal(readyDelta*ms).text,
            Decimal(gap.priorTail*ms).text,Decimal(gap.priorReady*ms).text,gap.deferrals);
        if (window>0 && unsigned(window)<sizeof line) xboxLogWrite(line,unsigned(window));
    };
    if (worst.cost.id) reportGap("worstDisplay",worst);
    for (unsigned i=0;i<sampled;++i) reportGap("floorMiss",misses[i]);
}

void Display::recordSimulation(unsigned ticks,uint64_t elapsedCycles,bool playing)
{
    if (inMatch) {
        const auto frame=nextFrame();
        // Snapshot cumulative submission counters before view preparation.
        auto &cost=gameTags[frame&7];
        cost.id=playing && ticks ? frame : 0;
        if (cost.id) {
            cost={frame,ticks,elapsedCycles,submits.prepareCycles,submits.drawCycles,
                  submits.ownershipCycles,submits.rewindCycles,submits.presentCycles};
            cost.linearWords=submits.words;
            cost.readerWaits=submits.readerWaits;
        }
    }
    if (!ticks || ticks>5) return;
    auto &bucket=simulation[ticks-1];
    ++bucket.frames;
    bucket.total+=elapsedCycles;
    if (elapsedCycles>cpuHz/30) ++bucket.overBudget;
    if (elapsedCycles>bucket.worst) {
        bucket.worst=elapsedCycles;
        bucket.worstFrame=nextFrame();
    }
}

Display::~Display()
{
    if (!active) return;
    logStage("final display report");
    report();
    logStage("entering pb_kill");
    pb_kill();
    logStage("pb_kill returned");
    Geometry::releaseCorners(corners);
    MmFreeContiguousMemory(storage);
    logStage("display released");
}

void Display::report()
{
    if (!active) return;
    drain();
    if (!submits.frames && !submits.errors) return;
    char line[512];
    auto write = [&](int n) {
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    };
    write(std::snprintf(line,sizeof line,
        "[TS:display] distinct=%u intervals=%u fps=%s averageMs=%s worstMs=%s "
        "worstFrame=%u worstBlanks=%u missed60=%u over33.333ms=%u over2blanks=%u "
        "repeated=%u skipped=%u lost=%u untagged=%u heldRefreshes=%u deferredSwaps=%u\n",
        scans.distinct,scans.intervals,Decimal(scans.fps()).text,Decimal(scans.averageMs()).text,
        Decimal(scans.worstMs()).text,
        scans.worstFrame,scans.worstBlanks,scans.missedRefresh,scans.over33ms,
        scans.overTwoRefreshes,scans.repeated,scans.skipped,scans.lost,scans.untagged,
        scans.heldRefreshes,g_tsPbkitDeferredSwaps-deferredStart));
    const double perFrame = submits.frames ? 1.0/submits.frames : 0;
    const double ms = 1000.0*perFrame/cpuHz;
    for (unsigned i=0;i<5;++i) {
        const auto &b=simulation[i];
        if (!b.frames) continue;
        write(std::snprintf(line,sizeof line,
            "[TS:simulation] ticksPerFrame=%u frames=%u averageMs=%s worstMs=%s worstFrame=%u over33ms=%u\n",
            i+1,b.frames,Decimal(double(b.total)*1000/cpuHz/b.frames).text,
            Decimal(double(b.worst)*1000/cpuHz).text,b.worstFrame,b.overBudget));
    }
    write(std::snprintf(line,sizeof line,
        "[TS:submit] frames=%u errors=%u prepareMs=%s drawMs=%s ringWaitMs=%s "
        "targetWaitMs=%s presentMs=%s blocks=%s words=%s rewinds=%u waits=%u "
        "draws=%s triangles=%s sharedPoses=%s joints=%s dynamicLit=%s "
        "actorDraws=%s paletteLoads=%s residentWords=%s\n",
        submits.frames,submits.errors,Decimal(submits.prepareCycles*ms).text,
        Decimal(submits.drawCycles*ms).text,Decimal(submits.rewindCycles*ms).text,
        Decimal(submits.ownershipCycles*ms).text,Decimal(submits.presentCycles*ms).text,
        Decimal(submits.blocks*perFrame).text,Decimal(submits.words*perFrame).text,
        submits.rewinds,submits.readerWaits,Decimal(submits.draws*perFrame).text,
        Decimal(submits.triangles*perFrame).text,Decimal(submits.sharedPoses*perFrame).text,
        Decimal(submits.joints*perFrame).text,Decimal(submits.dynamicLit*perFrame).text,
        Decimal(submits.actorDraws*perFrame).text,Decimal(submits.paletteLoads*perFrame).text,
        Decimal(submits.residentWords*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:transfer] methodsPerFrame=%s spansPerFrame=%s transferMs=%s\n",
        Decimal(submits.methods*perFrame).text,Decimal(submits.spans*perFrame).text,
        Decimal(submits.transferCycles*ms).text));
    write(std::snprintf(line,sizeof line,
        "[TS:rooms] visiblePerFrame=%s runsPerFrame=%s precompiledDrawsPerFrame=%s\n",
        Decimal(submits.visibleRooms*perFrame).text,
        Decimal(submits.roomRuns*perFrame).text,Decimal(submits.compiledDraws*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:portalPass] opaquePerFrame=%s translucentPerFrame=%s depthGroupsPerFrame=%s\n",
        Decimal(submits.opaqueRooms*perFrame).text,Decimal(submits.translucentRooms*perFrame).text,
        Decimal(submits.depthGroups*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:roomSections] testedPerFrame=%s submittedViewsPerFrame=%s "
        "skippedViewsPerFrame=%s skippedTrianglesPerFrame=%s spansPerFrame=%s\n",
        Decimal(submits.roomSections*perFrame).text,Decimal(submits.sectionViews*perFrame).text,
        Decimal(submits.skippedSections*perFrame).text,Decimal(submits.skippedTriangles*perFrame).text,
        Decimal(submits.roomSpans*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:roomTree] branchesPerFrame=%s sectionsResolvedByBranchesPerFrame=%s\n",
        Decimal(submits.roomBranches*perFrame).text,Decimal(submits.resolvedSections*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:glassDraw] filteredPerFrame=%s replaysPerFrame=%s emptyGroupsPerFrame=%s\n",
        Decimal(submits.glassPackets*perFrame).text,Decimal(submits.glassReplays*perFrame).text,
        Decimal(submits.glassSkipped*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:traversal] membershipsPerFrame=%s passEntriesPerFrame=%s viewVisitsPerFrame=%s "
        "modelRunsPerFrame=%s modelTailDrawsPerFrame=%s\n",
        Decimal(submits.memberships*perFrame).text,Decimal(submits.passEntries*perFrame).text,
        Decimal(submits.roomVisits*perFrame).text,Decimal(submits.modelRuns*perFrame).text,
        Decimal(submits.modelDraws*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:roomLists] objectsPerFrame=%s blocksPerFrame=%s multiRoomPropViewsPerFrame=%s "
        "duplicateRoomsExcludedPerFrame=%s\n",
        Decimal(submits.scheduledObjects*perFrame).text,Decimal(submits.drawBlocks*perFrame).text,
        Decimal(submits.propOwners*perFrame).text,Decimal(submits.duplicatePropRooms*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:submission] meshCallsPerFrame=%s linkedDrawsPerFrame=%s "
        "residentMaterialWordsPerFrame=%s liveStateWordsPerFrame=%s\n",
        Decimal((submits.roomRuns+submits.characterRuns+submits.modelRuns)*perFrame).text,
        Decimal((submits.compiledDraws+submits.characterDraws+submits.modelDraws)*perFrame).text,
        Decimal(submits.linkedWords*perFrame).text,Decimal(submits.liveStateWords*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:materials] linkedProgramChangesPerFrame=%s linkedAlphaChangesPerFrame=%s "
        "residentCallsPerFrame=%s\n",
        Decimal(submits.linkedPrograms*perFrame).text,
        Decimal(submits.linkedAlphaChanges*perFrame).text,Decimal(submits.materialCalls*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:models] poseUploadsPerFrame=%s poseReusesPerFrame=%s "
        "posePacketsPerFrame=%s poseReplaysPerFrame=%s\n",
        Decimal(submits.modelLoads*perFrame).text,Decimal(submits.modelReuses*perFrame).text,
        Decimal(submits.modelPackets*perFrame).text,Decimal(submits.modelReplays*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:scenery] callsPerFrame=%s lightUpdatesPerFrame=%s lightReplaysPerFrame=%s\n",
        Decimal(submits.sceneryCalls*perFrame).text,Decimal(submits.sceneryLightUpdates*perFrame).text,
        Decimal(submits.sceneryLightReplays*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:meshSequences] copiesPerFrame=%s interiorRunsPerFrame=%s glassSlotVisitsPerFrame=%s\n",
        Decimal(submits.meshSequences*perFrame).text,Decimal(submits.interiorRuns*perFrame).text,
        Decimal(submits.breakableRuns*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:sceneryStreams] spansPerFrame=%s placementsPerFrame=%s propViewsPerFrame=%s\n",
        Decimal(submits.sceneryStreams*perFrame).text,Decimal(submits.sceneryEntries*perFrame).text,
        Decimal(submits.sceneryViews*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:characters] runsPerFrame=%s precompiledDrawsPerFrame=%s "
        "carriedPassesPerFrame=%s uniqueCarriedPassesPerFrame=%s\n",
        Decimal(submits.characterRuns*perFrame).text,Decimal(submits.characterDraws*perFrame).text,
        Decimal(submits.carriedPasses*perFrame).text,Decimal(submits.carriedPlans*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:actorStreams] builtPerFrame=%s copiesPerFrame=%s relinksPerFrame=%s retainedPerFrame=%s\n",
        Decimal(submits.actorStreams*perFrame).text,Decimal(submits.actorCopies*perFrame).text,
        Decimal(submits.actorRelinks*perFrame).text,Decimal(submits.actorRetained*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:props] resident=%s visiblePerFrame=%s animatedPerFrame=%s\n",
        Decimal(submits.residentProps*perFrame).text,Decimal(submits.visibleProps*perFrame).text,
        Decimal(submits.animatedProps*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:propVisibility] nodeTestsPerFrame=%s membershipsSkippedPerFrame=%s\n",
        Decimal(submits.propNodeTests*perFrame).text,Decimal(submits.skippedLinks*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:frustum] poseChecksPerFrame=%s posesSkippedPerFrame=%s multiViewTestsPerFrame=%s\n",
        Decimal(submits.poseChecks*perFrame).text,Decimal(submits.posesSkipped*perFrame).text,
        Decimal(submits.viewGroups*perFrame).text));
    write(std::snprintf(line,sizeof line,
        "[TS:actors] posedBoundsPerFrame=%s adjacentViewsPerFrame=%s "
        "palettePackets=%s paletteReplays=%s\n",
        Decimal(submits.posedBounds*perFrame).text,Decimal(submits.adjacentViews*perFrame).text,
        Decimal(submits.palettePackets*perFrame).text,Decimal(submits.paletteReplays*perFrame).text));
}

bool Display::open()
{
    if (active) return true;
    // Establish the full display mode before switching to the RGB565
    // scanout format. XVideoSetMode releases the startup buffer on switch.
    auto select=[](OutputMode mode) {
        logStage(mode.height==720 ? "opening 1280x720" : "opening 640x480");
        if (!XVideoSetMode(mode.width,mode.height,32,REFRESH_60HZ) ||
            !XVideoSetMode(mode.width,mode.height,16,REFRESH_60HZ)) return false;
        outputMode=mode;
        return true;
    };
    bool hd=false;
    if (auto *request=std::fopen("D:\\720p.flag","rb")) {
        std::fclose(request);
        hd=select({1280,720,2.f,1.5f});
        if (!hd) {
            constexpr char fallback[]="[TS:video] 720p unavailable, trying 640x480\n";
            xboxLogWrite(fallback,sizeof fallback-1);
        }
    }
    if (!hd && !select({})) {
        constexpr char failure[]="[TS:video] requested mode unavailable\n";
        xboxLogWrite(failure,sizeof failure-1);
        return false;
    }
    const int width=outputMode.width,height=outputMode.height;
    pb_set_color_format(NV097_SET_SURFACE_FORMAT_COLOR_LE_R5G6B5,false);
    pb_ts_set_depth_format(NV097_SET_SURFACE_FORMAT_ZETA_Z24S8);
    pb_ts_native_targets(1);
    pb_size(pushBytes);
    if (pb_init()!=0) return false;
    const auto mode=XVideoGetMode();
    const unsigned pitch=pb_back_buffer_pitch();
    char line[128];
    const int n=std::snprintf(line,sizeof line,
        "[TS:video] mode=%dx%d bpp=%d refresh=%d pitch=%u encoder=%08x\n",
        mode.width,mode.height,mode.bpp,mode.refresh,pitch,unsigned(XVideoGetEncoderSettings()));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    // Read back the scanout stride and pixel format independently of
    // pbkit's render target. Restore the index after the indexed reads.
    auto *crtc=reinterpret_cast<volatile unsigned char *>(0xfd6013d4u);
    const unsigned char saved=crtc[0];
    auto reg=[&](unsigned char index) { crtc[0]=index; return unsigned(crtc[1]); };
    const unsigned low=reg(0x13), high=reg(0x19), pixel=reg(0x28);
    const unsigned horizontal=reg(1), vertical=reg(0x12), overflow=reg(7);
    crtc[0]=saved;
    const unsigned stride=(low+((high&0xe0)<<3))*8;
    const unsigned rows=1+vertical+((overflow&2)<<7)+((overflow&64)<<3);
    const int len=std::snprintf(line,sizeof line,
        "[TS:scanout] columns=%u rows=%u pitch=%u pixel=%02x\n",
        (horizontal+1)*8,rows,stride,pixel);
    if (len>0 && unsigned(len)<sizeof line) xboxLogWrite(line,unsigned(len));
    if (mode.width!=width || mode.height!=height || mode.bpp!=16 || pitch!=2*outputMode.width) {
        pb_kill();
        return false;
    }
    corners=Geometry::createCorners();
    if (!corners) { pb_kill(); return false; }
    // Keep the addressable shared packets separate from the GPU reader.
    storage=next=static_cast<uint32_t *>(MmAllocateContiguousMemoryEx(
        planBytes,0,0x03ffafffu,4096,PAGE_READWRITE));
    if (!storage) { Geometry::releaseCorners(corners); pb_kill(); return false; }
    xboxLogToScreen(false);
    pb_show_front_screen();
    pb_ts_rewind(0);
    ringEnd = pb_ts_put()+pushBytes/4-1;
    scanIndex = ts60_scan_next;
    active = true;
    return true;
}

// The stock console faulted at consecutive PFIFO calls with the return
// register still active. Resolve references here and publish only complete
// NV097 methods. The hardware ring can wrap independently of shared data.
bool Display::submitMethods()
{
    const auto transferStart=cycles();
    const uint32_t *pc=start, *resume=nullptr;
    const auto *end=commands.cursor;
    // Submit partial batches as we copy so the GPU can start the first
    // view while later views are still being encoded. Reserve enough for
    // the largest unsplittable method, flip commands and a wrap word.
    auto openBatch=[&]() {
        if (ringEnd-pb_ts_put()<int(2048+tailWords)) {
            const auto before=cycles();
            unsigned state=pb_ts_window(2048+tailWords,&ringEnd);
            submits.rewindCycles+=cycles()-before;
            if (state&TS_PUSH_WRAPPED) ++submits.rewinds;
            if (state&TS_PUSH_QUEUED) ++submits.readerWaits;
        }
        return pb_begin();
    };
    auto *dst=openBatch();
    auto *batch=dst;
    // dst reserves space for the pending span. Material and geometry
    // links are CPU addresses. Only contiguous NV2A methods reach the
    // ring, and each is validated before extending the reservation.
    unsigned pending=0, spans=0, methods=0, copied=0;
    auto copySpan=[&]() {
        if (!pending) return;
        std::memcpy(dst-pending,pc-pending,pending*sizeof(uint32_t));
        copied+=pending;
        ++spans;
        pending=0;
    };
    unsigned remaining=4*1024*1024; // bound corrupt or cyclic packet links
    bool ok=true;
    while (resume || pc!=end) {
        if (!remaining-- || (!resume && (pc<start || pc>end)) ||
            (resume && uintptr_t(pc)>=0x83ffb000u)) { ok=false; break; }
        const uint32_t op=*pc;
        if (op==0x00020000u) {
            copySpan();
            if (!resume) { ok=false; break; }
            pc=resume;
            resume=nullptr;
            continue;
        }
        if (op&3) {
            copySpan();
            if (op<4096 || op>=0x03ffb000u || (op&3)==3) { ok=false; break; }
            if (op&2) {
                if (resume) { ok=false; break; }
                resume=pc+1;
            }
            pc=reinterpret_cast<const uint32_t *>(0x80000000u|(op&~3u));
            continue;
        }
        const unsigned words=1+((op>>18)&2047);
        if ((op&0xa0030000u) || (!resume && unsigned(end-pc)<words) ||
            (resume && uintptr_t(pc)+4*words>0x83ffb000u)) { ok=false; break; }
        if (ringEnd-dst<int(words+tailWords) || dst-batch>=8192) {
            copySpan();
            pb_end(dst);
            dst=batch=openBatch();
        }
        pending+=words;
        ++methods;
        dst+=words;
        pc+=words;
    }
    copySpan();
    pb_end(dst);
    submits.words+=copied;
    submits.methods+=methods;
    submits.spans+=spans;
    submits.transferCycles+=cycles()-transferStart;
    if (!ok) {
        char line[96];
        const int n=std::snprintf(line,sizeof line,"[TS:submit] invalid packet pc=%08x resume=%08x\n",
                                  unsigned(uintptr_t(pc)),unsigned(uintptr_t(resume)));
        if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    }
    return ok;
}

void Display::flush()
{
    if (!start) return;
    ++submits.blocks;
    if (!submitMethods()) { submissionFailed=true; ++submits.errors; }
    next=commands.cursor;
    commands = {};
    start = nullptr;
}

bool Display::acquire(unsigned words)
{
    if (!active || words>planBytes/4) return false;
    flush();
    if (submissionFailed) return false;
    uint32_t *limit=storage+planBytes/4;
    if (limit-next<int(words)) {
        next=storage;
        if (!++generation) ++generation;
    }
    start=next;
    const unsigned available=unsigned(limit-start);
    const unsigned requested = words>Commands::blockWords ? words : Commands::blockWords;
    commands = {start,start+(available<requested ? available : requested),this,generation,corners,roomLighting};
    return commands.fits(words);
}

bool Commands::reserve(unsigned words)
{
    if (fits(words)) return true;
    return owner && this==&owner->commands && owner->acquire(words);
}

void Display::drain()
{
    cleared={};
    if (!active) return;
    flush();
    while (pb_busy()) SwitchToThread();
    for (;;) {
        const uint32_t observed = pb_vbl_count();
        collect();
        if (!queued) break;
        pb_ts_wait_after(observed);
    }
}

// The next target and level color are known before any actors move.
// Never wait here. A late flip can retire during the simulation instead.
bool Display::prepareTarget(uint32_t color,bool variableLight)
{
    if (!active || !inMatch || start || cleared.target) return true;
    collect();
    if (queued>=2 || pb_ts_back_buffer_on_screen()) {
        ++busyClears;
        return true;
    }
    if (!clearTarget(color,variableLight)) return false;
    cleared={pb_back_buffer(),color,outputMode.shift(),cycles()};
    return true;
}

bool Display::begin(uint32_t color,bool variableLight)
{
    const auto pending=cleared;
    cleared={};
    const auto before = cycles();
    // Three buffers. The other two can be in flight, but the next target
    // may still be scanned out until a queued flip actually retires.
    for (;;) {
        const uint32_t observed = pb_vbl_count();
        collect();
        if (queued<2 && !pb_ts_back_buffer_on_screen()) break;
        pb_ts_wait_after(observed);
    }
    submits.ownershipCycles += cycles()-before;
    // Revalidate after any intervening input, capture or screen adjustment.
    if (pending.target && pending.target==pb_back_buffer() && pending.color==color &&
        pending.shift==outputMode.shift() && installed && roomLighting==variableLight) {
        const auto lead=before-pending.issued;
        ++earlyClears;
        clearLead+=lead;
        auto &tag=gameTags[nextFrame()&7];
        if (tag.id==nextFrame()) tag.clearLead=lead;
    } else if (!clearTarget(color,variableLight)) return false;
    return acquire(1024);
}

bool Display::clearTarget(uint32_t color,bool variableLight)
{
    if ((flashEnabled || spawnCapture || routePending) && flashCount) retireFlash();
    if (!acquire(1024)) return false;
    if (!installed || roomLighting!=variableLight) {
        if (!Geometry::install(commands,variableLight)) return false;
        commands.roomLighting=roomLighting=variableLight;
        installed = true;
    }
    if (!MaterialState::beginFrame(commands)) return false;
    auto *&p = commands.cursor;
    set(p,NV097_SET_CONTROL0,NV097_SET_CONTROL0_TEXTURE_PERSPECTIVE_ENABLE);
    set(p,NV097_SET_STENCIL_TEST_ENABLE,0);
    set(p,NV097_SET_CULL_FACE_ENABLE,0);
    set(p,NV097_SET_FOG_ENABLE,0);
    for (unsigned unit=1; unit<4; ++unit) set(p,NV097_SET_TEXTURE_CONTROL0+64*unit,0);
    method(p,NV097_SET_WINDOW_CLIP_HORIZONTAL,16);
    for (unsigned i=0; i<8; ++i) *p++ = (outputMode.width-1)<<16;
    for (unsigned i=0; i<8; ++i) *p++ = (outputMode.height-1)<<16;
    method(p,NV097_SET_CLEAR_RECT_HORIZONTAL,2);
    *p++ = (outputMode.width-1)<<16;
    *p++ = (outputMode.height-1)<<16;
    method(p,NV097_SET_ZSTENCIL_CLEAR_VALUE,3);
    *p++ = 0; // reversed Z
    // The colour target is R5G6B5. Each clear word covers two pixels.
    const uint32_t rgb565 = ((color>>8)&0xf800) | ((color>>5)&0x07e0) | ((color>>3)&31);
    *p++ = rgb565 | (rgb565<<16);
    *p++ = 0xf3;
    // Screen Adjust exposes a strip beyond the logical picture. Clear
    // only that strip to black on levels with a non-black sky color.
    const int shift=outputMode.shift();
    if (shift && rgb565) {
        const unsigned edge=shift>0 ? 0 : outputMode.width+shift;
        const unsigned end=shift>0 ? unsigned(shift) : outputMode.width;
        set(p,NV097_SET_CLEAR_RECT_HORIZONTAL,edge|((end-1)<<16));
        method(p,NV097_SET_ZSTENCIL_CLEAR_VALUE,3);
        *p++=0;
        *p++=0;
        *p++=0xf0;
        set(p,NV097_SET_CLEAR_RECT_HORIZONTAL,(outputMode.width-1)<<16);
    }
    // Leave no open command block while simulation owns the CPU.
    flush();
    return !submissionFailed;
}

bool Display::finish(uint32_t gameFrame, uint32_t tick)
{
    flush();
    if (submissionFailed) return false;
    submittedPixels=pb_back_buffer();
    const auto before = cycles();
    for (;;) {
        const uint32_t observed = pb_vbl_count();
        if (!pb_ts_finished(gameFrame,tick)) break;
        pb_ts_wait_after(observed);
        collect();
    }
    submits.presentCycles += cycles()-before;
    ++queued;
    auto &cost=gameTags[gameFrame&7];
    if (inMatch && cost.id==gameFrame) {
        cost.linearWords=submits.words-cost.linearWords;
        cost.readerWaits=submits.readerWaits-cost.readerWaits;
        cost.prepare=submits.prepareCycles-cost.prepare;
        cost.draw=submits.drawCycles-cost.draw;
        cost.target=submits.ownershipCycles-cost.target;
        cost.ring=submits.rewindCycles-cost.ring;
        cost.present=submits.presentCycles-cost.present;
        ++gameplaySubmitted;
    }
    ++submits.frames;
    lastSubmitted = gameFrame;
    collect();
    return true;
}

bool Display::captureLast(const char *path, Audio *audio)
{
    drain();
    if (!submittedPixels || previous!=lastSubmitted || pb_back_buffer_pitch()<2*outputMode.width) return false;
    // Read the submitted RGB565 surface directly. Give DirectSound time
    // between disk writes even when the menu loop is waiting on a capture.
    const unsigned pitch=pb_back_buffer_pitch(), bytes=2*outputMode.width;
    const auto file=CreateFileA(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);
    if (file==INVALID_HANDLE_VALUE) return false;
    const auto *pixels=static_cast<const unsigned char *>(submittedPixels);
    unsigned y=0;
    while (y<outputMode.height) {
        if (audio) audio->service();
        unsigned rows=outputMode.height-y;
        if (rows>32768/bytes) rows=32768/bytes;
        DWORD written=0;
        if (pitch==bytes) {
            if (!WriteFile(file,pixels+y*pitch,rows*bytes,&written,nullptr) ||
                written!=rows*bytes) break;
        } else {
            // Strip any pitch padding without allocating another surface.
            unsigned i=0;
            for (;i<rows;++i)
                if (!WriteFile(file,pixels+(y+i)*pitch,bytes,&written,nullptr) ||
                    written!=bytes) break;
            if (i!=rows) break;
        }
        y+=rows;
    }
    return CloseHandle(file) && y==outputMode.height;
}

// Perfect-Dark-X 46aa1ed, port/fast3d/gfx_nv2a.cpp, nv2a_draw_loading_frame.
// Keep its physical screen coordinates and clock. Submit through our own
// RGB565 target ownership and presentation path, without resetting pbkit.
bool Display::loadingWheel(bool start)
{
    const uint64_t now=KeQueryPerformanceCounter();
    if (start) wheelFrames=0;
    if (wheelFrames && now-lastWheel<KeQueryPerformanceFrequency()/10u) return true;
    if (!begin(0xff000000) || !commands.reserve(8*7)) return false;
    const float scale=outputMode.height/480.f;
    const float cx=outputMode.width*.5f,cy=outputMode.height-30.f*scale;
    const float radius=13.f*scale;
    const int dot=std::max(3,int(3.5f*scale+.5f));
    constexpr float offsets[8][2]={
        {0,-1},{.707f,-.707f},{1,0},{.707f,.707f},
        {0,1},{-.707f,.707f},{-1,0},{-.707f,-.707f}
    };
    auto *&p=commands.cursor;
    for (unsigned i=0;i<8;++i) {
        const unsigned age=(i-(wheelFrames&7u)+8u)&7u;
        const unsigned red=18u+(7u-age)*4u,green=80u+(7u-age)*18u,blue=135u+(7u-age)*14u;
        const unsigned rgb=((red>>3)<<11)|((green>>2)<<5)|(blue>>3);
        const int x=int(cx+offsets[i][0]*radius+.5f);
        const int y=int(cy+offsets[i][1]*radius+.5f);
        method(p,NV097_SET_CLEAR_RECT_HORIZONTAL,2);
        *p++=(x-dot)|((x+dot-1)<<16);
        *p++=(y-dot)|((y+dot-1)<<16);
        method(p,NV097_SET_ZSTENCIL_CLEAR_VALUE,3);
        *p++=0;
        *p++=rgb|(rgb<<16);
        *p++=0xf0;
    }
    if (!finish(nextFrame(),pb_vbl_count())) return false;
    lastWheel=now;
    ++wheelFrames;
    return true;
}

bool Display::menu(Overlay paint, void *context, unsigned tick)
{
    Camera camera{};
    camera.viewport = {0,0,640,480};
    if (!active || !paint || !begin(0xff000000) || !Geometry::overlay(commands) ||
        !paint(commands,camera,0,context)) {
        ++submits.errors;
        return false;
    }
    return finish(nextFrame(),tick);
}

// bossMainLoop (0x200a48) draws four black rectangles after the HUD.
// The source uses inclusive window ends and inclusive fill coordinates.
// Keep their widths in the original 640 by 224 coordinate system.
static bool playerBorders(Commands &commands,unsigned players)
{
    if (!commands.reserve(17+players*4*7)) return false;
    auto *&p=commands.cursor;
    method(p,NV097_SET_WINDOW_CLIP_HORIZONTAL,16);
    for (unsigned i=0;i<8;++i) *p++=(outputMode.width-1)<<16;
    for (unsigned i=0;i<8;++i) *p++=(outputMode.height-1)<<16;
    auto fill=[&](int x0,int y0,int x1,int y1) {
        const int l=outputMode.column(x0),r=outputMode.column(x1);
        const int t=outputMode.row(std::clamp((y0*480+112)/224,0,480));
        const int b=outputMode.row(std::clamp((y1*480+112)/224,0,480));
        if (l>=r || t>=b) return;
        method(p,NV097_SET_CLEAR_RECT_HORIZONTAL,2);
        *p++=l|((r-1)<<16);
        *p++=t|((b-1)<<16);
        method(p,NV097_SET_ZSTENCIL_CLEAR_VALUE,3);
        *p++=0;
        *p++=0;
        *p++=0xf0; // color only
    };
    for (unsigned i=0;i<players;++i) {
        const auto w=GameWindow::player(i,players);
        fill(w.left-2,w.top-1,w.right+1,w.top+1);
        fill(w.left-2,w.bottom-1,w.right+1,w.bottom+1);
        fill(w.left-2,w.top-1,w.left+2,w.bottom+1);
        fill(w.right-2,w.top-1,w.right+2,w.bottom+1);
    }
    return true;
}

bool Display::renderPlayers(World &world, const PlayerView *players, unsigned number,
                            const Placement *items, unsigned count, uint32_t clearColor, uint32_t gameFrame,
                            uint32_t tick, GameOverlay overlay)
{
    ViewSet views;
    const auto before = cycles();
    if (!views.prepare(world.graph(),players,number)) {
        ++submits.errors;
        return false;
    }
    submits.prepareCycles += cycles()-before;
    return render(world,views.cameras,views.origins,views.count,items,count,
                  clearColor,gameFrame,tick,overlay);
}

bool Display::render(World &world, const Camera *cameras, const RoomCamera *origins,
                     unsigned players, const Placement *items, unsigned count,
                     uint32_t clearColor,
                     uint32_t gameFrame, uint32_t tick, GameOverlay overlay)
{
    if (!active || !gameFrame || gameFrame==lastSubmitted) return false;
    auto before = cycles();
    if (!world.prepare(cameras,origins,players,items,count)) {
        ++submits.errors;
        return false;
    }
    if (overlay.prepare) overlay.prepare(cameras,players,overlay.context);
    submits.prepareCycles += cycles()-before;
    const auto beforeWait = submits.ownershipCycles;
    before = cycles();
    if (!begin(clearColor,world.graph().usesRoomLight())) {
        flush();
        ++submits.errors;
        return false;
    }
    // Player windows are disjoint. Keep world depth for every camera until
    // the shared effects pass finishes, then allow foreground depth clears.
    bool complete=true;
    for (unsigned view=0; complete && view<players; ++view) {
        complete=world.draw(commands,view);
        if (complete && (view+1<players || overlay.effects || overlay.draw))
            complete=acquire(1024); // Publish each view before building the next pass.
    }
    const auto worldEnd=cycles();
    if (complete && overlay.effects) {
        complete=overlay.effects(commands,cameras,players,overlay.context);
        if (complete && overlay.draw && commands.cursor!=start) complete=acquire(1024);
    }
    const auto effectsEnd=cycles();
    if (overlay.draw) for (unsigned view=0; complete && view<players; ++view)
        complete=overlay.draw(commands,cameras[view],view,overlay.context);
    if (complete) complete=playerBorders(commands,players);
    if (!complete) {
        flush();
        // An interrupted effect pass may still own the model slots.
        installed=false;
        ++submits.errors;
        return false;
    }
    flush(); // Include final packet submission in the draw measurement.
    submits.drawCycles += cycles()-before-(submits.ownershipCycles-beforeWait);
    auto &tag=gameTags[gameFrame&7];
    if (inMatch && tag.id==gameFrame) {
        tag.decalFans=world.stats().decalFans;
        tag.closeFans=world.stats().closeFans;
        tag.worldCycles=worldEnd-before-(submits.ownershipCycles-beforeWait);
        tag.effectsCycles=effectsEnd-worldEnd;
    }
    const auto &stats = world.stats();
    submits.draws += stats.draws;
    submits.triangles += stats.triangles;
    submits.sharedPoses += stats.sharedPoses;
    submits.joints += stats.poseJoints;
    submits.dynamicLit += stats.dynamicLit;
    submits.actorDraws += stats.actorDraws;
    submits.paletteLoads += stats.paletteLoads;
    submits.palettePackets += stats.palettePackets;
    submits.paletteReplays += stats.paletteReplays;
    submits.residentWords += stats.residentWords;
    submits.visibleRooms += stats.visibleRooms;
    submits.roomRuns += stats.roomRuns;
    submits.opaqueRooms+=stats.opaqueRooms;
    submits.translucentRooms+=stats.translucentRooms;
    submits.depthGroups+=stats.depthGroups;
    submits.roomSections += stats.roomSections;
    submits.roomBranches += stats.roomBranches;
    submits.resolvedSections += stats.resolvedSections;
    submits.sectionViews += stats.sectionViews;
    submits.skippedSections += stats.skippedSections;
    submits.skippedTriangles += stats.skippedTriangles;
    submits.roomSpans += stats.roomSpans;
    submits.compiledDraws += stats.compiledDraws;
    submits.glassPackets += stats.glassPackets;
    submits.glassReplays += stats.glassReplays;
    submits.glassSkipped += stats.glassSkipped;
    submits.characterRuns += stats.characterRuns;
    submits.characterDraws += stats.characterDraws;
    submits.carriedPasses += stats.carriedPasses;
    submits.carriedPlans += stats.carriedPlans;
    submits.actorStreams += stats.actorStreams;
    submits.actorCopies += stats.actorCopies;
    submits.actorRelinks += stats.actorRelinks;
    submits.actorRetained += stats.actorRetained;
    submits.memberships += stats.memberships;
    submits.passEntries += stats.passEntries;
    submits.scheduledObjects += stats.scheduledObjects;
    submits.drawBlocks += stats.drawBlocks;
    submits.propOwners += stats.propOwners;
    submits.duplicatePropRooms += stats.duplicatePropRooms;
    submits.roomVisits += stats.roomVisits;
    submits.modelRuns += stats.modelRuns;
    submits.modelDraws += stats.modelDraws;
    submits.linkedWords += stats.linkedWords;
    submits.linkedPrograms += stats.linkedPrograms;
    submits.linkedAlphaChanges += stats.linkedAlphaChanges;
    submits.modelLoads += stats.modelLoads;
    submits.modelReuses += stats.modelReuses;
    submits.modelPackets += stats.modelPackets;
    submits.modelReplays += stats.modelReplays;
    submits.sceneryCalls += stats.sceneryCalls;
    submits.sceneryStreams += stats.sceneryStreams;
    submits.meshSequences += stats.meshSequences;
    submits.interiorRuns += stats.interiorRuns;
    submits.breakableRuns += stats.breakableRuns;
    submits.sceneryEntries += stats.sceneryEntries;
    submits.sceneryViews += stats.sceneryViews;
    submits.sceneryLightUpdates += stats.sceneryLightUpdates;
    submits.sceneryLightReplays += stats.sceneryLightReplays;
    submits.liveStateWords += stats.liveStateWords;
    submits.materialCalls += stats.materialCalls;
    submits.residentProps += stats.residentProps;
    submits.visibleProps += stats.visibleProps;
    submits.propNodeTests += stats.propNodeTests;
    submits.skippedLinks += stats.skippedLinks;
    submits.animatedProps += stats.animatedProps;
    submits.posedBounds += stats.posedBounds;
    submits.poseChecks += stats.poseChecks;
    submits.posesSkipped += stats.posesSkipped;
    submits.viewGroups += stats.viewGroups;
    submits.adjacentViews += stats.adjacentViews;
    return finish(gameFrame,tick);
}
}
