# Preparing a fresh display-sized VRAM grant

When a large display is active, a burst of requests for smaller IOSurfaces can fill the zeroed-block pool before its first matching screen-size request. Retaining an existing display-size block helps after the first successful refill. The separate build selection `NVRMFB_PREZERO_DISPLAY_RESERVE=2` also lets the background worker prepare one eligible cold size ahead of demand.

The choice uses the current pitch times height rounded up to 64 KiB. The existing 16 MiB minimum, maximum block size, and four-block capacity check still apply. An empty pool starts with the ordinary requested size. A hot size with no available block gets its first refill before a speculative choice. Priming needs an available slot, sufficient free bytes and no existing same-size entry. It never requests eviction to make room. The worker uses the existing allocation, live mapping, zeroing and overlap checks. When recording the new entry it rechecks the selected size and the stop, suspension, and capacity gates. A completed prime is an ordinary unused pool entry, subject to the existing pressure and shutdown drains. The worker keeps the original scanout and console exclusion checks.

The existing disabled and keep-only build settings are preserved. The prime occupies up to one eligible block inside the current pool limit. This trades free capacity for lower first-use latency. It cannot avoid a cold request that reaches the driver before the worker has supplied a slot.

Four read-only counters record what happened. The prefix is `debug.nvrmfb_vram_prezero_`.

| Suffix | Meaning |
| --- | --- |
| `primed` | Completed speculative blocks parked in the pool |
| `prime_hits` | Successful grants consuming a block marked as primed |
| `display_hits` | Successful hits matching the eligible display size |
| `display_misses` | Foreground misses matching the eligible display size |

The counters are shared across requests. Use deltas and correlate them with allocation timing. A successful grant can belong to a different client from the one playing video.

Run `PREZERO_SANITIZE=1 python3 -B tools/test_prezero_display_reserve.py` to execute the grant and refill selection code with all three policies. The test covers first use after smaller requests, reuse, capacity, hot-bucket priority, timing changes, drains and shutdown. Device testing must additionally check pixels and activity on both physical outputs.
