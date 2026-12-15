from pathlib import Path
import subprocess
import tempfile
import os

root = Path(__file__).resolve().parents[1]
plugin = root / 'plugin'
text = (plugin / 'NVMTLObjects.m').read_text()
start = text.index('#define NVMTL_P010_HOST_IMPORT_CAP ')
body = text[start:text.index('static void nvmtl_p010_mapping_log(', start)]
start = text.index('@interface NVMTLP010HostMapping : NSObject')
stop = text.index('static void nvmtl_p010_mapping_schedule_sweep(void) {', start)
body += text[start:stop]
start = text.index('static NVMTLP010HostMapping *nvmtl_p010_mapping_get(', stop)
assert 'nvmtl_p010_mapping_sweep_once(' in text[stop:start]
body += text[start:text.index('\n}', start)+2]
source = root / 'tools/test_p010_active_sweep.m'

with tempfile.TemporaryDirectory() as work:
    d = Path(work)
    (d / 'mapping.inc').write_text(body)
    for sanitizer in ('address,undefined', 'thread'):
        cmd = ['xcrun','clang','-fobjc-arc','-fblocks','-O2','-Wall','-Wextra','-Werror',
               '-Wno-unused-variable','-Wno-unused-parameter','-Wno-unused-function',
               '-fsanitize='+sanitizer,'-fno-sanitize-recover=all','-I',str(plugin),'-I',str(d),
               str(source),'-framework','Foundation','-framework','IOSurface','-o',str(d/'suite')]
        subprocess.run(cmd, check=True)
        for profile,process,setting,expected in [
            ('default','WindowServer','1',0), ('pool-ring','WindowServer','1',0),
            ('dual-pool-ring','Other','1',0), ('dual-pool-ring','WindowServer','0',0),
            ('dual-pool-ring','WindowServer',None,0), ('dual-pool-ring','WindowServer','invalid',0),
            ('dual-pool-ring','WindowServer','1',1)]:
            env = dict(os.environ, NVMTL_P010_MAPPING_PROFILE=profile,
                       NM_TEST_NAME=process, NVMTL_P010_MAPPING_STATS='1')
            env.pop('NVMTL_P010_ACTIVE_SWEEP', None)
            if setting is not None:
                env['NVMTL_P010_ACTIVE_SWEEP'] = setting
            subprocess.run([str(d/'suite'),str(expected)], env=env,check=True,timeout=12)
