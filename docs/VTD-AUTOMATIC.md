# WindowServer automatic AppleVTD policy

The Metal plugin checks the AppleVTD service as WindowServer reads its configuration. With the service present, the plugin supplies `applevtd` for missing selectors in that process. Each existing feature gate still checks its own prerequisites. Without a matching service or when the service cannot be read, there are no automatic additions. A missing configuration file is treated as empty. An unreadable file suppresses the additions. No component rewrites the configuration, changes firmware settings or switches the boot entry.

Existing assignments take priority, including `0`, manually supplied `1`, process names and empty values. The final user-block assignment wins over a shipped value. Automatic entries use the driver's existing environment record, so an inheriting process can discard them. The NVK event selector is supplied in the same WindowServer process before NVK initializes its single-fence policy. A standalone process loading NVK directly does not use the Metal plugin's automatic defaults.

| Mask | Selector |
| --- | --- |
| 1 | NVMTL_P010_LINEAR_VRAM |
| 2 | NVMTL_SURFIN_LINEAR_VRAM |
| 4 | NVMTL_WS_AHEAD_THREAD |
| 8 | NVMTL_WS_FOLLOWUP_SUBMIT |
| 16 | NVMTL_WS_READY_BATCH |
| 32 | NVMTL_WS_PEER_SCHEDULED |
| 64 | NVMTL_WS_RESERVED_TAIL |
| 128 | NVRM_EVENT_FENCE_SLEEP |

The launch record starts with `NVMTL_VTD_AUTO_V1`. The service field reports 1 for a match, 0 for absence and −1 for a query error. The configured and supplied masks separate existing assignments from automatic additions. They describe selection at initialization. Use the separate execution records to establish actual activity. A reader should require the capability marker and the corresponding runtime key. A missing log or a missing runtime is an unknown observation.

Shared video, mapping and queue settings retain their current values across both profiles. P010 requires `NVMTL_P010_ASYNC=1` and host imports. Active mapping retention also requires `dual-pool-ring`. Explicitly disabling event waits keeps the optional binary fence path off. Submission paths retain their original ordering, capacity and alias checks.

Run `python3 -IB tools/test_ws_vtd_defaults.py` to exercise the configuration reader, the NVK environment lookup, overrides and simulated service transitions. Pass `--live` for a read-only service query. An on-device service transition requires booting the other platform profile.
