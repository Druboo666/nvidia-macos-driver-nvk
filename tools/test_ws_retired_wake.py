from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
events = (root / "plugin/NVMTLEventSync.m").read_text()
objects = (root / "plugin/NVMTLObjects.m").read_text()
base = objects.index("@implementation NVMTLCommandBuffer\n")

def body(s, token, start=0):
    first = s.index(token + " {", start)
    return s[first:s.index("\n}", first) + 2]

cleanup = body(objects, "- (void)dealloc", base)
reserve = body(events, "- (void)nvmtlReserveQueue")
release = body(events, "- (void)nvmtlReleaseReservation")
capacity = body(objects, "- (void)nvmtlReleaseCapacity", base)
assert cleanup.index("nvmtlReleaseCapacity") < cleanup.index("nvmtl_idle_submit_allowed") < cleanup.index("nvmtlReleaseReservation")
assert events.count("[cb nvmtlReleaseReservation];") == events.count("[nvmtl_pending_buffers removeObjectIdenticalTo:cb];") == 2
assert "nvmtl_request_wait_notification" in events and "nvmtl_pump_buffers();" in body(events, "static void nvmtl_request_wait_notification(NVMTLSubmissionPart *part)")
fixture = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
@class NVMTLCommandBuffer;
@interface NVMTLQueueReservation : NSObject { @public __weak NVMTLCommandBuffer *buffer; } @end
@implementation NVMTLQueueReservation @end
@interface Queue : NSObject {
    @public NSMutableArray *_reservations;
    dispatch_semaphore_t _capacity;
}
@end
@implementation Queue @end
@interface NVMTLCommandBuffer : NSObject {
    @public Queue *_queue;
    id _reservation, _cbError;
    BOOL _executionDone, _committed, _capacityHeld;
    struct { void *cb; } _c;
}
- (void)nvmtlReserveQueue;
- (void)nvmtlReleaseReservation;
- (void)nvmtlReleaseCapacity;
@end
static BOOL nvmtl_idle_submit_allowed, asynchronous;
static _Atomic unsigned wakes, retired, abandons;
static BOOL nvmtl_async_commit_on(void) { return asynchronous; }
static void nvmtl_ws_configure(void) {}
static void nvmtl_res2_cb_done(__unsafe_unretained NVMTLCommandBuffer *v) {
    assert(v != nil);
    atomic_fetch_add(&retired,1);
}
static void nvmtl_vk_cmd_abandon(void *v) {
    assert(v);
    atomic_fetch_add(&abandons,1);
}
static void nvmtl_pump_buffers(void) { atomic_fetch_add(&wakes,1); }
@implementation NVMTLCommandBuffer
@@RESERVE@@
@@RELEASE@@
@@CAPACITY@@
@@CLEANUP@@
@end
static NVMTLCommandBuffer *make(Queue *q, BOOL enqueued) {
    NVMTLCommandBuffer *b=[NVMTLCommandBuffer new];
    b->_queue=q;
    b->_capacityHeld=YES;
    b->_c.cb=(void *)1;
    if (enqueued) @synchronized ([NVMTLCommandBuffer class]) { [b nvmtlReserveQueue]; }
    return b;
}
static void drain(Queue *q, unsigned n) {
    for (unsigned i=0;i<n;++i) assert(!dispatch_semaphore_wait(q->_capacity,DISPATCH_TIME_NOW));
    assert(dispatch_semaphore_wait(q->_capacity,DISPATCH_TIME_NOW));
}
int main(void) {
    @autoreleasepool {
        Queue *q=[Queue new];
        q->_capacity=dispatch_semaphore_create(0);
        for (unsigned i=0;i<128;++i) {
            unsigned prev=wakes, old=retired, before=abandons;
            nvmtl_idle_submit_allowed=!!(i&1);
            asynchronous=!!(i&2);
            @autoreleasepool {
                NVMTLCommandBuffer *v=make(q,!!(i&4));
                v->_committed=!!(i&8);
                v->_executionDone=!!(i&16);
                v->_cbError=(i&32)?[NSObject new]:nil;
                if(i&64) [v nvmtlReleaseCapacity];
            }
            assert(retired==old+1 && !q->_reservations.count);
            assert(abandons==before+!(i&8));
            assert(wakes==prev+((i&63)!=27));
            drain(q,1);
        }
        nvmtl_idle_submit_allowed=YES;
        asynchronous=YES;
        unsigned before=wakes;
        NVMTLCommandBuffer *blocked;
        @autoreleasepool {
            NVMTLCommandBuffer *predecessor=make(q,YES);
            blocked=make(q,YES);
            blocked->_committed=YES;
            assert(q->_reservations.firstObject==predecessor->_reservation);
        }
        assert(wakes==before+1 && q->_reservations.firstObject==blocked->_reservation);
        blocked->_executionDone=YES;
        [blocked nvmtlReleaseReservation];
        blocked=nil;
        assert(wakes==before+1);
        drain(q,2);
        unsigned old=retired;
        before=wakes;
        const unsigned n=8192;
        dispatch_apply(n,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^(size_t i){
            @autoreleasepool {
                NVMTLCommandBuffer *v=make(q,YES);
                if (i%4) {
                    v->_committed=YES;
                    v->_executionDone=YES;
                    [v nvmtlReleaseCapacity];
                    @synchronized ([NVMTLCommandBuffer class]) { [v nvmtlReleaseReservation]; }
                }
            }
        });
        assert(!q->_reservations.count && retired==old+n && wakes==before+n/4);
        drain(q,n);
        puts("PASS 128 lifetime states, abandoned queue head, 6144 retired and 2048 abandoned buffers, exact capacity and wakeups");
    }
    return 0;
}
'''
fixture = fixture.replace("@@RESERVE@@", reserve).replace("@@RELEASE@@", release)
fixture = fixture.replace("@@CAPACITY@@", capacity).replace("@@CLEANUP@@", cleanup)
with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp) / "retired.m"
    exe = Path(tmp) / "retired"
    src.write_text(fixture)
    flags = ["-O2", "-fobjc-arc", "-Wall", "-Wextra", "-Werror", "-framework", "Foundation"]
    if os.environ.get("RETIRED_SANITIZER"):
        flags.append("-fsanitize=" + os.environ["RETIRED_SANITIZER"])
    subprocess.run(["xcrun", "clang", *flags, str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
