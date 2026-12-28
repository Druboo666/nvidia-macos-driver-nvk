/* test_shared_wc.c - the coherency rules of a Shared buffer's VRAM working copy, proven on the host without a GPU.
   cc -I plugin tools/test_shared_wc.c -o /tmp/test_shared_wc && /tmp/test_shared_wc
   The "GPU" is a second byte array (the VRAM side); a copy is a memcpy of the ranges the logic returns. */
#include "nvmtl_shared_wc.h"
#include <stdio.h>

static int fails;
#define ARM(name, cond) do { const int arm_ok = !!(cond); printf("%s  %s\n", arm_ok ? "ok  " : "FAIL", name); if (!arm_ok) fails++; } while (0)

#define N (10 * NVMTL_SWC_PAGE + 123)   /* ten pages and a partial one */
static unsigned char host[N], base[N], vram[N];
static nvmtl_swc_ranges r;

static int before(nvmtl_swc *s)
{
    const int n = nvmtl_swc_before_submit(s, host, base, &r);
    for (int i = 0; i < n; i++) memcpy(vram + r.v[i].lo, base + r.v[i].lo, r.v[i].hi - r.v[i].lo);
    return n;
}
static void after(nvmtl_swc *s) { nvmtl_swc_after_complete(s, host, base, vram); }
static void k_inc(void) { for (size_t i = 0; i < N; i++) vram[i]++; }
static int range_is(int i, size_t lo, size_t hi) { return (size_t)i < r.count && r.v[i].lo == lo && r.v[i].hi == hi; }

