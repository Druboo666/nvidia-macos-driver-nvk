#include <cassert>
#include <cstdio>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include "../kexts/NVRMFB/fb/nvrmfb_vbl_phase.h"
static std::atomic<uint64_t> clockValue{0};
static uint64_t mach_absolute_time() { return clockValue.load(); }

using SInt64 = int64_t;
using UInt32 = uint32_t;
using IOInterruptState = unsigned;
using IOSimpleLock = std::mutex;
using IOReturn = int;
static thread_local bool locked;
static unsigned IOSimpleLockLockDisableInterrupt(IOSimpleLock *l)
{
    assert(!locked);
    l->lock();
    locked=true;
    return 1;
}
static void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *l, unsigned token)
{
    assert(token==1 && locked);
    locked=false;
    l->unlock();
}
static void OSAddAtomic64(SInt64 delta,SInt64 *v) { __atomic_add_fetch(v,delta,__ATOMIC_RELAXED); }
struct OSObject {
    std::atomic<int> refs{1};
    void retain(){++refs;}
    void release(){assert(!locked && refs.fetch_sub(1)>1);}
};
using IOFBInterruptProc = void (*)(OSObject *,void *);
enum { kIOReturnSuccess=0, kIOReturnBadArgument=1, kEnabledInterruptState=1, kDisabledInterruptState=0 };
using UInt64 = uint64_t;
struct FakeCall { bool pending = false; unsigned queued = 0; uint64_t deadline = 0; };
using thread_call_t = FakeCall *;
static bool thread_call_enter_delayed(FakeCall *call, uint64_t deadline)
{
    assert(locked && call);
    bool pending=call->pending;
    call->pending=true;
    call->deadline=deadline;
    if (!pending) call->queued++;
    return pending;
}
static bool thread_call_enter(FakeCall *call) { return thread_call_enter_delayed(call,0); }
static void OSAddAtomic(int delta, int *value) { *value+=delta; }
struct NVRMNVDAFramebuffer {
    struct {IOFBInterruptProc proc;OSObject *target;void *ref;} fVbl={},fConnect={};
    bool fStopping=false, fVblEnabled=true;
    unsigned fHead=0,fVblReg=0;
    unsigned long long fVblCalls=0;
    IOSimpleLock mutex;
    IOSimpleLock *fFlipCacheLock=&mutex;
    void install(IOFBInterruptProc proc, OSObject *target, void *ref, void **interruptRef);
    IOReturn setInterruptState(void *,UInt32);
    IOReturn unregisterInterrupt(void *);
    bool fHwVblArmed=false;
    uint64_t fVblPhasePeriod=0;
    uint64_t fVblReferencePeriod=0;
    NvrmVblPhase fVblPhase;
    bool fHwVblTracePending=false;
    UInt64 fHwVblTraceTick=0,fHwVblTracePendingCount=0;
    FakeCall hw, cursor, timer;
    thread_call_t fHwVblCall=&hw, fCursorCall=&cursor;
    int fCursorOutstanding=0,refs=1;
    void retain() { assert(locked);++refs; }
    void release() { assert(refs>1);--refs; }
    void scheduleCall(thread_call_t, uint64_t, bool=false, UInt64=0, UInt64=0);
    bool queueHwVblLocked(bool);
    void deliverRequestedVbl(bool hardware=false);
    void fire() {
        assert(hw.pending && refs>=2 && !locked);
        hw.pending=false;
        deliverRequestedVbl(true);
        release();
        assert(!locked);
    }
};
#define NVRMFB_VBL_REQUESTS 3
#include "vbl_impl.inc"
#include "vbl_schedule.inc"
void NVRMNVDAFramebuffer::install(IOFBInterruptProc proc, OSObject *target, void *ref, void **interruptRef)
{
#include "vbl_registration.inc"
}
struct Listener {
    NVRMNVDAFramebuffer *device;
    OSObject *target;
    void *handle;
    unsigned calls;
    unsigned action;
};
static void callback(OSObject *target,void *opaque)
{
    Listener *v=static_cast<Listener *>(opaque);
    assert(!locked && v->target==target && target->refs>1);
    v->calls++;
    if(v->action==1)assert(!v->device->setInterruptState(v->handle,kDisabledInterruptState));
    if(v->action==2)assert(!v->device->unregisterInterrupt(v->handle));
}
static void deferred()
{
    assert(gVblQueueMask==0);
    unsigned cases=0;
    for (int mask=-1;mask<=4;mask++) for (int gate=-1;gate<=4;gate++) for (unsigned head=0;head<3;head++) {
        gVblRequestMask=mask;
        gVblQueueMask=gate;
        NVRMNVDAFramebuffer fb;
        fb.fHead=head;
        OSObject target;
        Listener v={&fb,&target,nullptr,0,0};
        fb.install(callback,&target,&v,&v.handle);
        const bool requests=head<2 && mask>=0 && mask<=3 && (mask & (1<<head));
        const bool selected=requests && gate>=0 && gate<=3 && (gate & (1<<head));
        auto after=[&] (unsigned n) {
            assert(!fb.hw.pending && fb.refs==1 && !locked && v.calls==n && target.refs==1);
        };
        fb.scheduleCall(&fb.hw,0);
        fb.scheduleCall(&fb.hw,0);
        assert(fb.hw.queued==1 && fb.refs==2);
        fb.fire();
        unsigned count=1;
        after(count);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        fb.scheduleCall(&fb.hw,0);
        assert(fb.hw.pending==!selected);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        if (fb.hw.pending) { fb.fire();++count; }
        after(count);
        fb.scheduleCall(&fb.hw,0);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.fire();
        count+=!selected;
        after(count);
        fb.scheduleCall(&fb.hw,0);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.scheduleCall(&fb.hw,0);
        fb.fire();
        after(++count);
        fb.scheduleCall(&fb.hw,0);
        assert(!fb.unregisterInterrupt(v.handle));
        fb.install(callback,&target,&v,&v.handle);
        fb.fire();
        count+=!selected;
        after(count);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        fb.scheduleCall(&fb.hw,0,true,137,16);
        assert(fb.fHwVblTracePending && fb.fHwVblTraceTick==137 && fb.fHwVblTracePendingCount==16);
        fb.fire();
        count+=!requests;
        after(count);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.deliverRequestedVbl();
        after(++count);
        fb.scheduleCall(&fb.hw,0);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.fire();
        after(++count);
        fb.scheduleCall(&fb.timer,87);
        fb.scheduleCall(&fb.cursor,11);
        fb.scheduleCall(&fb.cursor,12);
        assert(fb.timer.deadline==87 && fb.cursor.deadline==12 && fb.fCursorOutstanding==1 && fb.refs==3);
        fb.release();fb.release();
        fb.fStopping=true;
        fb.scheduleCall(&fb.hw,0);
        fb.scheduleCall(nullptr,0);
        after(count);
        cases++;
    }
    gVblRequestMask=3;
    for (unsigned head=0;head<2;head++) for (int gate : {0,3}) {
        gVblQueueMask=gate;
        NVRMNVDAFramebuffer fb;
        fb.fHead=head;
        OSObject target;
        Listener v={&fb,&target,nullptr,0,1};
        fb.install(callback,&target,&v,&v.handle);
        const unsigned edges=(head?75:60)*75;
        auto start=gVblRequests[head];
        for (unsigned i=0;i<edges;i++) {
            if (i%1000==0) assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
            fb.scheduleCall(&fb.hw,0);
            if (fb.hw.pending) fb.fire();
        }
        assert(v.calls==(edges+999)/1000);
        assert(fb.hw.queued==(gate?v.calls:edges));
        assert(gVblRequests[head].skipped-start.skipped==(gate?edges-v.calls:0));
        assert(gVblRequests[head].masked-start.masked==edges-v.calls);
        assert(gVblRequests[head].unarmed==start.unarmed);
        assert(target.refs==1 && fb.refs==1 && !locked);
        printf("head=%u gate=%d edges=%u scheduled=%u delivered=%u\n",head,gate,edges,fb.hw.queued,v.calls);
    }
    {
        NVRMNVDAFramebuffer fb;
        OSObject target;
        Listener v={&fb,&target,nullptr,0,0};
        fb.install(callback,&target,&v,&v.handle);
        gVblQueueMask=3;
        auto start=gVblRequests[0];
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        fb.scheduleCall(&fb.hw,0,true,12,3);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.fire();
        assert(v.calls==0 && gVblRequests[0].unarmed==start.unarmed+1);
        fb.scheduleCall(&fb.hw,0);
        fb.fire();
        assert(v.calls==1 && target.refs==1);
        gVblQueueMask=0;
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        fb.scheduleCall(&fb.hw,0);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.fire();
        assert(v.calls==2 && gVblRequests[0].unarmed==start.unarmed+2);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        fb.scheduleCall(&fb.hw,0);
        gVblQueueMask=3;
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        fb.fire();
        assert(v.calls==2 && gVblRequests[0].unarmed==start.unarmed+3);
        fb.scheduleCall(&fb.hw,0);
        fb.fire();
        assert(v.calls==3 && fb.refs==1);
        std::thread state([&]{
            for(unsigned n=0;n<50000;n++)assert(!fb.setInterruptState(v.handle,n&1));
        });
        std::thread irq([&]{
            for(unsigned n=0;n<50000;n++) {
                fb.scheduleCall(&fb.hw,0);
                if (fb.hw.pending) fb.fire();
            }
        });
        state.join();irq.join();
        assert(fb.refs==1 && target.refs==1 && !locked);
        assert(gVblRequests[0].masked-start.masked+v.calls==50005);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        unsigned before=v.calls;
        fb.scheduleCall(&fb.hw,0);
        fb.fire();
        assert(v.calls==before+1 && !fb.hw.pending);
    }
    gVblQueueMask=0;
    printf("PASS %u queue and request combinations, deferred re-arm, pending merge, tracing, timer, teardown\n",cases);
}
static void startup()
{
    using V = NvrmVblPhase;
#if defined(NVRMFB_VBL_PRIMARY_GUARD) && NVRMFB_VBL_PRIMARY_GUARD
    constexpr int expected = 1;
#else
    constexpr int expected = 0;
#endif
    static_assert(V::startupMask(3) == expected && V::startupMask(1) == expected);
    static_assert(!V::startupMask(0) && !V::startupMask(2) && !V::startupMask(-1) && !V::startupMask(5));
    assert(gVblPhaseMask == expected);
    assert(V::mode(gVblPhaseMask, 1) == V::Off);
    assert(V::mode(gVblPhaseMask, 0) == (expected ? V::Guard : V::Off));
    unsigned cases = 0;
    for (unsigned h : {0u, 1u}) for (uint64_t lag : {490593ull, 685479ull, 3939667ull, 4222438ull, 4518713ull})
    for (bool worker : {false, true}) for (bool disable : {false, true}) {
        NVRMNVDAFramebuffer fb;
        OSObject target;
        Listener v = {&fb, &target, nullptr, 0, 0};
        const uint64_t period = h ? 13333333 : 16666666;
        fb.fVblPhasePeriod = period;
        fb.fHead = h;
        gVblPhaseMask = expected;
        const auto before = gVblRequests[h];
        fb.install(callback, &target, &v, &v.handle);
        assert(!fb.setInterruptState(v.handle, kDisabledInterruptState));
        for (unsigned i = 0; i < 12; ++i) {
            clockValue = (1200 + i) * period + (i % 5) * 1349;
            fb.scheduleCall(&fb.hw, 0);
            fb.fire();
        }
        assert(!v.calls && !fb.hw.pending);
        assert(!fb.setInterruptState(v.handle, kEnabledInterruptState));
        const uint64_t due = 1212 * period;
        clockValue = due + (worker ? 0 : lag);
        fb.scheduleCall(&fb.hw, 0);
        clockValue = due + lag;
        if (disable) gVblPhaseMask = 0;
        fb.fire();
        const bool deferred = expected && !h && !disable && lag > period / 32;
        assert(v.calls == unsigned(!deferred));
        assert(gVblRequests[h].phaseChecks - before.phaseChecks == int(expected && !h && !disable));
        assert(gVblRequests[h].phaseLate - before.phaseLate == int(deferred));
        assert(gVblRequests[h].phaseDeferred - before.phaseDeferred == int(deferred));
        clockValue = due + period;
        fb.scheduleCall(&fb.hw, 0);
        fb.fire();
        assert(v.calls == 1u + unsigned(!deferred));
        assert(gVblRequests[h].forwarded - before.forwarded == v.calls);
        assert(!fb.hw.pending && fb.refs == 1 && target.refs == 1 && !locked);
        ++cases;
    }
    gVblPhaseMask = 0;
    printf("PASS %u primary/secondary callback replays at boot policy %d\n", cases, expected);
}

