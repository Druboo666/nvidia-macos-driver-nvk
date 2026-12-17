#ifndef NVACCEL_COPY_RETRY_H
#define NVACCEL_COPY_RETRY_H

struct NVIopCopyRetry {
    NVDisplayPipe *pipe;
    NVAccel *accel;
    IOService *fb;
    IOSurface *surface;
    NVResource *resource;
    struct thread_call *call;
    uint64_t deadline;
    uint64_t peerDeadline;
    uint64_t tailDeadline;
    uint64_t epoch;
    unsigned attempts;
    unsigned plannedUs;
    bool waitForGpu;
    bool paced;
    bool extended;
    bool tailAllowed;
};

static NVIopCopyRetry gIopCopyRetrySlots[kNvMaxFB];

static bool nvAccelCopyInFlight(const NVDisplayPipe *pipe)
{
    for (unsigned i = 0; i < kNvMaxFB; ++i)
        if (__atomic_load_n(&gIopCopyRetrySlots[i].pipe, __ATOMIC_ACQUIRE) == pipe) return true;
    return false;
}

static bool nvAccelCopyHeadBusy(unsigned head)
{
    if (head >= kNvMaxFB || !__atomic_load_n(&gIopCopyRetrySlots[head].pipe, __ATOMIC_ACQUIRE)) return false;
    OSAddAtomic64(1, &gCntIopCopyOverlap);
    OSAddAtomic64(1, &gCntIopCopySkip);
    return true;
}

static bool nvAccelCopyRetryEnabled()
{
    const int mode = __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE);
    return (mode == 1 || mode == 2 || mode == 3 || mode == 4 || mode == 5) &&
           __atomic_load_n(&gIopAsync, __ATOMIC_ACQUIRE) && __atomic_load_n(&gNvIop, __ATOMIC_ACQUIRE) &&
           !nvAccelFrameTraceEnabled();
}

static bool nvAccelCopyRetryReady(NVIopCopyRetry *slot)
{
    const unsigned id = slot->surface->getSurfaceID();
    if (slot->waitForGpu) {
        bool pending = false;
        if (nvSurfCopyState(id, &pending) != slot->epoch) return false;
        if (pending && !nvSurfWaitReady(id, true)) return false;
        slot->waitForGpu = false;
        clock_interval_to_deadline(4000, kMicrosecondScale, &slot->deadline);
    }
    return nvSurfCopyEpoch(id) == slot->epoch;
}

static bool nvAccelPeerRetry(NVIopCopyRetry *slot, uint64_t *next)
{
    const unsigned step = slot->attempts;
    if (step < 9 || step >= 12 || !slot->peerDeadline ||
        __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE) != 4) return false;
    if (!slot->extended && step != 9) return false;
    if (step == 9) OSAddAtomic64(1, &gCntIopCopyPeerCheck);
    const bool waiting = nvSurfOtherSleeping(slot->surface->getSurfaceID());
    if (!slot->extended && !waiting) return false;
    const uint64_t now = mach_absolute_time();
    if (now >= slot->peerDeadline || (!slot->extended && now >= slot->deadline)) return false;
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(slot->peerDeadline - now, &ns);
    const unsigned reserve = 400 + 4000 * (11 - step);
    unsigned delay = 200;
    if (waiting && ns / 1000 > reserve + delay)
        delay = static_cast<unsigned>(ns / 1000) - reserve;
    clock_interval_to_deadline(delay, kMicrosecondScale, next);
    if (*next >= slot->peerDeadline) return false;
    if (!slot->extended) {
        slot->extended = true;
        OSAddAtomic64(1, &gCntIopCopyPeer);
    }
    return true;
}

static uint64_t nvAccelCopyStopTime(const NVIopCopyRetry *slot)
{
    if (slot->tailDeadline) return slot->tailDeadline;
    return slot->extended ? slot->peerDeadline : slot->deadline;
}

static bool nvAccelCopyTailNext(NVIopCopyRetry *slot, uint64_t *next)
{
    const unsigned step = slot->attempts;
    if (!slot->tailAllowed || (step != 12 && step != 13) ||
        __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE) != 5) return false;
    const uint64_t now = mach_absolute_time();
    if (now >= nvAccelCopyStopTime(slot) || (step == 13 && !slot->tailDeadline)) return false;
    uint64_t offset = 0, extra = 0;
    nanoseconds_to_absolutetime(step == 12 ? 600000 : 1600000, &offset);
    nanoseconds_to_absolutetime(2000000, &extra);
    if (!offset || offset >= extra || slot->deadline > ~uint64_t(0) - extra) return false;
    const uint64_t target = slot->deadline + offset;
    if (target <= now) return false;
    if (step == 12) {
        const unsigned head = static_cast<unsigned>(slot - gIopCopyRetrySlots);
        if (head >= 2) return false;
        slot->tailDeadline = slot->deadline + extra;
        OSAddAtomic64(1, &gCntIopCopyTail[head]);
    }
    *next = target;
    return true;
}

