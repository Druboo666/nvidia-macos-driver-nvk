#include <cassert>
#include <cstdint>
#include <cstdio>
#include <thread>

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
static void clock_interval_to_deadline(unsigned n, unsigned scale, uint64_t *t) { *t = ticks + n*scale; }
static bool pending[3], held, dirty=true, changed, neverReady;
static unsigned gpuWaits, unlocks;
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
static thread_call *thread_call_allocate(void (*fn)(void *,void *),void *arg) {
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
static int reply = kIOReturnSuccess;
static IOReturn nvAccelPresentVramCopy(NVAccel *a, IOService *fb, IOSurface *s, void *trace, bool &busy, NVResource *res, uint64_t epoch)
{
    assert(!trace && a->refs > 1 && !a->inactive && fb->refs > 1 && res->refs > 1 && s->refs > 1);
    assert(epoch && epochs[s->id] == epoch && !pending[s->id]);
    ++submits;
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
}
