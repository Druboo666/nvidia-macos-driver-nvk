from pathlib import Path
import os, subprocess, tempfile

root=Path(__file__).resolve().parents[1]
text=(root/'plugin/NVMTLObjects.m').read_text()
def extract(name):
    a=text.index(name)
    return text[a:text.index('\n}',a)+2]
helpers=extract('static id nvmtl_surface_sync(')+'\n'+extract('static void nvmtl_surface_remark_try(')+'\n'+extract('static void nvmtl_surface_remark_later(')
fixture=r'''
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <assert.h>
#include <dispatch/dispatch.h>
#include <stdint.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
typedef struct { unsigned sid; _Atomic unsigned seed; } Probe;
@interface NVMTLTexture:NSObject {
@public Probe *_surf; NSUInteger _plane; unsigned _surfSeed, _surfGen;
}
@end
@implementation NVMTLTexture
@end
static Probe surf[10];
static _Atomic unsigned tries[10], published[10];
static _Atomic int busy[10];
static dispatch_semaphore_t mark_event[10];
static unsigned IOSurfaceGetID(Probe *s){return s->sid;}
static unsigned IOSurfaceGetSeed(Probe *s){return atomic_load(&s->seed);}
static int nvmtl_vk_surface_dirty_try(unsigned sid,unsigned plane) {
    assert(sid<10 && plane<2);
    int result=atomic_load(&busy[sid]);
    unsigned count=atomic_fetch_add(&tries[sid],1)+1;
    if(!result)atomic_fetch_add(&surf[sid].seed,1);
    if(count==1 || count==50)dispatch_semaphore_signal(mark_event[sid]);
    return result;
}
static unsigned nvmtl_vram_tag_bump(Probe *s,unsigned plane,unsigned seed){
    assert(plane<2 && IOSurfaceGetSeed(s)==seed);
    return atomic_fetch_add(&published[s->sid],1)+1;
}
static NVMTLTexture *make(unsigned i,NSUInteger plane){
    NVMTLTexture *a=[NVMTLTexture new];
    a->_surf=&surf[i];a->_surfSeed=IOSurfaceGetSeed(a->_surf);a->_plane=plane;
    return a;
}
static void await(unsigned i) {
    assert(!dispatch_semaphore_wait(mark_event[i],dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)));
}
'''
checks=r'''
int main(void){ @autoreleasepool {
    for(unsigned i=0;i<10;++i){surf[i].sid=i;atomic_store(&surf[i].seed,81);mark_event[i]=dispatch_semaphore_create(0);}
    NVMTLTexture *a=make(1,0),*b=make(2,0);
    atomic_store(&busy[1],1);
    nvmtl_surface_remark_later(a,81);
    await(1);
    uint64_t start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    nvmtl_surface_remark_later(b,81);
    await(2);
    const uint64_t end=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const unsigned at=atomic_load(&tries[1]);
    printf("delivery_us=%.3f competing_attempts=%u\n",(end-start)/1e3,at);fflush(stdout);
#ifdef BASELINE
    assert(at==50);
    return 0;
#else
    assert(at<50);
#endif
    await(1);
    usleep(8000);
    assert(atomic_load(&tries[1])==50 && !atomic_load(&published[1]));
    assert(atomic_load(&tries[2])==1 && atomic_load(&published[2])==1);
    @synchronized(nvmtl_surface_sync(b)){assert(b->_surfGen==1 && b->_surfSeed==82);}
    NVMTLTexture *changed=make(3,0),*refused=make(4,0),*retry=make(5,0);
    atomic_store(&busy[3],1);atomic_store(&busy[4],-1);atomic_store(&busy[5],1);
    nvmtl_surface_remark_later(changed,81);await(3);
    atomic_store(&surf[3].seed,110);
    nvmtl_surface_remark_later(refused,81);await(4);
    nvmtl_surface_remark_later(retry,81);await(5);
    atomic_store(&busy[5],0);
    for(int i=0;i<400 && !atomic_load(&published[5]);i++)usleep(500);
    assert(!atomic_load(&published[3])&&!atomic_load(&published[4])&&atomic_load(&published[5])==1);
    assert(atomic_load(&tries[3])<50 && atomic_load(&tries[4])==1 && atomic_load(&tries[5])>=2);
    NVMTLTexture *stale=make(6,0), *sentinel=make(7,0);
    @synchronized(nvmtl_surface_sync(stale)){
        nvmtl_surface_remark_later(stale,81);await(6);
        usleep(6000);
        atomic_store(&surf[6].seed,99);
    }
    nvmtl_surface_remark_later(sentinel,81);await(7);
    assert(!atomic_load(&published[6]));
    NVMTLTexture *left=make(8,0),*right=make(8,0),*different=make(8,1);
    dispatch_apply(20000,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t k){
        @autoreleasepool {
            id one=nvmtl_surface_sync(k%2?right:left);
            assert(one==nvmtl_surface_sync(left) && one==nvmtl_surface_sync(right));
            assert(one!=nvmtl_surface_sync(different));
        }
    });
    __weak NVMTLTexture *weak;
    @autoreleasepool {
        NVMTLTexture *owned=make(9,0);weak=owned;atomic_store(&busy[9],1);
        nvmtl_surface_remark_later(owned,81);await(9);
    }
    assert(weak);
    atomic_store(&busy[9],0);
    for(int i=0;i<500 && weak!=nil;i++)usleep(500);
    assert(!weak && atomic_load(&published[9])==1);
    puts("PASS independent delivery, 50 attempts, stale and refused work, alias ownership and release");
}return 0;}
'''
with tempfile.TemporaryDirectory()as tmp:
 p=Path(tmp)
 (p/'check.m').write_text(fixture+helpers+checks)
 args=['xcrun','clang','-O2','-fobjc-arc','-framework','Foundation','-fno-sanitize-recover=all']
 if os.getenv('SANITIZER'):args+=['-fsanitize='+os.environ['SANITIZER']]
 subprocess.run(args+[str(p/'check.m'),'-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)