static bool nvAccelCopyRetryNext(NVIopCopyRetry *slot, uint64_t *next)
{
    const unsigned step = slot->attempts;
    if (step >= 12) return nvAccelCopyTailNext(slot, next);
    if (!step) return false;
    if (slot->peerDeadline && nvAccelPeerRetry(slot, next)) return true;
    if (slot->extended) return false;
    unsigned delayUs = 200;
    if (slot->paced && step > 5) {
        const uint64_t now = mach_absolute_time();
        if (now >= slot->deadline) return false;
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(slot->deadline - now, &ns);
        if (ns > 400000 && ns <= 4000000) {
            const unsigned remainingUs = static_cast<unsigned>(ns / 1000);
            const unsigned elapsedUs = 4000 - remainingUs;
            const unsigned lagUs = elapsedUs > slot->plannedUs ? (elapsedUs - slot->plannedUs) / step : 0;
            const unsigned strideUs = (remainingUs - 400) / (12 - step);
            if (strideUs > lagUs + delayUs)
                delayUs = strideUs - lagUs > 500 ? 500 : strideUs - lagUs;
        }
    }
    clock_interval_to_deadline(delayUs, kMicrosecondScale, next);
    if (delayUs > 200 && *next >= slot->deadline) {
        delayUs = 200;
        clock_interval_to_deadline(delayUs, kMicrosecondScale, next);
    }
    if (*next >= slot->deadline) return false;
    slot->plannedUs += delayUs;
    return true;
}

static void nvAccelRunCopyRetry(void *context, void *)
{
    auto *slot = static_cast<NVIopCopyRetry *>(context);
    const unsigned head = static_cast<unsigned>(slot - gIopCopyRetrySlots);
    NVDisplayPipe *pipe = __atomic_load_n(&slot->pipe, __ATOMIC_ACQUIRE);
    NVAccel *a = slot->accel;
    IOService *fb = slot->fb;
    IOSurface *s = slot->surface;
    NVResource *resource = slot->resource;
    unsigned current = kNvMaxFB;
    bool contended = false;
    IOReturn result = kIOReturnNotReady;
    const uint64_t start = mach_absolute_time();
    const bool late = start >= nvAccelCopyStopTime(slot);
    if (nvAccelCopyRetryEnabled() && !late &&
        nvAccelCopyRetryReady(slot) && nvAccelCopyRetryEnabled() &&
        a == NVAccel::gAccel && !a->isInactive() && !fb->isInactive() && !pipe->isInactive() &&
        a->pipeFramebuffer(pipe, &current) == fb && current == head &&
        fb->getProperty(NVRM_COPY_PRESENT_PROPERTY) == kOSBooleanTrue &&
        fb->getProperty(NVRM_COPY_PRESENT_VRAM_PROPERTY) == kOSBooleanTrue &&
        (!slot->extended || __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE) == 4) &&
        (!slot->tailDeadline || __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE) == 5) &&
        (!slot->paced || mach_absolute_time() < nvAccelCopyStopTime(slot))) {
        result = nvAccelPresentVramCopy(a, fb, s, nullptr, contended, resource, slot->epoch);
        if (contended) {
            if (++slot->attempts == 6) OSAddAtomic64(1, &gCntIopCopyDeep);
            uint64_t next = 0;
            if (nvAccelCopyRetryNext(slot, &next)) {
                OSAddAtomic64(1, &gCntIopCopyRearms);
                thread_call_enter_delayed(slot->call, next);
                return;
            }
        }
    }
    if (result == kIOReturnSuccess) {
        OSAddAtomic64(1, &gCntIopSrcSurf);
        OSAddAtomic64(1, &gCntIopOk);
        OSAddAtomic64(1, &gCntIopOkHead[head]);
        if (slot->attempts >= 6) OSAddAtomic64(1, &gCntIopCopyDeepOk);
        if (slot->tailDeadline) OSAddAtomic64(1, &gCntIopCopyTailOk[head]);
        OSAddAtomic64(1, &gCntIopCopyRecovered);
        if (slot->extended) {
            OSAddAtomic64(1, &gCntIopCopyPeerOk);
            if (start >= slot->deadline) OSAddAtomic64(1, &gCntIopCopyPeerLateOk);
        }
    } else if (result == kIOReturnBusy) {
        OSAddAtomic64(1, &gCntIopCopyFbBusy);
        if (slot->extended) OSAddAtomic64(1, &gCntIopCopyPeerBusy);
        if (slot->tailDeadline) OSAddAtomic64(1, &gCntIopCopyTailBusy[head]);
    } else {
        OSAddAtomic64(1, &gCntIopCopySkip);
        if (contended || mach_absolute_time() >= nvAccelCopyStopTime(slot)) {
            if (slot->tailDeadline) OSAddAtomic64(1, &gCntIopCopyTailExpired[head]);
            if (slot->extended) OSAddAtomic64(1, &gCntIopCopyPeerExpired);
            if (late) OSAddAtomic64(1, slot->attempts ? &gCntIopCopyRearmLate : &gCntIopCopyFirstLate);
            else if (contended && slot->attempts == (slot->tailDeadline ? 14u : 12u)) OSAddAtomic64(1, &gCntIopCopyLimit);
            else OSAddAtomic64(1, &gCntIopCopyDeadline);
            OSAddAtomic64(1, &gCntIopCopyExpired);
        } else {
            if (slot->tailDeadline) OSAddAtomic64(1, &gCntIopCopyTailCancelled[head]);
            OSAddAtomic64(1, &gCntIopCopyRejected);
        }
    }
    slot->accel = nullptr;
    slot->fb = nullptr;
    slot->surface = nullptr;
    slot->resource = nullptr;
    __atomic_store_n(&slot->pipe, static_cast<NVDisplayPipe *>(nullptr), __ATOMIC_RELEASE);
    _ZN18IOAccelDisplayPipe26signalTransactionInterruptEPv(pipe, nullptr);
    resource->release();
    reinterpret_cast<OSObject *>(s)->release();
    fb->release();
    a->release();
    pipe->release();
}

