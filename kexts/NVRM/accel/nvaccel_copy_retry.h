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
    uint64_t epoch;
    unsigned attempts;
    bool waitForGpu;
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
    return (mode == 1 || mode == 2) &&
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
    if (nvAccelCopyRetryEnabled() && mach_absolute_time() < slot->deadline &&
        nvAccelCopyRetryReady(slot) && nvAccelCopyRetryEnabled() &&
        a == NVAccel::gAccel && !a->isInactive() && !fb->isInactive() && !pipe->isInactive() &&
        a->pipeFramebuffer(pipe, &current) == fb && current == head &&
        fb->getProperty(NVRM_COPY_PRESENT_PROPERTY) == kOSBooleanTrue &&
        fb->getProperty(NVRM_COPY_PRESENT_VRAM_PROPERTY) == kOSBooleanTrue) {
        result = nvAccelPresentVramCopy(a, fb, s, nullptr, contended, resource, slot->epoch);
        if (contended && ++slot->attempts < 12) {
            uint64_t next = 0;
            clock_interval_to_deadline(200, kMicrosecondScale, &next);
            if (next < slot->deadline) {
                thread_call_enter_delayed(slot->call, next);
                return;
            }
        }
    }
    if (result == kIOReturnSuccess) {
        OSAddAtomic64(1, &gCntIopSrcSurf);
        OSAddAtomic64(1, &gCntIopOk);
        OSAddAtomic64(1, &gCntIopOkHead[head]);
        OSAddAtomic64(1, &gCntIopCopyRecovered);
    } else if (result == kIOReturnBusy) {
        OSAddAtomic64(1, &gCntIopCopyFbBusy);
    } else {
        OSAddAtomic64(1, &gCntIopCopySkip);
        if (contended || mach_absolute_time() >= slot->deadline) OSAddAtomic64(1, &gCntIopCopyExpired);
        else OSAddAtomic64(1, &gCntIopCopyRejected);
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
    if (!slot->call) slot->call = thread_call_allocate(nvAccelRunCopyRetry, slot);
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
    slot->waitForGpu = pending;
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
