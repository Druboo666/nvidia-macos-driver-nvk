#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/resource.h>
#ifdef NDEBUG
#error Assertions required
#endif
static uint64_t cost(void) {
    struct rusage u;
    assert(!getrusage(RUSAGE_SELF,&u));
    return (u.ru_utime.tv_sec+u.ru_stime.tv_sec)*1000000ull+(u.ru_utime.tv_usec+u.ru_stime.tv_usec);
}
static uint64_t wall(void) {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}
static uint64_t threadCPU(void) {return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);}
int main(int argc,char **argv) { @autoreleasepool {
    if (argc!=3 || argv[1][0]!='/')return 2;
    const unsigned n=atoi(argv[2]);
    assert(n>=2 && n<=64);
    assert(dlopen(argv[1],RTLD_NOW|RTLD_LOCAL));
    io_service_t svc=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NVAccel"));
    if(!svc)return 77;
    Class kind=NSClassFromString(@"NVMTLDevice");
    id<MTLDevice> d=((id(*)(id,SEL,mach_port_t))objc_msgSend)([kind alloc],NSSelectorFromString(@"initWithAcceleratorPort:"),svc);
    IOObjectRelease(svc);
    id<MTLCommandQueue> q=[d newCommandQueue];
    assert(d && q);
    fprintf(stderr,"GPU %s\n",d.name.UTF8String);
    const unsigned w=3840,h=2160;
    const size_t row=w*4,bytes=row*h;
    id<MTLBuffer> dst=[d newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    uint32_t *input=malloc(bytes);
    assert(input && dst && dst.contents);
    puts("cycle,pass,format,seed,create_ns,commit_ns,commit_cpu_ns,ready_ns,process_us,correct");
    for (unsigned i=0;i<n;++i) @autoreleasepool {
        IOSurfaceRef s=IOSurfaceCreate((__bridge CFDictionaryRef)@{
            (id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,
            (id)kIOSurfaceBytesPerRow:@(row),(id)kIOSurfacePixelFormat:@(0x42475241u)});
        assert(s);
        MTLPixelFormat fmt=(i&1)?MTLPixelFormatBGRA8Unorm_sRGB:MTLPixelFormatBGRA8Unorm;
        MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
        desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        desc.storageMode=MTLStorageModeShared;
        id<MTLTexture> t=nil;
        for(unsigned j=0;j<3;++j) @autoreleasepool {
            for (size_t k=0;k<bytes/4;k++) input[k]=(uint32_t)(k*10007u+7*i+41*j+(k>>14));
            assert(!IOSurfaceLock(s,0,NULL));
            memcpy(IOSurfaceGetBaseAddress(s),input,bytes);
            assert(!IOSurfaceUnlock(s,0,NULL));
            uint32_t seed=IOSurfaceGetSeed(s);
            const uint64_t begun=wall();
            if(!t)t=[d newTextureWithDescriptor:desc iosurface:s plane:0];
            uint64_t create=wall()-begun;
            assert(t && [[(id)t valueForKey:@"vramOn"]boolValue]);
            id<MTLCommandBuffer> cb=[q commandBuffer];
            id<MTLBlitCommandEncoder> enc=[cb blitCommandEncoder];
            assert(cb && enc);
            [enc copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                      sourceSize:MTLSizeMake(w,h,1) toBuffer:dst destinationOffset:0
                      destinationBytesPerRow:row destinationBytesPerImage:bytes];
            [enc endEncoding];
            const uint64_t start=wall(),busy=threadCPU(),cpu=cost();
            [cb commit];
            const uint64_t spent=threadCPU()-busy,submitted=wall()-start;
            assert(!IOSurfaceLock(s,0,NULL));
            memset(IOSurfaceGetBaseAddress(s),0x13,bytes);
            assert(!IOSurfaceUnlock(s,0,NULL));
            [cb waitUntilCompleted];
            uint64_t elapsed=wall()-start,process=cost()-cpu;
            assert(cb.status==MTLCommandBufferStatusCompleted && !cb.error && !memcmp(dst.contents,input,bytes));
            printf("%u,%u,%lu,%u,%llu,%llu,%llu,%llu,%llu,1\n",i,j,(unsigned long)fmt,seed,create,submitted,spent,elapsed,process);
            fflush(stdout);
        }
        t=nil;
        CFRelease(s);
    }
    free(input);
    fprintf(stderr,"PASS %u post-commit rewrites and full 4K readbacks\n",3*n);
    return 0;
}}
