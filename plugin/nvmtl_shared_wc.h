/* nvmtl_shared_wc.h - a VRAM working copy for a Shared Metal buffer that the GPU writes.

   A Shared buffer lives in mapped system memory, so every GPU access to it crosses PCIe (measured 186x slower than VRAM
   on a convolution kernel). Metal only promises coherency between CPU and GPU at command buffer boundaries: the GPU
   sees the CPU's writes made before commit, and the CPU sees the GPU's writes once the command buffer has completed.
   That is enough to give the GPU its own copy in VRAM:

     - the system-memory side stays what contents returns (the "host side");
     - a second system-memory side, the baseline, holds what VRAM held at the last synchronisation;
     - before a command buffer that binds the buffer is submitted, the words of the host side that differ from the
       baseline are copied to the baseline and from there to VRAM (the CPU gives no range, unlike a Managed buffer's
       didModifyRange);
     - after that command buffer has completed, the VRAM side is read into a scratch buffer and only the bytes that
       differ from the baseline, which are the GPU's writes, go to the host side. The CPU may already have written
       other parts of the buffer for a later command buffer, so the rest of the host side is never touched.

   Opt-in (NVMTL_SHARED_VRAM=1), bounded by a size window. Pure over its own state (no Vulkan), so
   tools/test_shared_wc.c proves the coherency rules on the host. */
#ifndef NVMTL_SHARED_WC_H
#define NVMTL_SHARED_WC_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#endif

#define NVMTL_SWC_PAGE 4096u

#define NVMTL_SWC_PAGE_RANGES 256u
#define NVMTL_SWC_MAX_RANGES 2048u
#define NVMTL_SWC_CHUNKS 4u

typedef struct nvmtl_swc {
    size_t size, pages;
    int vram_valid;        /* 0 until the first upload: the VRAM side then holds nothing the host side has */
    uint64_t uploads, upload_bytes, downloads, download_bytes, clean_submits;
} nvmtl_swc;

/* a byte range of the buffer */
typedef struct nvmtl_swc_range { size_t lo, hi; } nvmtl_swc_range;
typedef struct nvmtl_swc_ranges { nvmtl_swc_range *v; size_t count, cap; int failed; } nvmtl_swc_ranges;

static inline int nvmtl_swc_init(nvmtl_swc *s, size_t size)
{
    memset(s, 0, sizeof *s);
    if (!size) return -1;
    s->size = size; s->pages = (size + NVMTL_SWC_PAGE - 1) / NVMTL_SWC_PAGE;
    return 0;
}
static inline void nvmtl_swc_free(nvmtl_swc *s) { memset(s, 0, sizeof *s); }
static inline void nvmtl_swc_ranges_free(nvmtl_swc_ranges *r) { free(r->v); memset(r, 0, sizeof *r); }

static inline size_t nvmtl_swc_page_end(const nvmtl_swc *s, size_t page)
{
    size_t e = (page + 1) * (size_t)NVMTL_SWC_PAGE; return e > s->size ? s->size : e;
}

static inline void nvmtl_swc_add_range(nvmtl_swc_ranges *r, size_t lo, size_t hi)
{
    if (r->count && r->v[r->count - 1].hi == lo) { r->v[r->count - 1].hi = hi; return; }
    if (r->count == r->cap) {
        const size_t cap = r->cap ? r->cap * 2 : 32;
        nvmtl_swc_range *v = (nvmtl_swc_range *)realloc(r->v, cap * sizeof *v);
        if (!v) { r->failed = 1; return; }
        r->v = v; r->cap = cap;
    }
    r->v[r->count].lo = lo; r->v[r->count].hi = hi; r->count++;
}

static inline void nvmtl_swc_take_host_page(const uint8_t *host, uint8_t *base, size_t lo, size_t hi, nvmtl_swc_ranges *out)
{
    const size_t n = hi - lo;
    if (!memcmp(host + lo, base + lo, n)) return;
    uint8_t snapshot[NVMTL_SWC_PAGE];
    memcpy(snapshot, host + lo, n);
    nvmtl_swc_range found[NVMTL_SWC_PAGE_RANGES];
    unsigned count = 0;
    for (size_t at = 0; at < n; at += 4) {
        const size_t width = n - at < 4 ? n - at : 4;
        if (!memcmp(snapshot + at, base + lo + at, width)) continue;
        if (count && found[count - 1].hi == lo + at) found[count - 1].hi += width;
        else if (count < NVMTL_SWC_PAGE_RANGES) { found[count].lo = lo + at; found[count].hi = lo + at + width; count++; }
        else { found[0].lo = lo; found[0].hi = hi; count = 1; break; }
    }
    memcpy(base + lo, snapshot, n);
    for (unsigned i = 0; i < count; i++) nvmtl_swc_add_range(out, found[i].lo, found[i].hi);
}

static inline void nvmtl_swc_fold_ranges(nvmtl_swc_ranges *r)
{
    if (r->count <= NVMTL_SWC_MAX_RANGES) return;
    size_t kept = 0;
    for (size_t i = 1; i < r->count; i++) {
        if (r->v[i].lo - r->v[kept].hi < NVMTL_SWC_PAGE) r->v[kept].hi = r->v[i].hi;
        else r->v[++kept] = r->v[i];
    }
    r->count = kept + 1;
}

