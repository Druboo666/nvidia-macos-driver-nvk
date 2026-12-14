from pathlib import Path
import subprocess
import tempfile
import os
here=Path(__file__).resolve().parent
repo=here.parents[1]
s=(repo/'video/nvenc-turing.patch').read_text()
vt=s.split('diff --git a/vt/nvencvt_dec.c ',1)[1].split('diff --git ',1)[0]
text='\n'.join(t[1:] for t in vt.splitlines() if t.startswith('+') and not t.startswith('+++'))
b=text.index('static LocalOutputPool gLocalOutputPool;')
a=text.rindex('typedef struct {',0,b)
e=text.index('\n}',text.index('static void setup_local_output('))+2
body=text[a:e]
assert 'park_local_output(s)' in text
assert 's->localLimit' in text
assert 'CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL, pool, s->localLimit, pb)' in text
assert 'CVBufferRemoveAllAttachments' in text
assert 'CVPixelBufferRelease(*pb); *pb=NULL;' in text
with tempfile.TemporaryDirectory() as t:
    d=Path(t)
    (d/'local_output.inc').write_text(body)
    subprocess.run(['clang','-O1','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations',
                 '-fsanitize=address,undefined','-fno-sanitize-recover=all','-fblocks','-I'+t,
                 str(here/'test_main10_output_pool.c'),'-framework','CoreFoundation','-framework','VideoToolbox',
                 '-framework','CoreMedia','-framework','CoreVideo','-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True,env={'PATH':os.environ['PATH']},timeout=20)
