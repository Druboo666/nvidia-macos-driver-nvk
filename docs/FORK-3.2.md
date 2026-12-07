# This fork: HighDelay 3.2 + sleep/wake and video fixes (RTX 2080, Turing)

Branch `fork/3.2-geekaudio-sleep` is HighDelay's `v3.2-nvk` (051c26ac) with the commits below. It is the driver
running on the RTX 2080 Hackintosh (macOS 26, 2560x1440 120 Hz, HDR and 10-bit) since 2026-12-07.

| Commit | Author | What it does |
|---|---|---|
| Reduce CPU time for 4K NVDEC surface unpacking | GeekAudio (c06906aa) | 4K untile on two workers instead of four |
| Reduce HEVC Main10 output CPU with adaptive plane copying | GeekAudio (fa5c4d74) | luma and chroma in one task, parallel only when output falls behind |
| Avoid treating HEVC prefetch as output overload | GeekAudio (45df4067) | prefetch no longer forces the parallel path |
| Require sustained producer blocking before parallel HEVC untile | GeekAudio (e80dc308) | parallel untile only after a sustained stall |
| NVRM: recover utilization sampling after transient RM delays | GeekAudio (f87f59e2) | GPU % keeps updating after a short RM delay |
| NVRM: wait for the GPU's own firmware boot before resuming after S3 | Faradis | after sleep, waits up to 5 s for GFW_BOOT before RM resumes (the failed wake of 2026-12-07 14:59: `failed to wait for GFW_BOOT: (progress 0x1)`, then Xid 119) |
| NVAccel: map the owning framebuffer scanout after wake | GeekAudio (f22922ae) | maps the screen surface for the GPU again after wake (the frozen picture of 2026-12-07 16:12) |

GeekAudio's four video commits change `video/nvenc-turing.patch` in their repository; 3.2 builds the codec from
`vendor/nvenc`, so each one is applied there as the same source change. None of the GeekAudio commits needed changes
for the RTX 2080; conflicts with 3.2 were resolved by leaving out code 3.2 does not have (see each commit message).

Tested on 2026-12-07: 4K 10-bit HEVC in Stremio decoded by the NVIDIA decoder (`x420` 3840x2160, no dropped frames);
five sleep/wake cycles, including maintenance wakes, with a live desktop afterwards.

## Build the package

On an Intel Mac with Xcode or the Command Line Tools:

```bash
# 1. the official 3.2 package (everything this fork does not change comes from it)
#    download nvidia-macos-driver-3.2-nvk.tar.gz from HighDelay's v3.2-nvk release, then:
mkdir -p ~/fork-build && tar -xzf nvidia-macos-driver-3.2-nvk.tar.gz -C ~/fork-build
#    (check it with its Verify.command; this gives ~/fork-build/pkgroot)

# 2. NVIDIA's open kernel modules 620.70.06, untouched
git clone https://github.com/NVIDIA/open-gpu-kernel-modules ~/fork-build/ogkm-620.70.06
git -C ~/fork-build/ogkm-620.70.06 checkout e6a2e01579fbbd1ca2ed43fef2ee2589e9bd8bd9

# 3. this branch
git clone -b fork/3.2-geekaudio-sleep https://github.com/Druboo666/nvidia-macos-driver-nvk ~/fork-build/src
cd ~/fork-build/src && bash build/build_fork_package.sh ~/fork-build/pkgroot ~/fork-build/ogkm-620.70.06 ~/fork-build/out
```

`build/build_fork_package.sh` builds NVRM, NVRMFB, NVAccel (macOS 15 and 26) and libnvencvt from this branch, puts
them into a copy of the 3.2 package, signs them, reseals the plugin bundle and updates `SHA256SUMS` and
`PACKAGE-IDENTITY.json`. The package check should show only the 3 STOPs the official 3.2 package shows too (Ryzen parts,
two firmware files). The first run compiles NVIDIA's RM and takes a while.

An unmodified `v3.2-nvk` built this way gives the same code and strings as HighDelay's released kexts, so the
differences in the result are only the commits above.

## Install and undo

```bash
cd ~/fork-build/out/pkgroot && sudo ./install.sh --dlss=yes --webkit-fixup=auto --efi-target disk0s1
```

Restart. Undo: run the same command from the official 3.2 `pkgroot`. If the desktop does not come up, see
`READ-ME.md` in the package (macOS boot-fallback, or `nvram "7C436110-AB2A-4BBB-A880-FE41995C9F82:nullmoth-remove=1"`
from Recovery).

To rebuild DLSS during an install, move its manifest away first:
`sudo mv /Library/NullMoth/dlss/manifest.txt /Library/NullMoth/dlss/manifest.txt.old` (or run
`sudo ./dlss_fetch.sh --yes --force` from the package).

## Settings this system uses

OpenCore boot-args for the driver:

```
nvfb=1 nvaccel=1 nvfbheads=4 -nvkmsnosmooth nvrmsettle=10000 nmxaudio=0 nvfbhidpi=1 nvfbhdr=1 nvfb10bit=1
```

`/Library/GPUBundles/nvmtl/nvrm610.conf`, the block the installer keeps on update:

```
# --- my settings, kept on update ---
NVMTL_SANDBOX_NVDEC=Stremio,WhatsApp,Bitwarden,AdobeAcrobat
NVRM_610_BOOST=0
# --- end my settings ---
```

- `NVMTL_SANDBOX_NVDEC`: sandboxed apps allowed to use the NVIDIA video decoder directly. Change the list with
  `sudo tools/fork/nvdec.sh add /Applications/Name.app`, `remove`, `list`, `on` or `off`.
- `NVRM_610_BOOST=0`: leaves clock boost to the GPU's own power management, so it boosts under load and idles down.

## 10-bit desktop

With `nvfb10bit=1` the driver offers 10-bit versions of every mode; macOS has to choose one. `tools/fork/mode10.swift`
shows and sets the depth:

```bash
xcrun swiftc -O -o mode10 tools/fork/mode10.swift
./mode10 list          # current mode and its 8-/10-bit versions
./mode10 10 save       # switch to 10-bit and store it in macOS's display preferences (kept across logins and restarts)
./mode10 8 save        # back to 8-bit
```

`mode10 10 save` is enough on this system: after it, every login came up 10-bit. If a login still comes up 8-bit,
`bash tools/fork/mode10-install.sh` adds a login agent that switches to 10-bit after each login
(`mode10-install.sh uninstall` removes it).

## Checking a wake

```bash
/usr/bin/log show --last 15m --predicate 'eventMessage CONTAINS "GFW_BOOT"'
/usr/bin/log show --last 15m --predicate 'eventMessage CONTAINS "MM commit"'
```

After a wake: `wake: GFW_BOOT complete after N ms`, and `MM commit: MAPPED ... (scanout 1)` lines, not only `NOT MAPPED`.
