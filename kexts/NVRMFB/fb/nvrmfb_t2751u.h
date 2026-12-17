#pragma once

enum {
    kT2751UNativeClock = 533250000,
    kT2751UClock60 = 4000 * 2222 * 60,
    kT2751UTrimClock = kT2751UClock60 - 2000,
    kT2751UNativeRate = 59997,
    kT2751URate60 = 60000
};

static inline bool nvrmT2751USink(const unsigned char *edid, unsigned size, unsigned fingerprint)
{
    if (!fingerprint || !edid || size != 256 || edid[126] != 1 ||
        edid[8] != 0x21 || edid[9] != 0x63 || edid[10] != 0x51 || edid[11] != 0x27 ||
        edid[54] != 0x4d || edid[55] != 0xd0) return false;
    unsigned hash = 2166136261u;
    for (unsigned i = 0; i < size; i += 128) {
        unsigned sum = 0;
        for (unsigned j = 0; j < 128; ++j) {
            const unsigned b = edid[i+j];
            sum += b;
            hash = (hash ^ b) * 16777619u;
        }
        if (sum & 255u) return false;
    }
    return hash == fingerprint;
}

static inline bool nvrmT2751UIdentity(const unsigned char *data, unsigned size)
{
    return data && size >= 128 && data[8] == 0x21 && data[9] == 0x63 &&
           data[10] == 0x51 && data[11] == 0x27;
}

static inline bool nvrmT2751UTrimExtension(const unsigned char *data, unsigned size)
{
    if (!data || size != 384 || data[126] != 2) return false;
    const unsigned char prefix[] = {
        0x70,0x20,0x79,0x04,0x00,0x22,0x00,0x14,0x1d,0x23,0x08,0x04,
        0xff,0x0e,0x9f,0x00,0x2f,0x80,0x1f,0x00,0x6f,0x08,0x3d,0x00,
        0x02,0x00,0x04,0x00
    };
    for (unsigned i = 0; i < 126; ++i)
        if (data[256 + i] != (i < sizeof prefix ? prefix[i] : 0)) return false;
    return data[382] == 0xad && data[383] == 0x90;
}

static inline bool nvrmT2751USupplement(const unsigned char *data, unsigned size, unsigned fingerprint)
{
    const bool extended = nvrmT2751UTrimExtension(data, size);
    if (!nvrmT2751UIdentity(data, size) || (size != 256 && !extended) || !fingerprint ||
        data[128] != 2 || data[129] != 3 || data[130] != 38 || data[131] != 0x74 ||
        data[220] != 0x50 || data[221] != 0xd0) return false;
    for (unsigned i = 2; i < 18; ++i)
        if (data[220 + i] != data[54 + i]) return false;
    unsigned char native[256];
    unsigned sum = 0, removed = 0;
    for (unsigned i = 0; i < 256; ++i) {
        if (i >= 128) sum += data[i];
        if (i >= 220 && i < 238) {
            removed += data[i];
            native[i] = 0;
        } else {
            native[i] = data[i];
        }
    }
    if (sum & 255u) return false;
    if (extended) {
        native[126] = 1;
        native[127] = (unsigned char)(native[127] + 1);
    }
    native[255] = (unsigned char)(native[255] + removed);
    return nvrmT2751USink(native, sizeof native, fingerprint);
}

static inline bool nvrmT2751UOverride(const unsigned char *native, unsigned size,
                                     const unsigned char *replacement, unsigned bytes, unsigned fingerprint)
{
    if (!nvrmT2751UIdentity(native, size)) return true;
    if (!nvrmT2751USupplement(replacement, bytes, fingerprint) ||
        !nvrmT2751USink(native, size, fingerprint)) return false;
    for (unsigned i = 0; i < 255; ++i) {
        if (bytes == 384 && (i == 126 || i == 127)) continue;
        if (i >= 220 && i < 238) {
            if (native[i]) return false;
        } else if (native[i] != replacement[i]) return false;
    }
    return true;
}

template <class Timing>
static inline bool nvrmT2751UTiming(const Timing &t, bool exact, bool trim = false)
{
    const unsigned active = trim ? kT2751UTrimClock : kT2751UClock60;
    return t.pixelClockHz == (exact ? active : kT2751UNativeClock) &&
           t.refreshRate == (exact ? kT2751URate60 : kT2751UNativeRate) &&
           t.hVisible == 3840 && t.hSyncStart == 3888 && t.hSyncEnd == 3920 && t.hTotal == 4000 &&
           t.vVisible == 2160 && t.vSyncStart == 2163 && t.vSyncEnd == 2168 && t.vTotal == 2222 &&
           !t.hSkew && !t.flags.interlaced && !t.flags.doubleScan &&
           t.flags.hSyncPos && !t.flags.hSyncNeg && t.flags.vSyncNeg && !t.flags.vSyncPos;
}

