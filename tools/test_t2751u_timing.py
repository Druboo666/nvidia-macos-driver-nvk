from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
folder = root / 'kexts/NVRMFB/fb'
s = (folder / 'nvrm-fb.cpp').read_text()
i = s.index('bool NVRMNVDAFramebuffer::tryT2751UTiming(')
j = s.index('\n}', i) + 2
assert 'if (fT2751UAttempted) nvrmT2751UClock(m.timings, fT2751UActive, fT2751UTrimmed);' in s
assert 'if (retryNative) setT2751UTiming(false);' in s
assert 'if (fT2751UTrimmed && !retryNominal) retryNominal = true;' in s
assert 'if (mask == 7) result = nvrmT2751UApply(requested, valid, submit, true);' in s
assert 'if (!fT2751UTrimmed && !fSubmissionFaulted)' in s
assert 'if (fT2751UAttempted) nvrmT2751UDetail(fDT[n - 1], fT2751UActive, fT2751UTrimmed);' in s
assert 'tryT2751UTiming(cfg, rep) ? NV_TRUE : submitConfig(cfg, rep, NV_TRUE, true)' in s
with tempfile.TemporaryDirectory() as path:
    d = Path(path)
    (d / 'clock_attempt.inc').write_text(s[i:j])
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(d), '-I', str(folder),
                    str(root / 'tools/test_t2751u_timing.cpp'), '-o', str(d / 'test')], check=True)
    subprocess.run([str(d / 'test')], check=True)
    if sys.argv[1:] == ['--stdin-edid']:
        data = sys.stdin.buffer.read()
        if len(data) != 256:
            raise ValueError('expected one 256-byte EDID')
        subprocess.run([str(d / 'test'), 'panel'], input=data, check=True)
