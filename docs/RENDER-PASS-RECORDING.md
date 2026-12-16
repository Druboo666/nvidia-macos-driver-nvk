# Render pass recording checks

Render pass creation reads the color attachment array, the primary
attachment, depth texture and visibility buffer once per encoder. Only an
active attachment with resolve storage needs a resolve texture. The
remaining color attachments, depth and stencil still use the descriptor
for each new encoder. Texture membership, residency, load, store and
resolve decisions retain their previous scope.

A pipeline already bound in the same begun pass can take the existing
repeat check before looking up a channel-order variant. A changed pipeline
still needs variant resolution and the second identity check. The pass-time
pool and the existing repeat-disable option retain their normal behavior.
Pipeline and direct index-buffer retention use the encoder's recent
resource list. Its entries expire when the command buffer seals a part.

Build the isolated GPU check with ARC. It requires an installed compatible
NVK runtime, a matching AIR reader alongside the selected plugin and a
signed build of that plugin.

```sh
xcrun clang -fobjc-arc -O2 -Wall -Wextra -Werror \
  tools/test_render_pass_recording_gpu.m -o pass_probe \
  -framework Foundation -framework Metal -framework IOKit
for variant in 0 1 2
do
  NVMTL_PROCESS_ENV=1 NVMTL_NO_FBFETCH=1 ./pass_probe "$IMAGE" 42 24 28 "$variant"
done
```

The arguments specify the absolute plugin path, batches, passes per batch,
draws per pass and variation. The variations exercise repeated indexed
draws, alternating RGBA and BGRA attachments, and alternating index
buffers. Each batch reads back all pixels from four targets, including the
uncovered columns. The columns printed per batch are the batch number,
encoding CPU, CPU through submission and wall time through completion.
Time columns use nanoseconds. Also run with the repeat and bind caches
disabled, and test depth, stencil, multisample and surface feedback cases.
