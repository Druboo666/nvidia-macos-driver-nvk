#include <assert.h>
#include "sensor_snapshot.h"

static NV00DE_SHARED_DATA block;
static char text[4096];

static void read_snapshot(const struct sensor_device *device)
{
    memset(text, 0, sizeof text);
    FILE *out = fmemopen(text, sizeof text, "w");
    assert(out);
    sensor_report(device, &block, out);
    assert(!fclose(out));
}

int main(void)
{
    uint64_t n;
    const char *invalid[] = {"", "-1", "+123", "1x", "0", " 22", "18446744073709551616"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) assert(!sensor_id(invalid[i], &n));
    assert(sensor_id("4294969247", &n) && n == 4294969247ULL);
    struct sensor_device device = {.accelerator=n, .pci=4294968369ULL};
    NvU32 ids[] = {0, 256, UINT32_MAX, UINT32_MAX};
    unsigned slot;
    assert(!sensor_select(&device, ids, 4, &slot));
    assert(!sensor_head(&device, UINT32_MAX));
    assert(sensor_head(&device, 256) && sensor_head(&device, 256));
    assert(!sensor_head(&device, 257));
    assert(sensor_select(&device, ids, 4, &slot) && slot == 1);
    ids[0] = ids[1];
    assert(!sensor_select(&device, ids, 4, &slot));
    ids[0] = ids[1] = 15;
    assert(!sensor_select(&device, ids, 4, &slot));
    device.haveLink = device.haveCapabilities = true;
    device.link = 61700;
    device.capabilities = 4541700;
    device.haveTotal = device.haveActive = true;
    device.total = 10ULL << 30;
    device.active = 0;
    read_snapshot(&device);
    assert(strstr(text, "nvaccel_registry_id 4294969247\npci_registry_id 4294968369\nnvrm_gpu_id 256\n"));
    assert(strstr(text, "pcie_current_gen 4\npcie_current_width 16\npcie_max_gen 4\npcie_max_width 16\n"));
    assert(strstr(text, "vram_total_bytes 10737418240\nvram_active_bytes 0\n"));
    assert(!strstr(text, "temperature_c") && !strstr(text, "fan_slot") && !strstr(text, "pma_"));
    device.active = 6ULL << 30;
    block.pmaMemoryInfo.lastModifiedTimestamp = RUSD_SEQ_START + 2;
    block.pmaMemoryInfo.totalPmaMemory = 9ULL << 30;
    block.pmaMemoryInfo.freePmaMemory = 2ULL << 30;
    block.temperatures[0].lastModifiedTimestamp = 1;
    block.temperatures[0].temperature = 55 * 256 + 128;
    block.temperatures[1].lastModifiedTimestamp = 2;
    block.temperatures[1].temperature = 70 * 256;
    block.instPowerUsage.lastModifiedTimestamp = 3;
    block.instPowerUsage.info.instGpuPower = 80023;
    block.avgPowerUsage.lastModifiedTimestamp = 4;
    block.avgPowerUsage.info.averageGpuPower = 77001;
    block.clkPublicDomainInfos.lastModifiedTimestamp = 5;
    block.clkPublicDomainInfos.info[0].actualClkKHz = 1125125;
    block.clkPublicDomainInfos.info[1].actualClkKHz = 9301000;
    block.perfDevUtil.lastModifiedTimestamp = 6;
    block.perfDevUtil.info.gpuPercentBusy = 88;
    block.perfDevUtil.info.memoryPercentBusy = 101;
    block.perfDevUtil.info.engUtil[RUSD_ENG_UTILIZATION_VID_ENG_NVDEC].clkPercentBusy = 31;
    block.perfCurrentPstate.lastModifiedTimestamp = 6;
    block.perfCurrentPstate.currentPstate = 1;
    block.powerLimitGpu.lastModifiedTimestamp = 6;
    block.powerLimitGpu.info.requestedmW = 345000;
    block.powerLimitGpu.info.enforcedmW = 310000;
    block.clkThrottleInfo.lastModifiedTimestamp = 6;
    block.clkThrottleInfo.reasonMask = 16;
    block.fanCoolerStatus.lastModifiedTimestamp = 6;
    for (unsigned i = 0; i < 16; ++i) block.fanCoolerStatus.info.rpmCurr[i] = UINT32_MAX;
    block.fanCoolerStatus.info.rpmCurr[0] = 0;
    block.fanCoolerStatus.info.rpmCurr[2] = 875;
    block.fanCoolerStatus.info.rpmCurr[3] = 40000;
    block.fanCoolerStatus.info.rpmCurr[15] = 1430;
    read_snapshot(&device);
    assert(strstr(text, "vram_active_bytes 6442450944\n"));
    assert(strstr(text, "pma_total_bytes 9663676416\npma_used_bytes 7516192768\n"));
    assert(strstr(text, "temperature_c 55.50\n") && strstr(text, "vram_temperature_c 70.00\n"));
    assert(strstr(text, "power_w 80.023\n") && strstr(text, "average_power_w 77.001\n"));
    assert(strstr(text, "clock_mhz_graphics 1125.125\nclock_mhz_memory 9301.000\n"));
    assert(!strstr(text, "clock_mhz_sm"));
    assert(strstr(text, "fan_sample 6\nfan_slot_0_raw_rpm 0\nfan_slot_2_raw_rpm 875\nfan_slot_15_raw_rpm 1430\n"));
    assert(strstr(text, "power_limit_w requested 345.0 enforced 310.0\npstate P1\n"));
    assert(strstr(text, "util_gpu_pct 88\nutil_nvenc_pct 0\nutil_nvdec_pct 31\nthrottle_reasons 0x10\n"));
    assert(!strstr(text, "util_memory_pct"));
    block.fanCoolerStatus.lastModifiedTimestamp = RUSD_TIMESTAMP_WRITE_IN_PROGRESS;
    block.clkPublicDomainInfos.lastModifiedTimestamp = RUSD_SEQ_START + 1;
    block.instPowerUsage.info.instGpuPower = UINT32_MAX;
    block.avgPowerUsage.lastModifiedTimestamp = 0;
    block.temperatures[1].temperature = 0;
    block.pmaMemoryInfo.freePmaMemory = block.pmaMemoryInfo.totalPmaMemory + 1;
    device.active = device.total + 1;
    device.capabilities = device.link = UINT32_MAX;
    read_snapshot(&device);
    assert(!strstr(text, "fan_") && !strstr(text, "clock_") && !strstr(text, "power_w"));
    assert(!strstr(text, "vram_temperature_c") && !strstr(text, "vram_active_bytes"));
    assert(!strstr(text, "pma_") && !strstr(text, "pcie_"));
    assert(!strstr(text, "icx_fan"));
    device.boardMemory = 49;
    device.haveBoardFans = true;
    device.boardFans[1] = 540;
    read_snapshot(&device);
    assert(strstr(text, "icx_fan_2_rpm 0\nicx_fan_3_rpm 540\n"));
    assert(strstr(text, "vram_temperature_c 49.00\nvram_temperature_source evga-icx2-board\n"));
    block.temperatures[1].temperature = 70 * 256;   /* the GPU's own sensor always wins */
    read_snapshot(&device);
    assert(strstr(text, "vram_temperature_c 70.00\n") && !strstr(text, "evga"));
    block.temperatures[1].temperature = 0;
    device.boardMemory = 0;
    device.haveBoardFans = false;
    device.haveTotal = false;
    block.temperatures[0].temperature = 150 * 256;
    block.pmaMemoryInfo.lastModifiedTimestamp = 0;
    block.pmaMemoryInfo.freePmaMemory = 0;
    read_snapshot(&device);
    assert(!strstr(text, "temperature_c") && !strstr(text, "pma_") && !strstr(text, "vram_"));
    puts("PASS device identity, duplicate heads, PCIe, fan slots, temperatures, clocks, power, memory, invalid sequences");
    return 0;
}
