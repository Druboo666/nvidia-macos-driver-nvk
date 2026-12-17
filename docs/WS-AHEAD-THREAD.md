# WindowServer submission worker

`NVMTL_WS_AHEAD_THREAD=applevtd` enables one sleeping worker for the existing
submit-ahead pass in WindowServer when the AppleVTD service is available.
The setting is off by default. Use the user settings block in
`nvrm610.conf`. A new WindowServer session reads the change.

Ordinary requests go to the serial queue. If a caller waits for scheduling
and the pass remains queued after 400 µs, the helper can claim it.

With ready batches enabled, a caller waiting behind an already reserved
queue entry can give the sleeping worker the first attempt. This applies to
single-part commands that failed direct eligibility solely with the busy and
reserved flags. The measured cases had four pending buffers and two queue
reservations, or five pending buffers and two or four reservations. Every
reservation on that queue must match its owner and order. The caller can
hand off only an idle submission pass. The execution worker still observes
the new pump generation. If the handoff remains unclaimed after the timed
wait, the serial queue can take over the same pass. Both workers use the
same atomic claim and the existing submission checks.

A request during a running pass asks for another pass. The caller always
waits for the scheduled result and ordered callbacks. The existing
\`ws_submit_route\` record includes \`assist=1\` when the worker was asked
first. It does not report which worker eventually won the claim.

The optional worker starts lazily and sleeps on a semaphore. It uses the
same interactive quality of service as the serial queue. Initialization
failure leaves the original queue in charge. Reservation order, event
dependencies, in-flight limits and completion checks remain in their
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

Run the separate \`tools/test_ws_batch_gpu.m\` fixture with arguments
\`"$PLUGIN" 512 4 0 0 reuse\` to put the same host input on the first and
fourth command. It checks each submitted buffer, the scheduling callbacks
and every output byte. Use the same process-scoped worker, batch and
ready-submit options as in the playback tests.
