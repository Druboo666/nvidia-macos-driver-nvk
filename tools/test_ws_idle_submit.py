#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
events = (root / 'plugin/NVMTLEventSync.m').read_text()
start = events.index('- (void)nvmtlSubmitWithEvents {')
selector = events[events.index('static BOOL nvmtl_ws_select_submit_option('):events.index('static BOOL nvmtl_ws_followup_enabled(')]
ready = events[events.index('static BOOL nvmtl_ws_known_buffer('):events.index('- (BOOL)nvmtlAdvancePart {')]
method = ready + events[start:events.index('\n}\n', start)+3]
pump = events[events.index('static void nvmtl_pump_buffers(void) {'):]
assert pump.index('|| nvmtl_idle_submitting) return;') < pump.index('nvmtl_pumping = YES;')
assert 'if (nvmtl_pumping && !nvmtl_idle_submitting) nvmtl_gsub_ahead_pass();' in events
assert pump.index('if (nvmtl_idle_submitting) { nvmtl_pumping = NO; return; }') < pump.index('nvmtl_gsub_ahead_pass();')
source = r'''
#import <Foundation/Foundation.h>
#import <mach/mach_time.h>
#include <stdatomic.h>
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#define nvlog(...) ((void)0)
static unsigned logged;
static void acceptLog(const char *format, ...) { if (strstr(format, "event=ws_idle_submit ")) ++logged; }
static uint64_t nvmtl_global_trace_id(id cb) { return (uint64_t)(uintptr_t)(__bridge const void *)cb; }
#define os_log_with_type(channel,level,...) acceptLog(__VA_ARGS__)
enum { MTLCommandBufferStatusCommitted = 2, MTLStorageModeManaged = 1, MTLStorageModeShared = 0 };
typedef struct {
    dispatch_queue_t order;
    dispatch_block_t batch;
    dispatch_block_t releaseOrder;
    BOOL paired;
} nvmtl_inline_scope;
static _Thread_local nvmtl_inline_scope *nvmtl_inline_callbacks;
static BOOL nvmtl_inline_allowed;
static BOOL nvmtl_idle_submitting, nvmtl_pumping, nvmtl_ready_submit_allowed;
static BOOL commitAhead;
static uint64_t fakeTime = 10000000;
static unsigned followupCount;
static BOOL nvmtl_ws_followup_enabled(void) { return YES; }
static uint64_t nvmtl_ws_submit_time(void) { return fakeTime; }
static void nvmtl_ws_record_followup(void) { ++followupCount; }
static BOOL nvmtl_commit_ahead_on(void) { return commitAhead; }
static BOOL batchAllowed, tailEnabled, peerHandoff;
static BOOL nvmtl_ws_peer_scheduled_enabled(void) {return peerHandoff;}
static unsigned handoffOffered, handoffTaken;
static void nvmtl_ws_record_peer_scheduled(void) {++handoffTaken;}
static unsigned peerCalls, peerMarks, refusal;
static BOOL nvmtl_ws_reserved_tail_enabled(void) {return tailEnabled;}
static void nvmtl_ws_record_predecessor(NSUInteger n) {assert(n>=2 && n<=6);++peerMarks;}
static unsigned batchHits, capacity;
static BOOL nvmtl_ws_batch_enabled(void) { return batchAllowed; }
static void nvmtl_ws_record_batch(NSUInteger n) { assert(n>=2 && n<=6);++batchHits; }
static unsigned nvmtl_gsub_cap(void) { return capacity; }
static unsigned observedOverlap;
static uint64_t nvmtl_pump_generation;
static BOOL arrived, stopped;
static unsigned inlineCount;
static _Atomic int gsub_inflight, nvmtl_ws_marks_on;
static BOOL server, late, allowAhead, failSubmit, raiseError;
static unsigned directCalls, pumps, state;
static unsigned immediate;
static BOOL nvmtl_ahead_handoff(void) {
    assert(!pumps && !directCalls && state == 4);
    ++immediate;
    return YES;
}
static NSMutableArray *nvmtl_pending_buffers;
static _Thread_local const void *nvmtl_waiting_submit;
static BOOL nvmtl_compositor_wait_trace_enabled(void) {return YES;}
static void nvmtl_flush_surfin_batch(id obj) {assert(state==0);state=1;}
static void nvmtl_gpu_uses_raise(id obj,id part) {assert(state==1);state=2;}
static void nvmtl_ws_mark_pending(id obj) {assert(state==2);state=3;}
static BOOL nvmtl_surface_schedule_after_publish(id obj) {return late;}
static void nvmtl_surface_register_writes(id obj) {assert(state==3);state=4;}
static BOOL nvmtl_gsub_ahead_on(void) {return allowAhead;}
static BOOL nvmtl_ws_is_windowserver(void) {return server;}
#define IOServiceMatching testLookup
#define IOServiceGetMatchingService testMatch
#define IOObjectRelease testRelease
static BOOL inherited;
static unsigned foundVtd, deniedMatch, releasedVtd;
static const char *process;
#define getprogname() process
#define kIOMainPortDefault 0
static CFMutableDictionaryRef testLookup(const char *name) {assert(!strcmp(name,"AppleVTD"));return deniedMatch?NULL:(CFMutableDictionaryRef)(void *)&foundVtd;}
static io_service_t testMatch(int port, CFMutableDictionaryRef matching) {assert(!port && matching);return foundVtd;}
static void testRelease(io_service_t obj) {assert(obj);++releasedVtd;}
static int nvmtl_process_env_on(void) {return inherited;}
''' + selector + r'''
static NSUInteger nvmtl_ep_enter(void) {return 1;}
static void nvmtl_pump_buffers(void) {assert(state>=4);++pumps;}
@class NVMTLCommandBuffer;
@interface NVMTLQueueReservation : NSObject { @public __weak NVMTLCommandBuffer *buffer; }
@end
@implementation NVMTLQueueReservation @end
@interface NVMTLQueue : NSObject { @public NSMutableArray *_reservations; }
@end
@implementation NVMTLQueue @end
typedef struct {
    void *buf,*mem,*map,*pool;
    size_t size,alloc,poff,moff;
    int imported,placed,sparse,bind_lost;
    void *lost_mem;
} nvk_buffer;
@interface NVMTLBuffer : NSObject {
@public void *_swc,*_hostPtr,*_heap,*_subHeap; NSUInteger _hostLen,_storage;
nvk_buffer _shadow,_b;
int _gpuRefs;
BOOL _aliased,_texSeen;
}
@end
@implementation NVMTLBuffer @end
@interface NVMTLSubmissionPart : NSObject {
@public struct {void *cb;} commands;
unsigned encoders;
BOOL claimed, inflight, aheadFailed, queueSubmitted;
id waitEvent, signalEvent;
NSArray *signals,*copyInputs,*surfaces,*scratch;
NSSet *resources;
}
@end
@implementation NVMTLSubmissionPart @end
static void nvmtl_prepare_submission_copies(NVMTLSubmissionPart *part){assert(state==4);}
@interface NVMTLCommandBuffer : NSObject {
@public NVMTLQueue *_queue;
BOOL _committed,_commitMarking,_recordingUnavailable,_executionDone,_partsRetiring,_scheduleAfterPublish;
NSUInteger _rep,_nextPart,_nextSubmit,_cbstatus;
NSCondition *_completionCondition;
id _reservation,_cbError;
NSMutableArray *_parts;
}
@end
@implementation NVMTLCommandBuffer
- (void)nvmtlReserveQueue { assert(!_committed); }
- (void)nvmtlSealPartWithSignal:(id)e value:(NSUInteger)v restart:(BOOL)b {assert(_commitMarking);}
- (BOOL)nvmtlSubmitAheadBefore:(NSUInteger)end {
    assert(end==1);
    if (nvmtl_pending_buffers.lastObject != self) {
        assert(tailEnabled && !peerCalls && !directCalls && !nvmtl_idle_submitting);
        assert(!nvmtl_inline_callbacks && nvmtl_pumping && _committed && !_commitMarking);
        assert(nvmtl_pending_buffers[nvmtl_pending_buffers.count-2]==self);
        assert(_queue->_reservations[_queue->_reservations.count-2]==_reservation);
        ++peerCalls;
        NVMTLSubmissionPart *prior=_parts.firstObject;
        assert(!prior->claimed && !prior->inflight && !prior->queueSubmitted);
        if (refusal==1) return NO;
        _nextSubmit=1;
        prior->queueSubmitted=refusal!=2;
        prior->inflight=refusal!=3;
        prior->aheadFailed=refusal==4;
        if (refusal==5) [_queue->_reservations insertObject:@3 atIndex:0];
        return YES;
    }
    if (peerCalls) assert(peerCalls==1 && !refusal);
    assert(state==4 && nvmtl_idle_submitting && !_commitMarking && _committed);
    const BOOL overlap = nvmtl_pending_buffers.count > 1;
    assert(nvmtl_pending_buffers.lastObject==self);
    if(overlap){
        assert(nvmtl_pumping);
        if (nvmtl_inline_callbacks && nvmtl_inline_callbacks->paired) {
            assert(peerHandoff && nvmtl_waiting_submit && batchAllowed && nvmtl_ready_submit_allowed &&
                   !peerCalls && _queue->_reservations.count==2);
            assert(nvmtl_pending_buffers.count==3 || (nvmtl_pending_buffers.count==4 &&
                   (!((NVMTLSubmissionPart *)_parts.firstObject)->copyInputs.count ||
                    ((NVMTLBuffer *)((NVMTLSubmissionPart *)_parts.firstObject)->copyInputs.firstObject)->_storage==MTLStorageModeManaged)));
            ++handoffOffered;
        } else assert(!nvmtl_inline_callbacks || _queue->_reservations.count==1);
        ++observedOverlap;
    }
    ++directCalls;
    if (nvmtl_waiting_submit && nvmtl_inline_allowed && (!overlap || _queue->_reservations.count==1 || handoffOffered)) {
        assert(nvmtl_inline_callbacks && !nvmtl_inline_callbacks->batch);
        nvmtl_inline_callbacks->order=dispatch_queue_create("test.inline",DISPATCH_QUEUE_SERIAL);
        __block BOOL entered=NO;
        if (handoffOffered) nvmtl_inline_callbacks->releaseOrder=^{
            assert(!nvmtl_inline_callbacks && nvmtl_idle_submitting && !entered);
            entered=YES;
        };
        nvmtl_inline_callbacks->batch=^{
            assert(entered==!!handoffOffered);
            assert(!nvmtl_inline_callbacks && !nvmtl_idle_submitting && pumps+nvmtl_pump_generation==1);
            dispatch_semaphore_t unlocked=dispatch_semaphore_create(0);
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{
                @synchronized([NVMTLCommandBuffer class]) { dispatch_semaphore_signal(unlocked); }
            });
            assert(!dispatch_semaphore_wait(unlocked,dispatch_time(DISPATCH_TIME_NOW, 3*NSEC_PER_SEC)));
            ++inlineCount;
        };
    }
    dispatch_semaphore_t proof=dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{
        @synchronized([NVMTLCommandBuffer class]) {
            assert(nvmtl_idle_submitting);
            if (arrived) [nvmtl_pending_buffers addObject:@33];
            if (stopped) nvmtl_pumping=NO;
            dispatch_semaphore_signal(proof);
        }
    });
    assert(!dispatch_semaphore_wait(proof,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
    if(raiseError) [NSException raise:@"test" format:@"injected"];
    return !failSubmit;
}
''' + method + r'''
@end
int main(void) {
    process="BatchProbe";
    assert(!nvmtl_ws_select_submit_option(NULL) && !nvmtl_ws_select_submit_option(""));
    assert(!nvmtl_ws_select_submit_option("BatchProbe"));
    inherited=YES;
    assert(nvmtl_ws_select_submit_option("BatchProbe") && !nvmtl_ws_select_submit_option("Batch"));
    foundVtd=1;
    assert(!nvmtl_ws_select_submit_option("applevtd"));
    inherited=NO;server=YES;process="WindowServer";deniedMatch=1;
    assert(!nvmtl_ws_select_submit_option("WindowServer"));
    assert(!nvmtl_ws_select_submit_option("applevtd"));
    deniedMatch=0;foundVtd=0;
    assert(!nvmtl_ws_select_submit_option("applevtd"));
    foundVtd=1;
    assert(nvmtl_ws_select_submit_option("applevtd") && releasedVtd==1);

    unsigned acceptedPeers=0;
    for(int pass=0;pass<13;pass++) for(int arm=0;arm<292;arm++)@autoreleasepool{
        if(pass>=3) {
            const int selected = pass==8 ? 94 : (pass==7 || pass>=11) ? 92 : 35;
            if(arm!=selected) continue;
        }
        handoffOffered=handoffTaken=0;
        peerHandoff=pass==2 || (pass>=4 && pass!=9);
        nvmtl_inline_allowed=(pass>0); inlineCount=0;
        nvmtl_ws_last_submit=0; followupCount=0;batchHits=0;
        peerMarks=peerCalls=refusal=0;
        tailEnabled=arm>=152;
        batchAllowed=arm>=92 || pass>=3;
        capacity=batchAllowed ? 16 : 4;
        NVMTLCommandBuffer *cb=[NVMTLCommandBuffer new];
        cb->_queue=[NVMTLQueue new];cb->_reservation=[NSObject new];
        cb->_queue->_reservations=[NSMutableArray arrayWithObject:cb->_reservation];
        NVMTLSubmissionPart *p=[NVMTLSubmissionPart new];
        p->encoders=1;p->commands.cb=(void *)1;
        NVMTLBuffer *b=[NVMTLBuffer new];
        p->copyInputs=@[b];
        cb->_parts=[NSMutableArray arrayWithObject:p];
        nvmtl_pending_buffers=[NSMutableArray new];
        state=directCalls=pumps=logged=immediate=0;
        nvmtl_waiting_submit=(__bridge const void *)cb;
        server=allowAhead=YES;late=nvmtl_idle_submitting=nvmtl_pumping=raiseError=failSubmit=NO;
        atomic_store(&gsub_inflight,0);atomic_store(&nvmtl_ws_marks_on,1);
        nvmtl_ready_submit_allowed=arm>=35;
        commitAhead=YES;
        observedOverlap=0;
        nvmtl_pump_generation=0;
        arrived=arm==67 || arm==69;
        stopped=arm==68 || arm==69;
        if(arm>=35){
            NVMTLCommandBuffer *prev=[NVMTLCommandBuffer new];
            prev->_committed=YES;
            prev->_queue=cb->_queue;
            prev->_nextSubmit=1;
            prev->_reservation=[NSObject new];
            [prev->_queue->_reservations insertObject:prev->_reservation atIndex:0];
            NVMTLSubmissionPart *prior=[NVMTLSubmissionPart new];
            prior->queueSubmitted=YES;
            prior->claimed=YES;
            prev->_parts=[NSMutableArray arrayWithObject:prior];
            [nvmtl_pending_buffers addObject:prev];
            if(pass==6 || pass==9 || pass==10) p->copyInputs=nil;
            if(pass==10) batchAllowed=NO;
            int extra = pass>=11 ? pass-8 : pass>=5 ? 2 : pass>=3 ? 1 : 0;
            for (int i=0;i<extra;++i) {
                NVMTLCommandBuffer *other=[NVMTLCommandBuffer new];
                other->_committed=YES;
                other->_queue=[NVMTLQueue new];
                other->_nextSubmit=1;
                NVMTLSubmissionPart *sent=[NVMTLSubmissionPart new];
                sent->queueSubmitted=sent->claimed=YES;
                other->_parts=[NSMutableArray arrayWithObject:sent];
                [nvmtl_pending_buffers addObject:other];
            }
            nvmtl_pumping=YES;
            atomic_store(&gsub_inflight,1);
            if (arm>=92){
                NVMTLBuffer *other=[NVMTLBuffer new];
                prior->copyInputs=@[other];
                other->_hostPtr=(void *)0x5000;other->_hostLen=0x1000;
                other->_b.buf=(void *)2;other->_b.mem=(void*)21;other->_b.size=0x1000;
                b->_b.mem=(void*)22;b->_b.size=0x1000;b->_shadow.mem=(void*)23;
                b->_storage=MTLStorageModeManaged;
                b->_shadow.map=(void *)0x4000;b->_shadow.size=0x1000;
                b->_shadow.buf=(void *)3;b->_b.buf=(void *)4;
                if(arm>=112 && arm<122){
                    NSUInteger count=arm==114 ? 7 : arm==112 ? 5 : 6;
                    if(arm!=117) p->copyInputs=nil;
                    for(NSUInteger i=2;i<count;i++){
                        NVMTLCommandBuffer *earlier=[NVMTLCommandBuffer new];
                        earlier->_queue=cb->_queue;
                        earlier->_reservation=[NSObject new];
                        earlier->_committed=YES;earlier->_nextSubmit=1;
                        NVMTLSubmissionPart *queued=[NVMTLSubmissionPart new];queued->queueSubmitted=YES;
                        if(i==3 && arm==115)queued->signals=@[@1];
                        if(i==3 && arm==116)queued->queueSubmitted=NO;
                        earlier->_parts=[NSMutableArray arrayWithObject:queued];
                        [nvmtl_pending_buffers addObject:earlier];
                        [cb->_queue->_reservations insertObject:earlier->_reservation atIndex:i-1];
                    }
                    atomic_store(&gsub_inflight,(unsigned)count-1);
                }
                if(arm>=138){
                    b->_shadow.pool=other->_b.pool=(void*)9;
                    b->_shadow.placed=other->_b.placed=1;
                    b->_shadow.mem=other->_b.mem=(void*)21;
                    b->_shadow.alloc=other->_b.alloc=0x1000;
                    b->_shadow.moff=b->_shadow.poff=0x1000;
                }
                switch(arm){
                    case 93:batchAllowed=NO;break;
                    case 94:prior->copyInputs=@[b];break;
                    case 95:other->_hostPtr=(void *)0x4000;break;
                    case 96:other->_hostPtr=(void *)0x4fff;break;
                    case 97:other->_hostPtr=(void *)0x3001;break;
                    case 98:other->_hostPtr=(void *)0x3000;break;
                    case 99:other->_b.map=(void *)0x4fff;other->_b.size=2;break;
                    case 100:other->_shadow.map=(void *)0x4fff;other->_shadow.size=2;break;
                    case 101:other->_b.buf=b->_shadow.buf;break;
                    case 102:other->_shadow.buf=b->_b.buf;break;
                    case 103:b->_swc=(void *)1;break;
                    case 104:b->_hostPtr=(void *)1;break;
                    case 105:b->_storage=0;break;
                    case 106:b->_shadow.imported=1;break;
                    case 107:b->_heap=(void *)1;break;
                    case 108:other->_subHeap=(void *)1;break;
                    case 109:b->_shadow.map=(void *)(UINTPTR_MAX-5);break;
                    case 110:other->_hostPtr=(void *)(UINTPTR_MAX-5);break;
                    case 111:b->_shadow.size=0;break;
                    case 118:[cb->_queue->_reservations exchangeObjectAtIndex:2 withObjectAtIndex:3];break;
                    case 119:capacity=4;break;
                    case 120:batchAllowed=NO;break;
                    case 121:p->copyInputs=@[b];b->_hostPtr=(void *)1;break;
                    case 122:prior->copyInputs=@[other,other,other,other,other];break;
                    case 123:other->_swc=(void *)1;break;
                    case 124:raiseError=YES;break;
                    case 125:failSubmit=YES;break;
                    case 126:atomic_store(&gsub_inflight,0);break;
                    case 127:p->copyInputs=@[b,other];break;
                    case 128:p->signalEvent=@1;break;
                    case 129:other->_hostLen=0;break;
                    case 130:other->_b.placed=1;break;
                    case 131:other->_shadow.sparse=1;break;
                    case 132:b->_shadow.placed=1;break;
                    case 133:b->_b.sparse=1;break;
                    case 134:other->_shadow.imported=1;break;
                    case 135:b->_b.mem=other->_shadow.mem=(void *)8;break;
                    case 136:b->_shadow.mem=other->_b.mem=(void *)8;break;
                    case 137:other->_hostPtr=(void *)0x3fff;other->_hostLen=1;break;
                    case 139:b->_shadow.moff=b->_shadow.poff=0xfff;break;
                    case 140:b->_shadow.poff=0x1001;break;
                    case 141:b->_shadow.alloc=0xfff;break;
                    case 142:b->_shadow.poff=b->_shadow.moff=SIZE_MAX-2;break;
                    case 143:b->_shadow.pool=(void*)8;break;
                    case 144:b->_shadow.placed=0;break;
                    case 145:other->_b.poff=other->_b.moff=0x2000;break;
                    case 146:other->_b.poff=other->_b.moff=0x1fff;break;
                    case 147:other->_b.mem=NULL;break;
                    case 148:b->_b.bind_lost=1;break;
                    case 149:b->_b.mem=b->_shadow.mem;break;
                    case 150:other->_shadow.buf=b->_b.buf;other->_shadow.mem=b->_b.mem;other->_shadow.size=16;break;
                    case 151:other->_b.alloc=SIZE_MAX;other->_b.poff=1;other->_b.moff=1;break;
                }
            }
            if (arm>=152) {
                NVMTLQueueReservation *ra=[NVMTLQueueReservation new], *rb=[NVMTLQueueReservation new];
                ra->buffer=prev; rb->buffer=cb;
                prev->_reservation=ra;cb->_reservation=rb;
                cb->_queue->_reservations=[NSMutableArray arrayWithObjects:ra,rb,nil];
                prev->_nextSubmit=0;prior->queueSubmitted=prior->claimed=NO;
                prior->copyInputs=p->copyInputs=nil;
                prior->commands.cb=(void*)9;prior->encoders=1;
                if (arm >= 192) {
                    prev->_nextSubmit = 1;
                    prior->queueSubmitted = prior->claimed = YES;
                    prior->copyInputs = p->copyInputs = @[b];
                    int depth = arm == 246 || arm == 247 ? 4 : arm >= 204 ? 3 : arm == 193 || arm == 194 || arm == 196 ? 5 : arm == 195 ? 6 : 4;
                    int peers = arm == 194 ? 2 : arm == 196 ? 1 : 0;
                    for (int i = 2; i < depth; ++i) {
                        NVMTLCommandBuffer *entry = [NVMTLCommandBuffer new];
                        entry->_committed = YES;
                        entry->_nextSubmit = 1;
                        entry->_queue = i - 2 < peers ? cb->_queue : [NVMTLQueue new];
                        if (entry->_queue == cb->_queue) {
                            NVMTLQueueReservation *slot = [NVMTLQueueReservation new];
                            slot->buffer = entry;
                            entry->_reservation = slot;
                            [entry->_queue->_reservations insertObject:slot atIndex:0];
                        }
                        NVMTLSubmissionPart *queued = [NVMTLSubmissionPart new];
                        queued->queueSubmitted = queued->claimed = YES;
                        entry->_parts = [NSMutableArray arrayWithObject:queued];
                        [nvmtl_pending_buffers insertObject:entry atIndex:0];
                    }
                    if (arm == 197) rb->buffer = prev;
                    if (arm == 198) ra->buffer = nil;
                    if (arm == 199) batchAllowed = NO;
                    if (arm == 200) nvmtl_waiting_submit = NULL;
                    if (arm == 201) p->waitEvent = @1;
                    if (arm == 202) p->signalEvent = @1;
                    if (arm == 203) late = YES;
                    if (arm >= 204) {
                        NVMTLCommandBuffer *sibling = nvmtl_pending_buffers[0];
                        NVMTLSubmissionPart *sib = sibling->_parts.firstObject;
                        NVMTLBuffer *other=[NVMTLBuffer new];
                        other->_b.buf=(void *)2;
                        other->_b.mem=(void *)24;
                        other->_b.map=(void *)0x500000;
                        other->_b.size=other->_hostLen=1179648;
                        other->_hostPtr=(void *)0x200000;
                        other->_gpuRefs=1;
                        p->copyInputs=@[other];
                        if (arm >= 244) {
                            NVMTLBuffer *(^managed)(uintptr_t) = ^NVMTLBuffer *(uintptr_t slot) {
                                NVMTLBuffer *x=[NVMTLBuffer new];
                                x->_gpuRefs=1;
                                x->_storage=MTLStorageModeManaged;
                                x->_b.buf=(void *)(1000+slot*2);
                                x->_shadow.buf=(void *)(1001+slot*2);
                                x->_b.mem=(void *)(2000+slot*2);
                                x->_shadow.mem=(void *)(2001+slot*2);
                                x->_shadow.map=(void *)(0x1000000+slot*0x10000);
                                x->_b.size=x->_shadow.size=4096;
                                return x;
                            };
                            NVMTLBuffer *x=managed(0), *y=managed(1), *z=managed(2);
                            p->copyInputs=@[x,other];
                            switch (arm) {
                                case 244:break;
                                case 245:p->copyInputs=@[other,x];break;
                                case 246:p->copyInputs=@[x,y,z,other];break;
                                case 247:sib->copyInputs=@[managed(3),managed(4),managed(5)];break;
                                case 248:p->copyInputs=@[y,x,other];break;
                                case 249:[nvmtl_pending_buffers exchangeObjectAtIndex:0 withObjectAtIndex:1];break;
                                case 250:other->_hostPtr=(void *)0x5000;break;
                                case 251:x->_shadow.map=(void *)(0x200000+1179648);break;
                                case 252:x->_shadow.map=(void *)(0x200000+1179647);break;
                                case 253:x->_shadow.map=(void *)0x4fff;break;
                                case 254:x->_shadow.buf=b->_b.buf;break;
                                case 255:x->_b.mem=b->_shadow.mem;break;
                                case 256:x->_b.buf=other->_b.buf;break;
                                case 257:x->_b.mem=other->_b.mem;break;
                                case 258:x->_b.mem=x->_shadow.mem;break;
                                case 259:x->_b.lost_mem=(void *)1;break;
                                case 260:x->_b.bind_lost=1;break;
                                case 261:x->_shadow.map=(void *)(UINTPTR_MAX-8);break;
                                case 262:x->_shadow.map=other->_b.map;break;
                                case 263:x->_shadow.map=NULL;break;
                                case 264:x->_shadow.imported=1;break;
                                case 265:x->_b.sparse=1;break;
                                case 266:x->_gpuRefs=2;break;
                                case 267:x->_gpuRefs=0;break;
                                case 268:x->_texSeen=YES;break;
                                case 269:x->_aliased=YES;break;
                                case 270:x->_heap=(void *)1;break;
                                case 271:x->_swc=(void *)1;break;
                                case 272:x->_subHeap=(void *)1;break;
                                case 273:other->_gpuRefs=2;break;
                                case 274:other->_b.imported=1;break;
                                case 275:other->_hostPtr=b->_shadow.map;break;
                                case 276:prior->copyInputs=@[x];break;
                                case 277:prior->copyInputs=@[other];break;
                                case 278:p->copyInputs=@[other,other];break;
                                case 279:p->copyInputs=@[x,y];break;
                                case 280:p->copyInputs=@[x,y,z,other,managed(3)];break;
                                case 281:p->copyInputs=@[x,y,other];y->_b.buf=x->_shadow.buf;break;
                                case 282:p->copyInputs=@[x,y,other];y->_shadow.map=x->_shadow.map;break;
                                case 283:sib->copyInputs=@[managed(3),managed(4),managed(5),managed(6)];break;
                                case 284:sib->copyInputs=@[y];y->_shadow.map=x->_shadow.map;break;
                                case 285:rb->buffer=prev;break;
                                case 286:ra->buffer=nil;break;
                                case 287:batchAllowed=NO;break;
                                case 288:prior->signalEvent=@1;break;
                                case 289:p->signals=@[@1];break;
                                case 290:sib->queueSubmitted=NO;break;
                                case 291:prev->_commitMarking=YES;break;
                            }
                        }
                        switch (arm) {
                            case 204:break;
                            case 205:[nvmtl_pending_buffers exchangeObjectAtIndex:0 withObjectAtIndex:1];break;
                            case 206:sib->copyInputs=@[b];prior->copyInputs=nil;break;
                            case 207:other->_hostPtr=(void *)0x5000;break;
                            case 208:other->_hostPtr=(void *)0x4fff;break;
                            case 209:other->_b.map=(void *)0x4f00;break;
                            case 210:other->_hostPtr=(void *)0x500001;break;
                            case 211:other->_hostPtr=NULL;break;
                            case 212:other->_b.map=NULL;break;
                            case 213:other->_shadow.mem=(void *)11;break;
                            case 214:other->_storage=MTLStorageModeManaged;break;
                            case 215:other->_b.buf=b->_b.buf;break;
                            case 216:other->_b.mem=b->_shadow.mem;break;
                            case 217:other->_hostLen--;break;
                            case 218:other->_hostLen=other->_b.size=(1u<<20)-1;break;
                            case 219:other->_hostLen=other->_b.size=(2u<<20)+1;break;
                            case 220:other->_hostPtr=(void *)(UINTPTR_MAX-1);break;
                            case 221:other->_b.map=(void *)(UINTPTR_MAX-8);break;
                            case 222:other->_gpuRefs=2;break;
                            case 223:other->_gpuRefs=0;break;
                            case 224:other->_texSeen=YES;break;
                            case 225:other->_aliased=YES;break;
                            case 226:other->_swc=(void *)1;break;
                            case 227:other->_heap=(void *)1;break;
                            case 228:other->_subHeap=(void *)2;break;
                            case 229:other->_b.sparse=1;break;
                            case 230:other->_b.bind_lost=1;break;
                            case 231:other->_b.imported=1;break;
                            case 232:b->_shadow.imported=1;break;
                            case 233:b->_shadow.lost_mem=(void *)1;break;
                            case 234:b->_hostPtr=(void *)1;break;
                            case 235:b->_texSeen=YES;break;
                            case 236:b->_aliased=YES;break;
                            case 237:sib->copyInputs=@[b];break;
                            case 238:rb->buffer=nil;break;
                            case 239:ra->buffer=cb;break;
                            case 240:batchAllowed=NO;break;
                            case 241:sib->waitEvent=@1;break;
                            case 242:prior->queueSubmitted=NO;break;
                            case 243:prev->_partsRetiring=YES;break;
                        }
                    }
                } else if (arm>=182) {
                    for (int j=0;j<2;++j) {
                        NVMTLCommandBuffer *older=[NVMTLCommandBuffer new];
                        older->_committed=YES;older->_nextSubmit=1;
                        older->_queue=j ? cb->_queue : [NVMTLQueue new];
                        NVMTLQueueReservation *rc=[NVMTLQueueReservation new];rc->buffer=older;
                        older->_reservation=rc;
                        if (!j)older->_queue->_reservations=[NSMutableArray new];
                        [older->_queue->_reservations insertObject:rc atIndex:0];
                        NVMTLSubmissionPart *part=[NVMTLSubmissionPart new];
                        part->queueSubmitted=part->claimed=YES;
                        older->_parts=[NSMutableArray arrayWithObject:part];
                        [nvmtl_pending_buffers insertObject:older atIndex:0];
                    }
                    atomic_store(&gsub_inflight,2);
                }
                switch(arm){
                    case 153:prior->copyInputs=@[b];break;
                    case 154:p->copyInputs=@[b];break;
                    case 155:tailEnabled=NO;break;
                    case 156:batchAllowed=NO;break;
                    case 157:prior->claimed=YES;break;
                    case 158:prior->inflight=YES;break;
                    case 159:prior->queueSubmitted=YES;break;
                    case 160:prior->waitEvent=@1;break;
                    case 161:prior->signalEvent=@1;break;
                    case 162:prior->signals=@[@1];break;
                    case 163:prior->commands.cb=NULL;break;
                    case 164:prior->encoders=0;break;
                    case 165:prev->_executionDone=YES;break;
                    case 166:prev->_cbError=@1;break;
                    case 167:prev->_commitMarking=YES;break;
                    case 168:prev->_scheduleAfterPublish=YES;break;
                    case 169:prev->_partsRetiring=YES;break;
                    case 170:ra->buffer=nil;break;
                    case 171:rb->buffer=prev;break;
                    case 172:prev->_queue=[NVMTLQueue new];break;
                    case 173:capacity=2;break;
                    case 174:atomic_store(&gsub_inflight,0);break;
                    case 175:prior->copyInputs=@[b];b->_hostPtr=(void*)8;break;
                    case 176:p->copyInputs=@[b];b->_swc=(void*)7;break;
                    case 177:case 178:case 179:case 180:case 181:refusal=arm-176;break;
                    case 183:[cb->_queue->_reservations exchangeObjectAtIndex:0 withObjectAtIndex:1];break;
                    case 184:[cb->_queue->_reservations removeObjectAtIndex:0];break;
                    case 185:((NVMTLCommandBuffer*)nvmtl_pending_buffers[1])->_nextSubmit=0;break;
                    case 186:((NVMTLCommandBuffer*)nvmtl_pending_buffers[0])->_nextSubmit=2;break;
                    case 187:prior->copyInputs=p->copyInputs=@[b];break;
                    case 188:capacity=3;break;
                    case 189:prev->_nextPart=1;break;
                    case 190:prior->aheadFailed=YES;break;
                    case 191:p->waitEvent=@1;break;
                }
            }
            if (arm>=70 && arm<92) {
                nvmtl_ws_last_submit=fakeTime-2000000;
                nvmtl_waiting_submit=NULL;
                p->copyInputs=nil;
                if (arm != 88) {
                    prev->_queue=[NVMTLQueue new];
                    [cb->_queue->_reservations removeObjectAtIndex:0];
                }
            }
            switch(arm){
                case 89:[nvmtl_pending_buffers removeAllObjects];nvmtl_pumping=NO;atomic_store(&gsub_inflight,0);break;
                case 90:atomic_store(&gsub_inflight,0);break;
                case 91:nvmtl_pumping=NO;break;
                case 71:nvmtl_ws_last_submit--;break;
                case 72:nvmtl_ws_last_submit=fakeTime+1;break;
                case 73:nvmtl_ws_last_submit=0;break;
                case 74:p->copyInputs=@[b];break;
                case 75:p->signals=@[@1];break;
                case 76:p->signalEvent=@1;break;
                case 77:p->waitEvent=@1;break;
                case 78:p->encoders=0;break;
                case 79:[cb->_parts addObject:p];break;
                case 80:prior->queueSubmitted=NO;break;
                case 81:prev->_commitMarking=YES;break;
                case 82:nvmtl_ready_submit_allowed=NO;break;
                case 83:commitAhead=NO;break;
                case 84:nvmtl_waiting_submit=(__bridge const void *)prev;break;
                case 85:late=YES;break;
                case 86:prior->copyInputs=@[b];break;
                case 87:failSubmit=YES;break;
                case 36:prev->_queue=[NVMTLQueue new];[cb->_queue->_reservations removeObjectAtIndex:0];break;
                case 37:prev->_nextSubmit=0;break;
                case 38:prev->_nextPart=1;break;
                case 39:prev->_partsRetiring=YES;break;
                case 40:prev->_commitMarking=YES;break;
                case 41:prev->_committed=NO;break;
                case 42:prev->_scheduleAfterPublish=YES;break;
                case 43:prior->queueSubmitted=NO;break;
                case 44:prior->aheadFailed=YES;break;
                case 45:prior->waitEvent=@1;break;
                case 46:prior->signalEvent=@1;break;
                case 47:prior->signals=@[@1];break;
                case 48:prior->copyInputs=@[b];break;
                case 49:prior->copyInputs=@[b];p->copyInputs=nil;break;
                case 50:[prev->_parts addObject:prior];break;
                case 51:atomic_store(&gsub_inflight,4);break;
                case 52:[cb->_queue->_reservations insertObject:@2 atIndex:0];break;
                case 53:[cb->_queue->_reservations removeObjectAtIndex:0];break;
                case 54:cb->_queue->_reservations[0]=@2;break;
                case 55:failSubmit=YES;break;
                case 56:raiseError=YES;break;
                case 57:nvmtl_ready_submit_allowed=NO;break;
                case 58:p->signalEvent=@1;break;
                case 59:p->waitEvent=@1;break;
                case 60:b->_swc=(void*)1;break;
                case 61:nvmtl_idle_submitting=YES;break;
                case 62:nvmtl_pumping=NO;break;
                case 63:[nvmtl_pending_buffers addObjectsFromArray:@[prev,prev,prev]];break;
                case 64:prev->_parts[0]=[NSNull null];break;
                case 65:late=YES;break;
                case 66:commitAhead=NO;break;
            }
        }
        switch(arm){
          case 1: nvmtl_waiting_submit=NULL;break;
          case 2: nvmtl_pumping=YES;break;
          case 3: [nvmtl_pending_buffers addObject:@3];break;
          case 4: [cb->_queue->_reservations addObject:@4];break;
          case 5: [cb->_parts addObject:p];break;
          case 6: allowAhead=NO;break;
          case 7: late=YES;break;
          case 8: atomic_store(&gsub_inflight,1);break;
          case 9: atomic_store(&nvmtl_ws_marks_on,0);break;
          case 10:p->waitEvent=@1;break;
          case 11:p->signalEvent=@1;break;
          case 12:p->signals=@[@1];break;
          case 13:p->claimed=YES;break;
          case 14:p->inflight=YES;break;
          case 15:p->aheadFailed=YES;break;
          case 16:p->encoders=0;break;
          case 17:b->_swc=(void*)1;break;
          case 18:b->_shadow.map=(void*)1;break;
          case 19:cb->_cbError=@1;break;
          case 20:p->queueSubmitted=YES;break;
          case 21:nvmtl_idle_submitting=YES;break;
          case 22:cb->_partsRetiring=YES;break;
          case 23:failSubmit=YES;break;
          case 24:raiseError=YES;break;
          case 25:p->signalEvent=@1;[cb->_parts addObject:[NVMTLSubmissionPart new]];break;
          case 26:p->signals=@[@1];[cb->_parts addObject:p];break;
          case 27:p->signals=@[@1];[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->waitEvent=@2;break;
          case 28:cb->_queue->_reservations=[NSMutableArray arrayWithObjects:@2,cb->_reservation,nil];break;
          case 29:p->signals=@[@1];[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->scratch=@[@1];break;
          case 30:p->signalEvent=@1;[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->signals=@[@2];break;
          case 31:p->signalEvent=@1;[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->surfaces=@[@2];break;
          case 32:p->signalEvent=@1;[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->resources=[NSSet setWithObject:b];break;
          case 33:p->signals=@[@1];p->resources=[NSSet setWithObject:b];[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->resources=[NSSet setWithObject:b];break;
          case 34:p->signals=@[@1];p->resources=[NSSet setWithObject:b];[cb->_parts addObject:[NVMTLSubmissionPart new]];
                  ((NVMTLSubmissionPart *)cb->_parts.lastObject)->resources=[NSSet setWithObject:[NVMTLBuffer new]];break;
        }
        BOOL threw=NO;
        @try{[cb nvmtlSubmitWithEvents];}
        @catch(NSException *e){assert([e.name isEqual:@"test"]);threw=YES;}
        assert(threw==raiseError);
        const BOOL distinct = arm>=204 && arm<=207;
        const BOOL mixed = arm>=244 && arm<=251;
        const BOOL batched = mixed || distinct || arm==92 || arm==98 || arm==112 || arm==113 || arm==117 || arm==137 || arm==138 || arm==145;
        const BOOL paired = (arm>=152 && arm<=154) || arm==182;
        assert(peerCalls==(unsigned)(paired || (arm>=177 && arm<=181)));
        assert(peerMarks==(unsigned)(paired || arm==181));
        const BOOL expected = (paired || batched || arm==124 || arm==125 || arm==0 || arm==4 || arm==11 || arm==12 || arm==18 ||
                                arm==23 || arm==24 || arm==25 || arm==33 || arm==35 || arm==36 ||
                                arm==49 || arm==55 || arm==56 || (arm>=67 && arm<=70) || arm==86 || arm==87);
        if(observedOverlap!=(unsigned)(arm>=35 && expected))fprintf(stderr,"arm=%d overlap=%u expected=%u\n",arm,observedOverlap,(unsigned)expected);
        assert(observedOverlap==(unsigned)(arm>=35 && expected));
        assert(immediate == (unsigned)(arm >= 192 && arm <= 194));
        assert(directCalls==(unsigned)expected);
        assert(handoffOffered==handoffTaken && handoffOffered==(unsigned)(pass==4 || pass==6 || pass==7 || ((mixed || distinct) && pass==2)));
        if(handoffOffered) {
            assert(peerHandoff && observedOverlap && expected && !peerCalls && handoffOffered==1);
            ++acceptedPeers;
        }
        assert(!nvmtl_inline_callbacks && inlineCount==((nvmtl_inline_allowed && arm<70 && (!observedOverlap || arm==36)) || handoffOffered?directCalls:0));
        assert(logged==(unsigned)(expected && !raiseError && (arm<70 || arm>=92)));
        assert(batchHits==(unsigned)batched);
        assert(followupCount==(unsigned)(arm==70 || arm==86));
        if (arm>=70 && arm<92) assert(!nvmtl_ws_last_submit);
        const BOOL keepWorker = immediate || paired || batched || arm==35 || arm==36 || arm==49 || arm==70 || arm==86;
        assert(nvmtl_pump_generation==(uint64_t)keepWorker);
        assert(pumps==(unsigned)!keepWorker && nvmtl_idle_submitting==(arm==21 || arm==61));
        [nvmtl_pending_buffers removeAllObjects];
    }
    assert(acceptedPeers==15);
    puts("PASS 144 mixed input cases, disjoint current and earlier reservations, three and four pending, bounded fan-in");
    puts("PASS 120 distinct third-command checks, overlapping host spans, allocation ownership, lifetimes, dependencies and reservations");
    puts("PASS 36 contended schedule checks, queue membership, signal, policy and depth exclusions");
    puts("PASS fourth command with no copies or checked disjoint input, alias, policy and deeper exclusions");
    puts("PASS eligible paired callback handoff and fallback exclusions");
    puts("PASS 40 reserved-tail paths with and without inline callbacks, ownership, ordering, cap, alias, failure and recheck");
    puts("PASS idle, ready, managed, bounded batches and adjacent submissions, expiry, dependency refusals, lock handoff and error cleanup");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    (d/'test.m').write_text(source)
    subprocess.run(['xcrun','clang','-O2','-fobjc-arc','-fblocks','-fsanitize=address,undefined','-Wall',
                    '-Werror','-framework','Foundation',str(d/'test.m'),'-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True,timeout=15)
