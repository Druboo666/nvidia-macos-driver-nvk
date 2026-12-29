/*
 * NullMoth NVIDIA driver for macOS
 * Copyright (c) 2026 NullMoth Systems.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

// Variable refresh as macOS drives it. WindowServer never sends kIOFBVariableRefreshRate: it puts the allowed blanking
// extension (lines) and a target time on each display-pipe transaction, and schedules the next frame from the times the
// driver reports back at every vblank. NVAccel reads the transaction, NVRMFB owns the head; this is what they exchange.
#define NVRM_VRR_FN "nvVrrFrame"
#define NVRM_VRR_ABI_VERSION 1u

// The family's IOAccelDisplayPipeVRRTimeStampInfo, in mach_absolute_time units: when the frame on the panel started, and the
// earliest and latest start of the next one.
struct NVRMVrrStamp { unsigned long long start, earliest, latest, reserved0, reserved1; };
typedef void (*NVRMVrrReport)(unsigned head, const NVRMVrrStamp *stamp);

struct NVRMVrrFrame {
    unsigned version, head;
    bool hasExtension;                               // the transaction carried the two values below
    unsigned long long minExtension, maxExtension;   // lines; a maximum of 0 asks for a fixed refresh
    NVRMVrrReport report;
    bool variable;                                   // out: this frame runs at a variable rate
};

enum { kNvrmVrrOff = 0, kNvrmVrrFollow = 1, kNvrmVrrForce = 2 };

// The registry property a program run by the logged-in user sets on the framebuffer to pick one of these. It chooses between
// a fixed and a variable refresh and nothing else: HDR10 and 10-bit output are not touched. The driver publishes the same
// key once a variable refresh is allowed, which is how a program knows it can be set.
#define NVRM_VRR_POLICY_KEY "NVRMVariableRefresh"
static inline bool nvrmVrrPolicyValid(unsigned long long policy)
{
    return policy <= kNvrmVrrForce;
}

// macOS lists every variable mode of a raster as one "Variable" entry at the fastest rate. When only slower rates fit HDR10
// on the link, that entry would leave no way to pick one of them, so the faster modes are listed as fixed rates. Only the
// listing changes: the head still runs them at a variable rate. hdrHz is the fastest variable HDR10 rate, 0 = none.
static inline bool nvrmVrrListed(unsigned hz, unsigned hdrHz)
{
    return !hdrHz || hz <= hdrHz;
}

// Whether the head runs at a variable rate. asked is the last maximum WindowServer sent: a transaction without one leaves
// it as it was, as in Apple's AMD driver. modeExtension is what the mode itself can stretch by.
static inline bool nvrmVrrWanted(int policy, unsigned modeExtension, unsigned long long asked)
{
    return modeExtension && (policy == kNvrmVrrForce || (policy == kNvrmVrrFollow && asked));
}

// A panel left without a new frame repeats the old one at its slowest rate, and an LCD is a little darker or brighter after
// a long refresh than after a short one. Frames that come unevenly, as a desktop's do, swing between the two and the whole
// screen flickers. So the head runs at a variable rate only while frames keep coming faster than the slowest refresh; for
// everything else, and for video below that rate, the fixed rate stays. All times are in ns, frameNs is one fixed refresh.
struct NVRMVrrSteady {
    unsigned long long last, since, settle;   // the last frame, the start of this steady run or variable stretch, how long to wait
    unsigned long long average;               // of the frame times, over about 32 frames
    unsigned recent;                          // one bit per frame, set when it came too late
    unsigned stray;                           // and set when it was far from the average, early or late
    bool on;
};
enum : unsigned long long {
    kNvrmVrrSettleNs = 2000000000ull, kNvrmVrrMaxSettleNs = 8000000000ull,   // doubled each time a stretch was short
    kNvrmVrrShortNs = 3000000000ull, kNvrmVrrPauseNs = 100000000ull, kNvrmVrrStrayNs = 4000000ull,
};
enum { kNvrmVrrLateFrames = 3, kNvrmVrrLateFixed = 5, kNvrmVrrStrayFrames = 6 };   // of the last 32; the last one at a variable rate only
static inline bool nvrmVrrSteady(NVRMVrrSteady *s, unsigned long long now, unsigned long long frameNs, unsigned long long longestNs)
{
    const unsigned long long gap = s->last && now > s->last ? now - s->last : 0;
    if (!s->last || !s->settle) { s->settle = kNvrmVrrSettleNs; s->since = now; s->average = longestNs; }
    s->last = now;
    if (!gap) return s->on;
    // A fixed rate rounds each frame up to the next refresh, so there an even stream has frames up to one refresh longer than
    // its average, but no more than that.
    const unsigned long long rounded = s->average + frameNs + frameNs / 8;
    const bool pause = gap > kNvrmVrrPauseNs;
    s->recent = s->recent << 1 | (gap > (s->on ? longestNs : rounded));
    s->stray = s->stray << 1 | (gap > s->average + kNvrmVrrStrayNs || gap + kNvrmVrrStrayNs < s->average);
    s->average = pause ? longestNs : s->average - s->average / 32 + gap / 32;
    // At a variable rate the real spacing shows: a game stays close to its average, a desktop jumps between 8 and 20 ms, and
    // those jumps are the flicker, even though none of them is longer than the panel's slowest refresh.
    const bool uneven = pause || (s->on && __builtin_popcount(s->stray) >= kNvrmVrrStrayFrames) || __builtin_popcount(s->recent) >= (s->on ? kNvrmVrrLateFrames : kNvrmVrrLateFixed);
    if (uneven) {
        if (s->on) {
            s->settle = now - s->since >= kNvrmVrrShortNs ? (unsigned long long)kNvrmVrrSettleNs : s->settle * 2;
            if (s->settle > kNvrmVrrMaxSettleNs) s->settle = kNvrmVrrMaxSettleNs;
        }
        s->on = false; s->since = now; s->recent = 0;
    } else if (!s->on && s->average < frameNs + frameNs / 20) {
        s->since = now;   // already at the fixed rate, where a variable one changes nothing
    } else if (!s->on && now - s->since >= s->settle && s->average < longestNs - longestNs / 20) {
        s->on = true; s->since = now; s->recent = 0; s->stray = 0;
    }
    return s->on;
}

// WindowServer places the next frame on a grid: the last vblank plus whole multiples of the vblank interval IOGraphics keeps
// in shared memory. On a variable-rate head that grid holds every frame back to the fixed rate again, so while such a head
// runs, the interval can be published as a fraction of itself. IOGraphics writes it once per mode set and never after, so
// a value other than the one written here is a new mode's own.
enum { kNvrmVrrMaxPace = 8, kNvrmVrrBootPace = 4 };
static inline unsigned long long nvrmVrrInterval(unsigned long long current, int divider, unsigned long long *own,
                                                 unsigned long long *written)
{
    if (!*written || current != *written) { *own = current; *written = 0; }
    if (divider < 2 || !*own) { *written = 0; return *own; }
    if (divider > kNvrmVrrMaxPace) divider = kNvrmVrrMaxPace;
    return *written = *own / (unsigned)divider;
}

// Offsets in ns from a vblank to the start of the frame it ends, and to the earliest and latest start of the next frame.
static inline bool nvrmVrrWindow(unsigned long long pixelClockHz, unsigned hTotal, unsigned vTotal, unsigned vVisible,
                                 unsigned minHz, unsigned long long *activeNs, unsigned long long *shortNs, unsigned long long *longNs)
{
    if (!pixelClockHz || !hTotal || !vTotal || !vVisible || vVisible > vTotal || !minHz) return false;
    const unsigned long long active = 1000000000ull * hTotal * vVisible / pixelClockHz;
    const unsigned long long frame = 1000000000ull * hTotal * vTotal / pixelClockHz;
    const unsigned long long longest = 1000000000ull / minHz;
    if (longest <= frame) return false;
    *activeNs = active; *shortNs = frame; *longNs = longest;
    return true;
}
