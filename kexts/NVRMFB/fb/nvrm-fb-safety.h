/*
 * Copyright (c) 2026 NullMoth Systems.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

// nvfbhotplugpoll=<seconds>. Zero leaves detection event-driven.
static inline bool nvrmHotplugPollValid(unsigned seconds)
{
    return seconds >= 1 && seconds <= 60;
}
enum { kNvrmBootRetries = 6 };
static inline unsigned nvrmBootRetryDelayMs(unsigned attempt)
{
    return attempt < kNvrmBootRetries ? 3000u : 0u;
}
static inline bool nvrmCheckedPitch(unsigned width, unsigned alignment, unsigned *out)
{
    if (!out || !width || !alignment || (alignment & (alignment - 1))) return false;
    const unsigned long long pitch = ((unsigned long long)width * 4 + alignment - 1) &
                                      ~((unsigned long long)alignment - 1);
    if (pitch > 0xffffffffULL) return false;
    *out = (unsigned)pitch;
    return true;
}
static inline bool nvrmKmsRasterValid(unsigned width, unsigned height)
{
    return width && height && width <= 0xffffu && height <= 0xffffu;
}
static inline unsigned long long nvrmApertureBytes(unsigned pitch, unsigned height,
                                                  unsigned long long owned)
{
    if (!pitch || !height) return 0;
    const unsigned long long need = (unsigned long long)pitch * height;
    if (need > owned) return 0;
    const unsigned long long spare = owned - need;
    return need + (spare < 128 ? spare : 128);
}
// The flip latch mode in effect. `setting` is the debug.nvrmfb_flip_latch value (1 = wait for every flip). From 143 Hz
// (a period of 7 ms or less) the wait costs about half the frame in upstream field reports: 2.08 ms of a 4.17 ms 240 Hz
// frame (#300), 3.57 ms of a 6.06 ms 165 Hz frame (#424), 2.6 ms average at 240 Hz (#603). So with `autoDefer` set a
// setting of 1 becomes 2: the flip is verified at the head of the next submit instead, still before its predecessor's
// surface can be reused. 120 Hz and slower keep the synchronous wait. An explicit 0 or 2 is never changed;
// debug.nvrmfb_flip_latch_auto=0 restores the wait at every rate. Surround commits always wait (see submitConfig).
static inline int nvrmFlipLatchMode(int setting, int autoDefer, unsigned long long periodNs)
{
    if (setting == 1 && autoDefer && periodNs && periodNs <= 7000000ull) return 2;
    return setting;
}

// ---- Variable refresh rate (adaptive sync) ----
// IOGraphics' model, from its public types: a display's IODisplayTimingRange carries kIORangeSupportsVRR, each detailed timing
// carries verticalBlankingExtension (the most blanking lines the display can stretch a frame by; 0 = none), and the
// kIOFBVariableRefreshRate attribute switches it on and off for the connection.
// CTA-861 HDR static metadata block with the ST 2084 EOTF.
static inline bool nvrmEdidHdrPq(const unsigned char *edid, unsigned bytes)
{
    if (!edid || bytes < 256) return false;
    const unsigned available = bytes / 128 - 1;
    const unsigned count = edid[126] < available ? edid[126] : available;
    for (unsigned i = 1; i <= count; ++i) {
        const unsigned char *block = edid + 128 * i;
        if (block[0] != 0x02 || block[2] < 4 || block[2] > 127) continue;
        for (unsigned pos = 4; pos < block[2];) {
            const unsigned length = block[pos] & 31;
            if (pos + 1 + length > block[2]) break;
            if ((block[pos] >> 5) == 7 && length >= 3 && block[pos + 1] == 6 && (block[pos + 2] & 4))
                return true;
            pos += 1 + length;
        }
    }
    return false;
}

// The panel's vertical rate range comes from the EDID range-limits descriptor (tag 0xFD): min and max vertical rate in Hz,
// with the offset flags in byte 4 adding 255 Hz to the two when set. 0 when the EDID gives no range.
static inline bool nvrmEdidVerticalRange(const unsigned char *e, unsigned n, unsigned *minHz, unsigned *maxHz)
{
    if (!e || n < 128 || !minHz || !maxHz) return false;
    for (unsigned off = 54; off + 18 <= 126; off += 18) {
        const unsigned char *d = e + off;
        if (d[0] || d[1] || d[2] != 0 || d[3] != 0xFD) continue;
        unsigned lo = d[5], hi = d[6];
        if (d[4] & 2) hi += 255;
        if (d[4] & 1) lo += 255;
        if (!lo || hi < lo) return false;
        *minHz = lo; *maxHz = hi; return true;
    }
    return false;
}
// Lines a frame of `vTotal` lines at `hz` can be stretched by before it drops under the display's minimum rate.
static inline unsigned nvrmVrrBlankExtension(unsigned vTotal, unsigned hz, unsigned minHz, unsigned maxHz)
{
    if (!vTotal || !hz || !minHz || hz > maxHz || hz < minHz) return 0;
    const unsigned long long stretched = ((unsigned long long)vTotal * hz + minHz / 2) / minHz;
    return stretched > vTotal ? (unsigned)(stretched - vTotal) : 0;
}

// ---- Surround: several heads, one logical display (nvfbsurround) ----
// Tiled 5K/6K panels work this way on a Mac: one framebuffer with a raster as wide as the tiles together, each head scanning its
// slice of the same surface. Members sit side by side in index order and must run the same height and the same refresh rate.
struct NvrmSurMode { unsigned w, h, hz; };
enum { kNvrmSurMaxMembers = 4, kNvrmSurMaxModes = 64 };
// Choose one mode per member: the tallest height every member has, then the highest refresh rate every member has at that height
// (within 1 Hz), and for each member the widest mode at that height and rate. Returns false when the members share nothing.
static inline bool nvrmSurroundPlan(const NvrmSurMode modes[][kNvrmSurMaxModes], const unsigned *count, unsigned members,
                                    unsigned *pick, unsigned *totalW, unsigned *height, unsigned *hz)
{
    if (members < 2 || members > kNvrmSurMaxMembers) return false;
    unsigned bestH = 0, bestHz = 0;
    for (unsigned a = 0; a < count[0]; a++) {
        const unsigned h = modes[0][a].h, r = modes[0][a].hz;
        if (h < bestH || (h == bestH && r <= bestHz)) continue;
        bool all = true;
        for (unsigned m = 1; m < members && all; m++) {
            bool has = false;
            for (unsigned b = 0; b < count[m] && !has; b++) has = modes[m][b].h == h && modes[m][b].hz + 1 >= r && modes[m][b].hz <= r + 1;
            all = has;
        }
        if (all) { bestH = h; bestHz = r; }
    }
    if (!bestH) return false;
    unsigned sum = 0;
    for (unsigned m = 0; m < members; m++) {
        int at = -1; unsigned bw = 0;
        for (unsigned b = 0; b < count[m]; b++)
            if (modes[m][b].h == bestH && modes[m][b].hz + 1 >= bestHz && modes[m][b].hz <= bestHz + 1 && modes[m][b].w > bw) { bw = modes[m][b].w; at = (int)b; }
        if (at < 0) return false;
        pick[m] = (unsigned)at; sum += bw;
    }
    *totalW = sum; *height = bestH; *hz = bestHz;
    return true;
}
// Members from a bit mask of framebuffer indices: the master is the lowest index, the rest are members that do not start as their
// own framebuffer. Only indices below `connected` count.
static inline unsigned nvrmSurroundMembers(unsigned mask, unsigned connected, unsigned *idx)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 8 && i < connected && n < kNvrmSurMaxMembers; i++) if (mask & (1u << i)) idx[n++] = i;
    return n;
}
// The slice offset of member m: the widths of the members before it.
static inline unsigned nvrmSurroundOffset(const unsigned *widths, unsigned m) { unsigned o = 0; for (unsigned i = 0; i < m; i++) o += widths[i]; return o; }
// The master of a surround mask is its lowest connected index; a member is any other connected index in the mask.
static inline unsigned nvrmSurroundMaster(unsigned mask, unsigned connected) { for (unsigned i = 0; i < 8 && i < connected; i++) if (mask & (1u << i)) return i; return 8; }
static inline bool nvrmSurroundIsMember(unsigned mask, unsigned index, unsigned connected)
{
    unsigned idx[kNvrmSurMaxMembers];
    return nvrmSurroundMembers(mask, connected, idx) >= 2 && index != nvrmSurroundMaster(mask, connected) && index < 8 && (mask & (1u << index));
}
// What a hot-plug scan does to a group. `total` = members in the mask, `up` = how many of them are connected now.
//   Formed and a member went away      -> Degrade: every display is its own again (members un-hidden).
//   Degraded and all members are back  -> Reform: members hidden, the master offers the combined mode again.
enum NvrmSurAction { kSurNone = 0, kSurDegrade = 1, kSurReform = 2 };
static inline NvrmSurAction nvrmSurroundNext(bool formed, bool degraded, unsigned total, unsigned up)
{
    if (formed && up < total) return kSurDegrade;
    if (degraded && total >= 2 && up == total) return kSurReform;
    return kSurNone;
}

// The T2751U accepts a native brightness update after the DDC/CI reply's minimum settle time.
static inline bool nvrmDdcFastBrightnessRead(const unsigned char *edid, unsigned size, unsigned connectorType)
{
    return connectorType == 0x400 && size >= 128 &&
           edid[8] == 0x21 && edid[9] == 0x63 && edid[10] == 0x51 && edid[11] == 0x27;
}

template <class TryFn, class SleepFn>
static inline bool nvrmTryUntil(TryFn tryFn, SleepFn sleepFn, unsigned totalMs, unsigned stepMs)
{
    if (tryFn()) return true;
    if (!stepMs) stepMs = 1;
    while (totalMs) {
        const unsigned delay = stepMs < totalMs ? stepMs : totalMs;
        sleepFn(delay);
        totalMs -= delay;
        if (tryFn()) return true;
    }
    return false;
}

enum { kNvrmMaxFrameRate = 1000, kNvrmMaxPixelClockMHz = 2700 };

static inline bool nvrmEdidValid(const unsigned char *e, unsigned n)
{
    static const unsigned char hdr[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    if (!e || n < 128 || n % 128) return false;
    for (unsigned i = 0; i < 8; i++) if (e[i] != hdr[i]) return false;
    if ((n / 128) != (unsigned)e[126] + 1u) return false;
    for (unsigned b = 0; b < n; b += 128) {
        unsigned char sum = 0;
        for (unsigned i = 0; i < 128; i++) sum = (unsigned char)(sum + e[b + i]);
        if (sum) return false;
    }
    return true;
}

static inline bool nvrmEdidSameDisplay(const unsigned char *a, const unsigned char *b)
{
    return a && b && a[8] == b[8] && a[9] == b[9] && a[10] == b[10] && a[11] == b[11];
}

static inline void nvrmEdidOverrideName(const unsigned char *real, char *out, unsigned size)
{
    static const char hex[] = "0123456789ABCDEF";
    if (!real || !out || size < 16) { if (out && size) out[0] = 0; return; }
    const unsigned char b[4] = { real[8], real[9], real[11], real[10] };
    unsigned k = 0;
    for (unsigned i = 0; i < 4; i++) {
        out[k++] = hex[b[i] >> 4]; out[k++] = hex[b[i] & 15];
        if (i == 1) out[k++] = '-';
    }
    out[k++] = '.'; out[k++] = 'b'; out[k++] = 'i'; out[k++] = 'n'; out[k] = 0;
}

static inline bool nvrmSmallRastersWanted(bool haveArg, unsigned argValue, bool fileTrusted)
{
    return haveArg ? argValue != 0 : fileTrusted;
}

static inline bool nvrmFileTrusted(unsigned uid, unsigned mode)
{
    return uid == 0 && !(mode & 022);
}

static inline unsigned long long nvrmDscThresholdBps(unsigned hdaConnectorType, bool internal)
{
    if (internal || hdaConnectorType == 0x400) return 25920000000ull;
    if (hdaConnectorType == 0x800) return 42670000000ull;
    return 0;
}

static inline unsigned nvrmPickTimings(const unsigned *hz, const unsigned char *must, unsigned count, unsigned budget,
                                       unsigned char *keep)
{
    unsigned kept = 0;
    for (unsigned i = 0; i < count; i++) keep[i] = 0;
    for (unsigned i = 0; i < count && kept < budget; i++) if (must && must[i]) { keep[i] = 1; kept++; }
    while (kept < budget) {
        unsigned best = 0; bool any = false;
        for (unsigned i = 0; i < count; i++) if (!keep[i] && (!any || hz[i] > best)) { best = hz[i]; any = true; }
        if (!any) break;
        for (unsigned i = 0; i < count && kept < budget; i++) if (!keep[i] && hz[i] == best) { keep[i] = 1; kept++; }
    }
    return kept;
}

enum { kNvrmDsrFactors = 7 };
static inline unsigned nvrmDsrAxisFactorMilli(unsigned i)
{
    static const unsigned f[kNvrmDsrFactors] = { 1095, 1225, 1333, 1414, 1500, 1732, 2000 };
    return i < kNvrmDsrFactors ? f[i] : 0;
}
static inline bool nvrmDsrSize(unsigned nativeW, unsigned nativeH, unsigned i, unsigned maxW, unsigned maxH, unsigned *w, unsigned *h)
{
    const unsigned f = nvrmDsrAxisFactorMilli(i);
    if (!w || !h || !f || !nativeW || !nativeH || nativeW > 65535 || nativeH > 65535) return false;
    const unsigned dw = (unsigned)(((unsigned long long)nativeW * f + 500) / 1000 + 1) & ~1u, dh = (unsigned)(((unsigned long long)nativeH * f + 500) / 1000 + 1) & ~1u;
    if (dw > maxW || dh > maxH || dw <= nativeW || dh <= nativeH) return false;
    *w = dw; *h = dh; return true;
}

enum { kNvrmRotFactors = 3 };
static inline bool nvrmRotatedDesktop(unsigned turnedW, unsigned turnedH, unsigned i, unsigned *w, unsigned *h)
{
    static const unsigned f[kNvrmRotFactors] = { 800, 667, 500 };
    if (!w || !h || i >= kNvrmRotFactors || !turnedW || !turnedH) return false;
    const unsigned dw = ((unsigned)((unsigned long long)turnedW * f[i] / 1000)) & ~1u, dh = ((unsigned)((unsigned long long)turnedH * f[i] / 1000)) & ~1u;
    if (dw < 640 || dh < 480) return false;
    *w = dw; *h = dh; return true;
}
static inline bool nvrmRotatedDesktopOk(bool enabled, unsigned deskW, unsigned deskH, unsigned turnedW, unsigned turnedH)
{
    return deskW == turnedW && deskH == turnedH ? true : (enabled && deskW && deskH && deskW <= turnedW && deskH <= turnedH && !(deskW & 1) && !(deskH & 1));
}

static inline unsigned long long nvrmScalerLoad(unsigned rasterW, unsigned rasterH, unsigned deskW, unsigned deskH, unsigned hz)
{
    const unsigned long long r = (unsigned long long)rasterW * rasterH, d = (unsigned long long)deskW * deskH;
    const unsigned long long area = r > d ? r : d;
    return hz && area > ~0ull / hz ? ~0ull : area * hz;
}
static inline unsigned long long nvrmScalerLearn(unsigned long long limit, unsigned long long refusedLoad)
{
    if (!refusedLoad) return limit;
    const unsigned long long l = refusedLoad - 1;
    return (!limit || l < limit) ? l : limit;
}
static inline bool nvrmScalerAllows(unsigned long long limit, unsigned long long load) { return !limit || load <= limit; }
template <class T>
static inline unsigned long long nvrmScalerSearch(const unsigned long long *loads, unsigned n, T test, unsigned *trials)
{
    unsigned lo = 0, hi = n, t = 0;
    while (lo < hi) {
        const unsigned mid = lo + (hi - lo) / 2;
        t++;
        if (test(loads[mid])) lo = mid + 1; else hi = mid;
    }
    if (trials) *trials = t;
    if (lo == n) return ~0ull;
    return lo ? loads[lo - 1] : 0;
}