static void sparseDelivery()
{
    using V = NvrmVblPhase;
    constexpr uint64_t observed = 16666666, raster = 16666729;
    constexpr uint64_t start = 1782652963606ull;
    struct Span { unsigned cycles; int64_t phase; };
    constexpr Span samples[] = {
        {1595, 2821931}, {2088, -2487117}, {1264, 4222438}, {6663, 4518713},
        {9644, 685479}, {300, 1200361}, {26415, 81861}, {400, 490593},
        {128, 0}, {45, -3}, {8, 520833}, {8, 520834}, {8, 8333333},
        {9, 8333332}, {16383, 3200000}, {16384, 3200000}, {64, -4585477}
    };
    static_assert(start + 1595 * observed + 2821931 == 1809239117807ull);
    unsigned cases = 0, extra = 0;
    for (unsigned head : {0u, 1u}) for (int mask : {0, 1, 3, 4, 12})
    for (bool calibrated : {false, true}) for (const auto &z : samples) {
        NVRMNVDAFramebuffer fb;
        OSObject target;
        Listener v = {&fb, &target, nullptr, 0, 0};
        gVblPhaseMask = mask;
        gVblRequestMask = 3;
        gVblQueueMask = 0;
        fb.fHead = head;
        fb.fVblPhasePeriod = raster;
        fb.fVblReferencePeriod = calibrated ? observed : 0;
        fb.install(callback, &target, &v, &v.handle);
        auto tick = [&](uint64_t t, bool armed) {
            clockValue = t;
            if (armed) assert(!fb.setInterruptState(v.handle, kEnabledInterruptState));
            fb.scheduleCall(&fb.hw, 0);
            fb.fire();
        };
        assert(!fb.setInterruptState(v.handle, kDisabledInterruptState));
        for (unsigned n = 12; n > 0; --n) tick(start - n * observed, false);
        tick(start, true);
        assert(v.calls == 1);
        assert(!fb.setInterruptState(v.handle, kDisabledInterruptState));
        const auto before = gVblRequests[head];
        for (unsigned n = 1; n <= z.cycles; ++n) {
            const int64_t offset = n + 7 >= z.cycles ? z.phase : 0;
            tick(start + n * observed + offset, n == z.cycles);
        }
        const auto policy = V::mode(mask, head);
        const bool compare = !head && calibrated && policy != V::Off && z.cycles < 16384;
        const bool late = compare && z.phase > int64_t(observed / 32) && z.phase < int64_t(observed / 2);
        const bool held = late && policy == V::Guard;
        assert(gVblRequests[head].referenceReady - before.referenceReady == int(!head && calibrated && policy != V::Off));
        assert(gVblRequests[head].referenceChecks - before.referenceChecks == int(compare));
        assert(gVblRequests[head].referenceExtra - before.referenceExtra == int(late));
        assert(gVblRequests[head].phaseLate - before.phaseLate == int(late));
        assert(gVblRequests[head].phaseDeferred - before.phaseDeferred == int(held));
        assert(v.calls == 2u - unsigned(held));
        tick(start + (z.cycles + 1) * observed + z.phase, false);
        assert(v.calls == 3u - unsigned(held));
        assert(fb.refs == 1 && target.refs == 1 && !fb.hw.pending && !locked);
        extra += late;
        ++cases;
    }
    for (unsigned scenario = 0; scenario < 13; ++scenario) {
        V f;
        auto edge = [&](uint64_t stamp, uint64_t ref = 16666666) { f.edge(V::Guard, raster, stamp, false, ref); };
        for (unsigned i = 0; i <= 8; ++i) edge(start - (8 - i) * observed);
        assert(f.delivery(V::Guard, raster, start, true, observed) == V::Timely);
        if (scenario == 0) f.reset();
        if (scenario == 1) f.edge(V::Off, raster, start + observed, false, observed);
        if (scenario == 2) f.edge(V::Guard, raster, start + observed, true, observed);
        if (scenario == 3) f.edge(V::Observe, raster, start + observed, false, observed);
        if (scenario == 4) f.edge(V::Guard, 0, start + observed, false, observed);
        if (scenario == 5) edge(start + observed, 0);
        if (scenario == 6) edge(start + observed, observed + 1);
        if (scenario == 7) edge(start);
        if (scenario == 8) edge(start + 3 * observed);
        if (scenario == 9) f.delivery(V::Guard, raster, start + observed, false, observed);
        if (scenario == 10) f.edge(V::Guard, raster + 1, start + observed, false, observed);
        if (scenario == 11) f.delivery(V::Guard, raster, start + observed, true, observed);
        if (scenario == 12) edge(start + observed, 1);
        for (unsigned n = scenario == 8 ? 4u : 2u; n < 12; ++n) edge(start + n * observed);
        const uint64_t t = start + 20 * observed + 2821931;
        for (unsigned i = 8; i > 0; --i) edge(t - i * observed);
        edge(t);
        assert(f.delivery(V::Guard, raster, t, true, observed) == V::Timely);
        assert(f.reference == V::None);
    }
    for (unsigned noisy = 0; noisy < 3; ++noisy) {
        V f;
        const uint64_t stop = start + 1595 * observed + 2821931;
        for (unsigned i = 0; i <= 8; ++i) f.edge(V::Guard, raster, start - (8 - i) * observed, false, observed);
        assert(f.delivery(V::Guard, raster, start, true, observed) == V::Timely);
        for (unsigned i = 1; i < 1595; ++i) {
            uint64_t noise = (noisy && i == 1592) ? 900000 : 0;
            if (noisy == 2 && i == 1593) noise = 2550000;
            f.edge(V::Guard, raster, start + i * observed + noise, false, observed);
        }
        f.edge(V::Guard, raster, stop, false, observed);
        assert(f.delivery(V::Guard, raster, stop, true, observed) == V::Defer);
        assert(f.reference == (noisy ? V::Extra : V::Compared));
        f.edge(V::Guard, raster, stop + observed, false, observed);
        assert(f.delivery(V::Guard, raster, stop + observed, true, observed) == V::Pass);
    }
    gVblPhaseMask = 0;
    printf("PASS %u sparse delivery cases, %u extra late classifications, 13 discontinuities and 3 edge histories\n", cases, extra);
}

