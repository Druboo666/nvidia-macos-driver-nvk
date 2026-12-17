# Bounded submissions from a waiting compositor thread

The opt-in setting `NVMTL_WS_READY_BATCH=applevtd` selects WindowServer
when the AppleVTD service is present. The original idle and ready submission
options must also select the process. With the setting absent the existing
four-entry rule and copy exclusions remain in force. An isolated
nonprivileged probe can select its own process by name.

The extension applies to callers of `commitAndWaitUntilSubmitted`. It can
accept the waiting tail of a batch of up to six single-part commands. It
first checks that every predecessor has already been accepted on the GPU
queue. The existing reservation order, in-flight cap, signal and wait event,
surface publication, claim and retirement checks still apply. The adjacent
ordinary commit path keeps its original limits.

The additional path accepts a tail without copy inputs or with one managed
buffer that needs no host bytes at submission. Its GPU allocation and CPU
shadow must be known, separate and disjoint from each previous copy input.
Mapped spans are checked for overflow and host overlap. Two ranges from the
same driver pool must fit their reserved extents and have nonoverlapping
bindings. Imported, sparse, heap, shared working-copy and uncertain
backings fall back to the existing worker. Each predecessor is limited to
four inspected copy inputs. Submission runs outside the class lock.
The original code still controls scheduled delivery, readback and completion.

One further three-command case applies to two reservations on the
waiting queue. Both predecessors have already submitted. Exactly one
predecessor requires a driver-owned managed shadow. The tail has one
shared input between 1 and 2 MiB that needs a full host refresh, with
a single committed use. Its input span, destination and the earlier
shadow must be disjoint. The existing allocation checks run in both
directions. Storage with texture views, untracked mappings, a second
copying predecessor or uncertain ownership remains on the worker path.
Use the GPU fixture with arguments `"$PLUGIN" 512 3 0 0 distinct` to check
the two input generations and the callbacks on both queues.

A mixed input batch can include one shared host source and one to
three driver-owned managed buffers. This path applies at depths three
and four with two reservations on the caller queue. All current inputs
require a single committed use. Up to four earlier copy inputs are
permitted across the submitted predecessors. Each must be a checked
managed buffer. The caller checks for overlap between every current input
and all earlier inputs, and between current inputs. Any uncertain backing
or view keeps the worker path. The original host refresh, GPU queue,
signals and completion processing are unchanged.

The optional compositor trace emits `event=ws_mixed_inputs` with depth,
decision and submission status. Decision 1 means the checks passed. Use
`accepted=1` to establish that the caller submitted successfully. Other
values indicate that the worker retained the request. Match the command
identifier to the binding record before counting a video hit.

Use `"$PLUGIN" 512 3 0 16667 mixed` and repeat at depth four to test
separate inputs. Replace `mixed` with `alias` to exercise a shared shadow.
The second command uses an ordinary commit. Every batch checks scheduling,
completion and the output bytes of both sources.

The debug log emits `NVMTL ready batch accepted=` on first acceptance and
every 512 acceptances when compositor wait tracing is enabled. The depth
includes the current command. Missing messages alone cannot determine
the configured state.

Run `python3 -B tools/test_ws_idle_submit.py` for the host tests. The
following example exercises a signed build in a process-local GPU test.
Each group contains six submissions on two queues with one managed input.
The final argument sets the interval in microseconds. Use zero for bursts.
Repeat with the new variable unset for comparison.

```sh
xcrun clang -fobjc-arc -O2 -Wall -Wextra -Werror tools/test_ws_batch_gpu.m \
  -framework Foundation -framework IOKit -framework Metal -o BatchProbe
NVMTL_PROCESS_ENV=1 NVMTL_GSUB_HOSTPTR_LIFT=1 NVMTL_SHARED_VRAM=0 \
NVMTL_WS_IDLE_SUBMIT=BatchProbe NVMTL_WS_READY_SUBMIT=BatchProbe \
NVMTL_WS_INLINE_SCHEDULED=BatchProbe NVMTL_WS_STREAM_INPUT=BatchProbe \
NVMTL_WS_READY_BATCH=BatchProbe ./BatchProbe "$IMAGE" 240 6 1 16667
```

The test verifies the scheduled callbacks and the output of each submission.
A shorter time to submit does not imply a shorter time to GPU completion.
Measure both times and the combined CPU cost before judging desktop playback.

## Callback delivery with an earlier reservation

The optional `NVMTL_WS_PEER_SCHEDULED=applevtd` setting requires the idle,
ready, batch and inline-scheduled options to match. It applies to a ready
synchronous submission with three pending commands and exactly two
reservations on its Metal queue. The preceding work must already be
submitted. A tail submitted with assistance stays on the original path.

When the callback order queue has no outstanding batches and the private
target is safe to enter, the submitter can join the serial order queue.
Any callback arriving before entry is held until the submitter reaches
that queue. Pending callbacks run later in order. The scheduling handler
still runs on its requested target, with submission reopened and all locks
released. A busy order queue, main or unknown target, or reentrant target
continues with asynchronous delivery. With the option absent the previous
behavior is unchanged.
