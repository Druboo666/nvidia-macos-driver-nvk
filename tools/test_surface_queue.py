#!/usr/bin/env python3
"""Exercise committed surface ownership using the production queue helpers."""
import pathlib, subprocess, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
source=(root/'plugin/NVMTLEventSync.m').read_text()
objects=(root/'plugin/NVMTLObjects.m').read_text()
start=source.index('@interface NVMTLPendingSurfaceWrite')
end=source.index('@implementation NVMTLSubmissionPart',start)
helpers=source[start:end]
def function(text, signature):
 start=text.index(signature);brace=text.index('{',start);depth=1;end=brace+1
 while depth:
  depth+=(text[end]=='{')-(text[end]=='}');end+=1
 return text[start:end]
trace_submit=function(objects,'void nvmtl_frame_trace_submit(')
ahead=source[source.index('- (BOOL)nvmtlSubmitAhead'):source.index('- (BOOL)nvmtlAdvancePart')]
idx=ahead.index('const NSUInteger submitPartIndex = _nextSubmit;')
submit=ahead.index('const int r = nvmtl_compositor_wait_trace_enabled()',idx)
advance=ahead.index('_nextSubmit++;',submit)
trace=ahead.index('nvmtl_frame_trace_submit(self, submitPartIndex, part->commands.fx_seq)',advance)
assert idx < submit < advance < trace, 'ahead trace registry must retain the selected part index across _nextSubmit++'
fixture=r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include "nvmtl_writer_handoff.h"
#include "nvrm_surfshare_abi.h"
#include <stdint.h>
#include <stdatomic.h>
#include <objc/runtime.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>
#include <sys/sysctl.h>
// the process is WindowServer; the kernel accepts the marks and every mark is logged as "id:pending"
static const char *test_progname(void){return "WindowServer";}
#define getprogname() test_progname()
static int markAnswer=0; static NSMutableArray *markLog;
// whether NVAccel publishes NVAccelSurfaceWait (its page-off waits for a pending surface): KERNEL_HALF=1 or 0
static int nvmtl_vk_accel_surface_wait(void){return getenv("KERNEL_HALF")&&!strcmp(getenv("KERNEL_HALF"),"1");}
static int nvmtl_vk_surface_gpu_mark(uint32_t sid,int pending){if(sid&&markLog)[markLog addObject:[NSString stringWithFormat:@"%u:%d",sid,pending]];return markAnswer;}
static void nvlog(const char *f,...){(void)f;}
struct __IOSurface {unsigned id,seed;};
// the kernel dirty mark makes the surface device-current, and IOSurface moves the seed when that happens (measured on
// Apple's driver: one seed step per GPU write); dirtyBumpsSeed models that, dirtyCalls counts the marks
static int dirtyBumpsSeed, dirtyCalls, refuseSingle; static struct __IOSurface *dirtySurface;
static int nvmtl_vk_surface_dirty(uint32_t s,uint32_t p){(void)p;dirtyCalls++;if(dirtyBumpsSeed&&dirtySurface&&dirtySurface->id==s)dirtySurface->seed++;return refuseSingle;}
static unsigned probeCalls, busyCalls;
static int nvmtl_compositor_wait_trace_enabled(void){return getenv("NM_TEST_TIMINGS") && atoi(getenv("NM_TEST_TIMINGS"));}
static int nvmtl_vk_surface_dirty_try(uint32_t s,uint32_t p){
    assert(nvmtl_compositor_wait_trace_enabled() && nvmtl_vk_accel_surface_wait());
    probeCalls++;
    if (atoi(getenv("NM_TEST_TIMINGS"))==2) { ++busyCalls; return 1; }
    return nvmtl_vk_surface_dirty(s,p);
}
#define os_log_with_type(category,level,...) do {} while(0)
static void nvtrace(const char *f,...) __attribute__((format(printf, 1, 2)));
static void nvtrace(const char *f,...){(void)f;}
// cross-process busy marks (PR #398) are off in WindowServer, which this test runs as; the consumer side is covered
// by test_surface_publication.py
static int busyWrites;
static void nvmtl_busy_write(IOSurfaceRef s,NSUInteger p,uint64_t seq,int done){(void)s;(void)p;(void)seq;(void)done;busyWrites++;}
static unsigned IOSurfaceGetID(IOSurfaceRef s){return s->id;}
static unsigned IOSurfaceGetSeed(IOSurfaceRef s){return s->seed;}
static int frameTracing, tracedMarks;
static bool groupSupported, refuseJoin, refuseSurfaceOut, deferPublication, groupAborted;
static unsigned groupedHolds, groupCookie=20, handoffs, surfaceOuts;
static dispatch_semaphore_t outputEntered, resumeOutput;
@class NVMTLCommandBuffer;
static NVMTLCommandBuffer *publishedOwner;
static int nvmtl_vk_surface_gpu_group_supported(void){return groupSupported;}
static uint64_t mach_absolute_time(void){static uint64_t now; return ++now;}
static uint32_t nvmtl_vk_surface_gpu_group(uint32_t sid,uint32_t op,uint32_t cookie,int pending){
    assert(sid == 4);
    switch(op){
        case NVRM_SS_PLANE_GPU_GROUP_BEGIN:
            assert(!cookie && pending && !groupedHolds);
            groupAborted=false;
            groupedHolds=1;
            return ++groupCookie;
        case NVRM_SS_PLANE_GPU_GROUP_JOIN:
            assert(cookie==groupCookie && pending && groupedHolds);
            if (refuseJoin) return 0;
            groupedHolds++;
            return cookie;
        case NVRM_SS_PLANE_GPU_GROUP_READY:
            assert(cookie==groupCookie && !pending && groupedHolds);
            groupedHolds--;
            return cookie;
        case NVRM_SS_PLANE_GPU_GROUP_ABORT:
            assert(cookie==groupCookie && !pending);
            groupAborted=true;
            return cookie;
        case NVRM_SS_PLANE_GPU_GROUP_PUBLISH:
            assert(cookie==groupCookie && !pending && !groupedHolds && !groupAborted && surfaceOuts);
            return cookie;
    }
    abort();
}
static pthread_mutex_t g_nvmtl_frame_trace_lock=PTHREAD_MUTEX_INITIALIZER;
static int nvmtl_frame_trace_on(void){return frameTracing;}
@class NVMTLCommandBuffer;
@class NVMTLTexture;
typedef struct { uint64_t cb; uint32_t part, seed, matches, seedChanged; } nvmtl_frame_source_writer;
uint64_t nvmtl_frame_trace_command_buffer_id(NVMTLCommandBuffer *cb);
BOOL nvmtl_frame_trace_source_writer_lookup(NVMTLCommandBuffer *consumer, NVMTLTexture *source, uint32_t sourceSeed, nvmtl_frame_source_writer *out);
void nvmtl_frame_trace_publish(NVMTLCommandBuffer *cb, NSUInteger completedPart, NSArray *textures);
static BOOL nvmtl_frame_trace_enabled(void) { return frameTracing; }
static uint32_t nvmtl_vk_surface_gpu_mark_trace(uint32_t sid, int pending) {
    nvmtl_vk_surface_gpu_mark(sid, pending);
    return 17;
}
static void nvmtl_frame_trace_mark(NVMTLCommandBuffer *cb, uint32_t sid, uint32_t writer) {
    assert(cb && sid == 4 && writer == (groupSupported ? 0 : 17));
    tracedMarks++;
}
@interface NVMTLTexture:NSObject{@public IOSurfaceRef _surf; BOOL _vramOn;NSUInteger _plane;NVMTLTexture *_parent;struct {void *img;} _surfaceLinear;struct {void *mem;} _vramBuf;}@end

