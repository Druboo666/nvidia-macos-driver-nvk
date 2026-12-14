#!/usr/bin/env python3
import subprocess
import tempfile
from pathlib import Path

source = (Path(__file__).resolve().parents[1] / 'plugin/NVMTLDevice.m').read_text()
def method(s):
    a = source.index(s)
    return source[a:source.index('\n}\n', a) + 3]

program = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <string.h>
''' + method("static bool nvmtl_gen_is(") + method("static bool nvmtl_nvencvt_selected(") + method("static NSDictionary *nvmtl_encoder_registration_info(") + r'''
int main(void) { @autoreleasepool {
    assert(!nvmtl_nvencvt_selected("1",NULL,"Ada"));
    assert(!nvmtl_nvencvt_selected("1","WindowServer","Ampere"));
    assert(!nvmtl_nvencvt_selected("WindowServer","WindowServer","Ada"));
    assert(nvmtl_nvencvt_selected(" :AppOne: AppTwo,App3  ","AppTwo",NULL));
    assert(!nvmtl_nvencvt_selected("AppTwoHelper","AppTwo","Ada"));
    assert(nvmtl_nvencvt_selected(NULL,"App","Ampere GA102"));
    assert(!nvmtl_nvencvt_selected(NULL,"App","AmpereOther"));
    char names[700]; memset(names,'a',sizeof names);
    memcpy(names+507,",OnlyHelper",11);
    strcpy(names+630,",LongName,End");
    assert(nvmtl_nvencvt_selected(names,"LongName","Ada"));
    assert(!nvmtl_nvencvt_selected(names,"Onl","Ada"));
    dispatch_apply(800,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^(size_t i) {
        const char *actors=(i&1)?"Stream,Encode:Render":"Studio:Stream,Play";
        assert(nvmtl_nvencvt_selected(actors,"Stream",NULL));
        assert(!nvmtl_nvencvt_selected(actors,"StreamX",NULL));
    });
    const char *options[]={NULL,"0","1","10",""};
    for (int i=0;i<5;++i) {
        if(options[i])setenv("NVMTL_ENCODER_LLRC",options[i],1); else unsetenv("NVMTL_ENCODER_LLRC");
        NSDictionary *d=nvmtl_encoder_registration_info(@"a",@"b");
        assert([d[@"VTRating"] intValue]==1000 && [d[@"VTIsHardwareAccelerated"] boolValue]);
        NSArray *v=d[@"SupportedSelectionProperties"][@"EnableLowLatencyRateControl"];
        assert((v!=nil)==(i==2));
        if(v) assert(( [v isEqual:@[@YES,@NO]] ));
    }
    puts("PASS exact opt-ins, long lists, concurrent readers and strict LLRC");
    return 0;
}}
'''
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d/'test.m').write_text(program)
    subprocess.run(['xcrun','clang','-fobjc-arc','-fblocks','-fsanitize=address,undefined',
                    '-Wall','-Werror','-framework','Foundation',str(d/'test.m'),'-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True)
