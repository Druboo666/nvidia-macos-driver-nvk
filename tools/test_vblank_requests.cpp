#include <cassert>
#include <cstdio>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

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
int main()
{
    deferred();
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
