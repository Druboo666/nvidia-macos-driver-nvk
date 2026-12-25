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
