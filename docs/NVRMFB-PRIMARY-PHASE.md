# Qualifying the primary sync callback

The default build starts the phase check disabled. A test build with `NVRMFB_VBL_PRIMARY_GUARD=1` and a request mask of 1 or 3 starts with phase mask 1. This selects hardware head zero only. Verify the output mapping on the target system. The build switch accepts only zero or one. There is no change to mode timings, EDID, VRR, flip completion, callback registration or the queue mask.

For stable fixed-rate streams the existing filter compares an isolated requested callback with the previous seven observed hardware ticks. At least six must agree on a delay over one thirty-second of a period and below half a period. A qualified callback waits for the next edge. The filter cannot hold consecutive deliveries. Timer fallback, trace activity, changed periods, unarmed requests and insufficient history bypass qualification. The timestamps measure local observation time and include scheduling delays.

An administrator can disable this check for the rest of the boot by setting `debug.nvrmfb_vbl_phase_mask` to 0. Setting the value to 4 records head-zero observations without deferring. Read the per-head check, late and deferred counters as deltas. A zero late count gives no evidence that the guard affected playback. A change in these counters alone does not establish a frame drop.

Run `python3 -B tools/test_vblank_requests.py` to exercise both heads, runtime disable, outliers at arrival and delivery, and normal fallback. Confirm CPU and presentation separately on the device.

## Sparse calibrated delivery

With the primary guard and both T2751U options enabled, a stable hardware stream can also compare a requested delivery to the last one forwarded for that head. The clock reference uses the calibrated period reported for the active mode. Neither the requested pixel clock nor the fallback timer period changes. Rotation, grouping, VRR, HDR, failed submissions, a missing display and inconsistent timing descriptions disable the additional check.

The comparison is valid only after the usual eight-edge qualification and between 8 and 16,383 reported periods apart. The upper bound limits accumulated clock error to less than one thirty-second of a period at one part per million. The check discards an old reference on a mode or policy change, tracing, a fallback timer callback, a nonmonotonic edge or an interruption of two complete raster periods. A positive phase step over one thirty-second and under one half of a period can qualify an otherwise missed late callback. A held delivery never becomes a reference. The next requested edge remains eligible for immediate forwarding. Observe mode still delivers every request.

Read the deltas of the following counters over the same time span as the existing phase and presentation counters.

- `debug.nvrmfb_vbl_phase_reference_checks_h0` counts comparisons to a valid previous delivery.
- `debug.nvrmfb_vbl_phase_reference_extra_h0` counts late callbacks identified only by that comparison. This is a subset of the phase late count. In observe mode the callback is still delivered.

Run `python3 -B tools/test_vbl_reference.py` for the clock eligibility checks and `python3 -B tools/test_vblank_requests.py` for sparse intervals and lifecycle checks. The simulated edge histories around recorded callback intervals are synthetic. A hit in this test does not prove the same sequence happened on the display.