static bool nvAccelDeferCopy(NVDisplayPipe *pipe, NVAccel *a, IOService *fb, unsigned head,
                             IOSurface *s, NVResource *resource, uint64_t epoch, bool waitForGpu)
{
    if (head >= kNvMaxFB || !pipe || !a || !fb || !s || !resource || !nvAccelCopyRetryEnabled()) return false;
    if (!epoch) return false;
    bool pending = false;
    if (nvSurfCopyState(s->getSurfaceID(), waitForGpu ? &pending : nullptr) != epoch) {
        OSAddAtomic64(1, &gCntIopCopySkip);
        return true;
    }
    NVIopCopyRetry *slot = &gIopCopyRetrySlots[head];
    NVDisplayPipe *empty = nullptr;
    if (!__atomic_compare_exchange_n(&slot->pipe, &empty, pipe, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        OSAddAtomic64(1, &gCntIopCopyOverlap);
        OSAddAtomic64(1, &gCntIopCopySkip);
        return true;
    }
    if (!slot->call) {
        slot->call = thread_call_allocate_with_options(nvAccelRunCopyRetry, slot, THREAD_CALL_PRIORITY_HIGH, THREAD_CALL_OPTIONS_ONCE);
    }
    if (!slot->call) {
        __atomic_store_n(&slot->pipe, static_cast<NVDisplayPipe *>(nullptr), __ATOMIC_RELEASE);
        return false;
    }
    pipe->retain();
    a->retain();
    fb->retain();
    reinterpret_cast<OSObject *>(s)->retain();
    resource->retain();
    slot->accel = a;
    slot->fb = fb;
    slot->surface = s;
    slot->resource = resource;
    slot->epoch = epoch;
    slot->attempts = 0;
    slot->plannedUs = 0;
    slot->waitForGpu = pending;
    const int mode = __atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE);
    slot->paced = !waitForGpu && (mode == 3 || mode == 4 || mode == 5);
    slot->tailAllowed = slot->paced && mode == 5 && head < 2;
    slot->tailDeadline = 0;
    slot->extended = false;
    slot->peerDeadline = 0;
    if (slot->paced && mode == 4) clock_interval_to_deadline(12000, kMicrosecondScale, &slot->peerDeadline);
    if (waitForGpu) OSAddAtomic64(1, &gCntIopCopyGpuDeferred);
    clock_interval_to_deadline(4000, kMicrosecondScale, &slot->deadline);
    OSAddAtomic64(1, &gCntIopCopyDeferred);
    thread_call_enter(slot->call);
    return true;
}

static bool nvAccelDeferPendingCopy(NVDisplayPipe *pipe, NVAccel *a, IOService *fb, unsigned head,
                                    IOSurface *s, NVResource *resource)
{
    if (__atomic_load_n(&gIopCopyRetry, __ATOMIC_ACQUIRE) != 2 || !nvAccelCopyRetryEnabled() ||
        head >= kNvMaxFB || !pipe || !a || !fb || !s || !resource || s->getPixelFormat() != NV_IOP_FMT_BGRA) return false;
    const unsigned id = s->getSurfaceID();
    bool pending = false;
    const uint64_t epoch = nvSurfCopyState(id, &pending);
    if (!epoch || !pending || !nvSVPend(id, 2)) return false;
    const auto width = s->getWidth(), height = s->getHeight(), pitch = s->getBytesPerRow();
    if (!width || !height || width > 16384 || height > 16384 || pitch < width * 4 ||
        pitch > 16384ull * 8 || (pitch & 3)) return false;
    if (nvFamLock(a, true)) {
        nvFamUnlock(a);
        return false;
    }
    if (!nvAccelDeferCopy(pipe, a, fb, head, s, resource, epoch, true)) return false;
    OSAddAtomic64(1, &gCntIopCopyContended);
    return true;
}

#endif
