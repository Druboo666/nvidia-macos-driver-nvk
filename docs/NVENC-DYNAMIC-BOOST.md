# Opt-in dynamic boost for native GA102 H.264 encoding

The candidate keeps the existing H.264 encoder and its VideoToolbox registration ID.
It does not replace its codec, rate control, frame handling, or quality settings.
The paired Metal plugin and codesigned companion are required; the companion by
itself does nothing. A missing companion, unsupported encoder object layout, or
refused boost request leaves the native encoder usable.

Enable `NVMTL_NVENC_DYNAMIC_BOOST=1` only with `NVRM_610_BOOST=0` or `apps`,
then relaunch the encoding app. The candidate applies to the native GA102 encoder
and 1920×1080 or 3840×2160 pixel buffers, not WindowServer, hardware decode, HEVC, or
VideoToolbox sessions explicitly marked real-time.
The adapter looks for several tightly spaced submissions, then requests a three-second
RM boost lease. Renewals are limited to once per second while the burst continues.
Draining, invalidating, or releasing the encoding session clears its request.
Process exit closes the RM client; a missing renewal cannot create an unlimited lease.

NVControl exposes this setting only if the installed Metal plugin and its companion
both report the versioned contract. It does not change the graphics-wide boost setting
when dynamic encoding boost is selected. An explicit graphics setting of Off or Apps
Only is required; continuous and all-process boost cannot be paired with this mode.

Build the companion with `tools/nvmtl-boost/build_encode_dynamic.sh` using the matching
NVIDIA headers and pinned WebKit SPI header. For integration, install it as
`libnvenc_dynamic_boost.dylib` alongside the Metal executable in the signed GPU bundle.
Do not activate the setting on an older release.

Candidate validation must compare hardware encoder identity, output completeness,
decoded quality, throughput, and idle power after completion, cancellation, and process
failure. Do not use GPU-Z scoring alone as a release gate.

## Optional HEVC Main batch boost

On GA102, `NVMTL_NVENC_HEVC_DYNAMIC_BOOST=1` enables an independent short
boost for the native HEVC hardware encoder at 1920×1080 or 3840×2160 with 8-bit
NV12 input. The H.264 setting and NVControl v2.1.11 behavior are unchanged.
Main 10/P010 input, explicit real-time sessions, hardware decode, and other GPUs
remain on their original policy. The HEVC option is off by default.

Edit `/Library/GPUBundles/nvmtl/nvrm610.conf` as administrator and place the
single key in the `my settings, kept on update` section (create that section
if needed). Set `NVRM_610_BOOST=0` or `apps`; continuous and all-process
boost are incompatible. Relaunch the encoding app. Remove the HEVC key or set
it to `0` to revert. NVControl v2.1.11 continues to show only the H.264 toggle.

## TU104 (RTX 2080)

Both options also pair with the Turing encoder libraries on TU104. The plugin carries the marker
`NVMTL_NVENC_DYNAMIC_BOOST_TU104_V1` so NVControl can tell it from older plugins, which refuse that chip. The burst
thresholds are the ones measured on GA102.

Measured on an RTX 2080 (Tahoe 26.7.3, AppleVTD on, 5-second runs, 8 frames in flight, not real-time): the resource
manager accepted every boost request (5 per run), no frame failed, and decoded quality matched the runs without boost.
It was not reliably faster, because the card raises its clocks by itself during an encode. Frames per second:

| Encode | Off | On |
|---|---|---|
| H.264 1920x1080 | 221 (first run, clocks still low), 385, 391 | 387, 400, 398 |
| H.264 3840x2160 | 122, 107 | 108, 115 |
| HEVC 1920x1080 | 300, 325 | 327, 306 |
| HEVC 3840x2160 | 83, 78 | 76, 73 |

Idle power afterwards, cancellation and process failure have not been measured.

## Submission accounting in revision 12

Both encoders require five successful native frame submissions in the current
burst. A failed submission discards that burst's progress. A full drain,
session restart, real-time transition or workload change ends the accounting
epoch. Late returns from an earlier epoch cannot renew the current lease.
The adapter tests the one-second renewal interval under the session lock and
records the time after a successful request. Each request lasts three seconds.

Run `tools/nvmtl-boost/test_encode_dynamic.sh "$OGKM" "$SPI"` with the same
headers as the build. It exercises the production policy with a simulated
clock and resource manager under AddressSanitizer, UBSan and ThreadSanitizer.
