#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#ifdef NDEBUG
#error Assertions are required for the GPU readback checks
#endif
#include <assert.h>
#include <dlfcn.h>
#include <time.h>
#include <stdint.h>
#include <sys/resource.h>

@interface NSObject (PassDevice)
- (instancetype)initWithAcceleratorPort:(mach_port_t)port;
@end
static uint64_t cpu(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
static uint64_t ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static uint64_t process(void) {
    struct rusage usage;
    assert(!getrusage(RUSAGE_SELF, &usage));
    return (uint64_t)(usage.ru_utime.tv_sec+usage.ru_stime.tv_sec)*1000000 + usage.ru_utime.tv_usec + usage.ru_stime.tv_usec;
}
int main(int argc, char **argv) { @autoreleasepool {
    assert(argc==6);
    const int batches=atoi(argv[2]),passes=atoi(argv[3]),draws=atoi(argv[4]);
    const int variant=atoi(argv[5]);
    assert(batches>0 && batches<=1000 && passes>=4 && passes<=512 && draws>0 && draws<=64 && variant>=0 && variant<=2);
    assert(dlopen(argv[1], RTLD_NOW|RTLD_LOCAL));
    io_service_t accel = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    assert(accel);
    id<MTLDevice> dev=[[NSClassFromString(@"NVMTLDevice") alloc] initWithAcceleratorPort:accel];
    IOObjectRelease(accel);
    assert(dev);
    NSError *error=nil;
    NSString *s=@"#include <metal_stdlib>\nusing namespace metal;\n"
    "vertex float4 v(uint i [[vertex_id]]){float2 p=float2((i<<1)&2,i&2);return float4(p*2.f-1.f,0,1);}\n"
    "fragment float4 f(){return float4(0.2,0.4,0.6,1.0);}\n";
    id<MTLLibrary> lib=[dev newLibraryWithSource:s options:nil error:&error];assert(lib);
    MTLRenderPipelineDescriptor *state=[MTLRenderPipelineDescriptor new];
    state.vertexFunction=[lib newFunctionWithName:@"v"];state.fragmentFunction=[lib newFunctionWithName:@"f"];
    state.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
    id<MTLRenderPipelineState> pipeline=[dev newRenderPipelineStateWithDescriptor:state error:&error];
    id<MTLCommandQueue> q=[dev newCommandQueue];assert(pipeline && q);
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:64 mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;desc.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    id<MTLTexture> textures[4];
    for(int i=0;i<4;i++){
        if(variant==1 && (i&1))desc.pixelFormat=MTLPixelFormatBGRA8Unorm;
        else desc.pixelFormat=MTLPixelFormatRGBA8Unorm;
        textures[i]=[dev newTextureWithDescriptor:desc];
        assert(textures[i]);
    }
    id<MTLBuffer> check=[dev newBufferWithLength:65536 options:MTLResourceStorageModeShared];
    assert(check);
    MTLRenderPassDescriptor *rp=[MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassColorAttachmentDescriptor *a=rp.colorAttachments[0];
    a.loadAction=MTLLoadActionClear; a.storeAction=MTLStoreActionStore;
    const uint16_t indices[]={0,1,2};
    id<MTLBuffer> index=[dev newBufferWithBytes:indices length:sizeof indices options:MTLResourceStorageModeShared];
    id<MTLBuffer> other=[dev newBufferWithBytes:indices length:sizeof indices options:MTLResourceStorageModeShared];
    assert(index && other);
    uint64_t cpu0=0;
    for(int batch=-6;batch<batches;batch++) @autoreleasepool {
        if(batch==0)cpu0=process();
        id<MTLCommandBuffer> cb=[q commandBuffer];
        uint64_t t=cpu(),w=ns();
        int final[4]={0,0,0,0};
        for(int pass=0;pass<passes;pass++){
            int j=pass%4;
            final[j]=(pass+batch+6)%50;
            a.texture=textures[j]; a.clearColor=MTLClearColorMake(final[j]/255.,0.,0.,1.);
            id<MTLRenderCommandEncoder> e=[cb renderCommandEncoderWithDescriptor:rp];assert(e);
            for(int draw=0;draw<draws;draw++){
                [e setRenderPipelineState:pipeline];
                id<MTLBuffer> selected=variant==2 && (draw&1) ? other : index;
                [e setScissorRect:(MTLScissorRect){draw,0,1,64}];
                [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 indexType:MTLIndexTypeUInt16 indexBuffer:selected indexBufferOffset:0];
            }
            [e endEncoding];
        }
        uint64_t emit=cpu()-t;
        id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];assert(blit);
        for(int j=0;j<4;j++)
            [blit copyFromTexture:textures[j] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(64,64,1) toBuffer:check destinationOffset:j*16384 destinationBytesPerRow:256 destinationBytesPerImage:16384];
        [blit endEncoding];
        [cb commit];uint64_t sub=cpu()-t;
        [cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
        uint64_t wall=ns()-w;
        uint8_t *r=check.contents;
        for(int j=0;j<4;j++)for(int i=0;i<4096;i++){
            int k=i*4+j*16384;
            int red=variant==1 && (j&1) ? 2 : 0;
            const int drawn=i%64<draws;
            assert(abs((int)r[k+red]-(drawn?51:final[j]))<=1);
            assert(abs((int)r[k+1]-(drawn?102:0))<=1);
            assert(abs((int)r[k+2-red]-(drawn?153:0))<=1);
            assert(r[k+3]==255);
        }
        if(batch>=0)printf("%d,%llu,%llu,%llu\n",batch,emit,sub,wall);
    }
    fprintf(stderr,"PASS batches=%d passes=%d draws=%d cpu_us=%llu\n",batches,passes,draws,process()-cpu0);
    return 0;
}}
