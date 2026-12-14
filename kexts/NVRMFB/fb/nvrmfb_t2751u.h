#pragma once

enum {
    kT2751UNativeClock = 533250000,
    kT2751UClock60 = 4000 * 2222 * 60,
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

template <class Timing>
static inline bool nvrmT2751UTiming(const Timing &t, bool exact)
{
    return t.pixelClockHz == (exact ? kT2751UClock60 : kT2751UNativeClock) &&
           t.refreshRate == (exact ? kT2751URate60 : kT2751UNativeRate) &&
           t.hVisible == 3840 && t.hSyncStart == 3888 && t.hSyncEnd == 3920 && t.hTotal == 4000 &&
           t.vVisible == 2160 && t.vSyncStart == 2163 && t.vSyncEnd == 2168 && t.vTotal == 2222 &&
           !t.hSkew && !t.flags.interlaced && !t.flags.doubleScan &&
           t.flags.hSyncPos && !t.flags.hSyncNeg && t.flags.vSyncNeg && !t.flags.vSyncPos;
}

template <class Timing>
static inline void nvrmT2751UClock(Timing &t, bool exact)
{
    if (!nvrmT2751UTiming(t, !exact)) return;
    t.pixelClockHz = exact ? kT2751UClock60 : kT2751UNativeClock;
    t.refreshRate = exact ? kT2751URate60 : kT2751UNativeRate;
}

template <class Detail>
static inline bool nvrmT2751UDetail(Detail &d, bool exact)
{
    if (d.pixelClock != (exact ? kT2751UNativeClock : kT2751UClock60) ||
        d.horizontalActive != 3840 || d.horizontalBlanking != 160 ||
        d.horizontalSyncOffset != 48 || d.horizontalSyncPulseWidth != 32 ||
        d.verticalActive != 2160 || d.verticalBlanking != 62 ||
        d.verticalSyncOffset != 3 || d.verticalSyncPulseWidth != 5 ||
        !(d.horizontalSyncConfig & 1) || (d.verticalSyncConfig & 1)) return false;
    d.pixelClock = d.minPixelClock = d.maxPixelClock = exact ? kT2751UClock60 : kT2751UNativeClock;
    return true;
}

enum class NvrmT2751UResult { NotEligible, Invalid, TestFailed, CommitFailed, Applied };

template <class Mode, class Check, class Submit>
static inline NvrmT2751UResult nvrmT2751UApply(Mode &request, Check check, Submit submit)
{
    if (!nvrmT2751UTiming(request.timings, false)) return NvrmT2751UResult::NotEligible;
    const Mode original = request;
    nvrmT2751UClock(request.timings, true);
    NvrmT2751UResult result;
    if (!check(request)) result = NvrmT2751UResult::Invalid;
    else if (!submit(false)) result = NvrmT2751UResult::TestFailed;
    else if (!submit(true)) result = NvrmT2751UResult::CommitFailed;
    else return NvrmT2751UResult::Applied;
    request = original;
    return result;
}
