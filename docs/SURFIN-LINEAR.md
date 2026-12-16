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
validated page range. The call waits for completion before the source can be reused.

For a single shared surface used as both a render target and a sampled texture,
the plugin can copy directly into the buffer that backs its linear image. It
checks the memory object, actual layout, format, offset, pitch and byte range
before it starts. The image enters GENERAL layout for the transfer. Memory
barriers order accesses across the two aliases and the image returns to the
shader read layout before completion. A failed submission stops the batch.

The [Vulkan aliasing rules](https://docs.vulkan.org/spec/latest/chapters/resources.html#resources-memory-aliasing)
describe access through a linear image and its buffer. The
[layout query](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetImageSubresourceLayout.html)
selects plane zero for the DRM linear modifier.

Run `python3 tools/test_surfin_alias.py` for rejection paths and barriers.
The `test_surfin_alias_gpu.m` probe compares the full buffer and image after
rewriting the CPU source. The `test_surfin_alias_metal.m` probe does the
same through a Metal blit on newly created and reused 4K surfaces.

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
