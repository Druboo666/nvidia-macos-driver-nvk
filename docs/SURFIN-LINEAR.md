# Large shared surface uploads with AppleVTD

Set `NVMTL_SURFIN_LINEAR_VRAM=applevtd` in the user block of `nvrm610.conf` to
try the optimization in WindowServer. It checks for the AppleVTD service once
per process. The default is off. Removing the setting and restarting the
session restores the original route. A value of `1` forces the route for
isolated tests.

On the imported host page path, a single ordered color upload larger than 8 MiB
and at most 32 MiB can copy into a linear device buffer before the image
transfer. The GPU performs both copies in the original submission. A transfer
barrier separates them. Source offsets and pitch remain bounded by the
validated page range. Aligned linear image aliases with a known backing extent
use the same barriers and destination as the direct route. The call still waits
for completion before the source can be reused.

The process admits one such transfer at a time. Busy transfers, a disabled
buffer cache and unsupported layouts keep the original direct route. A VRAM
refusal pauses further allocation attempts for one second. A submission or
completion error with uncertain ownership keeps the scratch buffer out of the
reuse cache.

Run `python3 tools/test_surfin_linear.py` for bounds, admission, pressure and
failure checks. Build `tools/test_surfin_linear_gpu.c` with the Vulkan headers
and pass it the absolute path of a signed plugin. Run separate processes with
the feature disabled and enabled. Compare the cold import and cached upload
distributions and verify that the test reports exact pixels after immediate
reuse of the entire source allocation. The test covers packed 8-bit and 10-bit
color, nonzero offsets and padded rows. It reads linear aliases back through
both the texture and its backing buffer.
