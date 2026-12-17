#include <cassert>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <initializer_list>

using IOReturn = int;
using SInt64 = int64_t;
static const unsigned kNvMaxFB = 5;
enum { kIOReturnSuccess, kIOReturnNotReady, kIOReturnUnsupported, kIOReturnBusy };
enum { kMicrosecondScale = 1000, NVRM_COPY_PRESENT_PROPERTY, NVRM_COPY_PRESENT_VRAM_PROPERTY };
static int gIopCopyRetry, gIopAsync = 1, gNvIop = 1;
static SInt64 gCntIopSrcSurf, gCntIopOk, gCntIopOkHead[kNvMaxFB], gCntIopCopySkip;
static SInt64 gCntIopCopyRecovered, gCntIopCopyExpired, gCntIopCopyRejected, gCntIopCopyDeferred, gCntIopCopyOverlap;
static uint64_t ticks, epochs[] = {0,1,1};
static bool tracing, failAlloc;
static int kOSBooleanTrue = 1;
static void OSAddAtomic64(SInt64 delta, SInt64 *v) { __atomic_add_fetch(v, delta, __ATOMIC_RELAXED); }
static bool nvAccelFrameTraceEnabled() { return tracing; }
static uint64_t mach_absolute_time() { return ticks; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns=t; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t=ns; }
static void clock_interval_to_deadline(unsigned n, unsigned scale, uint64_t *t) { *t = ticks + n*scale; }
static bool pending[3], held, dirty=true, changed, neverReady;
static unsigned gpuWaits, unlocks;
static SInt64 gCntIopCopyTail[2];
static SInt64 gCntIopCopyTailOk[2];
static SInt64 gCntIopCopyTailBusy[2];
static SInt64 gCntIopCopyTailExpired[2];
static SInt64 gCntIopCopyTailCancelled[2];
static SInt64 gCntIopCopyPeerCheck, gCntIopCopyPeer, gCntIopCopyPeerOk, gCntIopCopyPeerLateOk, gCntIopCopyPeerBusy, gCntIopCopyPeerExpired;
static bool peerWaiting;
static bool nvSurfOtherSleeping(unsigned id) { assert(id && id<3); return peerWaiting; }
static SInt64 gCntIopCopyFirstLate, gCntIopCopyRearmLate, gCntIopCopyLimit, gCntIopCopyDeep, gCntIopCopyDeepOk, gCntIopCopyDeadline, gCntIopCopyRearms;
static SInt64 gCntIopCopyFbBusy, gCntIopCopyGpuDeferred, gCntIopCopyContended;
static uint64_t nvSurfCopyState(unsigned id, bool *out) {
    if (out) *out = pending[id];
    return !out && pending[id] ? 0 : epochs[id];
}
static uint64_t nvSurfCopyEpoch(unsigned id) { return nvSurfCopyState(id,nullptr); }
static bool nvSurfWaitReady(unsigned id, bool keep) {
    assert(pending[id] && keep);
    ++gpuWaits;
    ticks+=6000000;
    if (neverReady) return false;
    if (changed) ++epochs[id];
    pending[id]=false;
    return true;
}
static bool nvSVPend(unsigned id,unsigned op) { assert(id && op==2); return dirty; }
static constexpr uint32_t NV_IOP_FMT_BGRA = 0x42475241;

