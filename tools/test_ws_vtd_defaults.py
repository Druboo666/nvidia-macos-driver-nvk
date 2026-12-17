from pathlib import Path
import os
import re
import subprocess as sp
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
objects = (root / 'plugin/NVMTLObjects.m').read_text()
events = (root / 'plugin/NVMTLEventSync.m').read_text()
vk = (root / 'plugin/nvmtl_vk.c').read_text()
settle = objects[objects.index('static void nvmtl_conf_settle(void)\n{'):]
assert settle.index('nvmtl_conf_forget_inherited()') < settle.index('nvmtl_conf_read_file(forgot)') < settle.index('nvmtl_vtd_automatic(') < settle.index('nvmtl_os_version_override(me, bid)')
assert 'NVMTL_VTD_AUTO_V1 service=' in settle and 'if (me && !strcmp(me, "WindowServer"))' in settle
keys = ['NVMTL_P010_LINEAR_VRAM', 'NVMTL_SURFIN_LINEAR_VRAM', 'NVMTL_WS_AHEAD_THREAD',
        'NVMTL_WS_FOLLOWUP_SUBMIT', 'NVMTL_WS_READY_BATCH', 'NVMTL_WS_PEER_SCHEDULED',
        'NVMTL_WS_RESERVED_TAIL', 'NVRM_EVENT_FENCE_SLEEP']
for k in keys[:7]:
    assert 'getenv("'+k+'")' in events+vk
