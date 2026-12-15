from pathlib import Path
import os,subprocess,tempfile
root=Path(__file__).resolve().parents[1]
source=(root/'plugin/NVMTLDevice.m').read_text()
start=source.index('#define NVMTL_VRAM_KEEP_N ')
cache=source[start:source.index('static int nvmtl_surface_image_create(',start)]
fixture=r'''
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <stdatomic.h>
#include <stdint.h>
#include <assert.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
struct __IOSurface { unsigned id; size_t size; atomic_uint refs,removed,released; };
typedef struct { void *buf,*map;size_t size; } nvk_buffer;
static dispatch_semaphore_t ready;
static _Atomic unsigned timeoutCount,started;
static struct __IOSurface surfaces[2400];
static void drop(nvk_buffer *b){
    IOSurfaceRef s=b->buf;
    assert(s && !atomic_fetch_add(&s->removed,1));
    memset(b,0,sizeof *b);
}
static void finish(IOSurfaceRef s){
    assert(s && atomic_load(&s->removed)==1);
    if(s->id==1){
        atomic_fetch_add(&started,1);
        if(dispatch_semaphore_wait(ready,dispatch_time(DISPATCH_TIME_NOW,100*NSEC_PER_MSEC)))
            atomic_fetch_add(&timeoutCount,1);
    }
    assert(!atomic_fetch_add(&s->released,1));
    assert(atomic_fetch_sub(&s->refs,1)==1);
}
static int nvmtl_vk_surface_vram(uint32_t i,uint32_t p,size_t n,nvk_buffer *out){return -1;}
static void nvmtl_vk_buffer_destroy(nvk_buffer *b){drop(b);}
static void nvmtl_vk_host_pages_drop(nvk_buffer *b){drop(b);}
#define nvlog(...) ((void)0)
#define IOSurfaceGetID(s) ((s)->id)
#define IOSurfaceGetAllocSize(s) ((s)->size)
#define CFRetain(s) atomic_fetch_add(&(s)->refs,1)
#define CFRelease(s) finish(s)
#define dispatch_after(a,b,c) ((void)0)
'''
cases=r'''
static IOSurfaceRef create(unsigned i,size_t size){
    IOSurfaceRef s=surfaces+i;
    s->id=i;s->size=size;atomic_store(&s->refs,1);
    return s;
}
static void park(unsigned i) {
    IOSurfaceRef s=create(i,1<<20);
    nvk_buffer vb={s,NULL,s->size};
    nvmtl_vram_keep_put(1,s,0,&vb,nvmtl_vram_keep_now());
    assert(!vb.buf && atomic_fetch_sub(&s->refs,1)==2);
}
static void removeEntry(unsigned i,size_t size) {
    IOSurfaceRef s=create(i,size);
    nvmtl_vram_kept e={.surf=s,.vb={s,NULL,size},.host=i&1};
    nvmtl_vram_keep_release(&e);
    assert(!e.vb.buf && atomic_load(&s->removed)==1);
}
int main(int argc,char **argv){@autoreleasepool{
    const int deferred=argc==1;
    ready=dispatch_semaphore_create(0);
    park(1);
    const uint64_t t=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    park(2);
    dispatch_semaphore_signal(ready);
    const uint64_t elapsed=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-t;
#ifndef CONTROL
    if(deferred)dispatch_sync(nvmtl_surface_release_queue(),^{});
#endif
    assert(atomic_load(&started)==1 && atomic_load(&timeoutCount)==!deferred);
    assert(atomic_load(&surfaces[1].released)==1);
    printf("PASS deferred=%d timeout=%u return_us=%.3f\n",deferred,atomic_load(&timeoutCount),elapsed/1000.0);
#ifndef CONTROL
    if(!deferred){assert(!nvmtl_surface_release_queue());return 0;}
    dispatch_queue_t q=nvmtl_surface_release_queue();
    dispatch_suspend(q);
    removeEntry(3,0);
    removeEntry(4,nvmtl_release_budget+1);
    assert(atomic_load(&surfaces[3].released) && atomic_load(&surfaces[4].released));
    for(unsigned i=5;i<38;++i)removeEntry(i,4096);
    assert(nvmtl_release_pending==32 && nvmtl_release_bytes==32*4096);
    assert(atomic_load(&surfaces[37].released)==1 && !atomic_load(&surfaces[5].released));
    dispatch_resume(q);dispatch_sync(q,^{});
    assert(!nvmtl_release_bytes&&!nvmtl_release_pending);
    dispatch_suspend(q);
    removeEntry(38,nvmtl_release_budget);
    removeEntry(39,1);
    assert(nvmtl_release_pending==1 && nvmtl_release_bytes==nvmtl_release_budget);
    assert(!atomic_load(&surfaces[38].released)&&atomic_load(&surfaces[39].released)==1);
    dispatch_resume(q);dispatch_sync(q,^{});
    dispatch_apply(2000,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t k){
        removeEntry((unsigned)k+40,(k%5+1)*1048576);
    });
    dispatch_sync(q,^{});
    assert(!nvmtl_release_pending&&!nvmtl_release_bytes);
    for(unsigned i=3;i<2040;++i)assert(surfaces[i].removed==1&&surfaces[i].released==1&&!surfaces[i].refs);
    assert(surfaces[2].refs==1 && !surfaces[2].removed && !surfaces[2].released);
    pthread_mutex_lock(&g_vram_kept_lock);
    nvmtl_vram_kept last=nvmtl_vram_keep_take_at(0);
    pthread_mutex_unlock(&g_vram_kept_lock);
    nvmtl_vram_keep_release(&last);
    dispatch_sync(q,^{});
    assert(surfaces[2].removed==1&&surfaces[2].released==1&&!surfaces[2].refs);
    assert(!g_vram_kept_n&&!g_vram_kept_bytes);
    puts("PASS 32 refs, 64 MiB, empty and oversized fallback, 2000 racing releases, one release per mapping");
#endif
    return 0;
}}
'''
with tempfile.TemporaryDirectory()as d:
 p=Path(d)
 f=p/'release.m'
 f.write_text(fixture+cache+cases)
 exe=p/'release'
 args=['xcrun','clang','-fobjc-arc','-O2','-framework','Foundation','-fno-sanitize-recover=all']
 if os.getenv('SANITIZER'):args+=['-fsanitize='+os.environ['SANITIZER']]
 subprocess.run(args+[str(f),'-o',str(exe)],check=True)
 for name in ['off','release']:
    env=dict(os.environ,NVMTL_VRAM_KEEP='1',NVMTL_VRAM_KEEP_MB='1',NVMTL_WS_RELEASE_QUEUE=name)
    subprocess.run([str(exe)]+(['control']if name=='off'else[]),env=env,timeout=5,check=True)
