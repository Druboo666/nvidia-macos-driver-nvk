#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "class/cl00de.h"

struct sensor_device {
    uint64_t accelerator, pci, total, active, link, capabilities;
    uint32_t gpu;
    unsigned vendor, device, subvendor, boardMemory;   /* PCI IDs; EVGA iCX2 memory reading in Celsius, 0 = none */
    bool haveBoardFans;
    unsigned boardFans[2];   /* fans 2 and 3 of an EVGA iCX2 card, RPM */
    bool found, haveTotal, haveActive, haveLink, haveCapabilities;
};

static inline bool sensor_id(const char *name, uint64_t *result)
{
    if (!name || !*name) return false;
    uint64_t n = 0;
    for (; *name; ++name) {
        unsigned digit = (unsigned)(*name - '0');
        if (digit > 9 || n > (UINT64_MAX - digit) / 10) return false;
        n = n * 10 + digit;
    }
    *result = n;
    return n != 0;
}

static inline bool sensor_head(struct sensor_device *device, uint64_t id)
{
    if (id >= UINT32_MAX || (device->found && device->gpu != id)) return false;
    device->gpu = (uint32_t)id;
    device->found = true;
    return true;
}

static inline bool sensor_select(const struct sensor_device *device, const NvU32 *ids,
                                 unsigned count, unsigned *index)
{
    if (!device->found) return false;
    unsigned found = count;
    for (unsigned i = 0; i < count; i++) {
        if (ids[i] != device->gpu) continue;
        if (found != count) return false;
        found = i;
    }
    if (found == count) return false;
    *index = found;
    return true;
}

static inline bool sensor_copy(const volatile NvU64 *seq, const void *src, void *dst, size_t size)
{
    for (unsigned i = 0; i < 4; ++i) {
        NvU64 before = __atomic_load_n(seq, __ATOMIC_ACQUIRE);
        if (!RUSD_SEQ_DATA_VALID(before)) continue;
        memcpy(dst, src, size);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (before == __atomic_load_n(seq, __ATOMIC_RELAXED)) return true;
    }
    memset(dst, 0, size);
    return false;
}

#define SENSOR_SAMPLE(member, value) sensor_copy(&(member).lastModifiedTimestamp, &(member), &(value), sizeof(value))

static inline void sensor_link(FILE *out, const char *kind, uint64_t bits)
{
    unsigned gen = bits & 15u, width = (bits >> 4) & 63u;
    if (gen >= 1 && gen <= 6) fprintf(out, "pcie_%s_gen %u\n", kind, gen);
    if (width == 1 || width == 2 || width == 4 || width == 8 || width == 12 || width == 16 || width == 32)
        fprintf(out, "pcie_%s_width %u\n", kind, width);
}

