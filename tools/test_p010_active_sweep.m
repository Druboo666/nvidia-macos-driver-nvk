#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#include <stdatomic.h>
#include <time.h>
#include <assert.h>
#include "nvmtl_trace_gate.h"
typedef struct { void *buf, *map; size_t size; int imported; } nvk_buffer;
#define NVMTLP010HostMapping MappingTestEntry
#define NVMTLP010FrameLease MappingTestLease
#define NVMTLTexture MappingTestOwner
@interface NVMTLTexture : NSObject { @public __weak id _p010HostMapping; }
@end
@implementation NVMTLTexture @end
int nvmtl_shared_kernel_trace_enabled(void) { return 0; }
static void nvlog(const char *message, ...) { (void)message; }
static void nvmtl_p010_mapping_log(const char *kind, const char *details) { (void)kind; (void)details; }
static void nvmtl_p010_mapping_schedule_sweep(void) {}
static _Atomic uint64_t tick;
static _Atomic unsigned imports, frees;
static _Atomic int blocked;
static dispatch_semaphore_t entered, resume;
static uint64_t test_time(clockid_t clock) { return clock == CLOCK_UPTIME_RAW_APPROX ? tick : clock_gettime_nsec_np(clock); }
static int test_import(void *ptr,size_t bytes,nvk_buffer *out) {
    ++imports;
    out->buf = ptr; out->map = ptr; out->size = bytes; out->imported = 1;
    return 0;
}
static int test_remove(nvk_buffer *b) {
    if (atomic_exchange(&blocked,0)) {
        dispatch_semaphore_signal(entered);
        assert(!dispatch_semaphore_wait(resume,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)));
    }
    ++frees;
    memset(b,0,sizeof *b);
    return 0;
}
#define getprogname() getenv("NM_TEST_NAME")
#define clock_gettime_nsec_np test_time
#define nvmtl_vk_buffer_import_host test_import
#define nvmtl_vk_buffer_destroy_host_import_now test_remove
#include "mapping.inc"
#undef nvmtl_vk_buffer_destroy_host_import_now
#undef nvmtl_vk_buffer_import_host
#undef getprogname
#undef clock_gettime_nsec_np
static BOOL sweepAt(uint64_t value) {
    const uint64_t previous = tick;
    tick = value;
    BOOL more = nvmtl_p010_mapping_sweep_once();
    tick = previous;
    return more;
}
static IOSurfaceRef makeSurface(void) {
    IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)@{
        (id)kIOSurfaceWidth:@64,(id)kIOSurfaceHeight:@64,(id)kIOSurfaceBytesPerElement:@4,
        (id)kIOSurfaceBytesPerRow:@256,(id)kIOSurfaceAllocSize:@16384});
    assert(s && IOSurfaceGetBaseAddress(s));
    return s;
}
static void bind(NVMTLTexture *root, IOSurfaceRef s, BOOL expected, size_t size) {
    @autoreleasepool {
        BOOL hit=NO;
        NVMTLP010HostMapping *m=nvmtl_p010_mapping_get(root,nil,s,IOSurfaceGetBaseAddress(s),size,&hit);
        assert(m && hit==expected && m->_surfaceID==IOSurfaceGetID(s));
    }
}
static void exerciseRing(void) {
    const size_t bytes=24891392;
    const uint64_t ttl=nvmtl_p010_mapping_idle_ns();
    IOSurfaceRef slots[14]={0};
    NVMTLTexture *owners[14]={nil};
    for (unsigned i=0;i<14;++i) {
        slots[i]=IOSurfaceCreate((__bridge CFDictionaryRef)@{
            (id)kIOSurfaceWidth:@3840,(id)kIOSurfaceHeight:@2160,
            (id)kIOSurfaceBytesPerElement:@2,(id)kIOSurfaceBytesPerRow:@7680,
            (id)kIOSurfaceAllocSize:@(bytes)});
        assert(slots[i] && IOSurfaceGetAllocSize(slots[i])>=bytes);
        owners[i]=[NVMTLTexture new];
    }
    assert(ttl==1000000000ull && !g_p010_host_import_bytes);
    for (unsigned arm=0;arm<9;++arm) @autoreleasepool {
        const uint64_t start=tick+20*ttl;
        const size_t length=arm==4 ? 16384 : bytes;
        tick=start;
        bind(owners[0],slots[0],NO,length);
        tick=start+4*ttl;
        for (unsigned i=1;i<=12;++i) {
            if (arm==1 && i==12) continue;
            tick=start+4*ttl-1;
            if (i==12 && arm==2) tick=start+4*ttl-ttl/2;
            if (i==12 && arm==8) tick=start+4*ttl+1;
            bind(owners[i],slots[i],NO,(i==12 && arm==3) ? length-4096 : length);
        }
        const BOOL protectedSlot=arm==0 || arm==5 || arm==6 || arm==7;
        assert(sweepAt(start+4*ttl));
        assert((owners[0]->_p010HostMapping!=nil)==protectedSlot);
        if (arm==0) {
            tick=start+6385405529ull;
            bind(owners[0],slots[0],YES,length);
            assert(!IOSurfaceIsInUse(slots[0]));
        } else if (arm==5) {
            tick=start+12*ttl-2;
            for (unsigned i=1;i<=12;++i) bind(owners[i],slots[i],YES,bytes);
            assert(sweepAt(tick+1) && owners[0]->_p010HostMapping);
            assert(sweepAt(tick+2) && !owners[0]->_p010HostMapping);
        } else if (arm==6) {
            const uint64_t limit=nvmtl_p010_mapping_import_cap();
            assert(nvmtl_p010_mapping_make_room_locked(limit-12*bytes,start+4*ttl));
            assert(!owners[0]->_p010HostMapping && g_p010_host_import_bytes==12*bytes);
        } else if (arm==7) {
            tick=start+4*ttl;
            bind(owners[0],slots[0],NO,bytes-4096);
            assert(g_p010_mapping_cache.count==14);
        }
        assert(!sweepAt(tick+2*ttl));
        assert(!g_p010_host_import_bytes && imports==frees);
    }
    for (unsigned i=0;i<14;++i) CFRelease(slots[i]);
    puts("PASS mature P010 rotation, expiry, pressure, inactive, geometry and clock boundaries");
}
static void runChecks(BOOL active) {
    assert(!!nvmtl_p010_mapping_active_sweep()==!!active);
    const uint64_t ttl=nvmtl_p010_mapping_idle_ns();
    IOSurfaceRef a=makeSurface(),b=makeSurface();
    NVMTLTexture *r=[NVMTLTexture new], *s=[NVMTLTexture new];
    tick=ttl;bind(r,a,NO,16384);
    tick=ttl*2-1;bind(s,b,NO,16384);
    assert(sweepAt(ttl*2));
    assert(g_p010_mapping_cache.count==(active?2u:1u));
    tick=ttl*2+1;bind(r,a,active,16384);
    assert(sweepAt(tick-1));
    assert(!sweepAt(tick+ttl));
    assert(!g_p010_host_import_bytes && imports==frees);
    if(active) {
        tick=ttl*5;bind(r,a,NO,16384);
        tick=ttl*9-2;bind(s,b,NO,16384);
        assert(sweepAt(tick+1));
        assert(g_p010_mapping_cache.count==2);
        assert(sweepAt(tick+2));
        assert(g_p010_mapping_cache.count==1);
        assert(!sweepAt(tick+ttl));
        tick=ttl*10;bind(r,a,NO,16384);
        tick+=ttl/2;bind(s,b,NO,16384);
        assert(sweepAt(tick+ttl/2));
        assert(g_p010_mapping_cache.count==1);
        assert(!sweepAt(tick+ttl));
        tick=ttl*12;bind(r,a,NO,16384);
        for(unsigned i=0;i<20;i++) {
            tick+=ttl+1;
            bind(s,b,i>0,16384);
            assert(sweepAt(tick+1));
            bind(r,a,YES,16384);
            assert(g_p010_mapping_cache.count==2);
        }
        assert(!sweepAt(tick+ttl));
        assert(!g_p010_host_import_bytes && imports==frees);
        tick+=ttl*2;bind(r,a,NO,16384);
        tick+=ttl;bind(s,b,NO,16384);
        entered=dispatch_semaphore_create(0);resume=dispatch_semaphore_create(0);
        dispatch_semaphore_t done=dispatch_semaphore_create(0);
        atomic_store(&blocked,1);
        uint64_t now=tick+ttl/2;
        tick=now;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{ @autoreleasepool {
            assert(nvmtl_p010_mapping_sweep_once());
            dispatch_semaphore_signal(done);
        }});
        assert(!dispatch_semaphore_wait(entered,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
        assert(atomic_load(&g_p010_host_import_bytes)==32768);
        tick=now+1;
        bind(s,b,YES,16384);
        dispatch_semaphore_signal(resume);
        assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
        assert(atomic_load(&g_p010_host_import_bytes)==16384);
        assert(!sweepAt(tick+ttl));
    }
    const uint64_t budget = nvmtl_p010_mapping_import_cap();
    tick+=ttl*2;
    bind(r,a,NO,16384);
    assert(!nvmtl_p010_mapping_make_room_locked(budget+1,tick));
    assert(g_p010_mapping_cache.count==1);
    tick++;
    bind(s,b,NO,16384);
    assert(nvmtl_p010_mapping_make_room_locked(budget-16384,tick));
    assert(g_p010_mapping_cache.count==1 && !r->_p010HostMapping);
    bind(s,b,YES,16384);
    assert(sweepAt(tick-1) && g_p010_mapping_cache.count==1);
    assert(!sweepAt(tick+ttl));
    assert(g_p010_host_import_bytes==0 && imports==frees);
    tick+=ttl*2;
    @autoreleasepool {
        bind(r,a,NO,16384);
        NVMTLP010HostMapping *current=r->_p010HostMapping;
        NVMTLP010FrameLease *lease=[[NVMTLP010FrameLease alloc]initWithSurface:a mapping:current];
        current=nil;
        assert(lease && IOSurfaceIsInUse(a));
        assert(!sweepAt(tick+ttl));
        assert(atomic_load(&g_p010_host_import_bytes)==16384);
        assert(!nvmtl_p010_mapping_make_room_locked(nvmtl_p010_mapping_import_cap(),tick+ttl));
        [lease releaseSurfaceUseCount];
        [lease releaseSurfaceUseCount];
        lease=nil;
    }
    assert(!g_p010_host_import_bytes && imports==frees);
    const NSUInteger cap=nvmtl_p010_mapping_cache_limit();
    IOSurfaceRef extra[36]={0};
    for(unsigned j=0;j<cap+3;j++){
        extra[j]=makeSurface();tick++;
        bind(r,extra[j],NO,16384);
        assert(g_p010_mapping_cache.count<=cap && g_p010_host_import_bytes<=nvmtl_p010_mapping_import_cap());
    }
    assert(!sweepAt(tick+ttl));
    for(unsigned j=0;j<cap+3;j++)CFRelease(extra[j]);
    assert(!g_p010_host_import_bytes && imports==frees);
    if (active) exerciseRing();
    CFRelease(a);CFRelease(b);
    printf("PASS active=%d cap=%lu imports=%u releases=%u\n",active,(unsigned long)cap,imports,frees);
}
int main(int argc,char **argv) { @autoreleasepool {
    assert(argc==2);runChecks(atoi(argv[1])!=0);
    return 0;
}}