/* Before a submit: brings the baseline up to the host side and returns the ranges of the baseline to copy to VRAM.
   Before the first upload the whole buffer is one range. Returns the count (0 = the VRAM side is already current), or
   -1 when there was no memory for the ranges: the next submit then uploads everything. */
static inline int nvmtl_swc_before_submit(nvmtl_swc *s, const void *host, void *base, nvmtl_swc_ranges *out)
{
    const uint8_t *h = (const uint8_t *)host;
    uint8_t *b = (uint8_t *)base;
    out->count = 0; out->failed = 0;
    if (!s->vram_valid) {
        memcpy(b, h, s->size);
        nvmtl_swc_add_range(out, 0, s->size);
        if (out->failed) return -1;
        s->vram_valid = 1; s->uploads++; s->upload_bytes += s->size;
        return 1;
    }
#ifdef __APPLE__
    if (s->pages >= 512) {
        const size_t per = (s->pages + NVMTL_SWC_CHUNKS - 1) / NVMTL_SWC_CHUNKS;
        nvmtl_swc_ranges parts[NVMTL_SWC_CHUNKS];
        memset(parts, 0, sizeof parts);
        nvmtl_swc_ranges *const part = parts;
        dispatch_apply(NVMTL_SWC_CHUNKS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t c) {
            const size_t end = (c + 1) * per < s->pages ? (c + 1) * per : s->pages;
            for (size_t i = c * per; i < end; i++)
                nvmtl_swc_take_host_page(h, b, i * NVMTL_SWC_PAGE, nvmtl_swc_page_end(s, i), &part[c]);
        });
        for (size_t c = 0; c < NVMTL_SWC_CHUNKS; c++) {
            out->failed |= parts[c].failed;
            for (size_t i = 0; i < parts[c].count; i++) nvmtl_swc_add_range(out, parts[c].v[i].lo, parts[c].v[i].hi);
            nvmtl_swc_ranges_free(&parts[c]);
        }
    } else
#endif
    for (size_t i = 0; i < s->pages; i++)
        nvmtl_swc_take_host_page(h, b, i * NVMTL_SWC_PAGE, nvmtl_swc_page_end(s, i), out);
    if (out->failed) { s->vram_valid = 0; return -1; }
    if (!out->count) { s->clean_submits++; return 0; }
    nvmtl_swc_fold_ranges(out);
    s->uploads++;
    for (size_t i = 0; i < out->count; i++) s->upload_bytes += out->v[i].hi - out->v[i].lo;
    return (int)out->count;
}

static inline void nvmtl_swc_take_gpu_page(uint8_t *host, uint8_t *base, const uint8_t *vram, size_t n)
{
    if (!memcmp(vram, base, n)) return;
    for (size_t at = 0; at < n; ) {
        if (n - at >= 8 && !memcmp(vram + at, base + at, 8)) { at += 8; continue; }
        const size_t end = n - at >= 8 ? at + 8 : n;
        for (; at < end; at++)
            if (vram[at] != base[at]) { host[at] = vram[at]; base[at] = vram[at]; }
    }
}

/* After the command buffer completed: vram is what the VRAM side was read into. */
static inline void nvmtl_swc_after_complete(nvmtl_swc *s, void *host, void *base, const void *vram)
{
    uint8_t *h = (uint8_t *)host, *b = (uint8_t *)base;
    const uint8_t *v = (const uint8_t *)vram;
    s->downloads++; s->download_bytes += s->size;
#ifdef __APPLE__
    if (s->pages >= 512) {
        const size_t per = (s->pages + NVMTL_SWC_CHUNKS - 1) / NVMTL_SWC_CHUNKS;
        dispatch_apply(NVMTL_SWC_CHUNKS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t c) {
            const size_t end = (c + 1) * per < s->pages ? (c + 1) * per : s->pages;
            for (size_t i = c * per; i < end; i++) {
                const size_t lo = i * NVMTL_SWC_PAGE;
                nvmtl_swc_take_gpu_page(h + lo, b + lo, v + lo, nvmtl_swc_page_end(s, i) - lo);
            }
        });
        return;
    }
#endif
    for (size_t i = 0; i < s->pages; i++) {
        const size_t lo = i * NVMTL_SWC_PAGE;
        nvmtl_swc_take_gpu_page(h + lo, b + lo, v + lo, nvmtl_swc_page_end(s, i) - lo);
    }
}

/* Which buffers qualify. 0 = no. A size window, because a tiny buffer's copy costs more than its PCIe reads and a
   huge one's working copy is not worth the VRAM; the shared kernel-argument and event words the plugin itself makes
   as Shared buffers are never promoted (they are written by the CPU between the same two submits all the time). */
static inline int nvmtl_swc_wants(int enabled, int storage_is_shared, size_t len, size_t lo, size_t hi)
{
    return enabled && storage_is_shared && len >= lo && len <= hi;
}
static inline int nvmtl_shared_vram_enabled(const char *env, const char *ws_env, const char *proc)
{
    if (!env || !*env)
        return 0;
    const int is_ws = proc && !strcmp(proc, "WindowServer");
    if (env[0] == 'a' || env[0] == 'A')
        return !is_ws;
    if (env[0] != '1')
        return 0;
    if (is_ws)
        return ws_env && ws_env[0] == '1';
    return 1;
}
#endif
