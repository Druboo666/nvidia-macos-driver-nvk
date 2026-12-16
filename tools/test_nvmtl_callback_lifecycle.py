#!/usr/bin/env python3
"""Exercise production command-buffer callback ordering and wait completion without a GPU."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
events = (root / "plugin/NVMTLEventSync.m").read_text()
dispatch = events[events.index("- (void)nvmtlDispatchHandlers") : events.index("- (void)nvmtlCollectDeviceTiming", events.index("- (void)nvmtlDispatchHandlers"))]
finish_callbacks = events[events.index("- (void)nvmtlFinishCallbacks") : events.index("static unsigned nvmtl_gsub_cap", events.index("- (void)nvmtlFinishCallbacks"))]
objects = (root / "plugin/NVMTLObjects.m").read_text()
add_handlers = objects[objects.index("- (void)addCompletedHandler:") : objects.index("- (void)enqueue", objects.index("- (void)addCompletedHandler:"))]
waits = objects[objects.index("- (void)waitUntilCompleted") : objects.index("- (MTLCommandBufferStatus)status", objects.index("- (void)waitUntilCompleted"))]
gate = events[events.index("static atomic_int nvmtl_ahead_state;"):events.index("static BOOL nvmtl_ahead_drain(")]
waits = "#include <stdatomic.h>\n" + gate + waits

submit_start = objects.index("- (BOOL)commitAndWaitUntilSubmitted {")
submit = objects[submit_start:objects.index("\n- (void)commit {", submit_start)]
gate_start = events.index("static char nvmtl_completion_key;")
gate = events[gate_start:events.index("static BOOL nvmtl_ws_is_windowserver(", gate_start)]
target_start = objects.index("- (id)completionQueue {")
target = objects[target_start:objects.index("\n}", objects.index("- (void)setCompletionQueue:", target_start)) + 2]
fixture = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <dispatch/dispatch.h>
#include <stdatomic.h>
#include <unistd.h>
#import <mach/mach_time.h>
static _Thread_local const void *nvmtl_waiting_submit;
static _Thread_local dispatch_block_t __strong *nvmtl_ordered_wait;
static BOOL trace, waitCompletion, raiseOnCommit, failAllocation;
static unsigned joined;
static BOOL nvmtl_idle_submit_allowed = YES;
static BOOL nvmtl_ordered_wait_allowed = YES;
typedef struct {
    dispatch_queue_t order;
    dispatch_block_t batch;
    dispatch_block_t releaseOrder;
    BOOL paired;
} nvmtl_inline_scope;
static _Thread_local nvmtl_inline_scope *nvmtl_inline_callbacks;
static BOOL nvmtl_inline_allowed;
enum { NVMTL_WS_WAIT_DEFAULT = 0, MTLCommandBufferStatusError = 5 };
static void nvmtl_ws_configure(void) {}
static int nvmtl_ws_wait_policy(void) { return NVMTL_WS_WAIT_DEFAULT; }
static BOOL nvmtl_ws_waits_for_gpu_completion(void) { return waitCompletion; }
static BOOL nvmtl_compositor_wait_trace_enabled(void) { return trace; }
static long checkedWait(dispatch_block_t task, dispatch_time_t deadline) {
    assert(!nvmtl_waiting_submit && !nvmtl_ordered_wait && task && deadline == DISPATCH_TIME_FOREVER);
    ++joined;
    long rc = dispatch_block_wait(task, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
    assert(!rc);
    return rc;
}
static dispatch_block_t checkedCreate(dispatch_block_flags_t flags, dispatch_block_t body) {
    if (failAllocation) return nil;
    return dispatch_block_create(flags,body);
}
#define dispatch_block_wait(...) checkedWait(__VA_ARGS__)
#define dispatch_block_create(...) checkedCreate(__VA_ARGS__)
#define nvmtl_compositor_wait_trace_cpu(...) ((void)0)
#define os_log_with_type(...) ((void)0)
static int nvmtl_cbt_on(void) { return 0; }
static uint64_t nvmtl_cbt_now(void) { return 0; }
#define nvmtl_cbt_line(...) ((void)0)
#define NVMTL_WS_SPAN(start, finish) ((void)0)

typedef long MTLCommandBufferStatus;
enum { MTLCommandBufferStatusNotEnqueued = 0, MTLCommandBufferStatusScheduled = 2,
       MTLCommandBufferStatusCompleted = 4 };
typedef void (^MTLCommandBufferHandler)(id);

@interface NVMTLCommandQueue : NSObject { @public id _completionQueue; dispatch_queue_t _callbackOrderQueue; unsigned _callbackBatches, _callbackTarget; NSMutableArray *_pendingCallbacks; } @end
''' + gate + r'''
@implementation NVMTLCommandQueue
''' + target + r'''
@end
@interface NVMTLCommandBuffer : NSObject {
@public NVMTLCommandQueue *_queue; NSCondition *_completionCondition; dispatch_group_t _callbackGroup, _scheduledGroup;
    NSMutableArray *_handlers, *_scheduledHandlers; BOOL _wasScheduled, _executionDone, _completionReady, _scheduleAfterPublish; MTLCommandBufferStatus _cbstatus;
    unsigned _nHandlers, _nWait;
    NVMTLCommandBuffer *_nested;
    uint64_t _cbtSeq, _cbtCreate, _cbtCommit;
    double _legacyKernelStart, _gpuStart, _gpuEnd;
    BOOL _gpuTimingSeen; struct { uint64_t host_after_ns; } _gpuTiming;
    unsigned _cbtND; char _cbtK[16];
}
@end
@implementation NVMTLCommandBuffer
'''

commit = r'''
- (MTLCommandBufferStatus)status { return _cbstatus; }
- (void)commit {
    if (raiseOnCommit) @throw [NSException exceptionWithName:@"test" reason:nil userInfo:nil];
    if (_nested) assert([_nested commitAndWaitUntilSubmitted]);
    [self nvmtlMarkScheduled];
    [self nvmtlFinishCallbacks];
}
'''
checks = r'''
@end
static NVMTLCommandBuffer *makeBuffer(NVMTLCommandQueue *q) {
    NVMTLCommandBuffer *cb=[NVMTLCommandBuffer new];
    cb->_queue=q;
    cb->_completionCondition=[NSCondition new];
    cb->_callbackGroup=dispatch_group_create();
    cb->_scheduledGroup=dispatch_group_create();
    return cb;
}
static void waitFor( dispatch_semaphore_t sem) { assert(dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0); }
int main(void) { @autoreleasepool {
    NVMTLCommandQueue *queue = [NVMTLCommandQueue new];
    queue->_completionQueue = dispatch_queue_create("nvmtl.test.callbacks", DISPATCH_QUEUE_SERIAL);
    NVMTLCommandBuffer *cb = [NVMTLCommandBuffer new]; cb->_queue = queue;
    cb->_completionCondition = [NSCondition new]; cb->_callbackGroup = dispatch_group_create(); cb->_scheduledGroup = dispatch_group_create();
    dispatch_semaphore_t scheduled = dispatch_semaphore_create(0), completed = dispatch_semaphore_create(0);
    NSMutableArray *order = [NSMutableArray new];
    [cb addScheduledHandler:^(id done) { (void)done; [order addObject:@"scheduled"]; dispatch_semaphore_signal(scheduled); }];
    [cb addCompletedHandler:^(id done) { (void)done; [order addObject:@"completed"]; dispatch_semaphore_signal(completed); }];

    [cb nvmtlMarkScheduled];
    waitFor(scheduled);
    assert(order.count == 1 && [order[0] isEqual:@"scheduled"]);
    [cb nvmtlFinishCallbacks];
    [cb waitUntilCompleted]; // must include the callback dispatch, not only the status transition
    waitFor(completed);
    assert(order.count == 2 && [order[1] isEqual:@"completed"]);

    // A second buffer on the same queue cannot overtake the first buffer's callback batch.
    NVMTLCommandBuffer *first = [NVMTLCommandBuffer new], *second = [NVMTLCommandBuffer new];
    first->_queue = second->_queue = queue;
    for (NVMTLCommandBuffer *b in @[first, second]) {
        b->_completionCondition = [NSCondition new]; b->_callbackGroup = dispatch_group_create(); b->_scheduledGroup = dispatch_group_create();
    }
    NSMutableArray *serialOrder = [NSMutableArray new]; dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [first addCompletedHandler:^(id b) { (void)b; [serialOrder addObject:@"first"]; }];
    [second addCompletedHandler:^(id b) { (void)b; [serialOrder addObject:@"second"]; dispatch_semaphore_signal(done); }];
    [first nvmtlMarkScheduled]; [first nvmtlFinishCallbacks];
    [second nvmtlMarkScheduled]; [second nvmtlFinishCallbacks];
    [second waitUntilCompleted]; waitFor(done);
    assert(serialOrder.count == 2 && [serialOrder[0] isEqual:@"first"] && [serialOrder[1] isEqual:@"second"]);
    dispatch_queue_t observer = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    static char key;
    dispatch_queue_set_specific(queue->_completionQueue, &key, &key, NULL);
    for (unsigned i=0; i<160; ++i) @autoreleasepool {
        NVMTLCommandBuffer *unit=makeBuffer(queue);
        nvmtl_ordered_wait_allowed=(i%7)!=1;
        waitCompletion=(i%7)==2;
        failAllocation=(i%7)==3;
        trace=(i%2)==1;
        const BOOL callbacks=(i%7)!=4;
        const BOOL nested=(i%7)==5;
        __block _Atomic unsigned state=0;
        if (nested) {
            unit->_nested=makeBuffer(queue);
            [unit->_nested addScheduledHandler:^(id unused) {
                assert(dispatch_get_specific(&key)==&key);
                assert(atomic_fetch_add(&state,1)==0);
            }];
        }
        unsigned count=callbacks ? i%5+1 : 0;
        for (unsigned j=0;j<count;j++) {
            [unit addScheduledHandler:^(id buffer) {
                assert(dispatch_get_specific(&key)==&key);
                assert(atomic_fetch_add(&state,1)==j+nested);
                if ((i&15)==0) usleep(30);
            }];
        }
        [unit addCompletedHandler:^(id buffer) {
            assert(dispatch_get_specific(&key)==&key);
            assert(atomic_fetch_add(&state,1)==count+nested);
        }];
        dispatch_group_t observers=dispatch_group_create();
        for (unsigned j=0;j<3;++j) {
            dispatch_group_async(observers,observer,^{
                [unit waitUntilScheduled];
                assert(atomic_load(&state)>=count+nested);
                [unit waitUntilCompleted];
                assert(atomic_load(&state)==count+nested+1);
            });
        }
        unsigned before=joined;
        assert([unit commitAndWaitUntilSubmitted]);
        assert(atomic_load(&state)>=count+nested);
        assert(!nvmtl_waiting_submit && !nvmtl_ordered_wait);
        assert(joined==before+(callbacks && nvmtl_ordered_wait_allowed && !waitCompletion && !failAllocation));
        assert(!dispatch_group_wait(observers,dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC)));
        assert(atomic_load(&state)==count+nested+1);
    }
    dispatch_sync(queue->_callbackOrderQueue,^{});
    nvmtl_inline_allowed=YES;
    nvmtl_ordered_wait_allowed=NO;
    waitCompletion=NO; failAllocation=NO; trace=YES;
    NVMTLCommandQueue *empty=[NVMTLCommandQueue new];
    NVMTLCommandBuffer *inlineBuffer=makeBuffer(empty);
    __block unsigned stage=0;
    [inlineBuffer addScheduledHandler:^(id cb) {
        assert(!nvmtl_inline_callbacks && stage==0);
        stage=1;
    }];
    [inlineBuffer addCompletedHandler:^(id cb) {
        assert(stage==1);
        stage=2;
    }];
    nvmtl_inline_scope scope={};
    nvmtl_waiting_submit=(__bridge const void *)inlineBuffer;
    nvmtl_inline_callbacks=&scope;
    [inlineBuffer nvmtlMarkScheduled];
    nvmtl_inline_callbacks=NULL;
    nvmtl_waiting_submit=NULL;
    assert(scope.order==empty->_callbackOrderQueue && scope.batch && stage==0);
    dispatch_block_t run=scope.batch;
    dispatch_sync(scope.order,^{
        [inlineBuffer nvmtlFinishCallbacks];
        run();
    });
    [inlineBuffer waitUntilCompleted];
    dispatch_sync(empty->_callbackOrderQueue,^{});
    assert(stage==2 && empty->_callbackBatches==0);
    dispatch_semaphore_t hold=dispatch_semaphore_create(0);
    NVMTLCommandBuffer *busy=makeBuffer(empty);
    [busy addCompletedHandler:^(id cb) { waitFor(hold); }];
    [busy nvmtlFinishCallbacks];
    for (NVMTLCommandQueue *candidate in @[empty,queue]) {
        NVMTLCommandBuffer *fallback=makeBuffer(candidate);
        [fallback addScheduledHandler:^(id cb) { (void)cb; }];
        nvmtl_inline_scope refused={};
        nvmtl_waiting_submit=(__bridge const void *)fallback;
        nvmtl_inline_callbacks=&refused;
        [fallback nvmtlMarkScheduled];
        nvmtl_inline_callbacks=NULL;
        nvmtl_waiting_submit=NULL;
        assert(!refused.order && !refused.batch);
        if (candidate==empty) dispatch_semaphore_signal(hold);
        [fallback waitUntilScheduled];
        dispatch_sync(candidate->_callbackOrderQueue,^{});
        assert(!candidate->_callbackBatches);
    }
    assert(nvmtl_callback_target(dispatch_get_main_queue())==NVMTL_CALLBACK_MAIN);
    assert(!nvmtl_callback_can_enter(NVMTL_CALLBACK_MAIN));
    assert(!nvmtl_callback_can_enter(NVMTL_CALLBACK_UNKNOWN));
    assert(nvmtl_callback_target(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0))==NVMTL_CALLBACK_GLOBAL);
    assert(nvmtl_callback_can_enter(NVMTL_CALLBACK_GLOBAL));
    NVMTLCommandQueue *client=[NVMTLCommandQueue new];
    dispatch_queue_t chosen=dispatch_queue_create("test.client",DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t child=dispatch_queue_create_with_target("test.child",DISPATCH_QUEUE_SERIAL,chosen);
    [client setCompletionQueue:chosen];
    assert([client completionQueue]==chosen && client->_callbackTarget==NVMTL_CALLBACK_PRIVATE);
    assert(nvmtl_callback_can_enter(client->_callbackTarget));
    dispatch_sync(chosen,^{ assert(!nvmtl_callback_can_enter(client->_callbackTarget)); });
    dispatch_sync(child,^{ assert(!nvmtl_callback_can_enter(client->_callbackTarget)); });
    dispatch_queue_set_specific(chosen,&key,&key,NULL);
    NVMTLCommandBuffer *operations=makeBuffer(client);
    __block unsigned delivered=0;
    [operations addScheduledHandler:^(id cb) {
        assert(dispatch_get_specific(&key)==&key);
        assert(!nvmtl_callback_can_enter(client->_callbackTarget));
        assert(!delivered++);
    }];
    nvmtl_inline_scope clientBatch={};
    nvmtl_waiting_submit=(__bridge const void *)operations;
    nvmtl_inline_callbacks=&clientBatch;
    [operations nvmtlMarkScheduled];
    nvmtl_inline_callbacks=NULL;
    nvmtl_waiting_submit=NULL;
    assert(clientBatch.batch && clientBatch.order && !delivered);
    dispatch_sync(clientBatch.order,clientBatch.batch);
    [operations waitUntilScheduled];
    assert(delivered==1 && !client->_callbackBatches);
    NVMTLCommandBuffer *reentrant=makeBuffer(client);
    [reentrant addScheduledHandler:^(id cb) {
        assert(dispatch_get_specific(&key)==&key);
        assert(delivered++==1);
    }];
    dispatch_sync(child,^{
        nvmtl_inline_scope inside={.paired=YES};
        nvmtl_waiting_submit=(__bridge const void *)reentrant;
        nvmtl_inline_callbacks=&inside;
        [reentrant nvmtlMarkScheduled];
        nvmtl_inline_callbacks=NULL;
        nvmtl_waiting_submit=NULL;
        assert(!inside.batch && !inside.order);
    });
    [reentrant waitUntilScheduled];
    dispatch_sync(client->_callbackOrderQueue,^{});
    assert(delivered==2 && !client->_callbackBatches);
    for (unsigned i=0; i<256; ++i) @autoreleasepool {
        __block unsigned turn=0;
        NVMTLCommandBuffer *first=makeBuffer(client);
        NVMTLCommandBuffer *later=makeBuffer(client);
        NVMTLCommandBuffer *newest=makeBuffer(client);
        [first addScheduledHandler:^(id cb){
            assert(dispatch_get_specific(&key)==&key && !client->_pendingCallbacks && turn++==0);
        }];
        [later addCompletedHandler:^(id cb){
            assert(dispatch_get_specific(&key)==&key && turn++==1);
        }];
        [newest addCompletedHandler:^(id cb){
            assert(dispatch_get_specific(&key)==&key && turn++==2);
        }];
        nvmtl_inline_scope handoff={.paired=YES};
        nvmtl_waiting_submit=(__bridge const void *)first;
        nvmtl_inline_callbacks=&handoff;
        [first nvmtlMarkScheduled];
        nvmtl_inline_callbacks=NULL;
        nvmtl_waiting_submit=NULL;
        assert(handoff.order && handoff.batch && handoff.releaseOrder && !turn);
        dispatch_sync(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            [later nvmtlFinishCallbacks];
            [newest nvmtlFinishCallbacks];
        });
        assert(!turn && client->_pendingCallbacks.count==2 && client->_callbackBatches==3);
        dispatch_sync(handoff.order,^{
            handoff.releaseOrder();
            assert(!client->_pendingCallbacks && !turn);
            handoff.batch();
        });
        [first waitUntilScheduled];
        [later waitUntilCompleted];
        [newest waitUntilCompleted];
        dispatch_sync(handoff.order,^{});
        assert(turn==3 && !client->_callbackBatches && !client->_pendingCallbacks);
    }
    for (unsigned i=0; i<1024; ++i) @autoreleasepool {
        __block _Atomic unsigned count=0;
        NVMTLCommandBuffer *first=makeBuffer(client);
        NVMTLCommandBuffer *peer=makeBuffer(client);
        [first addScheduledHandler:^(id cb) {
            assert(dispatch_get_specific(&key)==&key && !client->_pendingCallbacks);
            assert(atomic_fetch_add(&count,1)==0);
        }];
        [peer addCompletedHandler:^(id cb) {
            assert(dispatch_get_specific(&key)==&key);
            assert(atomic_fetch_add(&count,1)==1);
        }];
        nvmtl_inline_scope handoff={.paired=YES};
        nvmtl_waiting_submit=(__bridge const void *)first;
        nvmtl_inline_callbacks=&handoff;
        [first nvmtlMarkScheduled];
        nvmtl_inline_callbacks=NULL;
        nvmtl_waiting_submit=NULL;
        assert(handoff.order && handoff.batch && handoff.releaseOrder);
        dispatch_semaphore_t ready=dispatch_semaphore_create(0);
        dispatch_semaphore_t finished=dispatch_semaphore_create(0);
        dispatch_async(observer,^{
            dispatch_semaphore_signal(ready);
            [peer nvmtlFinishCallbacks];
            dispatch_semaphore_signal(finished);
        });
        if(i&1)waitFor(ready);
        dispatch_sync(handoff.order,^{
            handoff.releaseOrder();
            handoff.batch();
        });
        waitFor(finished);
        [first waitUntilScheduled];
        [peer waitUntilCompleted];
        dispatch_sync(handoff.order,^{});
        assert(atomic_load(&count)==2 && !client->_callbackBatches && !client->_pendingCallbacks);
    }
    puts("PASS 1024 concurrent handoffs and 256 deferred sequences on private targets");

    [client setCompletionQueue:nil];
    assert(![client completionQueue] && client->_callbackTarget==NVMTL_CALLBACK_UNKNOWN);
    puts("PASS custom completion queue, target chain, busy and reentrant fallback");
    raiseOnCommit=YES;
    @try { [makeBuffer(queue) commitAndWaitUntilSubmitted]; assert(0); }
    @catch (NSException *error) { assert([error.name isEqualToString:@"test"]); }
    assert(!nvmtl_waiting_submit && !nvmtl_ordered_wait);
    printf("PASS ordered wait joins=%u, concurrent observers, nesting, failure and cleanup\n",joined);
    puts("PASS: scheduled/completed waits include callback delivery; queue callback batches preserve submission order");
} }
'''

with tempfile.TemporaryDirectory() as directory:
    test = pathlib.Path(directory) / "test.m"
    exe = pathlib.Path(directory) / "test"
    test.write_text(fixture + dispatch + finish_callbacks + add_handlers + waits + submit + commit + checks)
    for flags in (["-O0"], ["-O2"], ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-O1", "-fsanitize=thread"]):
        subprocess.run(["clang", "-fobjc-arc", "-Werror", *flags, "-framework", "Foundation", str(test), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=30)
