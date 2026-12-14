from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root/'kexts/NVRMFB/fb/nvrm-fb.cpp').read_text()
start = src.index('static int gVblRequestMask')
end = src.index('\n#endif', start)
register = src.index('IOReturn NVRMNVDAFramebuffer::registerForInterruptType(')
first = src.index('        {\n            NvrmVblLock guard',register)
last = src.index('\n#else', first)
assert src.count('me->deliverRequestedVbl();')==2
assert 'const bool hwLive = me->fHwVblLast' in src
assert 'me->scheduleCall(me->fHwVblCall, 0, traceActive, traceTick, traceCount);' in src
assert 'fVblTimer, me->fVblNext' in src
for counter in ['enables','disables','forwarded','masked']:
    for h in [0,1]:
        assert src.count('sysctl_register_oid(&sysctl__debug_nvrmfb_vbl_'+counter+'_h'+str(h)+');')==1
with TemporaryDirectory() as t:
    temp=Path(t)
    (temp/'vbl_impl.inc').write_text(src[start:end])
    (temp/'vbl_registration.inc').write_text(src[first:last])
    exe=temp/'requests'
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I',t,str(root/'tools/test_vblank_requests.cpp'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True,timeout=20)
