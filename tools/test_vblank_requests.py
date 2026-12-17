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
assert src.count('me->deliverRequestedVbl();')==1
assert src.count('me->deliverRequestedVbl(true);')==1
assert 'static int gVblQueueMask = 0;' in src
assert src.count('sysctl_register_oid(&sysctl__debug_nvrmfb_vbl_queue_mask);')==1
schedule = src.index('void NVRMNVDAFramebuffer::scheduleCall(')
finish = src.index('\n}', schedule) + 2
assert src.index('me->fHwVblLast = now;') < src.index('me->scheduleCall(me->fHwVblCall')
assert src.index('queueHwVblLocked(',schedule) < src.index('retain();',schedule) < finish
assert 'const bool hwLive = me->fHwVblLast' in src
assert 'me->scheduleCall(me->fHwVblCall, 0, traceActive, traceTick, traceCount);' in src
assert 'fVblTimer, me->fVblNext' in src
assert src.count('sysctl_register_oid(&sysctl__debug_nvrmfb_vbl_phase_mask);')==1
assert 'static int gVblPhaseMask = NvrmVblPhase::startupMask(NVRMFB_VBL_REQUESTS);' in src
assert 'fVblPhase.edge(phase,' in src and 'fVblPhase.delivery(phase,' in src
assert 'me->fOwnsHead && !me->fVrrOn' in src
assert '__atomic_store_n(&me->fVblPhasePeriod, stablePeriod,' in src
for counter in ['enables','disables','forwarded','masked','skipped','unarmed','phase_checks','phase_late','phase_deferred']:
    for h in [0,1]:
        assert src.count('sysctl_register_oid(&sysctl__debug_nvrmfb_vbl_'+counter+'_h'+str(h)+');')==1
with TemporaryDirectory() as t:
    temp=Path(t)
    (temp/'vbl_impl.inc').write_text(src[start:end])
    (temp/'vbl_registration.inc').write_text(src[first:last])
    (temp/'vbl_schedule.inc').write_text(src[schedule:finish])
    exe=temp/'requests'
    build=['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
           '-fsanitize=address,undefined','-fno-sanitize-recover=all',
           '-I',t,str(root/'tools/test_vblank_requests.cpp'),'-o',str(exe)]
    for flag in (None, 0, 1):
        args=[] if flag is None else [f'-DNVRMFB_VBL_PRIMARY_GUARD={flag}']
        subprocess.run([*build,*args],check=True)
        subprocess.run([str(exe)],check=True,timeout=20)
    for value in (-1,2,3,4):
        result=subprocess.run([*build,f'-DNVRMFB_VBL_PRIMARY_GUARD={value}'],
                              capture_output=True,text=True,timeout=30)
        assert result.returncode and 'NVRMFB_VBL_PRIMARY_GUARD must be 0 or 1' in result.stderr
    print('PASS default, disabled, primary and four invalid startup modes')
