# Per-accelerator read-only sensors

Build the driver helper using the patched NVK Mesa tree with the card-selection patch and the matching NVIDIA class headers.

```sh
export OGKM=/path/to/open-gpu-kernel-modules-620.70.06
bash tools/nvmtl-smi/build.sh "$MESA" "$OUT/nvmtl-smi"
"$OUT/nvmtl-smi" --sensors "$NVACCEL_REGISTRY_ID"
```

Use the NVIDIA 620.70.06 class header even when the patched Mesa checkout links to another SDK. The helper checks the 3,184-byte shared block and its field offsets at build time. Both invocation modes request read-only access through the system memory path. Mixing this with a video-memory mapping can cause a mapping failure. The helper releases the mapping and RM objects after reading the report.

The argument is the positive decimal registry entry ID of an NVAccel service. The numeric GPU-index invocation retains its original output. Use the new mode only with a compatible helper. Older helpers can interpret a nonnumeric argument as GPU zero. Reject output unless the exit status is zero, `sensors_version` is 1 and both registry IDs match the selected records.

This helper opens a read-only sampling session through the existing RM interface. It selects the accelerator before opening RM, finds the NVRM service under the same PCI device, requires its display heads to agree on one GPU ID and requires that ID to occur exactly once in RM's attached IDs. It checks the relationship again after the usual sampling delay. Headless devices with no matching display nub, conflicting IDs, lost devices and ambiguous providers fail closed. In that case use only available per-device registry data. The helper does not load a kext, publish SMC keys or write sysctls.

## Line protocol

Each line starts with a field name followed by a space and its value. Values are decimal numbers except where specified below. An omitted reading is unavailable. Each shared-data field requires a stable, valid update sequence. This is a one-shot observation. The firmware updates fields independently. Sequence consistency alone does not prove freshness.

| Field | Unit and interpretation |
| --- | --- |
| nvaccel_registry_id, pci_registry_id, nvrm_gpu_id | Current boot accelerator, PCI parent and RM GPU ID. Keep these identifiers distinct. |
| temperature_c, vram_temperature_c | GPU and memory sensor in degrees Celsius from the corresponding RUSD slots, in units of 1/256 degree before conversion. Never synthesize one from another. |
| icx_fan_2_rpm, icx_fan_3_rpm | EVGA RTX 20 cards with iCX2 only: the two fans the card's own controller drives, which RM does not report. 0 means stopped. Fan 1 is `fan_slot_0`. |
| vram_temperature_source | Present only when `vram_temperature_c` is not from RUSD. `evga-icx2-board`: the hottest of the three board thermistors beside the memory on an EVGA RTX 20 card with iCX2, read over the GPU's I2C bus. |
| clock_mhz_graphics, clock_mhz_memory, clock_mhz_video, clock_mhz_sm | Actual kHz divided by 1,000. Zero or invalid clocks are omitted. |
| power_w, average_power_w | Instantaneous and average GPU power in watts. Excludes module and CPU power. |
| power_limit_w | Two labeled values in watts, in the order requested and enforced. |
| pstate | A P prefix followed by the current state number. |
| util_gpu_pct, util_memory_pct, util_nvenc_pct, util_nvdec_pct | Busy percentages from 0 through 100. |
| throttle_reasons | Hexadecimal mask with a 0x prefix. |
| fan_sample | Fan block update token. Compare within the same selected GPU and boot. |
| fan_slot_0_raw_rpm through fan_slot_15_raw_rpm | Zero-based controller slots. A positive value confirms activity. A zero can also mean an unused slot. Preserve holes. Mark a known slot stopped only with fresh zero evidence after observed positive RPM. A missing field, invalid sample or repeated token cannot establish a stop. Clear history on device change or sleep. |
| pcie_current_gen, pcie_current_width, pcie_max_gen, pcie_max_width | Advertised PCI registry values. Link status and capability are separate. Generation is the PCIe speed code and width is a lane count. |
| vram_total_bytes, vram_active_bytes | PCI VRAM capacity and IOAccelerator in-use accounting. A measured zero is valid. |
| pma_total_bytes, pma_used_bytes | RM page allocator capacity and total minus free. Keep separate from IOAccelerator accounting, BAR1 aperture and memory-controller utilization. |

## Existing registry data

Use the selected NVAccel and its direct IOPCIDevice parent. CPU-visible VRAM capacity comes from `VRAM,totalsize` in bytes or `VRAM,totalMB` in MiB. NVAccel publishes `PerformanceStatisticsAccum.inUseVidMemoryBytes`. Read `PerformanceStatistics` separately. `Temperature(C)` is the core reading. An invalid TSENS sample can leave a previous value visible. `Device Utilization %` and `GPU Core Utilization %` are two names for core busy time. `GPU Memory Utilization %` is controller busy time. `GPU Video Engine Utilization %` is encode and `GPU Video Decode Utilization %` is decode. These five utilization keys expire after five seconds without a new sample. Zero is valid for idle engines.

The PCI link status and link capabilities use bits 3 through 0 for the speed code and bits 9 through 4 for width. A registry snapshot does not establish real-time link retraining. A global sensor endpoint cannot by itself identify the selected GPU.

## Offline tests

```sh
H="$OGKM/src/common/sdk/nvidia/inc"
for name in test_evga_icx test_sensor_snapshot test_sensor_registry test_rusd_format test_tgp_format
do
  xcrun clang -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -isystem "$H" "tools/nvmtl-smi/$name.c" -framework CoreFoundation -o "$OUT/$name" && "$OUT/$name"
done
```

The fixtures use a synthetic RUSD block and mocked registry services. Both the old index mode and the new ID mode were also exercised twice on one GeForce RTX 3080 running Intel macOS 26.7.4. The card supplied two active RPM readings and no valid memory temperature. Mapping, unmapping and object release returned success in both modes. A non-accelerator registry ID returned an error with no sample. Hardware validation still needs multiple devices, firmware-specific memory temperature availability, changing RPM, load and sleep/wake. No third-party SMC plugin is required.