static void phaseGuard()
{
    using V = NvrmVblPhase;
    assert(gVblPhaseMask==0);
    for (int m=-1;m<=16;++m) for (unsigned h=0;h<=3;++h) {
        const int value=m>=0 && m<=15 && h<2 ? ((m>>h)&5) : 0;
        assert(V::mode(m,h)==(value==1?V::Guard:value==4?V::Observe:V::Off));
    }
    unsigned runs=0;
    for (uint64_t period : {16666666ull,13333333ull,6944444ull,4166666ull}) {
        for (unsigned h=0;h<2;++h) for (unsigned mask : {0u,1u,2u,3u,4u,5u,6u,8u,9u,12u,16u})
        for (unsigned q : {0u,3u}) for (unsigned cause=0;cause<13;++cause) {
            NVRMNVDAFramebuffer fb;
            OSObject target;
            Listener v={&fb,&target,nullptr,0,0};
            fb.fHead=h;
            fb.fVblPhasePeriod=period;
            gVblPhaseMask=mask;
            gVblRequestMask=3;
            gVblQueueMask=q;
            const V::Mode policy=V::mode(mask,h);
            fb.install(callback,&target,&v,&v.handle);
            auto before=gVblRequests[h];
            assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
            const uint64_t origin=period*1024;
            for (unsigned i=0;i<9;++i) {
                uint64_t noise=(i%4)*1511;
                if (cause==6 && (i==5 || i==7)) noise+=period/8;
                clockValue=origin+i*period+noise;
                fb.scheduleCall(&fb.hw,0);
                if (fb.hw.pending) fb.fire();
            }
            assert(!v.calls);
            if (cause==8) fb.install(callback,&target,&v,&v.handle);
            assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
            uint64_t lateness=period*3/16;
            if (cause==1) lateness=period/32;
            if (cause==2 && period==16666666) lateness=4222438;
            if (cause==3) lateness=period*3;
            if (cause==4) lateness=0;
            if (cause==9) lateness=period/2;
            if (cause==10) lateness=period;
            const uint64_t due=origin+9*period;
            clockValue=due+(cause==4?0:lateness);
            fb.scheduleCall(&fb.hw,0,cause==5,clockValue,1);
            if (cause==4)clockValue=due+period/8;
            if (cause==7)fb.fVblPhasePeriod=0;
            if (cause==10){
                clockValue=due+period;
                fb.scheduleCall(&fb.hw,0);
            }
            if (cause==11)gVblPhaseMask=0;
            if (cause==12)fb.deliverRequestedVbl();
            fb.fire();
            bool outlier=cause==0||cause==2||cause==4;
            const bool held=policy==V::Guard&&outlier;
            assert(v.calls==(cause==12?2u:held?0u:1u));
            assert(gVblRequests[h].phaseDeferred-before.phaseDeferred==static_cast<int>(held));
            assert(gVblRequests[h].phaseLate-before.phaseLate==static_cast<int>(outlier && policy!=V::Off));
            unsigned sent=v.calls;
            for (unsigned n=1;n<=22;++n) {
                clockValue=due+(n+4)*period;
                fb.scheduleCall(&fb.hw,0);
                clockValue+=period/8;
                fb.fire();
                assert(v.calls==sent+n);
            }
            assert(gVblRequests[h].forwarded-before.forwarded==v.calls);
            assert(fb.refs==1 && target.refs==1 && !locked);
            ++runs;
        }
    }
    for (bool cancel : {false,true}) {
        const uint64_t interval=16666666;
        NVRMNVDAFramebuffer fb;
        fb.fVblPhasePeriod=interval;
        OSObject target;
        Listener v={&fb,&target,nullptr,0,0};
        gVblPhaseMask=1;
        gVblRequestMask=3;
        gVblQueueMask=0;
        fb.install(callback,&target,&v,&v.handle);
        assert(!fb.setInterruptState(v.handle,kDisabledInterruptState));
        for (unsigned j=0;j<16;++j) {
            if (j==15)assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
            clockValue=(100+j)*interval;
            fb.scheduleCall(&fb.hw,0);
            if (j==15)clockValue+=4222438;
            fb.fire();
        }
        assert(!v.calls);
        if(cancel)assert(!fb.unregisterInterrupt(v.handle));
        clockValue=116*interval;
        fb.scheduleCall(&fb.hw,0);
        clockValue+=4222438;
        fb.fire();
        assert(v.calls==(cancel?0u:1u));
        assert(!fb.hw.pending && fb.refs==1 && target.refs==1);
    }
    gVblPhaseMask=0;
    gVblRequestMask=3;
    gVblQueueMask=0;
    printf("PASS %u isolated VBL cases, next edge, cancellation and live streams\n",runs);
}

