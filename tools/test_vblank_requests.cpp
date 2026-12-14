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
    void deliverRequestedVbl();
};
#define NVRMFB_VBL_REQUESTS 3
#include "vbl_impl.inc"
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
int main()
{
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
