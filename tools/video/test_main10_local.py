import os
import pathlib
import subprocess
import tempfile

here = pathlib.Path(__file__).resolve().parent
patch = (here.parents[1] / 'video/nvenc-turing.patch').read_text()
section = patch.split('diff --git a/src/hevcdec.c ', 1)[1].split('diff --git ', 1)[0]
added = '\n'.join(line[1:] for line in section.splitlines() if line.startswith('+'))
code = added[added.index('typedef struct HevcLocal'):added.index('#if defined(__x86_64__)')]
assert 'hevc_read_picture' in code
assert 'maxW == 3840 && maxH == 2160 && bit_depth == 10 && chroma_format == 1' in added
assert 'if (!use_local) for (int i = 0; i < HEVC_SURFACES; i++)' in added
assert 'if (hevcdec_local_failed(d)) return -1;' in added
assert 'if (!hevc_read_picture(d, surf, &sy, &suv)) return UINT_MAX;' in added
assert 'j->usUntile == UINT_MAX' in patch
if 'static bool main10_idle' in patch:
    assert 'hevcdec_local_failed(d) || d->err_status' in patch
    assert 'd->local && !hevcdec_local_enabled()' in patch
    assert 'if (!hevcdec_local_reset(d)) { free_main10(slot); return false; }' in patch
with tempfile.TemporaryDirectory() as directory:
    tmp = pathlib.Path(directory)
    (tmp / 'hevc_local.inc').write_text(code)
    binary = tmp / 'local'
    subprocess.run([os.getenv('CC', 'cc'), '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', directory,
                    str(here / 'test_main10_local.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, env={'PATH':os.environ['PATH']})
