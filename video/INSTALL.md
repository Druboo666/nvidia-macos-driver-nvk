# Additional NVIDIA video codecs

This driver can bundle [mickys/nvenc](https://github.com/mickys/nvenc) with a
pinned Turing overlay. On RTX 20 / TU10x, it adds hardware **VP8 and VP9 decoding**
through VideoToolbox while retaining the driver's H.264/HEVC encoders and decoders.
VP9 supports 8-bit NV12 and 10-bit P010 output. Low-level 12-bit VP9 decoding is
separate from the VideoToolbox output formats.

**VP8/VP9 encoding and AV1 encode/decode are not provided by Turing's hardware.**
Use an application's software encoder for VP8/VP9. The addon cannot add absent
hardware capabilities. Ada, TU117 and Ampere retain the upstream codec selection;
the new VP8 VideoToolbox adapter is enabled for TU10x only. Ada keeps its upstream
H.264/HEVC/AV1 encoders. Ampere keeps the driver's H.264/HEVC encoders and the
addon's upstream VP9/AV1 decoders. TU117 keeps its upstream H.264/HEVC encoders.
MX450 PCI IDs `1f97`, `1f98` and `1f9c` have no NVENC/NVDEC engines and are
excluded. Other families retain their existing codec sets; hardware support alone
does not mean every format/profile has a VideoToolbox adapter in this driver.
Check NVIDIA's [hardware matrix](https://developer.nvidia.com/video-encode-decode-support-matrix).

## Installed driver

Packages built with `--video-runtime` include `libnvencvt.dylib` beside the Metal
plugin and a source/license record in `/Library/GPUBundles/nvmtl/video`.
`NVMTL_NVENCVT=1` in `/Library/GPUBundles/nvmtl/nvrm610.conf` enables the addon.
Applications register it when creating a Metal device; VideoToolbox encoder and
decoder services also register their own codec role at plugin load, without a
render device. Configuration is applied before service registration. On systems
where a single RTX 30-series PCI display controller is present and the existing
accelerator bridge is accessible from the QuickTime Player sandbox, QuickTime can
register the addon's in-process H.264 and HEVC decoders. Systems with a second
display controller, including a headless iGPU, retain the system decoder route.
Other native sandboxed players can opt in through the list below. A pre-existing
explicit setting is preserved. Restart the application after changing it; no
reboot is needed for a userland codec update.

A sandboxed player can register the hardware decoders in its own process when
listed in `NVMTL_SANDBOX_NVDEC` and its accelerator bridge is accessible. The package
lists `Stremio` and Tencent Video (`QQLive`) by default. To customize the list, put
the setting in the `my settings, kept on update`
block of `nvrm610.conf`. Separate exact process names with commas and keep the
value within 64 characters for installer updates. Use an empty value to disable
the list. Remove an app whose picture freezes.

Applications must request VideoToolbox decoding for that codec. A registered
VP8 decoder does not redirect an application's private software VP8 decoder.
Container support and codec negotiation remain application-specific. Browser,
Discord, OBS and QuickTime use should be qualified separately from API tests.
Edge 156 VP9 YouTube playback at **2160p60** is verified on RTX 2060 SUPER / Tahoe
with VideoToolbox decoding and ANGLE enabled. If an earlier GPU crash forced
software rendering, fully quit and reopen the browser after updating.
[Browser repair and validation](../docs/BROWSER-VIDEO-DECODING.md).

On Intel Sequoia and Tahoe, install the matching optional NVWebKitFixup helper
in OpenCore and reboot. The complete package enables `NVMTL_WEBKIT_NVDEC=1`
by default. WebKit can then register the built-in H.264/HEVC decoders and the
addon's supported VP8, VP9 and AV1 decoders in its GPU process. The pinned addon
exposes AV1 on GA10x Ampere and Ada. Safari's codec and container selection still
applies. VP9 hardware playback was verified in Safari on an RTX 2060 SUPER.
[Safari setup and recovery](../docs/SAFARI-WEBGL.md).

For command-line tools, preload the codec before their first VideoToolbox
session. For example, with an existing compatible FFmpeg installation:

```sh
DYLD_INSERT_LIBRARIES=/Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/libnvencvt.dylib \
  ffmpeg -hwaccel videotoolbox -i input.webm -f null -
```

To disable the addon, add this block to `nvrm610.conf` (or put the setting inside
its existing block), then restart the affected applications. These markers keep
the setting across driver upgrades:

```ini
# --- my settings, kept on update ---
NVMTL_NVENCVT=0
# --- end my settings ---
```

Built-in H.264/HEVC codecs remain available. Remove the addon library only as part
of a signed bundle update or reinstall the previous complete driver package.

## Build and package

From the repository root, using sibling directories of your choice:

```sh
python3 build/build_nvenc.py ../nvenc-source ../nvenc-runtime --fetch
```

The builder verifies the pinned source and dependency revisions, applies only
the recorded overlay, builds/signs the x86_64 macOS 15.0 library, and records its
source identity, compiler, license notices and payload hashes in
`NVENC-BUILD.json`. Existing unrelated source edits and output directories are
rejected.

Pass `--video-runtime ../nvenc-runtime` to `build/stage_package.py`
alongside the normal Minecraft, Wine and driver build inputs, then complete the
normal Zink/combined package steps. Keep this runtime in future complete driver
packages. No kernel or CGL changes are required for the codec library.
The builder and package verifier require the matching scoped registration API
(`NVEncVT_RegisterCodecs`, version 2); rebuild an older addon before packaging it
with this plugin.

## Validation

On an RTX 2060 SUPER / Tahoe 26.7.1, 48 hardware VideoToolbox sessions decoded
360 synthetic VP8/VP9 frames through 4K, with every luma/chroma sample matching
libvpx. This includes odd dimensions, VP9 10-bit output, synchronous/asynchronous
delivery and minimal browser output requests. Every frame has IOSurface backing.
Separate checks confirmed installed-driver loading. The retained
H.264/HEVC hardware encoders each produced eight valid packets in a smoke test.

Ada, Ampere and TU117 codec registration is regression-tested with recorded OS
calls; those cards and Sequoia have not received hardware codec testing here.
Constructor-only service-role probes also pass on the RTX 2060 SUPER, including
VP8/VP9 pixel comparisons and H.264/HEVC hardware encoding without a Metal render
device. These probes do not reproduce an Apple XPC service's sandbox.
See the [initial validation](../docs/VIDEO-CODECS-VALIDATION.json),
[browser follow-up](../docs/BROWSER-VIDEO-DECODING.json) and the probes in
[`tools/video`](../tools/video). The probe's `installed` argument checks automatic
driver loading; a library path checks process-local registration.

### Optional GA10x Main10 session reuse

Set `NVMTL_MAIN10_REUSE=1` in nvrm610.conf to retain a single idle hardware
allocation for 250 ms after a clean 3840×2160 hvc1 Main10 session drains.
The option is off by default. Set `NVDEC_MAIN10_REUSE=0` in a test process to
override it. A matching format can reuse the allocation after clearing the
decoded planes, scratch buffers and stream state. Each session sets up its own
output pool. The retained allocation includes 16 reference slots, roughly
500 MiB of mapped storage. A delayed utility queue may postpone reclamation,
but cannot extend the interval in which a new session may take the slot.

Build the restart check with
`clang -O2 -fobjc-arc -Wno-deprecated-declarations tools/video/vt_main10_restart.m -framework AVFoundation -framework CoreMedia -framework Foundation -framework VideoToolbox -framework CoreVideo -o restart`.
Run `NVENCVT_LOG=1 NVDEC_MAIN10_REUSE=1 ./restart LIBRARY MOVIE` and repeat with
the option set to 0. Use a 4K Main10 file with at least two IDR groups of 32
or more samples. Compare the 128 PTS and active-plane SHA-256 rows. Check the
enabled log for two fresh allocations and two reuses, in the order fresh,
reuse, reuse, fresh. The final session starts after the reuse window expires.

## Optional HEVC Main10 local references

Set `NVMTL_MAIN10_LOCAL=1` in `nvrm610.conf` and reopen the decoding
application. The default is off. The package overlay accepts exactly
3840×2160 10-bit 4:2:0 HEVC on PCI device 2206 with NVDEC class C7B0.
An explicit `NVDEC_MAIN10_LOCAL=0` in the decoder process overrides
the configuration for comparisons.

One decoder per process can hold the reference pictures and filter,
motion-vector and intra buffers in GPU memory. They use approximately
453 MiB on the tested card. The copy engine reads back one picture into
a reusable 24 MiB host buffer before converting the visible rows to P010.
With AVX2 and aligned full-size planes the converter streams four rows
per group. Cropped or differently aligned output uses the existing
converter. An unavailable copy engine, an occupied slot or an allocation
failure during setup selects the existing host-memory path. A readback
failure during playback fails the frame and prevents further reuse.

Run `python3 tools/video/test_main10_local.py` for the host failure tests.
Run `python3 tools/video/test_nvencvt_p010_padding.py --overlay-root CODEC`
against the materialized pinned source. To compare visible pixels and
timestamps on an RTX 3080, supply distinct builds from before and after
this change and a 4K Main10 movie. Confirm the single local allocation
in the diagnostic log.

```sh
clang -fobjc-arc -O2 -Wno-deprecated-declarations tools/video/vt_main10_compare.m \
  -framework Foundation -framework AVFoundation -framework VideoToolbox \
  -framework CoreMedia -framework CoreVideo -o /tmp/vt_main10_compare
/tmp/vt_main10_compare BASE/libnvencvt.dylib NEW/libnvencvt.dylib clip.mov 0
```

For local Main10 surfaces the decoder assigns GPU workspace before allocating
the remaining host buffers. The copy engine clears at most two regions per
submission, completing each group before starting the next so display
copies can run between groups. The decoder checks the full list before
submitting any work. Host output pages are touched once on allocation.
Allocation or initialization failure retains the host-memory path.
On PCI 2206 with NVDEC C7B0, `python3 tools/video/test_main10_gpu_clear.py
--overlay-root CODEC` exercises the materialized code on the GPU. It checks
all 21 regions and both boundaries of every allocation. The test needs
approximately 453 MiB of free video memory and two host staging buffers.

## Optional output pool for local Main10 playback

With local references enabled, `NVMTL_MAIN10_POOL_CACHE=1` allows a direct
client requesting only Core Animation compatibility to use a decoder-owned
video-range P010 output pool. A clean, drained decoder can park one pool
per process for up to 250 ms. A subsequent open must match both the format
description and the normalized Core Video pixel-buffer attributes. Explicit
pixel formats and scaled or full-range requests keep their existing paths.
The cache excludes the VideoToolbox services, WindowServer and WebKit GPU
processes. `NVDEC_MAIN10_POOL_CACHE=0` overrides the setting locally.

The private pool uses a 24-buffer allocation threshold. If a checkout fails
the decoder tries the session pool. Each recycled picture still passes
through the P010 marker check and normal upload-fence lifetime tracking.
The existing WindowServer mapping budget is unchanged.

Use `python3 tools/video/test_main10_output_pool.py` to exercise the client,
format, lifetime and expiry checks. To check held pictures on hardware,
build the probe below and use a Main10 clip with at least two keyframes,
each followed by at least 31 samples. Compare the printed timestamps and
plane hashes with an unmodified reference decoder.

```sh
clang -O2 -fobjc-arc -Wno-deprecated-declarations tools/video/vt_main10_pool_holds.m \
  -framework Foundation -framework AVFoundation -framework CoreMedia \
  -framework CoreVideo -framework VideoToolbox -framework IOSurface \
  -o /tmp/vt_main10_pool_holds
NVDEC_MAIN10_POOL_CACHE=1 NVDEC_MAIN10_LOCAL=1 NVENCVT_LOG=1 HOLD_FRAMES=30 \
  /tmp/vt_main10_pool_holds NEW/libnvencvt.dylib clip.mov
```