int main()
{
    assert(gVblReferenceSource == 0);
    startup();
    deferred();
    phaseGuard();
    sparseDelivery();
    OSObject target;
    for(int mask=0;mask<=4;++mask)for(unsigned head=0;head<=2;++head) {
        gVblRequestMask=mask;
        NVRMNVDAFramebuffer fb;
        fb.fHead=head;
        Listener v={&fb,&target,nullptr,0,0};
        fb.deliverRequestedVbl();
        fb.install(callback,&target,&v,&v.handle);
        assert(v.handle==&fb.fVbl);
        fb.deliverRequestedVbl();
        assert(v.calls==1 && target.refs==1);
        assert(!fb.setInterruptState(&fb.fConnect,kDisabledInterruptState));
        assert(fb.setInterruptState(v.handle,42)==kIOReturnBadArgument);
        fb.deliverRequestedVbl();
        assert(v.calls==2);
        const bool enabled=head<2 && mask<4 && (mask & (1<<head));
        v.action=1;
        unsigned total=0;
        for(unsigned round=0;round<4;++round) {
            assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
            unsigned count=head==0?300:375;
            for(unsigned j=0;j<count;++j)fb.deliverRequestedVbl();
            total+=enabled?1:count;
        }
        assert(v.calls==total+2 && target.refs==1);
        assert(!fb.setInterruptState(v.handle,kEnabledInterruptState));
        v.action=2;
        fb.deliverRequestedVbl();
        fb.deliverRequestedVbl();
        assert(v.calls==total+3 && !fb.fVbl.proc && target.refs==1);
        v.action=0;
        fb.install(callback,&target,&v,&v.handle);
        fb.deliverRequestedVbl();
        assert(v.calls==total+4);
        fb.fStopping=true;
        fb.deliverRequestedVbl();
        assert(v.calls==total+4);
        assert(!fb.unregisterInterrupt(v.handle));
    }
    gVblRequestMask=3;
    NVRMNVDAFramebuffer fb;
    Listener listener={&fb,&target,nullptr,0,0};
    fb.install(callback,&target,&listener,&listener.handle);
    auto initial=gVblRequests[0];
    std::thread request([&] {
        for (unsigned i=0;i<100000;++i)assert(!fb.setInterruptState(listener.handle,i&1));
    });
    std::thread deliver([&] {
        for(unsigned i=0;i<100000;++i)fb.deliverRequestedVbl();
    });
    request.join();deliver.join();
    assert(target.refs==1);
    assert(gVblRequests[0].enables-initial.enables==50000);
    assert(gVblRequests[0].disables-initial.disables==50000);
    assert(gVblRequests[0].forwarded-initial.forwarded==listener.calls);
    assert(gVblRequests[0].masked-initial.masked+listener.calls==100000);
    puts("PASS VBL masks, two display periods, independent heads, connection isolation, reentrant state changes, unregister, replacement and concurrent delivery");
}
