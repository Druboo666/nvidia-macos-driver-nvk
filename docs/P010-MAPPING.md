# P010 imported mapping cache

NVEncVT's pooled Main10 IOSurfaces can be imported into the Metal upload path
without a CPU copy while the verified frame marker and surface-use lease are
valid. With the asynchronous upload switch below, the same path can also stage
an unmarked frame on a background worker. Vulkan host imports are cached per
Metal process and remain bounded.

The default policy stays at 128 MiB, 8 cached mappings and 500 ms idle expiry.
That default fits about five 3840×2160 P010 surfaces (about 23.73 MiB each),
so it can repeatedly import a surface when the decoder's pool cycles through a
larger ring. An opt-in `pool-ring` profile raises the per-process bound to
384 MiB, 16 mappings and 1 second idle expiry. It can retain the measured
16-surface ring (about 380 MiB) during active playback, then evicts it after
the process becomes idle. The limit is per process, not machine-wide; do not
enable it as a global default without measuring all P010-importing clients.

Use `dual-pool-ring` for a controlled WindowServer comparison with two active
4K Main10 pools. It retains up to 32 mappings within a 768 MiB process budget,
with the same 1 second idle expiry and fence lifetime as `pool-ring`.
Compare both profiles with the same driver build and measure the peak imported
bytes together with CPU and presentation timing.

## Asynchronous upload switch

WindowServer binds the Y and CbCr planes of a decoded P010 frame through an
asynchronous upload path: the pooled mapping above, or a staged copy of the
locked rows when the frame carries no verified marker, retired on a background
worker. It is off by default. The default keeps the synchronous paired upload
and the batched surface-in path, so a WindowServer without the setting never
creates the asynchronous upload queue.

Set `NVMTL_P010_ASYNC=1` to enable it for a controlled test. Any other value,
or no value, keeps it off. The setting is read once per process. For
WindowServer it goes in the user's `nvrm610.conf` block, like the mapping
profile below; remove it and reboot to restore the default. The mapping profile
and statistics variables only take effect while this switch is on.

## Optional VRAM copy for AppleVTD

When a paired P010 upload spends several milliseconds reading a mapped host
buffer into tiled textures, try `NVMTL_P010_LINEAR_VRAM=applevtd` with
`NVMTL_P010_ASYNC=1`. The plugin checks for the AppleVTD service in WindowServer
and caches the answer for that process. Remove the setting and restart the
session to restore the original upload path. The option is off by default.
Use `NVMTL_P010_LINEAR_VRAM=1` only to force the path in an isolated test.

The GPU copies the two validated plane ranges into a private, linear buffer
before writing the textures. Both operations share the original submission,
source lease and completion fence. After completion, the existing buffer
cache can supply the exact private allocation for the next pair. The driver
checks its placement, age and binding status before using it. A cache miss
or a pending budget refresh still takes the allocation budget check. Each eligible pair requires 8 to 32 MiB
and up to two transfers can allocate this storage at once. A 3840 × 2160 pair with
packed rows uses 24,883,200 bytes. Under VRAM pressure the plugin keeps the
direct route and skips the next 240 allocation attempts. Single planes,
snapshot uploads and processes with buffer reuse disabled keep their current
paths.

With the linear upload option and `dual-pool-ring` selected together, a
validated pair can keep its source lease through a short retirement backlog.
Transfers three and four read the mapped source directly on the GPU. A
3840 × 2160 or 4096 × 2160 pair may use a fifth slot if the entire mapped
source, including alignment and padding, fits in one fifth of the original
128 MiB source budget. The combined size of every outstanding direct lease
must also fit within 128 MiB. For instance, five 24,891,392-byte mappings
occupy 124,456,960 bytes. The extra slots use no linear staging and preserve
queue order, barriers, image pins and completion rules. A source larger than
32 MiB cannot use an extra slot. Further requests retain the snapshot fallback.
The regular limit remains two when either option or buffer reuse is off.

The P010 fence trace reports `pool_linear` for this route and `pool_async`
for the original direct route. Compare fence completion and the cost of
submission separately. Check both contiguous and padded leases with
`tools/test_p010_async_upload_gpu.c` before timing desktop playback.

## Controlled comparison

For a non-root test process, set these before launch:

```sh
NVMTL_PROCESS_ENV=1 NVMTL_P010_ASYNC=1 NVMTL_P010_MAPPING_PROFILE=pool-ring NVMTL_P010_MAPPING_STATS=1 <program>
```

The production plugin deliberately drops inherited driver variables from
privileged processes such as WindowServer. For a short WindowServer capture,
put the settings in the user's `nvrm610.conf` block, and remove them when the
capture ends:

```text
NVMTL_P010_ASYNC=1
NVMTL_P010_MAPPING_PROFILE=pool-ring
NVMTL_P010_MAPPING_STATS=kernel
```

`NVMTL_P010_MAPPING_STATS=kernel` samples the read-only
`debug.nvaccel_nmframe_trace` sysctl through the same 200 ms cache as the Metal frame and fence probes. Mapping counters and
import timers update only while that gate is on, and the plugin emits a summary
on the first and each sixteenth observed pooled upload in that process. Counts accumulate across enabled windows. Turn off the
kernel trace to stop collection while leaving playback in the same process.
Use `NVMTL_P010_MAPPING_STATS=1` only for a deliberately continuous diagnostic.
With statistics unset or disabled, timing calls and counter updates are skipped.

Statistics and idle-expiry summaries are emitted as public unified-log events
with `proc`, `pid` and `time_ns` fields, so release WindowServer events remain
collectable even though privileged processes do not write the opt-in NVMTL log
file. Query a short capture with:

```sh
/usr/bin/log show --last 5m --style compact --predicate 'eventMessage CONTAINS "NVMTL_P010_STATS" OR eventMessage CONTAINS "NVMTL_P010_IDLE"'
```

The summary reports cache hits and misses, host-import count/failures and
average/maximum import time, idle/budget/count eviction reasons, budget
rejections, live and peak imported bytes, and peak entry count. Idle expiry also
logs how many mappings it removed and the remaining imported bytes. These are
mapping costs and memory bounds; compare dropped frames, GPU completion and
whole-machine CPU separately before making the larger profile the default.

The isolated RTX 3080 4K probe at 24 submissions/s is a controlled reuse-spacing
test, not a claim that the source stream is 24 fps. With the default policy it
imported all 48 surfaces in the probe (about 1.12 ms average import), retained
five mappings at peak and reported 33 budget plus 10 idle evictions. With the
opt-in profile, 16 imports served 48 outputs (32 hits; about 1.19 ms average
per cold import), peak residency was about 380 MiB, and the cache returned to
zero imported bytes after idle expiry. All output samples matched the CPU
reference. Three interleaved whole-process runs measured child CPU averages of
1.052 s for the default and 1.000 s for `pool-ring`; wall time averaged 5.075 s
and 5.030 s respectively. This controlled probe is small and paced, so it
supports offering a bounded comparison profile but does not establish the
long-playback CPU benefit or memory trade-off across all Metal clients needed
to change the default.
