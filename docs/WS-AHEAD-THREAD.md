# WindowServer submission worker

`NVMTL_WS_AHEAD_THREAD=applevtd` enables one sleeping worker for the existing
submit-ahead pass in WindowServer when the AppleVTD service is available.
The setting is off by default. Use the user settings block in
`nvrm610.conf`. A new WindowServer session reads the change.

The worker starts lazily on the first request and lives for the process
lifetime. Only the idle-to-requested transition signals the semaphore. A
request arriving during a pass asks for another pass. Creation failure uses
the original serial dispatch queue. The worker uses the same interactive
quality of service as that queue. Reservation order, event dependencies,
in-flight limits, scheduled handlers and fence retirement remain in their
existing code paths.

Run `python3 tools/test_ws_ahead_thread.py` on macOS to exercise wakeups,
coalescing, process selection, initialization failures and idle behavior.
Compile `tools/test_ws_ahead_gpu.m` as an ARC executable with the Foundation,
Metal and IOKit frameworks. Pass a signed plugin path and a batch count.
In a separate nonprivileged process with `NVMTL_PROCESS_ENV=1`, set
`NVMTL_WS_AHEAD_THREAD` to that executable's name to compare the new worker
with the same executable using the default queue. Keep the plugin loaded
until the test process exits.

On the desktop, evaluate commit return to scheduled time separately from
GPU fence time. Check the count of delayed requests, CPU cost and the full
presentation sequence using an unchanged media source and display setup.
