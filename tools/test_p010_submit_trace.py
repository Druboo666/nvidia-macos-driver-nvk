import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "plugin/NVMTLObjects.m").read_text()
bind = source[source.index("static void nvmtl_p010_trace_binding("):source.index("static BOOL nvmtl_p010_async_enabled(void) {")]
assert bind.index("nvmtl_compositor_wait_trace_enabled()") < bind.index("nvmtl_p010_trace_record(")
assert "seed, boundMach)" in bind
assert "bind=handled pair=submit" in source
assert "bound_mach=%{public}llu entry_mach=%{public}llu bind=handled" in source
assert source.count('event=p010_submit ') == 1
wait_start = source.index("- (BOOL)commitAndWaitUntilSubmitted {")
commit_start = source.index("- (void)commit {", wait_start)
next_method = source.index("- (id<MTLComputeCommandEncoder>)", commit_start)
waiting = source[wait_start:commit_start]
commit = source[commit_start:next_method]
assert "[self commit]" in waiting and "nvmtl_compositor_wait_trace_cpu(" in waiting
assert "nvmtl_compositor_wait_trace_p010_submit(" not in waiting
assert "nvmtl_compositor_wait_trace_cpu(" not in commit
assert (commit.index("mach_absolute_time()") < commit.index("nvmtl_p010_trace_consume(")
        < commit.index("nvmtl_compositor_wait_trace_p010_submit(") < commit.index("[self nvmtlSubmitWithEvents]"))
assert "boundMach && nvmtl_compositor_wait_trace_enabled()" in commit

program = r"""
#include <assert.h>
#include "nvmtl_p010_submit_trace.h"

int main(void) {
    uint64_t first = 0, second = 0, invalid = 0;
    assert(!nvmtl_p010_trace_has_bind(&first));
    assert(!nvmtl_p010_trace_record(&first, 0));
    assert(!nvmtl_p010_trace_record(&first, UINT64_MAX));
    assert(nvmtl_p010_trace_record(&first, 30));
    assert(nvmtl_p010_trace_record(&first, 10));
    assert(!nvmtl_p010_trace_record(&first, 40));
    assert(nvmtl_p010_trace_record(&second, 56));
    assert(nvmtl_p010_trace_has_bind(&first));
    assert(nvmtl_p010_trace_consume(&first, 60) == 10);
    assert(!nvmtl_p010_trace_has_bind(&first));
    assert(!nvmtl_p010_trace_consume(&first, 61));
    assert(!nvmtl_p010_trace_record(&first, 19));
    assert(nvmtl_p010_trace_consume(&second, 56) == 56);
    assert(nvmtl_p010_trace_record(&invalid, 80));
    assert(!nvmtl_p010_trace_consume(&invalid, 79));
    return 0;
}
"""

compiler = os.environ.get("CC") or shutil.which("clang") or "cc"
with tempfile.TemporaryDirectory() as temp:
    binary = Path(temp) / "p010_submit_trace"
    subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root / "plugin"), "-x", "c", "-", "-o", str(binary)],
                   input=program, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("P010 submit trace: independent commands, first binding, one real entry, old record and no synthesis passed")
