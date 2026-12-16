from pathlib import Path
import re
import subprocess as sp
import tempfile

root = Path(__file__).resolve().parents[1]
name = "nvk-binary-fence-sleep"
sub = "src/nouveau/vulkan/nvkmd/nvrm/nvkmd_nvrm_sync.c"
chain = (root / "build/build_nvk.sh").read_text()
assert chain.count(name) == 1 and 'nvk-spill-heap-accounting ' + name + '"' in chain
start = (root / "nvk/nvk-macos.patch").read_text().split("+++ b/" + sub, 1)[1].splitlines()
length = int(re.fullmatch(r"@@ -0,0 \+1,(\d+) @@", start[1])[1])
assert all(x.startswith("+") for x in start[2:2+length])
with tempfile.TemporaryDirectory() as temp:
    folder = Path(temp)
    source = folder / sub
    source.parent.mkdir(parents=True)
    source.write_text("".join(x[1:] + "\n" for x in start[2:2+length]))
    warnings = (root / "nvk/nvk-warnings.patch").read_text()
    fixed = "--- a/" + sub + warnings.split("--- a/" + sub, 1)[1].split("diff -ru ", 1)[0]
    for patch in (fixed, (root / "nvk" / (name + ".patch")).read_text()):
        sp.run(["patch", "-p1", "--batch", "--fuzz=0", "-N"], input=patch, text=True, cwd=folder, check=True)
    body = source.read_text()
    first = body.index("static inline bool\nnvrm_gsub_is_binary")
    last = body.index("\n}", body.index("static void\nnvrm_gsub_reap", first)) + 2
    block = body[body.index("struct nvrm_fence_cursor {"):body.index("\nstatic VkResult\nnvrm_gsub_sync_wait_many(")]
    (folder / "wait.inc").write_text(body[first:last] + "\n" + block)
    paths = [
        ("WindowServer", "applevtd", 1, 1, 1),
        ("WindowServer", "applevtd", 0, 1, 0),
        ("WindowServer", "applevtd", 1, 0, 0),
        ("WindowServer", "applevtd", 2, 1, 0),
        ("WindowServer", "-", 1, 1, 0),
        ("WindowServer", "", 1, 1, 0),
        ("WindowServer", "Window", 1, 1, 0),
        ("Peer", "applevtd", 1, 1, 0),
        ("Peer", "Peer", 0, 1, 1),
        ("Peer", "Peer", 1, 0, 0),
        ("", "", 1, 1, 0),
    ]
    for sanitizer in ("address,undefined", "thread"):
        exe = folder / "wait"
        sp.run(["clang", "-std=c11", "-pthread", "-O2", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=" + sanitizer, "-fno-sanitize-recover=all", "-I", temp,
                str(root / "tools/nvk_binary_fence_probe.c"), "-o", str(exe)], check=True)
        for case in paths:
            sp.run([str(exe), *map(str,case)], check=True, timeout=15)
        print("PASS", sanitizer, len(paths), "selection cases and binary fence checks")
