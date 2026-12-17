# NoCopy input and output ranges

A client can supply memory containing both writable and read-only regions. The readable prefix is still the input size. The region walk now also records the writable intervals inside that prefix. A fully writable prefix needs no list. Protected regions use the copy path and never enter the bidirectional host import or managed working-copy path.

The upload still refreshes all readable bytes on each submission. Completion copies back only the recorded writable ranges, clipped to the available backing size. A fully read-only source has an empty output list. The prefix ends at the first hole or unreadable region and the rest of the owned allocation starts at zero. The application retains responsibility for keeping the mapping and its access rights stable for the lifetime of its buffer.

The buffer saves the original byte address and size before retiring its backing. Shared and managed imports can clear their mapping fields during retirement. The caller's deallocator is invoked after that retirement, exactly once, with the original arguments.

Run the host checks with `python3 -B tools/test_nocopy_readable_extent.py`, `python3 -B tools/test_nocopy_output.py` and `python3 -B tools/test_submission_copies.py`. The output test covers 768 protection and boundary combinations with address and undefined behavior sanitizers.

Build `tools/test_nocopy_protected_gpu.m` as an ARC executable with Foundation, Metal and IOKit. Run with a signed plugin path as its only argument. The device check covers two storage modes, 16 page permission patterns, aligned and unaligned host pointers, a protected tail, two successive input generations and bounded writes. Exercise both settings of `NVMTL_MANAGED_OWNED_VRAM` in separate test processes.