@implementation NVMTLTexture
- (BOOL)nvmtlSurfaceOut{
    assert(!groupedHolds);
    if (outputEntered) {
        dispatch_semaphore_signal(outputEntered);
        assert(!dispatch_semaphore_wait(resumeOutput,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)));
    }
    surfaceOuts++;
    return !refuseSurfaceOut;
}
- (BOOL)nvmtlSurfaceOutDirtied:(BOOL)dirtied{ (void)dirtied; return [self nvmtlSurfaceOut]; }
- (BOOL)nvmtlSurfaceOutDirtied:(BOOL)dirtied confirmedVRAM:(BOOL *)confirmed{
    BOOL result=[self nvmtlSurfaceOutDirtied:dirtied];
    *confirmed=result && !deferPublication;
    return result;
}
@end
@interface NVMTLCommandBuffer:NSObject{@public id _queue;NSArray *_parts;NSDictionary *_busyMarks;NSMutableDictionary *_frameTraceSubmits;}@end
@implementation NVMTLCommandBuffer @end
uint64_t nvmtl_frame_trace_command_buffer_id(NVMTLCommandBuffer *cb){return cb?1:0;}
void nvmtl_frame_trace_publish(NVMTLCommandBuffer *cb, NSUInteger part, NSArray *textures){(void)cb;(void)part;(void)textures;}
static BOOL nvmtl_frame_trace_surface_handoff_identity(NVMTLTexture *t,uint32_t *sid,uint32_t *plane,uintptr_t *backing,uint32_t *route){
    if (!t->_surf || !t->_vramBuf.mem || t->_surfaceLinear.img) return NO;
    *sid=IOSurfaceGetID(t->_surf); *plane=(uint32_t)t->_plane; *backing=(uintptr_t)t->_vramBuf.mem; *route=1;
    return YES;
}
static BOOL nvmtl_frame_trace_part_surface_input(NVMTLCommandBuffer *cb,NSUInteger part,NVMTLTexture *t){
    return cb && part==0 && t->_surf;
}
static uint64_t nvmtl_frame_trace_queue_id(NVMTLCommandBuffer *cb){ return cb->_queue ? 1 : 0; }
static void nvmtl_frame_trace_writer_handoff(NVMTLCommandBuffer *cb,NSUInteger part,uint32_t sid,uint32_t plane,
        uint32_t seed,uint64_t request,uint64_t queue,uint64_t seq,uint32_t writer,
        NSUInteger count,uint64_t begin,uint64_t end,uint32_t route){
    assert(!groupedHolds && surfaceOuts && request && queue && begin < end && route == 1);
    assert(part == 0 && sid == 4 && plane == 0 && seed && writer == groupCookie && count == 2 && seq == 705892);
    handoffs++;
    publishedOwner=cb;
}
@interface NVMTLSubmissionPart:NSObject{@public NSSet *surfaces;BOOL queueSubmitted,surfaceCopyRecorded;struct {uint64_t fx_seq;} commands;}@end
@implementation NVMTLSubmissionPart @end
'''
checks=r'''
static NVMTLTexture *texture(IOSurfaceRef surface){NVMTLTexture*t=[NVMTLTexture new];t->_surf=surface;t->_vramOn=YES;return t;}
static NVMTLCommandBuffer *writer(id queue,NVMTLTexture*t){NVMTLCommandBuffer*b=[NVMTLCommandBuffer new];b->_queue=queue;NVMTLSubmissionPart*p=[NVMTLSubmissionPart new];p->surfaces=[NSSet setWithObject:t];b->_parts=@[p];return b;}
static BOOL land(NVMTLCommandBuffer *cb, uint64_t seq){
    NVMTLSubmissionPart *part=cb->_parts[0];
    part->commands.fx_seq=seq; part->queueSubmitted=YES;
    NSMutableArray *settled=[NSMutableArray new];
    assert(!nvmtl_ws_part_landed(cb,0,settled).count);
    BOOL out=nvmtl_ws_publish_settled(settled,cb);
    nvmtl_surface_finish_writes(cb);
    return out;
}
int main(void){@autoreleasepool{
 frameTracing=1;
 NVMTLCommandBuffer *aheadCB=[NVMTLCommandBuffer new];NSUInteger nextSubmit=0;
 NSArray *aheadSeqs=@[@101,@102];
 for(NSNumber *seq in aheadSeqs){const NSUInteger submitPartIndex=nextSubmit;nextSubmit++;nvmtl_frame_trace_submit(aheadCB,submitPartIndex,seq.unsignedLongLongValue);}
 assert([aheadCB->_frameTraceSubmits[@0] unsignedLongLongValue]==101);
 assert([aheadCB->_frameTraceSubmits[@1] unsignedLongLongValue]==102);
 frameTracing=0;
 struct {unsigned id,seed;} surface={4,7};
 NVMTLTexture*t=texture((IOSurfaceRef)&surface),*alias=texture((IOSurfaceRef)&surface);
 NSObject*q=[NSObject new],*other=[NSObject new];
 NVMTLCommandBuffer*a=writer(q,t),*b=writer(q,t),*c=writer(other,t);
 assert(!nvmtl_surface_pending_write(b,t));
 nvmtl_surface_register_writes(a);
 assert(nvmtl_surface_pending_write(b,t));
 nvmtl_frame_source_writer sourceWriter={0};frameTracing=1;
 assert(nvmtl_frame_trace_source_writer_lookup(b,t,surface.seed,&sourceWriter));
 assert(sourceWriter.matches==1&&sourceWriter.cb==1&&sourceWriter.part==0&&sourceWriter.seed==surface.seed&&!sourceWriter.seedChanged);
 surface.seed++;
 sourceWriter=(nvmtl_frame_source_writer){0};
 assert(!nvmtl_frame_trace_source_writer_lookup(b,t,surface.seed-1,&sourceWriter));
 assert(sourceWriter.matches==0&&sourceWriter.seedChanged);
 surface.seed--;
 nvmtl_surface_register_writes(c);
 sourceWriter=(nvmtl_frame_source_writer){0};
 assert(nvmtl_frame_trace_source_writer_lookup(b,t,surface.seed,&sourceWriter));
 assert(sourceWriter.matches==2&&sourceWriter.cb==0&&sourceWriter.part==0&&sourceWriter.seed==0);
 nvmtl_surface_finish_writes(c);frameTracing=0;
 assert(nvmtl_surface_pending_write(b,alias));
 assert(!nvmtl_surface_pending_write(a,t));
 assert(nvmtl_surface_pending_write(c,t));
 struct {unsigned id,seed;} otherSurface={8,7};NVMTLTexture *unrelated=texture((IOSurfaceRef)&otherSurface);
 assert(!nvmtl_surface_pending_write(c,unrelated));
 surface.seed++;assert(!nvmtl_surface_pending_write(b,t));surface.seed--;
 alias->_vramOn=NO;assert(!nvmtl_surface_pending_write(b,alias));alias->_vramOn=YES;
 t->_vramOn=NO;assert(nvmtl_surface_pending_write(b,t));assert(!nvmtl_surface_pending_write(b,alias));t->_vramOn=YES;
 // Two tiled images are not the same GPU backing just because both can publish
 // to one family surface. Aliases sharing the actual root still match by object.
 alias->_surfaceLinear.img=(void*)1;assert(!nvmtl_surface_pending_write(b,alias));
 t->_surfaceLinear.img=(void*)1;assert(nvmtl_surface_pending_write(b,t));
 assert(!nvmtl_surface_pending_write(b,alias));t->_surfaceLinear.img=NULL;alias->_surfaceLinear.img=NULL;
 alias->_plane=1;assert(!nvmtl_surface_pending_write(b,alias));alias->_plane=0;
 nvmtl_surface_register_writes(b);nvmtl_surface_finish_writes(a);
 assert(nvmtl_surface_pending_write(a,t));
 nvmtl_surface_finish_writes(b);assert(!nvmtl_surface_pending_write(a,t));
 assert(nvmtl_surface_writers.count==0);
 for(unsigned i=0;i<1000;i++){nvmtl_surface_register_writes(a);assert(nvmtl_surface_pending_write(b,t));nvmtl_surface_finish_writes(a);assert(nvmtl_surface_writers.count==0);}
 __weak NVMTLCommandBuffer *weak;
 @autoreleasepool{NVMTLCommandBuffer*ephemeral=writer(q,t);weak=ephemeral;nvmtl_surface_register_writes(ephemeral);}
 assert(!weak);assert(!nvmtl_surface_pending_write(b,t));
 nvmtl_surface_finish_writes(b);assert(nvmtl_surface_writers.count==0);
 // WindowServer with an accelerator that takes the marks. The commit runs in production order (nvmtlSubmitWithEvents,
 // checked from its source below): the kernel marks, then the pending-write records.
 markAnswer=0; markLog=[NSMutableArray new]; dirtyBumpsSeed=1; dirtySurface=(struct __IOSurface*)&surface; dirtyCalls=0;
 const BOOL half=nvmtl_vk_accel_surface_wait();
 NVMTLCommandBuffer*w1=writer(q,t),*w2=writer(q,t);
 #define COMMIT(w) do{nvmtl_ws_mark_pending(w);nvmtl_surface_register_writes(w);}while(0)
 unsigned seed0=surface.seed;
 COMMIT(w1);
 assert([markLog containsObject:@"4:1"]);        // pending in the kernel either way
 if(half){
  // the capture fix: device-current at commit, which moves the seed, and the record must be stamped after that move,
  // or the next command buffer reads the surface as if its write had landed and imports the CPU copy over the GPU's
  assert(dirtyCalls==1&&surface.seed==seed0+1);
  assert(nvmtl_surface_pending_write(w2,t));
 }else{
  // an accelerator whose page-off does not wait: nothing is marked newest at commit (a CPU lock would page off a
  // surface still being drawn); the record is stamped as before
  assert(dirtyCalls==0&&surface.seed==seed0);
  assert(nvmtl_surface_pending_write(w2,t));
 }
 nvmtl_surface_finish_writes(w1);
 assert([markLog.lastObject isEqual:@"4:0"]&&!nvmtl_surface_pending_write(w2,t));
 // a surface without a shared VRAM copy is never marked newest at commit, and its record is stamped the same way
 t->_vramOn=NO;dirtyCalls=0;[markLog removeAllObjects];const unsigned seed1=surface.seed;
 COMMIT(w1);
 assert(dirtyCalls==0&&surface.seed==seed1&&[markLog containsObject:@"4:1"]&&nvmtl_surface_pending_write(w2,t));
 nvmtl_surface_finish_writes(w1);t->_vramOn=YES;
 // A tiled publication image becomes newest only after its GPU copy lands.
 t->_surfaceLinear.img=(void*)1;dirtyCalls=0;const unsigned tiledSeed=surface.seed;
 COMMIT(w1);assert(dirtyCalls==0 && surface.seed==tiledSeed);
 nvmtl_surface_finish_writes(w1);t->_surfaceLinear.img=NULL;
 // a CPU write after the commit still invalidates the record (later CPU edits import)
 COMMIT(w1);surface.seed++;assert(!nvmtl_surface_pending_write(w2,t));nvmtl_surface_finish_writes(w1);
 assert(nvmtl_surface_writers.count==0);
 // two command buffers in flight write the same surface: the kernel has one pending bit, so the older one finishing
 // first must not release it while the newer one still writes
 [markLog removeAllObjects];
 frameTracing=1;
 COMMIT(w1);COMMIT(w2);
 assert(tracedMarks==2 && markLog.count==2);
 assert([nvmtl_ws_pending_holds countForObject:@4]==2);
 nvmtl_surface_finish_writes(w1);
 assert(![markLog containsObject:@"4:0"]&&[nvmtl_ws_pending_holds countForObject:@4]==1);
 nvmtl_surface_finish_writes(w1);   // a second finish of the same buffer releases nothing more
 assert(![markLog containsObject:@"4:0"]&&[nvmtl_ws_pending_holds countForObject:@4]==1);
 nvmtl_surface_finish_writes(w2);
 assert([markLog.lastObject isEqual:@"4:0"]&&[nvmtl_ws_pending_holds countForObject:@4]==0);
 assert(nvmtl_surface_writers.count==0&&!nvmtl_ws_deferred.count);
 if (half) {
  // Reuse the two queue sequence numbers from the captured writer-zero pair.
  // The group cookie and matching imported backing are supplied by the fixture.
  groupSupported=true;
  t->_vramBuf.mem=(void*)1;
  for (unsigned scenario=0; scenario<6; ++scenario) {
   [markLog removeAllObjects];
   unsigned initialHandoffs=handoffs;
   surfaceOuts=0;
   refuseJoin=scenario==1;
   refuseSurfaceOut=scenario==2;
   deferPublication=scenario==5;
   NVMTLCommandBuffer *first=writer(q,t), *second=writer(scenario==3?other:q,t);
   COMMIT(first);COMMIT(second);
   assert(groupedHolds==(refuseJoin?1:2));
   if (scenario==4) nvmtl_surface_finish_writes(first); // failed or abandoned before GPU completion
   else assert(land(first,705891));
   assert(groupedHolds==1 && !surfaceOuts && handoffs==initialHandoffs);
   assert(land(second,705892)==!refuseSurfaceOut);
   assert(!groupedHolds && !nvmtl_ws_writer_groups.count && !nvmtl_ws_deferred.count);
   assert(handoffs == initialHandoffs+(scenario==0));
   if (!scenario) assert(publishedOwner==second);
   if (refuseJoin) assert(([markLog isEqualToArray:@[@"4:1", @"4:0"]]));
  }
  frameTracing=0;
  printf("PASS group publication from final shared-VRAM writer, rejected join fallback, failed SurfaceOut, mixed queues and failed submit\n");
 }

 if (half) {
  groupSupported=NO;refuseJoin=NO;deferPublication=NO;frameTracing=0;
  const BOOL active=getenv("NM_TEST_SINGLE")&&atoi(getenv("NM_TEST_SINGLE"));
  assert(nvmtl_ws_single_surface_on()==active);
  for(unsigned i=0;i<12;++i) @autoreleasepool {
   struct __IOSurface target={211,1};
   NVMTLTexture *one=texture(&target);
   NVMTLCommandBuffer *job=writer(q,one);
   NVMTLSubmissionPart *only=job->_parts.firstObject;
   only->queueSubmitted=i!=4;
   only->surfaceCopyRecorded=i==5;
   refuseSurfaceOut=i==1;refuseSingle=i==6;
   if(i==2)one->_surfaceLinear.img=(void*)1;
   if(i==3)one->_vramOn=NO;
   if(i==7)one->_parent=texture(&target);
   if(i==8)job->_parts=@[only,[NVMTLSubmissionPart new]];
   [markLog removeAllObjects];surfaceOuts=0;
   COMMIT(job);
   NVMTLSurfaceHolds *hold=objc_getAssociatedObject(job,nvmtl_ws_marks_key);
   BOOL compact=active && i!=2 && i!=3 && i!=5 && i!=7 && i!=8;
   if(compact){
     assert(hold->singleID==211 && !hold->ids && !hold->dirtied);
     assert(hold->singleDirty==(i==6?nil:one));
   }else assert(!hold->singleID && !hold->singleDirty);
   NVMTLCommandBuffer *peer=nil;
   if(i==9||i==10) {
    peer=writer(other,texture(&target));COMMIT(peer);
    if(i==10){assert(land(peer,501));assert(!surfaceOuts);}
   }
   if(i==11)frameTracing=1;
   BOOL output=YES;
   const BOOL direct=nvmtl_ws_publish_single(job,0,only,&output);
   assert(direct==(active&&i<=1));
   if(direct) {
    assert(output==(i==0) && surfaceOuts==1);
    assert(!objc_getAssociatedObject(job,nvmtl_ws_marks_key));
    assert(([markLog isEqualToArray:@[@"211:1",@"211:0"]]));
   } else {
    assert(output && !surfaceOuts && [nvmtl_ws_pending_holds countForObject:@211]==(i==9?2:1));
   }
   nvmtl_surface_finish_writes(job);
   if(i==9)nvmtl_surface_finish_writes(peer);
   assert(!nvmtl_ws_pending_holds.count && !nvmtl_ws_deferred.count && !nvmtl_surface_writers.count);
   assert([markLog.lastObject isEqual:@"211:0"] && markLog.count==((i==9||i==10)?3:2));
   frameTracing=0;refuseSingle=0;refuseSurfaceOut=NO;
  }
  if(active) {
   struct __IOSurface shared={217,1};
   NVMTLCommandBuffer *initial=writer(q,texture(&shared)), *next=writer(other,texture(&shared));
   NVMTLSubmissionPart *only=initial->_parts.firstObject;
   only->queueSubmitted=YES;
   [markLog removeAllObjects];surfaceOuts=0;
   COMMIT(initial);
   outputEntered=dispatch_semaphore_create(0);
   resumeOutput=dispatch_semaphore_create(0);
   dispatch_semaphore_t done=dispatch_semaphore_create(0);
   dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{ @autoreleasepool {
    BOOL result=NO;
    assert(nvmtl_ws_publish_single(initial,0,only,&result) && result);
    nvmtl_surface_finish_writes(initial);
    dispatch_semaphore_signal(done);
   }});
   assert(!dispatch_semaphore_wait(outputEntered,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
   COMMIT(next);
   assert(([markLog isEqualToArray:@[@"217:1",@"217:0",@"217:1"]]));
   dispatch_semaphore_signal(resumeOutput);
   assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
   outputEntered=nil;resumeOutput=nil;
   assert([nvmtl_ws_pending_holds countForObject:@217]==1 && surfaceOuts==1);
   assert(land(next,714));
   assert(surfaceOuts==2 && !nvmtl_ws_pending_holds.count && !nvmtl_ws_deferred.count);
   assert(([markLog isEqualToArray:@[@"217:1",@"217:0",@"217:1",@"217:0"]]));
   printf("PASS successor marks while publication is blocked outside the handoff lock\n");
  }
  if(active) {
   frameTracing=0;refuseSingle=0;refuseSurfaceOut=0;
   struct __IOSurface target={227,1};
   [markLog removeAllObjects];
   NVMTLTexture *one=texture(&target);
   NVMTLCommandBuffer *job=writer(q,one);COMMIT(job);
   NVMTLSurfaceHolds *hold=objc_getAssociatedObject(job,nvmtl_ws_marks_key);
   assert(hold->singleID==227 && hold->singleDirty==one);
   nvmtl_surface_finish_writes(job);nvmtl_surface_finish_writes(job);
   assert(!hold->singleID && !nvmtl_ws_pending_holds.count);
   assert(([markLog isEqualToArray:@[@"227:1",@"227:0"]]));
   [markLog removeAllObjects];frameTracing=1;
   struct __IOSurface duplicate={4,1};
   NVMTLTexture *otherTexture=texture(&duplicate);
   NVMTLCommandBuffer *traced=writer(q,otherTexture);COMMIT(traced);
   hold=objc_getAssociatedObject(traced,nvmtl_ws_marks_key);
   assert(!hold->singleID && [hold->ids containsObject:@4] && [hold->dirtied containsObject:otherTexture]);
   nvmtl_surface_finish_writes(traced);
   assert(!nvmtl_ws_pending_holds.count);
   frameTracing=0;
   printf("PASS inline hold cancellation, duplicate cleanup and traced fallback\n");
  }
  printf("PASS single surface %d: fallback, prior owners, trace, refusal, exact release\n",active);
 }
 if (half) {
  for(unsigned count=1;count<=10;count++) @autoreleasepool {
   frameTracing=0;
   struct __IOSurface targets[10];
   NSMutableSet *all=[NSMutableSet new];
   for(unsigned k=0;k<count;k++){
    targets[k]=(struct __IOSurface){200+k,1};
    [all addObject:texture(&targets[k])];
   }
   NVMTLCommandBuffer *multi=writer(q,all.anyObject);
   NVMTLSubmissionPart *head=multi->_parts[0], *tail=[NVMTLSubmissionPart new];
   head->surfaces=all;tail->surfaces=[NSSet setWithObject:all.anyObject];
   multi->_parts=@[head,tail];
   [markLog removeAllObjects];
   dirtyCalls=0;
   COMMIT(multi);
   assert(dirtyCalls==count && markLog.count==count);
   NSMutableArray *settled=[NSMutableArray new];
   assert(!nvmtl_ws_part_landed(multi,0,settled).count);
   assert(nvmtl_ws_pending_holds.count==1 && markLog.count==2*count-1);
   assert(nvmtl_ws_publish_settled(settled,multi));
   [settled removeAllObjects];
   assert(!nvmtl_ws_part_landed(multi,1,settled).count);
   assert(!nvmtl_ws_pending_holds.count && markLog.count==2*count);
   assert(nvmtl_ws_publish_settled(settled,multi));
   nvmtl_surface_finish_writes(multi);
   assert(!nvmtl_ws_deferred.count && !nvmtl_surface_writers.count && markLog.count==2*count);
  }
  printf("PASS inline and overflow releases, retained tail, no repeated kernel release at completion\n");
 }
 printf("PASS (kernel half %s): aliases, CPU seeds, queues, planes, private backing, latest writer, weak lifetime, 1000 cleanup "
        "cycles, WindowServer commit: %s, CPU edits still import, overlapping writers release the kernel mark once, with "
        "the last of them\n", half?"present":"absent",
        half?"VRAM marked newest at commit and the record stamped after the kernel's seed move"
            :"nothing marked newest at commit (old ordering for an accelerator without the page-off wait)");
    const int timing=atoi(getenv("NM_TEST_TIMINGS"));
    assert((probeCalls!=0)==(timing!=0 && half));
    assert(busyCalls==(timing==2?probeCalls:0));
}return 0;}
'''
# The commit's order lives in nvmtlSubmitWithEvents, which this harness cannot run: read it from the source. The kernel
# marks can wait for the accelerator lock, so they sit between the two class-lock sections, before the records are
# stamped; inside them the VRAM marks go in before this command buffer's own pending marks.
commit=source[source.index('- (void)nvmtlSubmitWithEvents'):]
commit=commit[:commit.index('\n}\n')]
first_lock_end=commit.index('\n    }\n')
marks=commit.index('nvmtl_ws_mark_pending(self);')
second_lock=commit.index('@synchronized ([NVMTLCommandBuffer class])',first_lock_end)
stamp=commit.index('nvmtl_surface_register_writes(self);')
assert first_lock_end<marks<second_lock<stamp, 'commit order: (class lock) seal, (unlocked) kernel marks, (class lock) records'
assert commit.index('_commitMarking = YES')<first_lock_end and second_lock<commit.index('_commitMarking = NO'), 'no submit-ahead while marking'
assert commit.count('nvmtl_vk_surface_dirty')==0
single=function(source,'static BOOL nvmtl_ws_mark_single(')
assert single.index('nvmtl_ws_commit_dirty(')<single.index('@synchronized (nvmtl_ws_lock())')<single.index('nvmtl_ws_mark(sid, YES)')
assert single.count('nvmtl_ws_commit_dirty(')==1 and single.count('nvmtl_ws_mark(sid, YES)')==1
assert 'nvmtl_frame_trace_enabled()' in single and 'part->surfaces.count != 1' in single
dirty=function(source,'static int nvmtl_ws_commit_dirty(')
assert 'if (!cost) return nvmtl_vk_surface_dirty(sid, plane);' in dirty
assert dirty.index('nvmtl_vk_surface_dirty_try(')<dirty.index('if (state != 1) return state;')<dirty.rindex('nvmtl_vk_surface_dirty(')
assert dirty.count('nvmtl_vk_surface_dirty_try(')==1 and dirty.count('nvmtl_vk_surface_dirty(')==2
pend=function(source,'static void nvmtl_ws_mark_surfaces(')
assert pend.index('nvmtl_ws_commit_dirty(')<pend.index('@synchronized (nvmtl_ws_lock())')<pend.index('nvmtl_ws_mark(n.unsignedIntValue, YES)'), 'VRAM marks before pending marks'
assert pend.count('nvmtl_ws_commit_dirty(')==2
dispatch=function(source,'static void nvmtl_ws_mark_pending(')
assert dispatch.count('nvmtl_ws_kernel_waits()')==2 and dispatch.count('nvmtl_ws_mark_surfaces(')==2
assert dispatch.index('nvmtl_ws_mark_surfaces(cb, &cost)')<dispatch.index('os_log_with_type(')
print('PASS: production commit order: kernel marks outside the class lock, VRAM marks before pending marks, records after both')
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d);(p/'test.m').write_text(fixture+helpers+trace_submit+checks)
 subprocess.run(['clang','-fobjc-arc','-framework','Foundation','-I',str(root/'plugin'),
                 '-I',str(root/'kexts/NVRM'),str(p/'test.m'),'-o',str(p/'test')],check=True)
 import os
 for half in ('1','0'):
  env=dict(os.environ,KERNEL_HALF=half);env.pop('NVMTL_WS_WAIT_COMPLETION',None)
  for option in (None, 'other', 'WindowServer'):
   env.pop('NVMTL_WS_SINGLE_SURFACE',None)
   if option is not None: env['NVMTL_WS_SINGLE_SURFACE']=option
   env['NM_TEST_SINGLE']='1' if option=='WindowServer' else '0'
   for trace in ('0','1','2'):
    subprocess.run([str(p/'test')],check=True,env=dict(env,NM_TEST_TIMINGS=trace))
