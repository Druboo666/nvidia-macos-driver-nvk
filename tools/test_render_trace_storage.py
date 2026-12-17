from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
header = (root / 'plugin/NVMTLObjects.h').read_text()
source = (root / 'plugin/NVMTLObjects.m').read_text()
start = source.index('@interface NVMTLRenderTraceTextures : NSObject')
stop = source.index('static uint64_t nvmtl_frame_trace_render_draw(', start)
helper = source[start:stop]
draw = source[stop:source.index('\n}',stop)]
assert 'NVMTLRenderTraceTextures *_frameBindings;' in header
assert '_frameVertexTextures' not in source + header and '_frameFragmentTextures' not in source + header
assert 'NVMTLRenderTraceTextures *bindings = encoder->_frameBindings;' in draw
for name, token in [('vertex','NO'), ('fragment','YES')]:
    assert draw.count('bindings ? bindings->'+name+'[i] : nil') == 2
    assert source.count('if (_frameBindings) nvmtl_frame_bind_texture(self, i, '+token+', nil);') == 2
    assert source.count('if (frameBound) nvmtl_frame_bind_texture(self, i, '+token+', nt);') == 1
fixture = r'''
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
enum { NVMTL_NBUFAT=32 };
@class NVMTLRenderTraceTextures;
static _Atomic unsigned allocated, destroyed;
static _Thread_local BOOL enabled;
static int nvmtl_frame_trace_on(void) { return enabled; }
@interface NVMTLTexture : NSObject @end
@implementation NVMTLTexture
- (instancetype)init { if((self=[super init])) ++allocated; return self; }
- (void)dealloc { ++destroyed; }
@end
@interface NVMTLRenderCommandEncoder : NSObject {
    @public NVMTLRenderTraceTextures *_frameBindings;
}
@end
@implementation NVMTLRenderCommandEncoder @end
@@PRODUCTION@@
static void record(BOOL fragment, NSUInteger i) {
    @autoreleasepool {
        NVMTLRenderCommandEncoder *e=[NVMTLRenderCommandEncoder new];
        enabled=NO;
        for(unsigned j=0;j<64;j++) nvmtl_frame_bind_texture(e,j,fragment,[NVMTLTexture new]);
        assert(!e->_frameBindings);
        enabled=YES;
        nvmtl_frame_bind_texture(e,i,fragment,nil);
        nvmtl_frame_bind_texture(e,NSUIntegerMax,fragment,[NVMTLTexture new]);
        nvmtl_frame_bind_texture(e,32,fragment,[NVMTLTexture new]);
        assert(!e->_frameBindings);
        __weak NVMTLTexture *previous;
        __weak NVMTLTexture *other;
        @autoreleasepool {
            NVMTLTexture *v=[NVMTLTexture new], *s=[NVMTLTexture new];
            previous=v; other=s;
            nvmtl_frame_bind_texture(e,i,fragment,v);
            nvmtl_frame_bind_texture(e,i,!fragment,s);
        }
        assert(previous && other && previous!=other);
        NVMTLRenderTraceTextures *bindings=e->_frameBindings;
        assert(bindings && bindings->vertex[i]==(fragment ? other : previous));
        assert(bindings->fragment[i]==(fragment ? previous : other));
        nvmtl_frame_bind_texture(e,i,fragment,[NVMTLTexture new]);
        assert(!previous && other);
        enabled=NO;
        nvmtl_frame_bind_texture(e,i,!fragment,nil);
        assert(!other);
        nvmtl_frame_bind_texture(e,i,fragment,nil);
        nvmtl_frame_bind_texture(e,i,!fragment,[NVMTLTexture new]);
        assert(!bindings->vertex[i] && !bindings->fragment[i]);
        enabled=YES;
        for(unsigned j=0;j<32;j++) {
            nvmtl_frame_bind_texture(e,j,YES,[NVMTLTexture new]);
            nvmtl_frame_bind_texture(e,j,NO,[NVMTLTexture new]);
        }
        assert(bindings==e->_frameBindings);
        for(unsigned j=0;j<32;j++) assert(bindings->vertex[j]!=bindings->fragment[j]);
    }
}
int main(void) {
    @autoreleasepool {
        dispatch_apply(2048,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^(size_t i){
            record((i/32)&1,i%32);
        });
        assert(allocated==destroyed && allocated==2048u*134u);
        printf("PASS 2048 render encoders, both stages, trace toggles, bounds, replacement, clears and %u releases\n",destroyed);
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    f=p/'test.m'
    f.write_text(fixture.replace('@@PRODUCTION@@',helper))
    for mode in (['-O2'],['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all'],['-O1','-fsanitize=thread']):
        subprocess.run(['xcrun','clang','-fobjc-arc','-Wall','-Wextra','-Werror',*mode,str(f),'-framework','Foundation','-o',str(p/'run')],check=True)
        subprocess.run([str(p/'run')],check=True,timeout=45)
