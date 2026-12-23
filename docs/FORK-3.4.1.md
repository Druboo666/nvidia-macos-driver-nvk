# This fork: 3.4.1 with GeekAudio's features and the S3 firmware wait

Branch `fork/3.4.1-geekaudio` is GeekAudio's `v3.4.1-geekaudio.13-stable` (28037681, itself HighDelay 3.4.1 plus the
GeekAudio commits, with their history and authors) and the commits below. It replaces `fork/3.2-geekaudio-sleep`.

| Commit | What it does |
|---|---|
| NVRM: wait for the GPU's own firmware boot before resuming after S3 | after sleep, waits up to 5 s for GFW_BOOT before RM resumes. It runs after GeekAudio's PCIe link retry (`nvrms3fix=1`) and before the panel state is restored |
| build: build_fork_package.sh | compiles the driver from this branch and puts it into HighDelay's 3.4 package |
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
| AppleVTD group | `NVMTL_P010_LINEAR_VRAM`, `NVMTL_SURFIN_LINEAR_VRAM`, `NVMTL_WS_AHEAD_THREAD`, `_FOLLOWUP_SUBMIT`, `_READY_BATCH`, `_PEER_SCHEDULED`, `_RESERVED_TAIL`, `NVRM_EVENT_FENCE_SLEEP` | automatic only while macOS runs AppleVTD. Turn VT-d on only with this driver: 3.4 has no DMA remapping |
| Dynamic encode boost | `NVMTL_NVENC_DYNAMIC_BOOST`, `NVMTL_NVENC_HEVC_DYNAMIC_BOOST` | added here for TU104 with the Turing encoder libraries; works on the RTX 2080 but was not reliably faster, see NVENC-DYNAMIC-BOOST.md |
| VRAM temperature | `nvmtl-smi --sensors` | added here for EVGA iCX2 cards: the hottest of the three thermistors beside the memory, not a sensor inside the chips. TU10x reports no memory temperature of its own, and NVAccel's register reading stays `10de:2206` only |

The driver runs on the RTX 2080 with and without AppleVTD. Sleep and wake have not been tried with this build.

## Build

`build/build_fork_package.sh` describes its arguments and the source trees it needs. The only GeekAudio binary in it is the CUDA archive described below. NVRMFB
and NVAccel (15 and 26) come out with the same SHA-256 as the inputs recorded in `build/package_geekaudio_r13.py`.

Still taken unchanged from HighDelay's official 3.4 package:

- NVIDIA's GPU firmware (`Users/Shared/nvfw`) and the NVIDIA NGX files for Wine; there is no source for these
- `libnvenc_h264*`, `libnvenc_hevc*`, `libnvdec_h264*`, `libnvdec_hevc`: this tree has no build script for them
- `air-runtime` (LLVM 21.1.8 and zstd)
- the Windows DLLs of DXVK, vkd3d-proton and DXVK-NVAPI
- `nullmoth-runtime-check` and the optional NVWebKitFixup kext

The optional NMXAudio 1.0.2, NMIntelFB and NMGopFB are built from this branch.

### Same files as NullMoth's release

`build/match_release_layout.py` adds every file of `nullmoth-nvidia-3.4.1.tar.gz` that was missing, at the same path, and
stops the build if one is absent. They are built from source except three copied from that release, pinned by hash:
`NMTrust.kext` and `NMTrustList.plist`, which have no public source, and `ai/Hackintosh-cuda-v3.3.0.zip`, GeekAudio's
prebuilt local AI package (RTX 30, 40 and 50 only; this fork's `ai_install.sh` downloads its own copy and ignores it). `install.sh` activates none of the added kexts. Differences that remain:

- the Vulkan loader's file name carries the version built here
- `SHA256SUMS`, `BASELINE-IDENTITY.json` and the scripts are this fork's; NullMoth's `.sig` files cannot be made here

`nvrm610.conf` gets the WindowServer and 10-bit video defaults of `build/geekaudio-341-r9.json`. A user's own settings
come after them in the file and are kept by the installer.