template <class Timing>
static inline void nvrmT2751UClock(Timing &t, bool exact, bool trim = false)
{
    if (!nvrmT2751UTiming(t, false) && !nvrmT2751UTiming(t, true) &&
        !nvrmT2751UTiming(t, true, true)) return;
    const unsigned active = trim ? kT2751UTrimClock : kT2751UClock60;
    t.pixelClockHz = exact ? active : kT2751UNativeClock;
    t.refreshRate = exact ? kT2751URate60 : kT2751UNativeRate;
}

template <class Detail>
static inline bool nvrmT2751UTrimRaster(const Detail &d)
{
    return d.pixelClock == kT2751UTrimClock &&
        d.horizontalActive == 3840 && d.horizontalBlanking == 160 &&
        d.horizontalSyncOffset == 48 && d.horizontalSyncPulseWidth == 32 &&
        d.verticalActive == 2160 && d.verticalBlanking == 62 &&
        d.verticalSyncOffset == 3 && d.verticalSyncPulseWidth == 5 &&
        (d.horizontalSyncConfig & 1) && !(d.verticalSyncConfig & 1) &&
        !(d.signalConfig & ~1u);
}

template <class Detail>
static inline bool nvrmT2751UReferenceTiming(const Detail &d)
{
    return nvrmT2751UTrimRaster(d) && d.minPixelClock == d.maxPixelClock &&
           (d.minPixelClock == d.pixelClock || d.minPixelClock == kT2751UClock60);
}

template <class Detail>
static inline bool nvrmT2751UMeasuredVbl(Detail &d)
{
    if (!nvrmT2751UTrimRaster(d) || d.minPixelClock != d.pixelClock ||
        d.maxPixelClock != d.pixelClock) return false;
    d.minPixelClock = d.maxPixelClock = kT2751UClock60;
    return true;
}

template <class Detail>
static inline void nvrmT2751URestoreVblInput(Detail &d)
{
    if (nvrmT2751UTrimRaster(d) && d.minPixelClock == kT2751UClock60 &&
        d.maxPixelClock == kT2751UClock60)
        d.minPixelClock = d.maxPixelClock = d.pixelClock;
}

template <class Detail>
static inline bool nvrmT2751UDetail(Detail &d, bool exact, bool trim = false)
{
    const unsigned active = trim ? kT2751UTrimClock : kT2751UClock60;
    if ((d.pixelClock != kT2751UNativeClock && d.pixelClock != kT2751UClock60 &&
         d.pixelClock != kT2751UTrimClock) || d.pixelClock == (exact ? active : kT2751UNativeClock) ||
        d.horizontalActive != 3840 || d.horizontalBlanking != 160 ||
        d.horizontalSyncOffset != 48 || d.horizontalSyncPulseWidth != 32 ||
        d.verticalActive != 2160 || d.verticalBlanking != 62 ||
        d.verticalSyncOffset != 3 || d.verticalSyncPulseWidth != 5 ||
        !(d.horizontalSyncConfig & 1) || (d.verticalSyncConfig & 1)) return false;
    d.pixelClock = d.minPixelClock = d.maxPixelClock = exact ? active : kT2751UNativeClock;
    return true;
}

enum class NvrmT2751UResult { NotEligible, Invalid, TestFailed, CommitFailed, Applied, NotEnumerated };

template <class Mode, class Check, class Submit>
static inline NvrmT2751UResult nvrmT2751UApply(Mode &request, Check check, Submit submit, bool trim = false)
{
    if (!nvrmT2751UTiming(request.timings, false)) return NvrmT2751UResult::NotEligible;
    const Mode original = request;
    nvrmT2751UClock(request.timings, true, trim);
    NvrmT2751UResult result;
    if (!check(request)) result = NvrmT2751UResult::Invalid;
    else if (!submit(false)) result = NvrmT2751UResult::TestFailed;
    else if (!submit(true)) result = NvrmT2751UResult::CommitFailed;
    else return NvrmT2751UResult::Applied;
    request = original;
    return result;
}
