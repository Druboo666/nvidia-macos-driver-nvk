#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, const char **argv) { @autoreleasepool {
    alarm(40);
    if (argc != 2 || !dlopen(argv[1], RTLD_NOW | RTLD_LOCAL)) return 2;
    io_service_t node = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    if (!node) return 2;
    id<MTLDevice> d = ((id (*)(id, SEL, mach_port_t))objc_msgSend)(
        [NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), node);
    IOObjectRelease(node);
    if (!d) return 2;
    NSError *error = nil;
    NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Args { texture2d<half,access::write> target [[id(0)]]; };\n"
        "kernel void write_color(constant Args &args [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {\n"
        "    args.target.write(half4(0.25h,0.50h,0.75h,1.0h),p);\n"
        "}\n";
    id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&error];
    id<MTLFunction> fn = [lib newFunctionWithName:@"write_color"];
    id<MTLComputePipelineState> pipeline = fn ? [d newComputePipelineStateWithFunction:fn error:&error] : nil;
    id<MTLArgumentEncoder> encoder = [fn newArgumentEncoderWithBufferIndex:0];
    if (!pipeline || !encoder) { fprintf(stderr, "%s\n", error.description.UTF8String ?: "pipeline/argument encoder missing"); return 2; }
    enum { Width=32, Height=32, Stride=Width*8 };
    NSDictionary *props = @{
        (__bridge NSString *)kIOSurfaceWidth:@(Width), (__bridge NSString *)kIOSurfaceHeight:@(Height),
        (__bridge NSString *)kIOSurfaceBytesPerElement:@8, (__bridge NSString *)kIOSurfaceBytesPerRow:@(Stride),
        (__bridge NSString *)kIOSurfaceAllocSize:@(Stride*Height), (__bridge NSString *)kIOSurfacePixelFormat:@0x52476841u
    };
    IOSurfaceRef surf = IOSurfaceCreate((__bridge CFDictionaryRef)props);
    if (!surf || IOSurfaceLock(surf,0,NULL)) return 2;
    memset(IOSurfaceGetBaseAddress(surf),0,Stride*Height);
    IOSurfaceUnlock(surf,0,NULL);
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                     width:Width height:Height mipmapped:NO];
    desc.usage = MTLTextureUsageUnknown;
    desc.storageMode = MTLStorageModeShared;
    id<MTLTexture> tex = [d newTextureWithDescriptor:desc iosurface:surf plane:0];
    id<MTLBuffer> args = [d newBufferWithLength:encoder.encodedLength options:MTLResourceStorageModeShared];
    id<MTLCommandQueue> q = [d newCommandQueue];
    if (!tex || !args || !q) return 2;
    [encoder setArgumentBuffer:args offset:0];
    [encoder setTexture:tex atIndex:0];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLComputeCommandEncoder> compute = [cb computeCommandEncoder];
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:args offset:0 atIndex:0];
    [compute dispatchThreadgroups:MTLSizeMake(4,4,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [compute endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) return 2;
    if (IOSurfaceLock(surf,kIOSurfaceLockReadOnly,NULL)) return 2;
    size_t bad=0;
    const float values[]={.25f,.50f,.75f,1.f};
    const uint8_t *bytes=IOSurfaceGetBaseAddress(surf);
    for (NSUInteger y=0;y<Height;y++){
        const _Float16 *p=(const _Float16 *)(bytes+y*IOSurfaceGetBytesPerRow(surf));
        for(NSUInteger x=0;x<Width*4;x++)bad+=!isfinite((float)p[x])||fabsf((float)p[x]-values[x&3])>.001f;
    }
    IOSurfaceUnlock(surf,kIOSurfaceLockReadOnly,NULL);
    CFRelease(surf);
    printf("embedded RGBA16Float IOSurface CPU readback: %zu mismatched components of %u\n",bad,Width*Height*4);
    return bad?1:0;
} }
