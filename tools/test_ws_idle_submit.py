#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
events = (root / 'plugin/NVMTLEventSync.m').read_text()
start = events.index('- (void)nvmtlSubmitWithEvents {')
ready = events[events.index('static BOOL nvmtl_ws_ready_locked('):events.index('- (BOOL)nvmtlAdvancePart {')]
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
static unsigned logged;
static void acceptLog(const char *format, ...) { if (strstr(format, "event=ws_idle_submit ")) ++logged; }
static uint64_t nvmtl_global_trace_id(id cb) { return (uint64_t)(uintptr_t)(__bridge const void *)cb; }
#define os_log_with_type(channel,level,...) acceptLog(__VA_ARGS__)
enum { MTLCommandBufferStatusCommitted = 2 };
typedef struct {
    dispatch_queue_t order;
    dispatch_block_t batch;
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
static unsigned nvmtl_gsub_cap(void) { return 4; }
static unsigned observedOverlap;
static uint64_t nvmtl_pump_generation;
static BOOL arrived, stopped;
static unsigned inlineCount;
static _Atomic int gsub_inflight, nvmtl_ws_marks_on;
static BOOL server, late, allowAhead, failSubmit, raiseError;
static unsigned directCalls, pumps, state;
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
static NSUInteger nvmtl_ep_enter(void) {return 1;}
static void nvmtl_pump_buffers(void) {assert(state>=4);++pumps;}
@interface NVMTLQueue : NSObject { @public NSMutableArray *_reservations; }
@end
@implementation NVMTLQueue @end
@interface NVMTLBuffer : NSObject {
@public void *_swc,*_hostPtr; NSUInteger _hostLen; struct {void *map;} _shadow;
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
    assert(state==4 && nvmtl_idle_submitting && !_commitMarking && _committed);
    const BOOL overlap = nvmtl_pending_buffers.count > 1;
    assert(nvmtl_pending_buffers.lastObject==self);
    if(overlap){
        assert(nvmtl_pumping);
        assert(!nvmtl_inline_callbacks || _queue->_reservations.count==1);
        ++observedOverlap;
    }
    ++directCalls;
    if (nvmtl_waiting_submit && nvmtl_inline_allowed && (!overlap || _queue->_reservations.count==1)) {
        assert(nvmtl_inline_callbacks && !nvmtl_inline_callbacks->batch);
        nvmtl_inline_callbacks->order=dispatch_queue_create("test.inline",DISPATCH_QUEUE_SERIAL);
        nvmtl_inline_callbacks->batch=^{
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
    for(int pass=0;pass<2;pass++) for(int arm=0;arm<92;arm++)@autoreleasepool{
        nvmtl_inline_allowed=(pass==1); inlineCount=0;
        nvmtl_ws_last_submit=0; followupCount=0;
        NVMTLCommandBuffer *cb=[NVMTLCommandBuffer new];
        cb->_queue=[NVMTLQueue new];cb->_reservation=[NSObject new];
        cb->_queue->_reservations=[NSMutableArray arrayWithObject:cb->_reservation];
        NVMTLSubmissionPart *p=[NVMTLSubmissionPart new];
        p->encoders=1;p->commands.cb=(void *)1;
        NVMTLBuffer *b=[NVMTLBuffer new];
        p->copyInputs=@[b];
        cb->_parts=[NSMutableArray arrayWithObject:p];
        nvmtl_pending_buffers=[NSMutableArray new];
        state=directCalls=pumps=logged=0;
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
            nvmtl_pumping=YES;
            atomic_store(&gsub_inflight,1);
            if (arm>=70) {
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
        const BOOL expected = (arm==0 || arm==4 || arm==11 || arm==12 || arm==18 ||
                                arm==23 || arm==24 || arm==25 || arm==33 || arm==35 || arm==36 ||
                                arm==49 || arm==55 || arm==56 || (arm>=67 && arm<=70) || arm==86 || arm==87);
        assert(observedOverlap==(unsigned)(arm>=35 && expected));
        assert(directCalls==(unsigned)expected);
        assert(!nvmtl_inline_callbacks && inlineCount==(nvmtl_inline_allowed && arm<70 && (!observedOverlap || arm==36)?directCalls:0));
        assert(logged==(unsigned)(expected && !raiseError && arm<70));
        assert(followupCount==(unsigned)(arm==70 || arm==86));
        if (arm>=70) assert(!nvmtl_ws_last_submit);
        const BOOL keepWorker = arm==35 || arm==36 || arm==49 || arm==70 || arm==86;
        assert(nvmtl_pump_generation==(uint64_t)keepWorker);
        assert(pumps==(unsigned)!keepWorker && nvmtl_idle_submitting==(arm==21 || arm==61));
        [nvmtl_pending_buffers removeAllObjects];
    }
    puts("PASS idle, ready and adjacent submissions, expiry, dependency refusals, lock handoff and error cleanup");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    (d/'test.m').write_text(source)
    subprocess.run(['xcrun','clang','-O2','-fobjc-arc','-fblocks','-fsanitize=address,undefined','-Wall',
                    '-Werror','-framework','Foundation',str(d/'test.m'),'-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True,timeout=15)