assert 'nvmtl_cfg_getenv("NVRM_EVENT_FENCE_SLEEP")' in (root/'nvk/nvk-binary-fence-sleep.patch').read_text()
cfg = (root/'nvk/nvk-macos.patch').read_text().split('+++ b/src/nouveau/vulkan/nvmtl_cfg.h',1)[1].splitlines()
n = int(re.fullmatch(r'@@ -0,0 \+1,(\d+) @@',cfg[1])[1])
direct = '\n'.join(t[1:] for t in cfg[2:n+2])
assert 'const char *e = getenv(name);' in direct
first = objects.index('static char g_conf_mine')
end = objects.index('static int nvmtl_vtd_service_at_launch(void)',first)
reader = objects[first:end]
assert reader.count('fopen(')==1
service = objects[end:objects.index('\n}',end)+2]
code = r'''
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include "nvmtl_vtd_defaults.h"
#include "nvmtl_p010_linear.h"
#include "nvmtl_surfin_linear.h"
static void nvlog(const char *format, ...) { (void)format; }
static const char *sample;
static FILE *fixture(const char *path, const char *mode) {
    assert(!strcmp(path,"/Library/GPUBundles/nvmtl/nvrm610.conf") && !strcmp(mode,"r"));
    if (!sample) {errno=EACCES;return NULL;}
    if (!strcmp(sample,"MISSING")) {errno=ENOENT;return NULL;}
    FILE *f=tmpfile();assert(f);
    assert(fputs(sample,f)>=0);
    rewind(f);return f;
}
#define NVMTL_RELEASE 0
#define fopen fixture
''' + reader + '\n' + direct + r'''
#undef fopen
static int present(void){return 1;}
static int absent(void){return 0;}
static const char *names[]={''' + ','.join('"'+t+'"'for t in keys) + r'''};
static void baseline(void) {
    for(unsigned i=0;i<8;i++)assert(!getenv(names[i]));
    assert(!getenv("NVMTL_CONF_SET"));
}
int main(void) {
    baseline();
    for(unsigned mask=0;mask<256;mask++)for(int enabled=-1;enabled<2;enabled++) {
        for(unsigned i=0;i<8;i++)if(mask&(1u<<i))assert(!setenv(names[i], i<2?"1":i==7?"WindowServer":"0",1));
        nvmtl_vtd_defaults v=nvmtl_vtd_automatic("WindowServer",1,enabled);
        unsigned expected=enabled==1?(255u^mask):0;
        assert(v.available==(unsigned)(enabled==1) && v.configured==mask && v.supplied==expected);
        if(enabled==1) {
            assert(!strcmp(nvmtl_cfg_getenv(names[7]), mask&128?"WindowServer":"applevtd"));
            for(unsigned i=0;i<2;i++) {
                const char *value=getenv(names[i]);
                assert(nvmtl_p010_linear_enabled(value,"WindowServer",present));
                assert(nvmtl_surfin_linear_selected(value,"WindowServer",present));
                assert(!!nvmtl_p010_linear_enabled(value,"WindowServer",absent)==!!(mask&(1u<<i)));
                assert(!!nvmtl_surfin_linear_selected(value,"WindowServer",absent)==!!(mask&(1u<<i)));
            }
        }
        for(unsigned i=0;i<8;i++) {
            const char *now=getenv(names[i]);
            if(mask&(1u<<i))assert(now&&!strcmp(now,i<2?"1":i==7?"WindowServer":"0"));
            else if(enabled==1)assert(now&&!strcmp(now,"applevtd"));
            else assert(!now);
        }
        assert(!nvmtl_vtd_automatic("WindowServer",1,enabled).supplied);
        unsigned count=0;
        for(unsigned i=0;i<8;i++)count+=!!(expected&(1u<<i));
        assert(nvmtl_conf_forget_inherited()==count);
        for(unsigned i=0;i<8;i++){
            assert(!!getenv(names[i])==!!(mask&(1u<<i)));
            unsetenv(names[i]);
        }
        baseline();
    }
    assert(!nvmtl_vtd_automatic("Renderer",1,1).supplied);
    assert(!nvmtl_vtd_automatic("WindowServerHelper",1,1).supplied);
    assert(!nvmtl_vtd_automatic(NULL,1,1).supplied);
    sample=NULL;assert(!nvmtl_vtd_automatic("WindowServer",nvmtl_conf_read_file(0),1).supplied);
    sample="MISSING";assert(nvmtl_vtd_automatic("WindowServer",nvmtl_conf_read_file(0),1).supplied==255);
    assert(nvmtl_conf_forget_inherited()==8);
    sample="NVMTL_WS_READY_BATCH=applevtd\nNVMTL_P010_ASYNC=1\nNVMTL_P010_ACTIVE_SWEEP=1\nNVMTL_P010_MAPPING_PROFILE=dual-pool-ring\nNVMTL_WS_FIRST_USE=WindowServer\n# --- my settings, kept on update ---\nNVMTL_WS_READY_BATCH=0\nNVMTL_P010_LINEAR_VRAM=1\nNVRM_EVENT_FENCE_SLEEP=WindowServer\nNVMTL_WS_PEER_SCHEDULED=\nNVMTL_SURFIN_LINEAR_VRAM=0\nNVRM_EVENT_WAIT=0\n# --- end my settings ---\n";
    for(unsigned i=0;i<3;i++){
        g_conf_nmine=0;
        nvmtl_vtd_defaults d=nvmtl_vtd_automatic("WindowServer",nvmtl_conf_read_file(0),i!=1);
        assert(d.configured==179 && d.supplied==(i==1?0u:76u));
        assert(!strcmp(getenv(names[4]),"0") && !strcmp(getenv(names[0]),"1") && !strcmp(getenv(names[1]),"0"));
        assert(!strcmp(nvmtl_cfg_getenv(names[7]),"WindowServer") && !strcmp(nvmtl_cfg_getenv("NVRM_EVENT_WAIT"),"0"));
        assert(!strcmp(getenv(names[5]),"") && !!getenv(names[6])==(i!=1));
        assert(!strcmp(getenv("NVMTL_WS_FIRST_USE"),"WindowServer"));
        assert(!strcmp(getenv("NVMTL_P010_ASYNC"),"1") && !strcmp(getenv("NVMTL_P010_ACTIVE_SWEEP"),"1"));
        assert(!strcmp(getenv("NVMTL_P010_MAPPING_PROFILE"),"dual-pool-ring"));
        assert(g_conf_nmine==6);
        assert(nvmtl_conf_forget_inherited()==(i==1?10u:13u));
        baseline();
    }
    char full[3072];memset(full,'x',sizeof full-1);full[sizeof full-1]=0;
    assert(!setenv("NVMTL_CONF_SET",full,1));
    assert(!nvmtl_vtd_automatic("WindowServer",1,1).supplied && !strcmp(getenv("NVMTL_CONF_SET"),full));
    unsetenv("NVMTL_CONF_SET");
    baseline();
    puts("PASS 768 activation and override cases, absent and unreadable files, exact process, child reset, NVK environment and on/off/on");
}
'''
with tempfile.TemporaryDirectory() as temp:
    folder=Path(temp)
    source=folder/'test.c'
    source.write_text(code)
    base=['xcrun','clang','-Wall','-Wextra','-Werror','-I',str(root/'plugin'),str(source),'-o',str(folder/'test')]
    for flags in (['-O2'],['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all']):
        sp.run(base+flags,check=True)
        sp.run([folder/'test'],env={k:v for k,v in os.environ.items()if not k.startswith(('NVMTL_','NVK_','NVRM_'))},check=True,timeout=20)
    if '--live' in sys.argv:
        source.write_text(r'''
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <assert.h>
#include "nvmtl_vtd_defaults.h"
''' + service + r'''
int main(void) {
    int state=nvmtl_vtd_service_at_launch();
    nvmtl_vtd_defaults d=nvmtl_vtd_automatic("WindowServer",1,state);
    assert(!d.configured && d.supplied==(state==1?255u:0u));
    printf("AppleVTD service=%d empty selector fixture supplied=%u\n",state,d.supplied);
}
''')
        sp.run(base+['-framework','IOKit','-framework','CoreFoundation'],check=True)
        sp.run([folder/'test'],env={k:v for k,v in os.environ.items()if not k.startswith(('NVMTL_','NVK_','NVRM_'))},check=True)
