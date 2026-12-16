import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "plugin/nvmtl_vk.c").read_text()

def section(start, stop):
    i = src.index(start)
    return src[i:src.index(stop,i + len(start))]

defs = section("#define NVMTL_BUFPARK_N", "static int bpark_on(")
book = section("static int bpark_kind(", "static void bpark_free(")
take = section("static int bpark_resident(", "static void bpark_drain_private(")
retire = section("void nvmtl_vk_buffer_retire(nvk_buffer *b)\n{", "void nvmtl_vk_image_destroy(")
linear = section("static _Atomic uint64_t g_p010_linear_reused;", "static VkBuffer nvmtl_asyncplanes_copy_linear(")
if "static int nvmtl_p010_linear_mode(" in src:
    linear = section("static int nvmtl_p010_linear_mode(", "static int nvmtl_p010_allows_burst(") + linear
finish = section("static void nvmtl_asyncplanes_finish(void *context)\n{", "static int nvmtl_asyncplanes_reserve(")
assert finish.index("nvmtl_vk_submit_finish_traced") < finish.index("if (rc || g_state != 1)") < finish.index("return;") < finish.index("nvmtl_vk_buffer_retire(&au->linear)")
assert "if (bpark_take(size, host_visible, out, 0) == 0) return 0;" in src
support = r'''
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <vulkan/vulkan_core.h>
#include "nvmtl_vk.h"
#include "nvmtl_p010_linear.h"
enum { Size = 24883200 };
static _Atomic uint64_t g_buf_made, g_buf_gone, relabels, new_ranges, released;
static _Atomic int g_state=1, g_budget_stale, ready, start, hits;
static int enabled=1, g_bar1_off, pressure, budget, allocs, sysmem, failed;
static int bpark_on(void) { return enabled; }
static int nvmtl_p010_vtd_active(void) { return 1; }
static inline void nvlog(const char *fmt, ...) { (void)fmt; }
uint64_t nvmtl_perf_now(void) { return 0; }
void nvmtl_perf_note(int k, uint64_t t, uint64_t b) {
    assert((k==NVP_BUFNEW||k==NVP_BUFDEL) && !t && b>0);
}
static void nvmtl_live_add(nvk_buffer *b, uint32_t kind) {
    assert(kind==NVMTL_LV_BUFFER && b->buf && !b->reg);
    b->reg=123;
    ++new_ranges;
}
static void nvmtl_live_relabel(nvk_buffer *b, uint32_t kind) {
    assert(kind==NVMTL_LV_PARKED || kind==NVMTL_LV_BUFFER);
    if(kind==NVMTL_LV_BUFFER) { assert(b->reg==123); ++relabels; }
}
static void bpark_free(nvk_buffer *b) { assert(b->buf); ++released; }
static int nvmtl_vk_vram_wall0(size_t bytes, uint64_t *a,uint64_t *b,uint64_t *c,int *m) {
    assert(bytes==Size && !a && !b && !c && !m);
    ++budget;
    return pressure;
}
int nvmtl_vk_buffer_create(size_t bytes, int host, nvk_buffer *b) {
    ++allocs;
    assert(bytes==Size && !host);
    if(failed)return -1;
    *b=(nvk_buffer){.buf=(void *)0x1234,.mem=(void *)0x5678,.size=bytes,
        .alloc=24903680,.sysmem=sysmem,.budget_epoch=943,.sparse=1,.fresh=1};
    ++g_buf_made;
    return 0;
}
void nvmtl_vk_buffer_destroy(nvk_buffer *b) { assert(b->buf); ++released; memset(b,0,sizeof *b); }
typedef struct {
    unsigned direct, planes, burst;
    uint64_t offsets[2];
    size_t reserved_bytes,spans[2];
    nvk_buffer linear;
} nvmtl_asyncplanes;
'''
tests = r'''
static void *compete(void *arg) {
    nvk_buffer *out=arg;
    ++ready;
    while(!start) sched_yield();
    if(nvmtl_p010_reuse_linear(Size,out))++hits;
    return NULL;
}
static void cooldown(nvmtl_asyncplanes *au,nvk_image **pair) {
    int prev=budget;
    for (unsigned i=0;i<240;i++) {
        nvmtl_asyncplanes_prepare_linear(au,pair);
        assert(!au->linear.buf && budget==prev);
    }
}
int main(void) {
    assert(!setenv("NVMTL_P010_LINEAR_VRAM","1",1));
    nvk_image y={.w=3840,.h=2160,.bpp=2},uv={.w=1920,.h=1080,.bpp=4}, *pair[]={&y,&uv};
    nvmtl_asyncplanes au={.direct=1,.planes=2,.reserved_bytes=Size,.spans={16588800,8294400},.offsets={0,16588800}};
    nvmtl_asyncplanes_prepare_linear(&au,pair);
    assert(au.linear.buf && budget==1 && allocs==1 && !g_p010_linear_reused);
    nvk_buffer tmp={0};
    assert(!nvmtl_p010_reuse_linear(Size,&tmp));
    nvmtl_vk_buffer_retire(&au.linear);
    assert(g_bpark_n==1 && !au.linear.buf);
    assert(!nvmtl_p010_reuse_linear(Size-4,&tmp));
    assert(!nvmtl_p010_reuse_linear(4096,&tmp));
    assert(!nvmtl_p010_reuse_linear(Size,&g_bpark[0]));
    enabled=0;
    assert(!nvmtl_p010_reuse_linear(Size,&tmp));
    enabled=1;
    g_state=-1;
    assert(!nvmtl_p010_reuse_linear(Size,&tmp));
    g_state=1;g_budget_stale=1;
    assert(!nvmtl_p010_reuse_linear(Size,&tmp));
    g_budget_stale=0;
    nvk_buffer saved=g_bpark[0];
#define CHECK(field,value) do { g_bpark[0].field=(value); assert(!nvmtl_p010_reuse_linear(Size,&tmp)); assert(g_bpark_n==1&&!tmp.buf);g_bpark[0]=saved; } while(0)
    CHECK(buf,NULL);CHECK(mem,NULL);CHECK(alloc,Size-1);CHECK(pool,(void*)1);CHECK(placed,1);
    CHECK(imported,1);CHECK(poff,1);CHECK(moff,1);CHECK(bar1,1);CHECK(map,(void*)1);
    CHECK(sysmem,1);CHECK(lost_mem,(void*)1);CHECK(bind_lost,1);CHECK(parked_ns,0);
    CHECK(parked_ns,UINT64_MAX);
    assert(!bpark_resident(&saved,saved.parked_ns+NVMTL_BUFPARK_AGE_NS+1));
    assert(bpark_resident(&saved,saved.parked_ns+NVMTL_BUFPARK_AGE_NS));
    for(unsigned i=0;i<4096;i++) {
        nvmtl_asyncplanes_prepare_linear(&au,pair);
        assert(au.linear.buf==saved.buf && au.linear.mem==saved.mem && !au.linear.fresh);
        assert(!g_bpark_n && !g_bpark_bytes && au.linear.budget_epoch==943);
        assert(!nvmtl_p010_reuse_linear(Size,&tmp));
        nvmtl_vk_buffer_retire(&au.linear);
        assert(g_bpark_n==1 && g_bpark_bytes==saved.alloc);
    }
    assert(g_buf_made==4097 && g_buf_gone==4097 && g_p010_linear_reused==4096);
    assert(new_ranges==1 && relabels==4095 && budget==1 && allocs==1);
    pthread_t workers[16];nvk_buffer results[16]={{0}};
    for(unsigned i=0;i<16;i++)assert(!pthread_create(&workers[i],NULL,compete,&results[i]));
    while(ready!=16)sched_yield();
    start=1;
    unsigned found=0;
    for(unsigned i=0;i<16;i++){
        assert(!pthread_join(workers[i],NULL));
        if(results[i].buf) {
            assert(results[i].buf==saved.buf);
            found++;
        }
    }
    assert(hits==1 && found==1 && !g_bpark_n && !g_bpark_bytes);
    pressure=1;
    nvmtl_asyncplanes_prepare_linear(&au,pair);
    assert(!au.linear.buf && budget==2 && allocs==1);
    pressure=0;cooldown(&au,pair);
    failed=1;
    nvmtl_asyncplanes_prepare_linear(&au,pair);
    assert(!au.linear.buf && budget==3 && allocs==2);
    failed=0;cooldown(&au,pair);
    sysmem=1;
    nvmtl_asyncplanes_prepare_linear(&au,pair);
    assert(!au.linear.buf && budget==4 && allocs==3 && released==1);
    sysmem=0;cooldown(&au,pair);
    nvmtl_asyncplanes_prepare_linear(&au,pair);
    assert(au.linear.buf && budget==5 && allocs==4);
    nvmtl_vk_buffer_retire(&au.linear);
    assert(!bpark_take(Size,0,&tmp,0) && tmp.buf==saved.buf && !g_bpark_n);
    puts("PASS 4096 exact local reuses, stable charge and registry, 16 competing takers, pressure, cooldown, size, age, placement and binding exclusions");
}
'''

with tempfile.TemporaryDirectory() as td:
    c=Path(td)/'park.c'
    exe=Path(td)/'park'
    po=section('#define NVMTL_POOL_MAX ', '\n')
    c.write_text('\n'.join((support, po, defs, book, take, retire, linear, tests)))
    for flags in (['-O2'],['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all'],['-O1','-fsanitize=thread']):
        subprocess.run(['xcrun','clang','-Wall','-Wextra','-Werror',*flags,'-I',str(Path.home()/'Vulkan-Headers/include'),'-I',str(root/'plugin'),str(c),'-o',str(exe)],check=True)
        print(' '.join(flags),flush=True)
        subprocess.run([str(exe)],check=True,timeout=30,env={**os.environ,'TSAN_OPTIONS':'halt_on_error=1'})
