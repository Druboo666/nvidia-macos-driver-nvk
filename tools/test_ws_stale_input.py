from pathlib import Path
import subprocess,tempfile

root=Path(__file__).resolve().parents[1]
device=(root/'plugin/NVMTLDevice.m').read_text()
def function(name):
    start=device.index(name)
    return device[start:device.index('\n}',start)+2]
fixture=r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <assert.h>
static BOOL enabled;
static unsigned probeCalls, releases;
static int simulate;
static kern_return_t probe_lock(IOSurfaceRef s, IOSurfaceLockOptions flags, uint32_t *seed) {
    ++probeCalls;
    assert(flags==(kIOSurfaceLockReadOnly|kIOSurfaceLockAvoidSync));
    if(simulate==1)return kIOReturnCannotLock;
    const kern_return_t result=IOSurfaceLock(s,flags,seed);
    if(!result && simulate==2)++*seed;
    return result;
}
static kern_return_t probe_unlock(IOSurfaceRef s, IOSurfaceLockOptions flags, uint32_t *seed) {
    ++releases;
    assert(flags==(kIOSurfaceLockReadOnly|kIOSurfaceLockAvoidSync));
    const kern_return_t result=IOSurfaceUnlock(s,flags,seed);
    if(simulate==3)++*seed;
    if(simulate==4)return kIOReturnError;
    if(simulate==5)IOSurfaceSetValue(s,CFSTR("NVMTLVramAt:p0"),CFSTR("new owner"));
    return result;
}
static void *probe_base(IOSurfaceRef s) { return simulate==6 ? NULL : IOSurfaceGetBaseAddress(s); }
#define IOSurfaceGetBaseAddress probe_base
#define IOSurfaceLock probe_lock
#define IOSurfaceUnlock probe_unlock
static BOOL nvmtl_ws_snapshot_enabled(void) { return enabled; }
'''
fixture+=device[device.index('typedef struct { uint32_t magic, seed, gen; } nvmtl_vram_tag;'):device.index('static unsigned long long g_surf_vram')]
fixture+='\n'.join(function(name) for name in ['static CFStringRef nvmtl_vram_tag_key(', 'static void nvmtl_vram_tag_write(', 'static BOOL nvmtl_ws_cpu_input('])
fixture+=r'''
#undef IOSurfaceGetBaseAddress
#undef IOSurfaceLock
#undef IOSurfaceUnlock
static IOSurfaceRef make_surface(size_t width,size_t height) {
    IOSurfaceRef s=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(width),(id)kIOSurfaceHeight:@(height),
        (id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')});
    assert(s); return s;
}
static void change(IOSurfaceRef s) {
    assert(IOSurfaceLock(s,0,NULL)==0);
    memset(IOSurfaceGetBaseAddress(s),0x5b,IOSurfaceGetAllocSize(s));
    assert(IOSurfaceUnlock(s,0,NULL)==0);
}
int main(void){ @autoreleasepool {
    size_t w=1810,h=875;
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead;
    IOSurfaceRef s=make_surface(w,h);
    change(s);
    printf("stride=%zu element=%zux%zu planes=%zu seed=%u\n",IOSurfaceGetBytesPerRow(s),IOSurfaceGetElementWidth(s),
           IOSurfaceGetElementHeight(s), IOSurfaceGetPlaneCount(s), IOSurfaceGetSeed(s));
    enabled=YES;
    IOSurfaceRef blank = make_surface(w,h);
    if (!IOSurfaceGetSeed(blank)) assert(!nvmtl_ws_cpu_input(d,blank,0,NO));
    CFRelease(blank);
    const uint32_t before=IOSurfaceGetSeed(s);
    assert(nvmtl_ws_cpu_input(d,s,0,NO));
    assert(IOSurfaceGetSeed(s)==before && probeCalls==1 && releases==1);
    simulate=6;
    assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    for (simulate=1;simulate<=5;simulate++) assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    assert(probeCalls==7 && releases==6 && IOSurfaceGetSeed(s)==before);
    simulate=0;
    CFStringRef key=nvmtl_vram_tag_key(0);
    IOSurfaceSetValue(s,key,CFSTR("not a tag"));CFRelease(key);
    assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    nvmtl_vram_tag_write(s,0,IOSurfaceGetSeed(s),0);
    assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    change(s);
    assert(nvmtl_ws_cpu_input(d,s,0,NO));
    enabled=NO;
    assert(!nvmtl_ws_cpu_input(d,s,0,NO));enabled=YES;
    assert(!nvmtl_ws_cpu_input(d,NULL,0,NO));
    assert(!nvmtl_ws_cpu_input(d,s,1,NO));
    assert(!nvmtl_ws_cpu_input(d,s,0,YES));
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    d.usage=MTLTextureUsageUnknown;assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    d.usage=MTLTextureUsageShaderRead;
    d.width=w-1;assert(!nvmtl_ws_cpu_input(d,s,0,NO));d.width=w;
    d.height=h-1;assert(!nvmtl_ws_cpu_input(d,s,0,NO));d.height=h;
    d.pixelFormat=MTLPixelFormatRG16Unorm;assert(!nvmtl_ws_cpu_input(d,s,0,NO));d.pixelFormat=MTLPixelFormatBGRA8Unorm_sRGB;
    assert(nvmtl_ws_cpu_input(d,s,0,NO));
    nvmtl_vram_tag_write(s,0,IOSurfaceGetSeed(s),1);
    change(s);
    assert(!nvmtl_ws_cpu_input(d,s,0,NO));
    CFRelease(s);
    for(NSNumber *width in @[@1920,@3840,@32,@4097]) {
        d.width=width.unsignedIntegerValue;
        s=make_surface(d.width,h);
        nvmtl_vram_tag_write(s,0,IOSurfaceGetSeed(s),0);change(s);
        assert(!nvmtl_ws_cpu_input(d,s,0,NO));
        CFRelease(s);
    }
    assert(probeCalls==7 && releases==6);
    puts("PASS first CPU-readable and changed read-only inputs, no readback, lock refusal, seed races, new writer and GPU tag exclusions");
    return 0;
}}
'''
with tempfile.TemporaryDirectory() as tmp:
    f=Path(tmp)/'probe.m'
    binary=Path(tmp)/'probe'
    f.write_text(fixture)
    subprocess.run(['xcrun','clang','-Wall','-Wextra','-Werror','-fobjc-arc','-fsanitize=address,undefined','-fno-sanitize-recover=all',str(f),'-framework','Metal','-framework','IOSurface','-framework','Foundation','-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
