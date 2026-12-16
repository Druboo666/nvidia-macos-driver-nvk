from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
vk = (root / 'plugin/nvmtl_vk.c').read_text()
start = vk.index('static _Atomic int g_surfin_linear_busy;')
end = vk.index('static int nvmtl_surfin_run_host(', start)
body = vk[start:end]
test = r'''
#include <assert.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>
#include "nvmtl_surfin_linear.h"

typedef struct { void *buf; size_t size; int sysmem, imported; } nvk_buffer;
typedef struct { unsigned w, h, bpp, linear, sysmem, usage, placed; void *mem; size_t hz_off, hz_len; } nvk_image;
typedef struct { nvk_image *img; size_t row_bytes; } nvmtl_host_upload_item;
typedef struct { void *cb; } nvk_cmdbuf;
typedef struct { int queue_submit_attempted; } nvmtl_inflight;
typedef int io_service_t;
typedef int CFMutableDictionaryRef;
typedef void *VkBuffer;
typedef struct { size_t bufferOffset; } VkBufferImageCopy;
typedef struct { size_t srcOffset, dstOffset, size; } VkBufferCopy;
typedef struct {
    int tag;
    void *next;
    int srcAccessMask, dstAccessMask;
    unsigned srcFamily, dstFamily;
    void *buffer;
    size_t offset, size;
} VkBufferMemoryBarrier;
enum {
    kIOMainPortDefault = 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
    VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
    VK_QUEUE_FAMILY_IGNORED, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
    VK_ACCESS_TRANSFER_WRITE_BIT
};
static int vtd = 1, port_calls, released, cache = 1, allocated, destroyed, retired;
static int pressure, refused, sysmem, begin, submitted, finish, sequence, main_path;
static uint64_t tick;
static CFMutableDictionaryRef IOServiceMatching(const char *name) {
    assert(!strcmp(name, "AppleVTD"));
    return 1;
}
static int IOServiceGetMatchingService(int port, int match) {
    assert(port == kIOMainPortDefault && match);
    ++port_calls;
    return vtd;
}
static void IOObjectRelease(int port) { assert(port == 1); ++released; }
#define getprogname() "WindowServer"
#define clock_gettime_nsec_np(clock) (tick)
#define nvlog(...) ((void)0)
#define os_log_with_type(...) ((void)0)
static int nvmtl_compositor_wait_trace_enabled(void) { return 0; }
static int bpark_on(void) { return cache; }
static int nvmtl_copy_aspect(const nvk_image *img) { return VK_IMAGE_ASPECT_COLOR_BIT; }
static int nvmtl_vk_vram_wall0(size_t s, void *a, void *b, void *c, void *d) { return pressure; }
static int nvmtl_vk_buffer_create(size_t n, int visible, nvk_buffer *b) {
    assert(!visible);
    ++allocated;
    if (refused) return -1;
    *b = (nvk_buffer){ (void *)2, n, sysmem, 0 };
    return 0;
}
static void nvmtl_vk_buffer_destroy(nvk_buffer *b) { assert(b->sysmem); ++destroyed; }
static void nvmtl_vk_buffer_retire(nvk_buffer *b) {
    assert(!b->sysmem && b->buf);
    ++retired;
    *b = (nvk_buffer){0};
}
static void pvkCmdPipelineBarrier(void *cb, int src, int dst, unsigned flags, unsigned mc, void *m,
                                  unsigned count, const VkBufferMemoryBarrier *bar, unsigned ic, void *i) {
    assert(count == 1 && dst == VK_PIPELINE_STAGE_TRANSFER_BIT);
    assert(bar->size == 33177600 && bar->dstAccessMask == VK_ACCESS_TRANSFER_READ_BIT);
    if (!sequence) {
        assert(src == VK_PIPELINE_STAGE_HOST_BIT && bar->srcAccessMask == VK_ACCESS_HOST_WRITE_BIT);
        assert(bar->buffer == (void *)1 && bar->offset == 256);
    } else {
        assert(sequence == 2 && src == dst && bar->srcAccessMask == VK_ACCESS_TRANSFER_WRITE_BIT);
        assert(bar->buffer == (void *)2 && !bar->offset);
    }
    ++sequence;
}
static void pvkCmdCopyBuffer(void *cb, void *src, void *dst, unsigned n, const VkBufferCopy *copy) {
    assert(sequence == 1 && src == (void *)1 && dst == (void *)2 && n == 1);
    assert(copy->srcOffset == 256 && !copy->dstOffset && copy->size == 33177600);
    ++sequence;
}
static int nvmtl_vk_submit_wait_at(nvk_cmdbuf *c, const char *name) { ++main_path; return 0; }
static int nvmtl_vk_submit_begin_at(nvk_cmdbuf *c, nvmtl_inflight *f, const char *name) {
    f->queue_submit_attempted = submitted;
    return begin;
}
static int nvmtl_vk_submit_finish(nvmtl_inflight *f) { assert(f->queue_submit_attempted); return finish; }
''' + body + r'''
int main(int argc, char **argv) {
    assert(argc == 2);
    const size_t frame = 33177600, cap = 32u << 20;
    assert(nvmtl_surfin_linear_span(frame, 0, 15360, 3840, 2160) == frame);
    assert(nvmtl_surfin_linear_span(cap, 256, 15488, 3840, 2160) == frame + 2159 * 128);
    assert(!nvmtl_surfin_linear_span(frame, 4, 15360, 3840, 2160));
    assert(!nvmtl_surfin_linear_span(cap, 1, 15360, 3840, 2160));
    assert(!nvmtl_surfin_linear_span(cap, 0, 15361, 3840, 2160));
    assert(!nvmtl_surfin_linear_span(frame, 0, 15356, 3840, 2160));
    assert(!nvmtl_surfin_linear_span(cap, 0, 4096, 1024, 2048));
    assert(!nvmtl_surfin_linear_span(cap + 4, 0, 16384, 4096, 2049));
    assert(!nvmtl_surfin_linear_span(SIZE_MAX, 0, 4, SIZE_MAX, 0));
    assert(!nvmtl_surfin_linear_span(SIZE_MAX, 0, 4, SIZE_MAX, 1));
    assert(!nvmtl_surfin_linear_span(SIZE_MAX, 0, 4, 1, SIZE_MAX));
    assert(!nvmtl_surfin_linear_span(SIZE_MAX, SIZE_MAX - 3, 15360, 3840, 2160));
    assert(!nvmtl_surfin_linear_selected(NULL, NULL, NULL));
    assert(!nvmtl_surfin_linear_selected("0", "WindowServer", nvmtl_surfin_vtd_active));
    assert(!nvmtl_surfin_linear_selected("applevtd", "Safari", nvmtl_surfin_vtd_active));
    assert(!nvmtl_surfin_linear_selected("applevtd", "WindowServerX", nvmtl_surfin_vtd_active));
    assert(!nvmtl_surfin_linear_selected("applevtd", "WindowServer", NULL));
    assert(nvmtl_surfin_linear_selected("1", NULL, NULL) && !port_calls);
    vtd = 0;
    assert(!nvmtl_surfin_linear_selected("applevtd", "WindowServer", nvmtl_surfin_vtd_active));
    assert(port_calls == 1 && released == 0);
    vtd = 1;
    nvk_image img = {3840, 2160, 4, 0, 0, VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    nvmtl_host_upload_item item = { &img, 15360 };
    nvk_buffer host = {(void *)1, cap, 0, 1}, tmp = {0}, other = {0};
    nvk_cmdbuf cmd = {0};
    VkBufferImageCopy r = {256};
#define TAKE(x) nvmtl_surfin_linear_acquire(&(x), &item, &host, 256)
    host.imported = 0; TAKE(tmp); host.imported = 1;
    img.bpp = 2; TAKE(tmp); img.bpp = 4;
    img.linear = 1; TAKE(tmp);
    img.placed = 1; TAKE(tmp);
    img.mem = (void *)3; img.hz_len = frame - 1; TAKE(tmp);
    img.hz_len = frame; img.hz_off = 32; TAKE(tmp);
    img.hz_off = 0; img.linear = 2; TAKE(tmp); img.linear = 0;
    img.sysmem = 1; TAKE(tmp); img.sysmem = 0;
    img.usage = 0; TAKE(tmp); img.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    cache = 0; TAKE(tmp); cache = 1;
    assert(!allocated && !tmp.buf && port_calls == 2 && released == 1);
    pressure = 1; TAKE(tmp); pressure = 0;
    ++tick; TAKE(tmp); assert(!allocated && !tmp.buf);
    tick += 1000000000; refused = 1; TAKE(tmp); refused = 0;
    assert(!tmp.buf && allocated == 1 && !g_surfin_linear_busy);
    tick += 1000000000; sysmem = 1; TAKE(tmp); sysmem = 0;
    assert(!tmp.buf && allocated == 2 && destroyed == 1 && !g_surfin_linear_busy);
    assert(nvmtl_surfin_linear_copy(&cmd, host.buf, &tmp, &r) == host.buf && r.bufferOffset == 256);
    assert(nvmtl_surfin_submit_host(&cmd, &tmp) == 0 && main_path == 1);
    tick += 1000000000; TAKE(tmp); TAKE(other);
    assert(tmp.buf && !other.buf && allocated == 3 && g_surfin_linear_busy);
    assert(nvmtl_surfin_linear_copy(&cmd, host.buf, &tmp, &r) == tmp.buf && !r.bufferOffset && sequence == 3);
    begin = -1;
    assert(nvmtl_surfin_submit_host(&cmd, &tmp) == -1 && retired == 1 && !g_surfin_linear_busy);
    img.linear = 1; TAKE(tmp); begin = 0; submitted = 1;
    assert(tmp.buf && allocated == 4);
    assert(nvmtl_surfin_submit_host(&cmd, &tmp) == 0 && retired == 2 && !g_surfin_linear_busy);
    TAKE(tmp);
    if (!strcmp(argv[1], "failure")) begin = -4;
    else finish = -2;
    assert(nvmtl_surfin_submit_host(&cmd, &tmp) < 0 && retired == 2 && g_surfin_linear_busy);
    TAKE(other);
    assert(!other.buf && main_path == 1 && port_calls == 2);
    puts("PASS layout, process, pressure, contention, barriers, completion and uncertain ownership");
}
'''
with tempfile.TemporaryDirectory() as name:
    source = Path(name) / 'trial.c'
    exe = Path(name) / 'trial'
    source.write_text(test)
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Werror', '-O2',
                    '-I', str(root / 'plugin'), str(source), '-o', str(exe)], check=True)
    for mode in ('failure', 'timeout'):
        subprocess.run([str(exe), mode], env={**os.environ, 'NVMTL_SURFIN_LINEAR_VRAM': 'applevtd'},
                       check=True, timeout=5)
