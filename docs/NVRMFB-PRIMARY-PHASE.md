# Qualifying the primary sync callback

The default build starts the phase check disabled. A test build with `NVRMFB_VBL_PRIMARY_GUARD=1` and a request mask of 1 or 3 starts with phase mask 1. This selects hardware head zero only. Verify the output mapping on the target system. The build switch accepts only zero or one. There is no change to mode timings, EDID, VRR, flip completion, callback registration or the queue mask.

For stable fixed-rate streams the existing filter compares an isolated requested callback with the previous seven observed hardware ticks. At least six must agree on a delay over one thirty-second of a period and below half a period. A qualified callback waits for the next edge. The filter cannot hold consecutive deliveries. Timer fallback, trace activity, changed periods, unarmed requests and insufficient history bypass qualification. The timestamps measure local observation time and include scheduling delays.

An administrator can disable this check for the rest of the boot by setting `debug.nvrmfb_vbl_phase_mask` to 0. Setting the value to 4 records head-zero observations without deferring. Read the per-head check, late and deferred counters as deltas. A zero late count gives no evidence that the guard affected playback. A change in these counters alone does not establish a frame drop.

Run `python3 -B tools/test_vblank_requests.py` to exercise both heads, runtime disable, outliers at arrival and delivery, and normal fallback. Confirm CPU and presentation separately on the device.