int main(void)
{
    nvmtl_swc s;
    ARM("a zero-length buffer is refused", nvmtl_swc_init(&s, 0) != 0);
    ARM("a buffer of ten and a bit pages has eleven pages", nvmtl_swc_init(&s, N) == 0 && s.pages == 11);

    for (size_t i = 0; i < N; i++) host[i] = (unsigned char)(i * 7 + 1);
    ARM("the first submit uploads the whole buffer as one range", before(&s) == 1 && range_is(0, 0, N));
    ARM("  and the VRAM side then equals the host side", memcmp(host, vram, N) == 0);

    k_inc(); after(&s);
    ARM("a kernel's writes are visible through contents after completion", memcmp(host, vram, N) == 0 && host[0] == 2);
    ARM("  and the copy-back is not mistaken for a CPU write at the next submit", before(&s) == 0 && s.clean_submits == 1);

    host[3 * NVMTL_SWC_PAGE + 10] ^= 0x5A;
    ARM("one changed byte uploads exactly its word", before(&s) == 1 && range_is(0, 3 * NVMTL_SWC_PAGE + 8, 3 * NVMTL_SWC_PAGE + 12));
    ARM("  and the VRAM side then equals the host side", memcmp(host, vram, N) == 0);

    host[0] ^= 1; host[6 * NVMTL_SWC_PAGE - 1] ^= 1; host[6 * NVMTL_SWC_PAGE] ^= 1;
    ARM("changes on both sides of a page edge merge into one range",
        before(&s) == 2 && range_is(0, 0, 4) && range_is(1, 6 * NVMTL_SWC_PAGE - 4, 6 * NVMTL_SWC_PAGE + 4) && memcmp(host, vram, N) == 0);

    host[N - 1] ^= 0xFF;
    ARM("a change in the partial last word uploads exactly the bytes that exist", before(&s) == 1 && range_is(0, N - 3, N));

    { int seen = 1;
      for (size_t i = 0; i < 9000; i += 37) { host[i] ^= 0x80; if (before(&s) != 1 || vram[i] != host[i]) seen = 0; }
      ARM("a single changed bit is seen wherever it is", seen); }

    { int ok = 1;
      for (int it = 0; it < 50; it++) {
          host[(it * 997) % N] ^= (unsigned char)(it + 1);
          unsigned char want[N]; for (size_t i = 0; i < N; i++) want[i] = host[i] + 1;
          before(&s); k_inc(); after(&s);
          if (memcmp(host, want, N)) ok = 0;
      }
      ARM("50 alternations of a CPU edit and a GPU pass: contents always equals the CPU's data plus the GPU's pass", ok); }

    { int kept = 1, drawn = 1;
      for (unsigned frame = 1; frame < 60; frame++) {
          const size_t slot = (frame % 3) * 256, next = ((frame + 1) % 3) * 256;
          memset(host + slot, (int)frame, 256);
          before(&s);
          memset(host + next, (int)frame + 1, 256);
          after(&s);
          if (host[next] != frame + 1 || host[next + 255] != frame + 1) kept = 0;
          before(&s);
          if (vram[next] != frame + 1) drawn = 0;
      }
      ARM("what the CPU writes for the next frame while the GPU draws this one survives the copy-back", kept);
      ARM("  and is what the GPU sees in that next frame", drawn); }

    { before(&s);
      vram[64] = 0xAB; vram[65] = 0xCD;
      host[60] ^= 0xFF; host[68] ^= 0xFF;
      const unsigned char low = host[60], high = host[68];
      before(&s);
      ARM("an upload next to bytes the GPU is writing leaves them alone", vram[64] == 0xAB && vram[65] == 0xCD);
      after(&s);
      ARM("  and the copy-back then merges both writers of one page",
          host[60] == low && host[68] == high && host[64] == 0xAB && host[65] == 0xCD && memcmp(host, vram, N) == 0); }

    { const uint64_t up = s.uploads; before(&s); after(&s);
      ARM("a submit with no CPU edit and a kernel that writes nothing uploads nothing", s.uploads == up); }

    { for (size_t i = 0; i < N; i += 8) host[i] ^= 1;
      const int n = before(&s);
      ARM("scattered changes fold into page ranges and nothing is dropped", n >= 1 && (size_t)n <= NVMTL_SWC_MAX_RANGES && memcmp(host, vram, N) == 0); }

    /* eligibility */
    ARM("a Shared buffer inside the window qualifies when enabled", nvmtl_swc_wants(1, 1, 1 << 20, 4096, 64 << 20));
    ARM("  not when disabled (the default)", !nvmtl_swc_wants(0, 1, 1 << 20, 4096, 64 << 20));
    ARM("  not a Managed or Private buffer", !nvmtl_swc_wants(1, 0, 1 << 20, 4096, 64 << 20));
    ARM("  not below the window", !nvmtl_swc_wants(1, 1, 100, 4096, 64 << 20));
    ARM("  not above the window", !nvmtl_swc_wants(1, 1, (size_t)1 << 30, 4096, 64 << 20));
    ARM("shared vram disabled when env unset or 0",
        !nvmtl_shared_vram_enabled(NULL, NULL, "Safari")
        && !nvmtl_shared_vram_enabled("0", "1", "Safari"));
    ARM("shared vram =1 enables apps and skips WindowServer by default",
        nvmtl_shared_vram_enabled("1", NULL, "Safari")
        && !nvmtl_shared_vram_enabled("1", NULL, "WindowServer")
        && !nvmtl_shared_vram_enabled("1", "0", "WindowServer")
        && nvmtl_shared_vram_enabled("1", "1", "WindowServer"));
    ARM("shared vram =apps enables apps and skips WindowServer",
        nvmtl_shared_vram_enabled("apps", NULL, "Safari")
        && nvmtl_shared_vram_enabled("Apps", "1", "Cyberpunk2077")
        && !nvmtl_shared_vram_enabled("apps", "1", "WindowServer"));

    { const size_t big = 9001 * (size_t)NVMTL_SWC_PAGE + 77;
      unsigned char *bh = calloc(1, big), *bb = calloc(1, big), *bv = calloc(1, big);
      nvmtl_swc bs; int ok = bh && bb && bv && !nvmtl_swc_init(&bs, big);
      if (ok) {
          for (size_t i = 0; i < big; i++) bh[i] = (unsigned char)(i * 31 + 9);
          ok = nvmtl_swc_before_submit(&bs, bh, bb, &r) == 1 && range_is(0, 0, big);
          memcpy(bv, bb, big);
          ok = ok && !nvmtl_swc_before_submit(&bs, bh, bb, &r);
          const size_t quarter = (bs.pages + 3) / 4 * NVMTL_SWC_PAGE;
          bh[quarter - 1] ^= 1; bh[quarter] ^= 1; bh[big - 1] ^= 1;
          ok = ok && nvmtl_swc_before_submit(&bs, bh, bb, &r) == 2 && range_is(0, quarter - 4, quarter + 4) && r.v[1].hi == big;
          for (size_t i = 0; i < r.count; i++) memcpy(bv + r.v[i].lo, bb + r.v[i].lo, r.v[i].hi - r.v[i].lo);
          ok = ok && !memcmp(bh, bv, big);
          for (size_t p = 0; p < bs.pages; p += 2) bh[p * NVMTL_SWC_PAGE] ^= 1;
          nvmtl_swc_before_submit(&bs, bh, bb, &r);
          for (size_t i = 0; i < r.count; i++) memcpy(bv + r.v[i].lo, bb + r.v[i].lo, r.v[i].hi - r.v[i].lo);
          ok = ok && !memcmp(bh, bv, big);
          bv[5] ^= 7; bv[big - 2] ^= 7; bh[100] ^= 7;
          const unsigned char mine = bh[100];
          nvmtl_swc_after_complete(&bs, bh, bb, bv);
          ok = ok && bh[5] == bv[5] && bh[big - 2] == bv[big - 2] && bh[100] == mine;
      }
      free(bh); free(bb); free(bv);
      ARM("a buffer handled in parallel chunks merges across chunk edges and keeps both writers", ok); }

    nvmtl_swc_ranges_free(&r);
    nvmtl_swc_free(&s);
    printf("%s\n", fails ? "FAILED" : "all arms passed");
    return fails != 0;
}
