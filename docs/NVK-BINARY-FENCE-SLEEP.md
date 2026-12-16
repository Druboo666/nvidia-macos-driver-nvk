# NVK completion events for a single binary fence

The 3.1 patch chain includes an optional earlier event wait for the NVIDIA
backend. The default is off. With `NVRM_EVENT_FENCE_SLEEP=applevtd`
only WindowServer on a system with an AppleVTD service is selected. A
nonprivileged test process can choose its exact executable name with the
same variable. The existing event policy must also be active. An explicit
`NVRM_EVENT_WAIT=0` leaves this path disabled.

A single binary wait may use the graphics event after two microseconds
when one pending submission has a live slot, a matching generation, a
graphics context and a valid event connection. The first pass reads the
event counter. Each pass through the existing loop reaps completions under
the normal lock and checks for errors, stalls and timeouts. The next wait
uses that earlier counter only for the same connection, slot, generation
and target. The returned counter can be reused only within this wait. An
event wake always returns to the semaphore check. A single sleep is bounded
by one millisecond and the remaining whole microseconds of the caller's
deadline. The event method runs outside the submission mutex.

Timeline, wait-any, pending-only, multiple-target, unsubmitted and copy-only
work retain the original wait path. A failed event call disables the
optional path for that process. The first successful timed call emits
`NVK binary fence event wait armed` once per process. The message indicates
that the event method ran. It cannot distinguish a blocking sleep from
an immediate wake. Check the loaded image and boot when using this marker.

Run `python3 -B tools/test_nvk_binary_fence.py` for the patched wait loop
with simulated completion, error, deadline, wraparound, generation change
and concurrent initialization. Test an isolated signed renderer on the
target card before installation. Compare the same binary both ways, record
wall time and CPU separately, and include concurrent submission and pixel
readback. Measure desktop behavior after a full system restart.
