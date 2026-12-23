# This fork: 3.4.1 with GeekAudio's features and the S3 firmware wait

Branch `fork/3.4.1-geekaudio` is GeekAudio's `v3.4.1-geekaudio.13-stable` (28037681, itself HighDelay 3.4.1 plus the
GeekAudio commits, with their history and authors) and the commits below. It replaces `fork/3.2-geekaudio-sleep`.

| Commit | What it does |
|---|---|
| NVRM: wait for the GPU's own firmware boot before resuming after S3 | after sleep, waits up to 5 s for GFW_BOOT before RM resumes. It runs after GeekAudio's PCIe link retry (`nvrms3fix=1`) and before the panel state is restored |
| build: build_fork_package.sh | puts this branch's NVRM into the r13 package |
| tools/fork | 10-bit desktop and NVDEC app-list helpers |

The four video commits, the utilization fix and the scanout-after-wake fix of the 3.2 branch are already in r13.

## What NVControl can now control, and on which card

| NVControl option | Setting | RTX 2080 (TU104) |
|---|---|---|
| WindowServer ready and idle submission, single surface, scheduled callbacks | `NVMTL_WS_IDLE_SUBMIT`, `_READY_SUBMIT`, `_SINGLE_SURFACE`, `_INLINE_SCHEDULED` | no card check |
| 10-bit video surfaces | `NVMTL_P010_ASYNC`, `_MAPPING_PROFILE`, `_ACTIVE_SWEEP` | no card check |
| Buffered copy retry and counters | `debug.nvaccel_iop_copy_retry`, `nvaccel_iop_copy_*` | no card check; needs `nvrmfbcopyflip=1` |
| VBL phase and pre-zero pool counters | `debug.nvrmfb_vbl_phase_*`, `nvrmfb_vram_prezero_*` | no card check |
| BAR1 address, ReBAR and Above 4G | `nvrm-bar1-*`, `nvrm-rebar*`, `nvrm-above-4g` | no card check |
| S3 wake recovery | `nvrms3fix=1` | no card check; written for eDP laptops |
| AppleVTD group | `NVMTL_P010_LINEAR_VRAM`, `NVMTL_SURFIN_LINEAR_VRAM`, `NVMTL_WS_AHEAD_THREAD`, `_FOLLOWUP_SUBMIT`, `_READY_BATCH`, `_PEER_SCHEDULED`, `_RESERVED_TAIL`, `NVRM_EVENT_FENCE_SLEEP` | automatic only while macOS runs AppleVTD |
| Dynamic encode boost | `NVMTL_NVENC_DYNAMIC_BOOST` | no: GA102 only |
| VRAM temperature from NVAccel | | no: RTX 3080 `10de:2206` only |

None of this has been booted on the RTX 2080 yet.

## Build

`build/build_fork_package.sh` describes its three arguments. NVRMFB and NVAccel (15 and 26) built from this branch with
the r13 definitions have the same SHA-256 as the inputs recorded in `build/package_geekaudio_r13.py`, so the package
keeps GeekAudio's binaries for everything except NVRM.