struct OSObject {
    unsigned refs = 1;
    bool inactive = false;
    void retain() { assert(refs > 0); ++refs; }
    void release() { assert(refs > 1); --refs; }
    bool isInactive() const { return inactive; }
};
struct IOService:OSObject {
    bool managed = true, gpu = true;
    int getProperty(unsigned prop) const { return prop == NVRM_COPY_PRESENT_PROPERTY ? managed : gpu; }
};
struct NVDisplayPipe:IOService { unsigned head = 0, signals = 0; };
struct NVResource:OSObject {};
struct IOSurface:OSObject {
    unsigned id = 1;
    unsigned getSurfaceID() const { return id; }
    unsigned format=NV_IOP_FMT_BGRA, pitch=4096;
    unsigned getPixelFormat() const { return format; }
    unsigned getWidth() const { return 1024; }
    unsigned getHeight() const { return 512; }
    unsigned getBytesPerRow() const { return pitch; }
};
struct NVAccel:IOService {
    static NVAccel *gAccel;
    IOService *fb[kNvMaxFB] = {};
    IOService *pipeFramebuffer(NVDisplayPipe *p, unsigned *h) { *h = p->head; return fb[*h]; }
};
NVAccel *NVAccel::gAccel;
static bool nvFamLock(NVAccel *,bool attempt) { assert(attempt); return !held; }
static void nvFamUnlock(NVAccel *) { assert(!held); ++unlocks; }
struct thread_call {
    void (*fn)(void *,void *);
    void *arg;
    bool queued;
    uint64_t when;
};
static thread_call calls[kNvMaxFB];
static unsigned allocated;
enum { THREAD_CALL_PRIORITY_HIGH = 0, THREAD_CALL_OPTIONS_ONCE = 1 };
static thread_call *thread_call_allocate_with_options(void (*fn)(void *,void *),void *arg,unsigned priority,uint32_t options) {
    assert(priority==0 && options==1);
    if (failAlloc) return nullptr;
    assert(allocated < kNvMaxFB);
    auto *c = &calls[allocated++];
    *c = {fn,arg,false,0};
    return c;
}
static void thread_call_enter_delayed(thread_call *call, uint64_t when) {
    assert(!call->queued);
    call->queued = true;
    call->when = when;
}
static void thread_call_enter(thread_call *call) { thread_call_enter_delayed(call, ticks); }
static unsigned lockMiss[3], submits;
static uint64_t lockedThrough;
static int reply = kIOReturnSuccess;
static IOReturn nvAccelPresentVramCopy(NVAccel *a, IOService *fb, IOSurface *s, void *trace, bool &busy, NVResource *res, uint64_t epoch)
{
    assert(!trace && a->refs > 1 && !a->inactive && fb->refs > 1 && res->refs > 1 && s->refs > 1);
    assert(epoch && epochs[s->id] == epoch && !pending[s->id]);
    ++submits;
    if (ticks < lockedThrough) { busy = true; return kIOReturnUnsupported; }
    if (lockMiss[s->id]) { --lockMiss[s->id]; busy = true; return kIOReturnUnsupported; }
    busy = false;
    return reply;
}
static void _ZN18IOAccelDisplayPipe26signalTransactionInterruptEPv(void *,void *);
#include "nvaccel_copy_retry.h"