static inline void sensor_report(const struct sensor_device *device, const NV00DE_SHARED_DATA *d, FILE *out)
{
    fprintf(out, "sensors_version 1\nnvaccel_registry_id %llu\npci_registry_id %llu\nnvrm_gpu_id %u\n",
            (unsigned long long)device->accelerator, (unsigned long long)device->pci, device->gpu);
    if (device->haveLink) sensor_link(out, "current", device->link);
    if (device->haveCapabilities) sensor_link(out, "max", device->capabilities);
    if (device->haveTotal && device->total) {
        fprintf(out, "vram_total_bytes %llu\n", (unsigned long long)device->total);
        if (device->haveActive && device->active <= device->total)
            fprintf(out, "vram_active_bytes %llu\n", (unsigned long long)device->active);
    }
    RUSD_PMA_MEMORY_INFO pma;
    if (SENSOR_SAMPLE(d->pmaMemoryInfo, pma) && pma.totalPmaMemory && pma.freePmaMemory <= pma.totalPmaMemory &&
        (!device->haveTotal || pma.totalPmaMemory <= device->total)) {
        fprintf(out, "pma_total_bytes %llu\npma_used_bytes %llu\n", (unsigned long long)pma.totalPmaMemory,
                (unsigned long long)(pma.totalPmaMemory - pma.freePmaMemory));
    }
    static const char *const names[] = {"temperature_c", "vram_temperature_c"};
    const int types[] = {RUSD_TEMPERATURE_TYPE_GPU, RUSD_TEMPERATURE_TYPE_MEMORY};
    for (unsigned i = 0; i < 2; ++i) {
        RUSD_TEMPERATURE t;
        if (SENSOR_SAMPLE(d->temperatures[types[i]], t) && t.temperature > 0 && t.temperature < 150 * 256)
            fprintf(out, "%s %.2f\n", names[i], (double)t.temperature / 256.0);
        else if (i == 1 && device->boardMemory)
            fprintf(out, "vram_temperature_c %u.00\nvram_temperature_source evga-icx2-board\n", device->boardMemory);
    }
    RUSD_INST_POWER_USAGE instant;
    if (SENSOR_SAMPLE(d->instPowerUsage, instant) && instant.info.instGpuPower != UINT32_MAX)
        fprintf(out, "power_w %.3f\n", instant.info.instGpuPower / 1000.0);
    RUSD_AVG_POWER_USAGE average;
    if (SENSOR_SAMPLE(d->avgPowerUsage, average) && average.info.averageGpuPower != UINT32_MAX)
        fprintf(out, "average_power_w %.3f\n", average.info.averageGpuPower / 1000.0);
    RUSD_POWER_LIMITS limit;
    if (SENSOR_SAMPLE(d->powerLimitGpu, limit) && limit.info.requestedmW && limit.info.enforcedmW &&
        limit.info.requestedmW != UINT32_MAX && limit.info.enforcedmW != UINT32_MAX)
        fprintf(out, "power_limit_w requested %.1f enforced %.1f\n",
                limit.info.requestedmW / 1000.0, limit.info.enforcedmW / 1000.0);
    RUSD_PERF_CURRENT_PSTATE state;
    if (SENSOR_SAMPLE(d->perfCurrentPstate, state) && state.currentPstate <= 15)
        fprintf(out, "pstate P%u\n", state.currentPstate);
    RUSD_PERF_DEVICE_UTILIZATION busy;
    if (SENSOR_SAMPLE(d->perfDevUtil, busy)) {
        static const char *const engines[] = {"gpu", "memory", "nvenc", "nvdec"};
        const unsigned values[] = {busy.info.gpuPercentBusy, busy.info.memoryPercentBusy,
            busy.info.engUtil[RUSD_ENG_UTILIZATION_VID_ENG_NVENC].clkPercentBusy,
            busy.info.engUtil[RUSD_ENG_UTILIZATION_VID_ENG_NVDEC].clkPercentBusy};
        for (unsigned i = 0; i < sizeof values / sizeof *values; ++i)
            if (values[i] <= 100) fprintf(out, "util_%s_pct %u\n", engines[i], values[i]);
    }
    RUSD_CLK_THROTTLE_INFO throttle;
    if (SENSOR_SAMPLE(d->clkThrottleInfo, throttle) && throttle.reasonMask != UINT32_MAX)
        fprintf(out, "throttle_reasons 0x%x\n", throttle.reasonMask);
    RUSD_CLK_PUBLIC_DOMAIN_INFOS clocks;
    if (SENSOR_SAMPLE(d->clkPublicDomainInfos, clocks)) {
        static const char *const domains[] = {"graphics", "memory", "video", "sm"};
        _Static_assert(RUSD_CLK_PUBLIC_DOMAIN_MAX_TYPE == 4, "clock domains");
        for (unsigned i = 0; i < RUSD_CLK_PUBLIC_DOMAIN_MAX_TYPE; ++i) {
            NvU32 khz = clocks.info[i].actualClkKHz;
            if (khz && khz != UINT32_MAX) fprintf(out, "clock_mhz_%s %.3f\n", domains[i], khz / 1000.0);
        }
    }
    if (device->haveBoardFans)
        fprintf(out, "icx_fan_2_rpm %u\nicx_fan_3_rpm %u\n", device->boardFans[0], device->boardFans[1]);
    RUSD_FAN_COOLER_STATUS fans;
    if (SENSOR_SAMPLE(d->fanCoolerStatus, fans)) {
        fprintf(out, "fan_sample %llu\n", (unsigned long long)fans.lastModifiedTimestamp);
        for (unsigned i = 0; i < RUSD_FAN_COOLER_MAX_COOLERS; ++i) {
            NvU32 rpm = fans.info.rpmCurr[i];
            if (rpm <= 30000) fprintf(out, "fan_slot_%u_raw_rpm %u\n", i, rpm);
        }
    }
}

#undef SENSOR_SAMPLE
