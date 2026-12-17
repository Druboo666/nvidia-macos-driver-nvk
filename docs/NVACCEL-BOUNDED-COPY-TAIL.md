# Buffered display copy retry after prolonged lock contention

On macOS 26 a buffered BGRA presentation can reach its twelfth accelerator lock miss before the ordinary 4 ms deadline. The associated video may already have been selected and bound to a command buffer. Compare CoreMedia drops, NVAccel expiration, skip and limit deltas, and framebuffer results independently.

The optional selector `debug.nvaccel_iop_copy_retry=5` uses the existing paced schedule for attempts 1–12. Only a twelfth lock miss while still inside the original budget may enter the extra stage. Heads 0 and 1 can each schedule callbacks for 4.6 and 5.6 ms after admission. The driver refuses to start a new attempt at or beyond 6 ms. These limits apply to starting an attempt. The graphics driver and hardware can complete a submitted operation later.

The new stage uses the existing retained per-head slot. It observes the producer epoch, pending-writer state, active pipe, framebuffer association, capabilities, actual resource, and allocation cookie before a copy. Scheduling a follow-up requires the selected mode at admission and at the point of use. A late callback, policy change, trace activation, superseding writer, detached output or busy framebuffer cannot start an additional retry chain. A finished transaction signals once and releases its existing holds. The concurrent-wait path of selector 4 remains separate.

The default build settings are unchanged. An explicit Tahoe build may set `NVACCEL_BUFFERED_RETRY_DEFAULT=5`. A runtime selection of 3 returns subsequent transactions to the ordinary paced deadline. Administrator privileges are required to change the selector.

## Observation

Read deltas of `debug.nvaccel_iop_copy_tail_h0` and `debug.nvaccel_iop_copy_tail_h1`. The corresponding `tail_ok`, `tail_busy`, `tail_expired` and `tail_cancelled` counts use the same head suffixes. Compare after in-flight transactions drain. An admission can still be in progress when the counters are sampled. Zero admissions mean the additional callbacks were not exercised. A framebuffer acceptance confirms handoff to that component only. It cannot establish a physical scanout.

The host harness includes both heads, all 6,001 integral microsecond lock durations through 6 ms, constant and varied wake delays, late and busy callbacks, policy changes and stale writer cases.

```sh
clang++ -std=c++17 -O1 -DNM_TAHOE -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -I kexts/NVRM/accel tools/test_iop_copy_retry.cpp -o test-retry
./test-retry
python3 -B tools/test_surface_wake.py
python3 -B tools/test_sysctl_allowlist.py
```
