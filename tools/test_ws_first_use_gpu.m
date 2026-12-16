#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <assert.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef NDEBUG
#error GPU checks require assertions
#endif
static void verify_image(const char *path) {
    struct stat expected, actual;
    assert(!stat(path,&expected));
    unsigned seen=0;
    for(unsigned j=0;j<_dyld_image_count();j++){
        const char *current=_dyld_get_image_name(j);
        const char *n=current?strrchr(current,'/'):NULL;
        if(!n || strcmp(n+1,"NVMTLDriver")) continue;
        assert(!stat(current,&actual));
        assert(actual.st_dev==expected.st_dev && actual.st_ino==expected.st_ino);
        ++seen;
    }
    assert(seen==1);
}
static void pixels(IOSurfaceRef surface, unsigned width, unsigned height, uint32_t color, BOOL write) {
    const int flags=write?0:kIOSurfaceLockReadOnly;
    assert(!IOSurfaceLock(surface,flags,NULL));
    const size_t row=IOSurfaceGetBytesPerRow(surface);
    unsigned char *base=IOSurfaceGetBaseAddress(surface);
    assert(base && row>=width*4);
    for(unsigned y=0;y<height;y++){
        uint32_t *p=(uint32_t*)(base+row*y);
        for(unsigned x=0;x<width;x++) {
            if(write)p[x]=color;
            else if(p[x]!=color){
                fprintf(stderr,"mismatch %u,%u got %#x want %#x\n",x,y,p[x],color);
                abort();
            }
        }
    }
    assert(!IOSurfaceUnlock(surface,flags,NULL));
}
static void submit(id<MTLCommandQueue> q, id<MTLTexture> texture, BOOL clear, uint32_t value) {
    MTLRenderPassDescriptor *rp=[MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassColorAttachmentDescriptor *a=rp.colorAttachments[0];
    a.texture=texture;
    a.loadAction=clear?MTLLoadActionClear:MTLLoadActionLoad;
    a.storeAction=MTLStoreActionStore;
    a.clearColor=MTLClearColorMake(((value>>16)&255)/255.,((value>>8)&255)/255.,(value&255)/255.,1);
    id<MTLCommandBuffer> cb=[q commandBuffer];
    id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:rp];
    assert(enc);
    [enc endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted && !cb.error);
}
int main(int argc,char **argv) { @autoreleasepool {
    if(argc!=5||argv[1][0]!='/')return 2;
    int active=atoi(argv[2]),loops=atoi(argv[3]),large=atoi(argv[4]);
    assert((active==0||active==1)&&(large==0||large==1)&&loops>=0&&loops<=50000);
    assert(dlopen(argv[1],RTLD_LOCAL|RTLD_NOW));
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NVAccel"));
    if(!service)return 77;
    id<MTLDevice> device=((id(*)(id,SEL,mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc],NSSelectorFromString(@"initWithAcceleratorPort:"),service);
    IOObjectRelease(service);
    id<MTLCommandQueue> queue=[device newCommandQueue];
    assert(device&&queue);
    verify_image(argv[1]);
    unsigned w=large?3840:256,h=large?2160:128;
    IOSurfaceRef surface=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@(0x42475241u),(id)kIOSurfaceBytesPerRow:@(4*w)});
    assert(surface);
    MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    td.storageMode=MTLStorageModeShared;
    td.usage=MTLTextureUsageRenderTarget;
    SEL setter=NSSelectorFromString(@"setFramebufferOnly:");
    if([td respondsToSelector:setter])((void(*)(id,SEL,BOOL))objc_msgSend)(td,setter,YES);
    uint32_t expected=0xff183a52;
    pixels(surface,w,h,expected,YES);
    for(unsigned i=0;i<16;i++)@autoreleasepool {
        BOOL clear=i%3==0;
        if(i%3==2){
            expected=0xff851902u+137*i;
            pixels(surface,w,h,expected,YES);
        }
        id<MTLTexture> t=[device newTextureWithDescriptor:td iosurface:surface plane:0];
        assert(t && [[(id)t valueForKey:@"vramOn"]boolValue]);
        if(i==0) fprintf(stderr,"observed usage=%lu framebufferOnly=%d\n",(unsigned long)t.usage,t.framebufferOnly);
        if(i%3==1){
            const BOOL synced=[[(id)t valueForKey:@"surfSynced"]boolValue];
            if(active)assert(!synced);
        }
        if(clear) expected=0xff08b501u+i*57;
        submit(queue,t,clear,expected);
        pixels(surface,w,h,expected,NO);
    }
    unsigned synced=0;
    const uint64_t cpu=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    for(int i=0;i<loops;i++)@autoreleasepool {
        id<MTLTexture> t=[device newTextureWithDescriptor:td iosurface:surface plane:0];
        assert(t);
        if(!(i&63))synced+=[[(id)t valueForKey:@"surfSynced"]boolValue];
    }
    const uint64_t ns=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-cpu;
    if(loops) {
        if(active)assert(!synced);
        else assert(synced);
    }
    printf("PASS %s %ux%u active=%d loops=%d cpu_ns=%llu checks=16 synced=%u\n",device.name.UTF8String,w,h,active,loops,ns,synced);
    verify_image(argv[1]);CFRelease(surface);
    return 0;
}}
