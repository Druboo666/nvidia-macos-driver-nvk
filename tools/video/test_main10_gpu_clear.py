import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description='Check GA102 picture and scratch clear fences and canaries')
parser.add_argument('--overlay-root', type=Path, required=True)
args = parser.parse_args()
work = args.overlay_root.resolve()
here = Path(__file__).resolve().parent
src = (work/'src/hevcdec.c').read_text()
a = src.index('#include "class/clb0b5sw.h"')
b = src.index('typedef struct HevcLocal', a)
assert 'static bool hevc_ce_clear_many' in src[a:b]
patch = (here.parents[1]/'video/nvenc-turing.patch').read_bytes()
if subprocess.check_output(['git','diff'],cwd=work)!=patch:
    raise ValueError('the materialized source must match the current overlay')
with tempfile.TemporaryDirectory() as temp:
    path = Path(temp)
    (path/'nvdec_copy.inc').write_text(src[a:b])
    exe = path/'guard'
    subprocess.run(['clang','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                    '-Isrc','-I'+temp,'-Ivendor/open-gpu-kernel-modules/src/common/sdk/nvidia/inc',
                    '-Ivendor/open-gpu-kernel-modules/src/nvidia/arch/nvalloc/unix/include',
                    '-Ivendor/open-gpu-doc/classes/video',str(here/'test_main10_gpu_clear.c'),
                    'src/rm.c','src/channel.c','-framework','IOKit','-framework','CoreFoundation',
                    '-o',str(exe)],cwd=work,check=True)
    subprocess.run([str(exe)],check=True,timeout=60)
