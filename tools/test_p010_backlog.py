import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "plugin/nvmtl_vk.c").read_text()

def block(start, stop):
    i = src.index(start)
    return src[i:src.index(stop,i+len(start))]

caps = block('#define NVMTL_ASYNC_PLANES_MAX_COUNT', 'typedef struct nvmtl_asyncplanes ')
ready = block('static int nvmtl_p010_linear_mode(', 'static void nvmtl_p010_burst_note(')
claim = block('static int nvmtl_asyncplanes_reserve(', 'static void nvmtl_asyncplanes_release_reservation(')
release = block('static void nvmtl_asyncplanes_budget_release_locked(', 'static void nvmtl_asyncplanes_remove_locked(')
direct = block('int nvmtl_vk_image_copy_p010_source_planes_async_traced(', 'static void nvmtl_asyncplanes_wait_image(VkImage img)\n{')
assert direct.index('spans[p] >') < direct.index('nvmtl_p010_allows_burst(') < direct.index('nvmtl_asyncplanes_reserve(au, lease.buffer->size, 1, allow_burst)')
assert 'if (!au->direct || au->burst || !nvmtl_p010_pair(' in src
assert 'if (au->burst) nvmtl_p010_burst_note(1, au->reserved_bytes);' in src
setup = r'''
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <vulkan/vulkan_core.h>
#include "nvmtl_vk.h"
#include "nvmtl_p010_linear.h"
typedef struct { unsigned direct, burst; size_t reserved_bytes; } nvmtl_asyncplanes;
static pthread_mutex_t g_asyncplanes_mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_asyncplanes_direct_count, g_asyncplanes_snapshot_count;
static uint64_t g_asyncplanes_direct_bytes, g_asyncplanes_snapshot_bytes;
static int reuse = 1;
static int bpark_on(void) { return reuse; }
static int nvmtl_p010_vtd_active(void) { return 1; }
'''
cases = r'''
enum { size = 24883200, N = 16 };
static _Atomic int ready, start;
static nvmtl_asyncplanes tasks[N];
static void *race(void *arg) {
    ++ready;
    while (!start) sched_yield();
    nvmtl_asyncplanes_reserve(arg,size,1,1);
    return NULL;
}
static void give_back(nvmtl_asyncplanes *au) {
    assert(au->reserved_bytes);
    pthread_mutex_lock(&g_asyncplanes_mutex);
    nvmtl_asyncplanes_budget_release_locked(au);
    pthread_mutex_unlock(&g_asyncplanes_mutex);
    *au = (nvmtl_asyncplanes){0};
}
int main(int argc, char **argv) {
    assert(argc==2);
    const int live = atoi(argv[1]);
    nvk_image y={.w=3840,.h=2160,.bpp=2},uv={.w=1920,.h=1080,.bpp=4};
    nvk_image *pair[2]={&y,&uv};
    nvk_buffer b={.size=size};
    nvmtl_p010_source_lease lease={.buffer=&b,.offsets={0,16588800}};
    size_t spans[2]={16588800,8294400};
    assert(nvmtl_p010_allows_burst(pair,2,&lease,spans)==live);
    assert(!nvmtl_p010_allows_burst(pair,1,&lease,spans));
    reuse=0;
    assert(!nvmtl_p010_allows_burst(pair,2,&lease,spans));
    reuse=1;
    uv.w++;
    assert(!nvmtl_p010_allows_burst(pair,2,&lease,spans));
    uv.w--;
    b.size=(32u<<20)+1;
    assert(!nvmtl_p010_allows_burst(pair,2,&lease,spans));
    b.size=size;
    lease.offsets[1]--;
    assert(!nvmtl_p010_allows_burst(pair,2,&lease,spans));
    lease.offsets[1]++;
    spans[1]++;
    assert(!nvmtl_p010_allows_burst(pair,2,&lease,spans));
    spans[1]--;
    nvmtl_asyncplanes a[9]={{0}};
    assert(nvmtl_asyncplanes_reserve(a,0,1,1));
    assert(nvmtl_asyncplanes_reserve(a,SIZE_MAX,1,1));
    for(unsigned i=0;i<2;i++)assert(!nvmtl_asyncplanes_reserve(&a[i],size,1,0) && !a[i].burst);
    assert(nvmtl_asyncplanes_reserve(&a[2],size,1,0));
    assert(!nvmtl_asyncplanes_reserve(&a[2],size,1,1) && a[2].burst);
    assert(!nvmtl_asyncplanes_reserve(&a[3],size,1,1) && a[3].burst);
    assert(nvmtl_asyncplanes_reserve(&a[4],size,1,1));
    assert(g_asyncplanes_direct_count==4 && g_asyncplanes_direct_bytes==4u*size);
    give_back(&a[0]);
    assert(nvmtl_asyncplanes_reserve(&a[0],size,1,0));
    for(unsigned i=1;i<=3;i++)give_back(&a[i]);
    assert(!g_asyncplanes_direct_count&&!g_asyncplanes_direct_bytes);
    assert(!nvmtl_asyncplanes_reserve(&a[0],64u<<20,1,0));
    assert(!nvmtl_asyncplanes_reserve(&a[1],48u<<20,1,0));
    assert(nvmtl_asyncplanes_reserve(&a[2],size,1,1));
    assert(!nvmtl_asyncplanes_reserve(&a[2],16u<<20,1,1));
    assert(nvmtl_asyncplanes_reserve(&a[3],1,1,1));
    for(unsigned i=0;i<8;i++)assert(!nvmtl_asyncplanes_reserve(&tasks[i],16u<<20,0,0)&&!tasks[i].burst);
    assert(nvmtl_asyncplanes_reserve(&tasks[8],1,0,0));
    assert(g_asyncplanes_snapshot_bytes==(128u<<20)&&g_asyncplanes_direct_bytes==(128u<<20));
    for(unsigned i=0;i<8;i++)give_back(&tasks[i]);
    for(unsigned i=3;i--;)give_back(&a[i]);
    pthread_t workers[N];
    for(unsigned i=0;i<N;i++)assert(!pthread_create(&workers[i],NULL,race,&tasks[i]));
    while(ready!=N)sched_yield();
    start=1;
    unsigned got=0,burst=0;
    for(unsigned i=0;i<N;i++){
        assert(!pthread_join(workers[i],NULL));
        if(tasks[i].reserved_bytes){got++;burst+=tasks[i].burst;}
    }
    assert(got==4&&burst==2);
    for(unsigned i=0;i<N;i++)if(tasks[i].reserved_bytes)give_back(&tasks[i]);
    assert(!g_asyncplanes_direct_count&&!g_asyncplanes_direct_bytes);
    assert(!g_asyncplanes_snapshot_count&&!g_asyncplanes_snapshot_bytes);
    printf("PASS backlog eligibility=%d, direct and snapshot limits, 16 contenders, balanced releases\n",live);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as folder:
    p = Path(folder)
    source = p/'test.c'
    output = p/'slots'
    source.write_text('\n'.join((setup,caps,ready,claim,release,cases)))
    for extra in (['-O2'],['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all'],['-O1','-fsanitize=thread']):
        subprocess.run(['xcrun','clang','-Wall','-Wextra','-Werror',*extra,'-I',str(Path.home()/'Vulkan-Headers/include'),'-I',str(root/'plugin'),str(source),'-o',str(output)],check=True)
        print(' '.join(extra),flush=True)
        for profile,on,expected in [('dual-pool-ring','1','1'),('dual-pool-ring','0','0'),('other','1','0'),('pool-ring','1','0'),('dual-pool-ring','applevtd','0')]:
            env={**os.environ,'NVMTL_P010_MAPPING_PROFILE':profile,'NVMTL_P010_LINEAR_VRAM':on,'TSAN_OPTIONS':'halt_on_error=1'}
            subprocess.run([str(output),expected],env=env,timeout=30,check=True)
