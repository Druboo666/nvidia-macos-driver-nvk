from pathlib import Path
import os,subprocess as sp,tempfile

root = Path(__file__).resolve().parents[1]
fb = root/'kexts/NVRMFB/fb'
src = (fb/'nvrm-fb.cpp').read_text()
i = src.index('IOReturn NVRMNVDAFramebuffer::getTimingInfoForDisplayMode(')
body = src[i:src.index('\n}',i)+2]
assert body.count('nvrmT2751UMeasuredVbl(d)') == 2
assert 'nvrmT2751URestoreVblInput(fDT[n - 1]);' in src
assert 'nvrmT2751UMeasuredVbl' not in src[:i]
assert 'nvrmT2751UMeasuredVbl' not in src[i+len(body):]
with tempfile.TemporaryDirectory() as folder:
    p = Path(folder)
    (p/'timing.inc').write_text(body)
    for enabled in (0,1):
        flags = ['-Wall','-Wextra','-Werror','-std=c++17','-O2','-fsanitize=address,undefined','-fno-sanitize-recover=all']
        if enabled:
            flags += ['-DNVRMFB_T2751U_60=1','-DNVRMFB_T2751U_VBL_CALIBRATION=1']
        sp.run(['clang++',*flags,'-I',str(p),'-I',str(fb),str(root/'tools/test_t2751u_vbl.cpp'),'-o',str(p/'clock')],check=True)
        sp.run([p/'clock',str(enabled)],check=True)
