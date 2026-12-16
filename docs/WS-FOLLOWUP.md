# Adjacent compositor submissions

The optional `NVMTL_WS_FOLLOWUP_SUBMIT=applevtd` policy is limited to
WindowServer with the AppleVTD service. The existing idle and ready
submission policies must already select this process. The default is off.

A successful caller submission opens a two-millisecond opportunity on that
thread. Only the next ordinary commit can consume it. A different queue
must already have accepted work in flight. This command must have the sole
reservation on its queue. An idle queue pair stays on the normal path.
The candidate must have one
encoded part, no host inputs, no event dependencies and no deferred surface
publication. The same reservation and prior-command checks as the existing
caller path still apply. Only the first part is attempted, outside the class
lock. A follow-up uses normal callback delivery and cannot start a chain.

Use `tools/test_ws_idle_submit.py` to exercise the admission predicates,
expiration, reservation order and failure cleanup. In a nonprivileged test
process with inherited settings enabled, a value equal to that process's
name selects it. Test both the unpaced and 60 Hz cases and compare CPU and
tail latency in addition to checking pixels.