static void _ZN18IOAccelDisplayPipe26signalTransactionInterruptEPv(void *raw,void *) {
    NVDisplayPipe *pipe = static_cast<NVDisplayPipe *>(raw);
    assert(pipe->refs > 1 && !nvAccelCopyInFlight(pipe));
    ++pipe->signals;
}
static void run(unsigned head) {
    auto *c = gIopCopyRetrySlots[head].call;
    assert(c && c->queued);
    c->queued = false;
    if (ticks < c->when) ticks = c->when;
    c->fn(c->arg,nullptr);
}
int main() {
    NVAccel accel;
    NVAccel::gAccel = &accel;
    IOService f[2];
    NVDisplayPipe p[2];
    IOSurface s[2];
    NVResource r[2];
    for (unsigned i = 0; i < 2; ++i) {
        p[i].head = i;
        s[i].id = i+1;
        accel.fb[i] = f+i;
    }
    auto arm = [&](unsigned i) { return nvAccelDeferCopy(p+i, &accel, f+i, i, s+i, r+i, epochs[i+1], false); };
    auto check = [&] {
        assert(accel.refs == 1);
        for (unsigned i = 0; i < 2; ++i) {
            assert(p[i].refs == 1 && f[i].refs == 1 && s[i].refs == 1 && r[i].refs == 1);
            assert(!nvAccelCopyInFlight(p+i) && !nvAccelCopyHeadBusy(i));
        }
        assert(gCntIopCopyDeferred == p[0].signals+p[1].signals);
        assert(gCntIopCopyDeferred == gCntIopCopyRecovered + gCntIopCopyExpired + gCntIopCopyRejected + gCntIopCopyFbBusy);
        assert(gCntIopCopyRecovered == gCntIopOk && gCntIopSrcSurf == gCntIopOk && gCntIopOk == gCntIopOkHead[0]+gCntIopOkHead[1]);
        assert(gCntIopCopySkip == gCntIopCopyRejected + gCntIopCopyExpired + gCntIopCopyOverlap);
        assert(gCntIopCopyExpired==gCntIopCopyLimit+gCntIopCopyDeadline+gCntIopCopyFirstLate+gCntIopCopyRearmLate);
    };
    assert(!arm(0));
    gIopCopyRetry=1; tracing=true; assert(!arm(0)); tracing=false;
    gIopAsync=0; assert(!arm(0)); gIopAsync=1;
    gNvIop=0; assert(!arm(0)); gNvIop=1;
    failAlloc=true; assert(!arm(0)); failAlloc=false;
    assert(!nvAccelDeferCopy(p,&accel,f,0,s,r,0,false));
    assert(nvAccelDeferCopy(p,&accel,f,0,s,r,2,false));
    assert(gCntIopCopySkip == 1 && !gCntIopCopyDeferred && !nvAccelCopyInFlight(p));
    gCntIopCopySkip=0;
    assert(!nvAccelDeferCopy(p,&accel,f,0,s,nullptr,1,false));
    assert(!nvAccelDeferCopy(p,&accel,f,kNvMaxFB,s,r,1,false));
    check();
    assert(arm(0) && arm(1) && !submits);
    assert(nvAccelCopyInFlight(p) && nvAccelCopyInFlight(p+1));
    assert(arm(0) && nvAccelCopyHeadBusy(1) && gCntIopCopyOverlap == 2);
    lockMiss[1] = 2;
    run(0); run(1); run(0);
    assert(!p[0].signals && p[1].signals == 1 && nvAccelCopyInFlight(p));
    run(0);
    assert(gCntIopCopyRecovered == 2 && ticks == 400000);
    check();
    std::puts("PASS two heads retry independently and signal exactly once, overlapping submissions cannot overtake");
    assert(arm(0));
    lockMiss[1] = 40;
    const unsigned before = submits;
    for (unsigned n=0;n<12;n++) run(0);
    assert(submits == before + 12 && gCntIopCopyExpired == 1);
    lockMiss[1]=0;
    assert(arm(0)); ticks+=4000000; run(0);
    assert(gCntIopCopyExpired==2 && submits==before+12);
    check();
    std::puts("PASS contention and a stalled callback have bounded retries with no spin");
    assert(arm(0)); ++epochs[1]; run(0);
    assert(arm(0)); epochs[1]=0; run(0); epochs[1]=3;
    assert(arm(0)); p[0].head=1; run(0); p[0].head=0;
    assert(arm(0)); f[0].inactive=true; run(0); f[0].inactive=false;
    assert(arm(0)); f[0].managed=false; run(0); f[0].managed=true;
    assert(arm(0)); f[0].gpu=false; run(0); f[0].gpu=true;
    assert(arm(0)); gIopCopyRetry=0; run(0); gIopCopyRetry=1;
    assert(arm(0)); NVAccel::gAccel=nullptr; run(0); NVAccel::gAccel=&accel;
    assert(arm(0)); p[0].inactive=true; run(0); p[0].inactive=false;
    assert(gCntIopCopyRejected==9 && submits==before+12);
    assert(arm(0)); reply=kIOReturnBusy; run(0); reply=kIOReturnSuccess;
    assert(gCntIopCopyRejected==9 && gCntIopCopyFbBusy==1 && gCntIopCopyRecovered==2);
    check();
    std::puts("PASS stale writers, detached pipes, inactive displays, disabled policy and framebuffer refusal do not claim copies");
    for (unsigned i=0; i<1000; ++i) {
        std::thread t([&]{ assert(arm(0)); });
        assert(arm(0));
        t.join();
        run(0);
    }
    assert(allocated == 2 && gCntIopCopyRecovered == 1002 && gCntIopCopyOverlap == 1002);
    check();
    std::puts("PASS 1000 paired concurrent producers reuse one slot per head without double completion or leaked references");
    auto early=[&]{ return nvAccelDeferPendingCopy(p,&accel,f,0,s,r); };
    pending[1]=true;
    assert(!early() && !gpuWaits);
    gIopCopyRetry=2;
    assert(!early() && unlocks==1);
    held=true;
    dirty=false; assert(!early()); dirty=true;
    s->format=0; assert(!early()); s->format=NV_IOP_FMT_BGRA;
    s->pitch=4095; assert(!early()); s->pitch=4096;
    pending[1]=false; assert(!early());
    pending[1]=true;
    const unsigned prior=submits;
    assert(early() && !gpuWaits && submits==prior && nvAccelCopyInFlight(p));
    lockMiss[1]=1;
    run(0);
    assert(gpuWaits==1 && !pending[1] && submits==prior+1 && nvAccelCopyInFlight(p));
    run(0);
    assert(gpuWaits==1 && !nvAccelCopyInFlight(p) && gCntIopCopyRecovered==1003);
    pending[1]=true;
    assert(early()); pending[1]=false; run(0);
    assert(gpuWaits==1 && gCntIopCopyRecovered==1004);
    pending[1]=true;
    assert(early()); ++epochs[1]; run(0);
    assert(gpuWaits==1 && gCntIopCopyRejected==10);
    assert(early()); changed=true; run(0); changed=false;
    assert(gpuWaits==2 && gCntIopCopyRejected==11);
    pending[1]=true;
    assert(early()); neverReady=true; run(0);
    assert(gpuWaits==3 && pending[1] && gCntIopCopyExpired==3);
    assert(gCntIopCopyGpuDeferred==5 && gCntIopCopyContended==5 && gCntIopCopyRecovered==1004);
    check();
    std::puts("PASS only contended pending BGRA frames wait on the worker, GPU holds and successor epochs survive timeouts");
    assert(gCntIopCopyLimit==1 && gCntIopCopyFirstLate==1 && gCntIopCopyDeadline==1);
    pending[1]=false;neverReady=false;
    auto replay=[&](int mode,uint64_t duration,uint64_t lag) {
        gIopCopyRetry=mode;
        const auto prior=gCntIopCopyRecovered;
        const auto previous=submits;
        const auto start=ticks;
        lockedThrough=start+duration;
        assert(arm(0));
        assert(!gIopCopyRetrySlots[0].waitForGpu);
        unsigned count=0;
        do {
            auto *c=gIopCopyRetrySlots[0].call;
            assert(c->queued && c->when < start+4000000);
            assert(++count<=12);
            ticks=c->when+lag;
            run(0);
        } while(nvAccelCopyInFlight(p));
        assert(submits-previous<=12);
        if(gCntIopCopyRecovered>prior)assert(ticks-start<4000000 && ticks>=lockedThrough);
        lockedThrough=0;
        check();
        return gCntIopCopyRecovered>prior;
    };
    for(unsigned lag: {0u, 8000u, 40000u, 80000u, 300000u}) {
        unsigned legacy=0,extended=0;
        for(unsigned us=0;us<=4200;++us) {
            const bool x=replay(1,us*1000ull,lag);
            const bool y=replay(3,us*1000ull,lag);
            if(!lag)assert(x==(us<=2200) && y==(us<=3600));
            if(x)assert(y);
            legacy+=x;extended+=y;
        }
        std::printf("lag_ns=%u fixed=%u paced=%u total=4201\n",lag,legacy,extended);
    }
    for(unsigned us=0;us<=4000;++us) {
        const uint64_t start=ticks;
        assert(!replay(1,4200000,us*1000ull));
        const auto legacy=ticks-start;
        const auto later=ticks;
        assert(!replay(3,4200000,us*1000ull));
        assert(ticks-later>=legacy && ticks-later<=legacy+1400000);
    }
    std::puts("PASS fixed and paced schedules examined at all 4001 constant microsecond wake delays");
    unsigned random=419201;
    for(int trial=0;trial<4096;trial++){
        gIopCopyRetry=3;
        const unsigned which=trial&1;
        assert(arm(which));
        const auto beforeWork=submits;
        auto &slot=gIopCopyRetrySlots[which];
        const auto savedDeadline=slot.deadline;
        unsigned iterations=0;
        lockMiss[which+1]=12;
        while(nvAccelCopyInFlight(p+which)){
            random=random*1664525u+1013904223u;
            auto *q=slot.call;
            assert(q->queued && q->when<savedDeadline && ++iterations<=12);
            ticks=q->when+random%650000;
            auto tries=submits;
            run(which);
            if(ticks>=savedDeadline)assert(tries==submits);
            if(nvAccelCopyInFlight(p+which)) {
                assert(slot.deadline==savedDeadline);
                assert(q->when>=ticks+200000 && q->when<=ticks+500000);
            }
        }
        lockMiss[which+1]=0;
        assert(submits-beforeWork<=12);
        check();
    }
    std::puts("PASS 4096 varying wake-delay schedules across both heads");
    assert(gCntIopCopyDeepOk>0 && gCntIopCopyRearms>0);
    gIopCopyRetry=3;
    const auto savedLate=gCntIopCopyRearmLate;
    assert(arm(0));lockMiss[1]=1;run(0);ticks+=4000000;run(0);
    assert(gCntIopCopyRearmLate==savedLate+1);
    const auto savedRejected=gCntIopCopyRejected;
    assert(arm(0));lockMiss[1]=6;
    for(int j=0;j<6;++j)run(0);
    ++epochs[1];run(0);
    assert(gCntIopCopyRejected==savedRejected+1);
    assert(arm(0));gIopCopyRetry=0;run(0);
    assert(gCntIopCopyRejected==savedRejected+2);
    check();
    std::puts("PASS paced retry respects the deadline, stale epochs and one completion per transaction");
    auto competing = [&](int mode, unsigned head, unsigned holdUs, uint64_t lag, bool peer) {
        gIopCopyRetry=mode;
        peerWaiting=peer;
        const uint64_t start=ticks;
        const auto ok=gCntIopCopyRecovered;
        const auto marked=gCntIopCopyPeer;
        const auto attempts=submits;
        lockedThrough=start+uint64_t(holdUs)*1000;
        assert(arm(head));
        auto &slot=gIopCopyRetrySlots[head];
        unsigned callbacks=0;
        do {
            auto *c=slot.call;
            assert(c->queued && ++callbacks<=12);
            auto bound=slot.extended?slot.peerDeadline:slot.deadline;
            assert(bound<=start+12000000 && c->when<bound);
            ticks=c->when+lag;
            auto count=submits;
            run(head);
            if(ticks>=bound)assert(count==submits);
        }while(nvAccelCopyInFlight(p+head));
        assert(submits-attempts<=12);
        if(!peer || mode!=4)assert(gCntIopCopyPeer==marked);
        if(ok<gCntIopCopyRecovered)assert(ticks>=lockedThrough && ticks-start<12000000);
        lockedThrough=0;
        check();
        return ok<gCntIopCopyRecovered;
    };
    for(unsigned us=0;us<=12000;us++){
        const bool fixed=competing(3,us&1,us,0,true);
        assert(fixed==(us<=3600));
        assert(fixed==competing(4,us&1,us,0,false));
        assert(competing(4,us&1,us,0,true)==(us<=11600));
    }
    assert(gCntIopCopyPeerOk && gCntIopCopyPeerLateOk==8000 && gCntIopCopyPeerExpired==400);
    assert(gCntIopCopyPeer==gCntIopCopyPeerOk+gCntIopCopyPeerExpired);
    std::puts("PASS 12001 lock durations on both heads with and without a second GPU waiter, 12 attempts maximum");
    for(unsigned lag=0;lag<=4000;lag++){
        assert(!competing(4,lag&1,12500,lag*1000ull,true));
        assert(!competing(4,lag&1,4200,lag*1000ull,false));
    }
    std::puts("PASS 4001 callback delays cannot start work beyond either deadline");
    for(unsigned trial=0;trial<4096;++trial){
        const unsigned h=trial&1;
        const auto before=submits;
        const auto origin=ticks;
        gIopCopyRetry=4;
        peerWaiting=true;
        assert(arm(h));
        auto &slot=gIopCopyRetrySlots[h];
        lockMiss[h+1]=12;
        unsigned n=0;
        while(nvAccelCopyInFlight(p+h)){
            auto *q=slot.call;
            const uint64_t boundary=origin+(slot.extended?12000000:4000000);
            assert(q->queued && q->when<boundary && ++n<=12);
            random=random*1664525u+1013904223u;
            ticks=q->when+random%(n<=9?110000:1600000);
            peerWaiting=n<=9 || (random&4);
            const auto previous=submits;
            run(h);
            if(ticks>=boundary)assert(previous==submits);
            if(nvAccelCopyInFlight(p+h))assert(q->when>=ticks+200000);
        }
        lockMiss[h+1]=0;
        assert(submits-before<=12);
        check();
    }
    assert(gCntIopCopyPeer<=gCntIopCopyPeerCheck);
    std::puts("PASS 4096 varying wake delays and disappearing peers remain bounded");
    auto extend=[&](unsigned h){
        gIopCopyRetry=4;
        peerWaiting=true;
        assert(arm(h));
        lockMiss[h+1]=9;
        for(int i=0;i<9;i++)run(h);
        assert(nvAccelCopyInFlight(p+h)&&gIopCopyRetrySlots[h].extended);
    };
    for(int k=0;k<10;++k) {
        extend(0);
        const auto n=submits;
        if(k==0)++epochs[1];
        if(k==1)pending[1]=true;
        if(k==2)gIopCopyRetry=1;
        if(k==3)gIopCopyRetry=3;
        if(k==4)tracing=true;
        if(k==5)f[0].gpu=false;
        if(k==6)accel.fb[0]=f+1;
        if(k==7)ticks=gIopCopyRetrySlots[0].peerDeadline;
        if(k==8)f[0].inactive=true;
        if(k==9)p[0].inactive=true;
        run(0);assert(n==submits);
        pending[1]=tracing=f[0].inactive=p[0].inactive=false;
        f[0].gpu=true;accel.fb[0]=f;
        check();
    }
    extend(0);peerWaiting=false;lockMiss[1]=1;run(0);
    assert(gIopCopyRetrySlots[0].call->when==ticks+200000);
    reply=kIOReturnBusy;run(0);reply=kIOReturnSuccess;
    assert(gCntIopCopyPeerBusy==1);
    extend(1);assert(arm(0));run(0);run(1);
    check();
    std::puts("PASS post-extension validation, policy transitions, independent heads, disappeared peer and busy framebuffer");
    auto verifyTail=[&](){
        check();
        for(unsigned h=0;h<2;h++)
            assert(gCntIopCopyTail[h]==gCntIopCopyTailOk[h]+gCntIopCopyTailBusy[h]+
                                        gCntIopCopyTailExpired[h]+gCntIopCopyTailCancelled[h]);
    };
    struct Run { uint64_t when[14]; unsigned calls; bool ok; };
    auto period=[&](int mode, unsigned h, unsigned holdUs, const uint32_t *lag) {
        gIopCopyRetry=mode;
        const uint64_t origin=ticks;
        const auto prior=gCntIopCopyRecovered;
        const auto peers=gCntIopCopyPeer;
        lockedThrough=origin+uint64_t(holdUs)*1000;
        assert(arm(h));
        auto &slot=gIopCopyRetrySlots[h];
        Run result={};
        while(nvAccelCopyInFlight(p+h)){
            unsigned i=result.calls++;
            assert(i<(mode==5?14u:12u));
            auto *c=slot.call;
            const uint64_t stop=nvAccelCopyStopTime(&slot);
            assert(slot.deadline==origin+4000000 && !slot.extended);
            assert(stop==origin+(i>=12?6000000:4000000));
            assert(c->queued && c->when<stop);
            if(i>=12)assert(c->when==origin+(i==12?4600000:5600000));
            ticks=c->when+(lag?lag[i]:0);
            result.when[i]=ticks-origin;
            const unsigned count=submits;
            run(h);
            if(ticks>=stop)assert(count==submits);
        }
        result.ok=prior<gCntIopCopyRecovered;
        if(result.ok)assert(ticks>=lockedThrough && ticks-origin<(mode==5?6000000:4000000));
        assert(peers==gCntIopCopyPeer);
        lockedThrough=0;
        verifyTail();
        return result;
    };
    auto compare=[&](unsigned h,unsigned us,const uint32_t *lag) {
        Run before=period(3,h,us,lag);
        Run after=period(5,h,us,lag);
        assert(after.calls>=before.calls);
        for(unsigned i=0;i<before.calls;i++)assert(before.when[i]==after.when[i]);
        if(before.ok)assert(after.ok && after.calls==before.calls);
        if(after.calls!=before.calls)assert(!before.ok && before.calls==12 && before.when[11]<4000000);
        return after;
    };
    unsigned recovered[2]={};
    for(unsigned h=0;h<2;h++)for(unsigned us=0;us<=6000;us++) {
        auto after=compare(h,us,nullptr);
        assert(after.ok==(us<=5600));
        if(after.ok)++recovered[h];
    }
    assert(recovered[0]==5601 && recovered[1]==5601);
    std::puts("PASS 6001 lock durations per head; modes 3 and 5 agree through twelve attempts; 5601 recoveries per head");
    uint32_t jitter[14]={};
    for(unsigned lag=0;lag<=6000;++lag) {
        for(auto &x:jitter)x=lag*1000;
        compare(lag%2,6000,jitter);
    }
    uint32_t rng=0x792d9a16u;
    for(unsigned i=0;i<16384;i++){
        for(unsigned j=0;j<14;j++){
            rng=rng*1664525u+1013904223u;
            jitter[j]=rng%(j<12?((i&1)?48000u:410000u):2500000u);
        }
        compare(i&1,(rng>>7)%6001,jitter);
    }
    std::puts("PASS 6001 constant callback delays and 16384 jitter schedules preserve every earlier success");
    auto tail=[&](unsigned h,unsigned count) {
        gIopCopyRetry=5;
        assert(arm(h));
        lockMiss[h+1]=count;
        for(unsigned k=0;k<count;k++)run(h);
        assert(nvAccelCopyInFlight(p+h) && gIopCopyRetrySlots[h].tailDeadline);
    };
    for(unsigned h=0;h<2;h++)for(unsigned n=12;n<=13;n++)for(unsigned k=0;k<14;k++) {
        tail(h,n);
        const auto begin=submits;
        const auto busy=gCntIopCopyTailBusy[h];
        const auto expired=gCntIopCopyTailExpired[h];
        const auto cancelled=gCntIopCopyTailCancelled[h];
        if(k==0)++epochs[h+1];
        if(k==1)pending[h+1]=true;
        if(k==2)gIopCopyRetry=0;
        if(k==3)gIopCopyRetry=3;
        if(k==4)gIopCopyRetry=4;
        if(k==5)tracing=true;
        if(k==6)f[h].gpu=false;
        if(k==7)accel.fb[h]=f+(1-h);
        if(k==8)f[h].inactive=true;
        if(k==9)p[h].inactive=true;
        if(k==10)accel.inactive=true;
        if(k==11)gIopAsync=0;
        if(k==12)ticks=gIopCopyRetrySlots[h].tailDeadline;
        if(k==13)reply=kIOReturnBusy;
        run(h);
        assert(submits==begin+(k==13));
        assert(busy+(k==13)==gCntIopCopyTailBusy[h]);
        assert(expired+(k==12)==gCntIopCopyTailExpired[h]);
        assert(cancelled+(k<12)==gCntIopCopyTailCancelled[h]);
        reply=kIOReturnSuccess;
        pending[h+1]=tracing=f[h].inactive=p[h].inactive=accel.inactive=false;
        gIopAsync=1;f[h].gpu=true;accel.fb[h]=f+h;
        verifyTail();
    }
    std::puts("PASS both late slots reject obsolete writers, disabled policy, changed service and busy displays on both heads");
    gIopCopyRetry=5;
    assert(arm(0) && arm(1));
    lockMiss[1]=12;lockMiss[2]=13;
    for(int i=0;i<12;i++){run(0);run(1);}
    assert(nvAccelCopyInFlight(p) && nvAccelCopyInFlight(p+1));
    const auto calls0=gCntIopCopyTailOk[0],calls1=gCntIopCopyTailOk[1];
    run(0);run(1);run(1);
    assert(gCntIopCopyTailOk[0]==calls0+1 && gCntIopCopyTailOk[1]==calls1+1);
    verifyTail();
    assert(arm(0));
    assert(!gIopCopyRetrySlots[0].tailDeadline);
    run(0);verifyTail();
    for(int mode:{3,5}) {
        gIopCopyRetry=mode;
        assert(arm(1));lockMiss[2]=12;
        const auto admitted=gCntIopCopyTail[1];
        for(int j=0;j<11;++j)run(1);
        gIopCopyRetry=mode==5?3:5;
        run(1);
        assert(gCntIopCopyTail[1]==admitted);
        verifyTail();
    }
    gIopCopyRetry=5;
    auto &edge=gIopCopyRetrySlots[0];
    const auto snapshot=edge;
    edge.attempts=12;edge.deadline=UINT64_MAX-100000;
    edge.tailDeadline=0;edge.tailAllowed=true;
    uint64_t next=0;
    assert(!nvAccelCopyRetryNext(&edge,&next));
    edge=snapshot;
    std::puts("PASS simultaneous heads, fresh slot state, pre-tail mode transitions and deadline overflow");
}
