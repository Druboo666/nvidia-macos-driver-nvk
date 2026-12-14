#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEVC_SURFACES = 16, RM_CLS_NVDEC = 1, pictures = 16, local_allocations = 21, reset_count = 21 };
typedef struct { struct { struct { int device_id; } pci_info; } card; int cls; } Rm;
typedef struct { size_t size; uint64_t gpu; void *cpu; bool sysmem; int id; } RmMem;
typedef struct { bool open; } Chan;
typedef struct {
    struct HevcLocal *local;
    unsigned maxH;
    size_t pitch;
    Rm *rm;
    RmMem filter, coloc, intra, luma[pictures], chroma[pictures];
} HevcDec;
static int allocations, fail_alloc, copies, fail_copy, channels, live, bad_address;
static bool no_channel;
static void *buffers[96];
static size_t sizes[96];
static int rm_class(Rm *r, int cls)
{
    assert(cls == RM_CLS_NVDEC);
    return r->cls;
}
static int rm_mem_alloc(Rm *r, RmMem *m, size_t n, size_t align, bool sys, bool cpu, bool gpu)
{
    assert(r && n > 0 && n < (1u << 20) && align == 4096 && sys == cpu && gpu);
    int id = ++allocations;
    assert(id < 96 && !buffers[id]);
    ++live;
    buffers[id] = malloc(n);
    assert(buffers[id]);
    memset(buffers[id], 0xaa, n);
    sizes[id] = n;
    *m = (RmMem){n, (uint64_t)id << 20, cpu ? buffers[id] : NULL, sys, id};
    if (id == bad_address) m->gpu |= 1;
    return id == fail_alloc;
}
static void rm_mem_free(Rm *r, RmMem *m)
{
    if (!m->id) return;
    assert(r && buffers[m->id] && live > 0);
    free(buffers[m->id]);
    buffers[m->id] = NULL;
    --live;
    *m = (RmMem){0};
}
static bool hevc_ce_open(Rm *r, Chan *c, RmMem *f)
{
    if (rm_mem_alloc(r, f, 4096, 4096, true, true, true)) return false;
    c->open = true;
    ++channels;
    return !no_channel;
}
static void chan_destroy(Chan *c)
{
    if (c->open) --channels;
    c->open = false;
}
static unsigned char *at(uint64_t address, size_t n)
{
    size_t id = address >> 20, offset = address & 0xfffff;
    assert(id && id < 96 && buffers[id] && offset + n <= sizes[id]);
    return (unsigned char *)buffers[id] + offset;
}
static bool hevc_ce_copy(Chan *c, RmMem *f, uint32_t *serial, const RmMem *s, const RmMem *d, size_t n)
{
    assert(c->open && f->cpu && n && n <= s->size && n <= d->size && n < (1u << 20));
    if (++copies == fail_copy) return false;
    ++*serial;
    memcpy(at(d->gpu, n), at(s->gpu, n), n);
    return true;
}
static bool hevc_ce_clear_many(Chan *c, RmMem *f, uint32_t *serial, const RmMem *src,
                               const RmMem **dest, unsigned count)
{
    assert(c->open && f->cpu && count && count<=24);
    for (unsigned i=0; i<count; ++i) {
        const RmMem *part = dest[i];
        assert(part->gpu && part->size && !part->sysmem && part->size<=src->size);
        if (++copies==fail_copy) return false;
        memset(at(part->gpu, part->size), 0, part->size);
    }
    ++*serial;
    return true;
}
#include "hevc_local.inc"
static Rm gpu = { .card.pci_info.device_id = 0x2206, .cls = 0xc7b0 };
static HevcDec setup(void)
{
    assert(!live && !channels && !hevc_local_in_use);
    allocations = fail_alloc = copies = fail_copy = bad_address = 0;
    no_channel = false;
    HevcDec d = { .rm = &gpu };
    assert(!rm_mem_alloc(&gpu, &d.filter, 4096, 4096, true, true, true));
    assert(!rm_mem_alloc(&gpu, &d.coloc, 28672, 4096, true, true, true));
    assert(!rm_mem_alloc(&gpu, &d.intra, 4096, 4096, true, true, true));
    return d;
}
static void cleanup(HevcDec *d)
{
    hevc_local_close(d);
    rm_mem_free(&gpu, &d->filter);
    rm_mem_free(&gpu, &d->intra);
    rm_mem_free(&gpu, &d->coloc);
    assert(!d->local && !live && !channels && !hevc_local_in_use);
}
static void legacy(HevcDec *d)
{
    assert(!hevc_local_open(d, 8192, 4096));
    assert(!d->local && live == 3 && !channels && !hevc_local_in_use);
    assert(d->coloc.cpu && d->filter.cpu && d->intra.cpu && d->coloc.sysmem);
    d->luma[0].cpu = d->filter.cpu;
    d->chroma[0].cpu = d->intra.cpu;
    const uint8_t *y, *uv;
    assert(hevc_read_picture(d, 0, &y, &uv) && y == d->filter.cpu && uv == d->intra.cpu);
    cleanup(d);
}
static void check_zero(const RmMem *m)
{
    for (size_t i=0; i<m->size; ++i) assert(!at(m->gpu, m->size)[i]);
}
static size_t nvenc_in_plane_size(size_t pitch, size_t rows)
{
    return pitch * rows;
}
static int open_work(HevcDec *d, unsigned maxW, unsigned maxH, int bit_depth, int chroma_format)
{
    Rm *rm = d->rm;
    d->pitch = 64;
    d->maxH = 128;
    struct { RmMem *m; size_t size; } b[] = {
        { &d->filter, 4010 }, { &d->coloc, 28500 }, { &d->intra, 64 }, { &d->luma[0], 64 }
    };
#include "hevc_alloc.inc"
    return use_local;
}
static void allocation_order(int failure, unsigned width)
{
    assert(!live && !channels && !hevc_local_in_use);
    HevcDec d = { .rm = &gpu };
    allocations = copies = fail_copy = bad_address = 0;
    fail_alloc = failure;
    no_channel = false;
    int selected = open_work(&d, width, 2160, 10, 1);
    assert(selected == (failure==0 && width==3840));
    assert(d.filter.size==4096 && d.coloc.size==28672 && d.intra.size==4096);
    assert(d.luma[0].cpu);
    check_zero(&d.luma[0]);
    check_zero(&d.filter);
    check_zero(&d.coloc);
    check_zero(&d.intra);
    if (selected) {
        assert(!d.filter.cpu && !d.coloc.cpu && !d.intra.cpu);
        assert(allocations==local_allocations+1 && live==local_allocations+1);
    } else {
        assert(d.filter.cpu && d.coloc.cpu && d.intra.cpu);
        assert(!d.local && live==4 && channels==0 && !hevc_local_in_use);
    }
    rm_mem_free(&gpu, &d.luma[0]);
    cleanup(&d);
}
int main(void)
{
    HevcDec d = setup();
    legacy(&d);
    setenv("NVMTL_MAIN10_LOCAL", "1", 1);
    setenv("NVDEC_MAIN10_LOCAL", "0", 1);
    d = setup();
    legacy(&d);
    unsetenv("NVDEC_MAIN10_LOCAL");
    for (int i=0; i<=local_allocations; i++) allocation_order(i, 3840);
    allocation_order(0, 1920);
    d = setup();
    gpu.cls = 0xc4b0;
    legacy(&d);
    gpu.cls = 0xc7b0;
    d = setup();
    gpu.card.pci_info.device_id = 0x2204;
    legacy(&d);
    gpu.card.pci_info.device_id = 0x2206;
    d = setup();
    no_channel = true;
    legacy(&d);
    for (int i=1; i<=local_allocations; ++i) {
        d = setup();
        fail_alloc = allocations + i;
        legacy(&d);
    }
    for (int i=3; i<=local_allocations; ++i) {
        d = setup();
        bad_address = allocations + i;
        legacy(&d);
    }
    for (int i=1; i<=reset_count; ++i) {
        d = setup();
        fail_copy = i;
        legacy(&d);
    }
    d = setup();
    assert(!hevc_local_open(&d, 0, 4096));
    assert(!hevc_local_open(&d, 4097, 4096));
    assert(!hevc_local_open(&d, 32u<<20, 4096));
    assert(hevc_local_open(&d, 8192, 4096) && copies == reset_count && live == local_allocations);
    HevcDec other = { .rm = &gpu };
    assert(!hevc_local_open(&other, 8192, 4096) && !other.local && channels == 1);
    for (int i=0; i<pictures; ++i) check_zero(&d.local->pictures[i]);
    check_zero(&d.filter);
    check_zero(&d.intra);
    check_zero(&d.coloc);
    memset(at(d.local->pictures[1].gpu, 12288), 9, 12288);
    const uint8_t *y = NULL, *uv = NULL;
    assert(!hevc_read_picture(&d, -1, &y, &uv) && !hevc_read_picture(&d, pictures, &y, &uv));
    assert(hevc_read_picture(&d, 1, &y, &uv) && uv-y == 8192 && *y == 9 && uv[4095] == 9);
    assert(hevcdec_local_reset(&d));
    check_zero(&d.local->pictures[1]);
    y = uv = NULL;
    fail_copy = copies + 1;
    assert(!hevc_read_picture(&d, 1, &y, &uv) && !y && !uv);
    assert(hevcdec_local_failed(&d) && !hevcdec_local_reset(&d));
    assert(!hevc_read_picture(&d, 0, &y, &uv) && copies == fail_copy);
    cleanup(&d);
    d = setup();
    assert(hevc_local_open(&d, 8192, 4096));
    fail_copy = copies + 2;
    assert(!hevcdec_local_reset(&d) && hevcdec_local_failed(&d));
    cleanup(&d);
    d = setup();
    assert(hevc_local_open(&d, 8192, 4096));
    d.coloc.size = 13 * 12288;
    const int completed = copies;
    assert(!hevcdec_local_reset(&d) && hevcdec_local_failed(&d) && copies==completed);
    cleanup(&d);
    puts("Passed all allocation, mapping, reset, ownership, fallback and readback checks");
    return 0;
}
