#import <Metal/Metal.h>
#include <stdatomic.h>
#include <unistd.h>

static NSString *const source = @"#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "vertex float4 triangle(uint i [[vertex_id]]) { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); }\n"
    "fragment uint drawn(device const uint *frame [[buffer(0)]]) { return frame[0]; }\n"
    "kernel void write(device uint *out [[buffer(0)]], constant uint &value [[buffer(1)]]) {\n"
    "    for (uint i = 0; i < 16; i++) out[i] = value + i; }\n";

enum { SLOTS = 3, FRAMES = 600, STEP = 1024, GPU_OFFSET = 512, WORDS = 64 };

static int run(id<MTLDevice> device, BOOL gpuWrites)
{
    NSError *error = nil;
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
    if (!library) { NSLog(@"%@", error); return 2; }
    MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = [library newFunctionWithName:@"triangle"];
    descriptor.fragmentFunction = [library newFunctionWithName:@"drawn"];
    descriptor.colorAttachments[0].pixelFormat = MTLPixelFormatR32Uint;
    id<MTLRenderPipelineState> draw = [device newRenderPipelineStateWithDescriptor:descriptor error:&error];
    id<MTLComputePipelineState> write = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"write"] error:&error];
    if (!draw || !write) { NSLog(@"%@", error); return 2; }
    MTLTextureDescriptor *target = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:512 height:512 mipmapped:NO];
    target.usage = MTLTextureUsageRenderTarget;
    target.storageMode = MTLStorageModePrivate;
    id<MTLBuffer> ring = [device newBufferWithLength:65536 options:MTLResourceStorageModeShared];
    id<MTLTexture> textures[SLOTS];
    id<MTLBuffer> pixels[SLOTS];
    for (int i = 0; i < SLOTS; i++) {
        textures[i] = [device newTextureWithDescriptor:target];
        pixels[i] = [device newBufferWithLength:256 options:MTLResourceStorageModeShared];
    }
    dispatch_semaphore_t free_slots = dispatch_semaphore_create(SLOTS);
    __block _Atomic int stale = 0, missing = 0;
    int lost = 0;
    for (uint32_t frame = 1; frame <= FRAMES; frame++) @autoreleasepool {
        dispatch_semaphore_wait(free_slots, DISPATCH_TIME_FOREVER);
        const int slot = frame % SLOTS;
        uint32_t *words = (uint32_t *)((char *)ring.contents + slot * STEP);
        for (int i = 0; i < WORDS; i++) words[i] = frame;
        usleep(500 + (frame * 37) % 1500);
        for (int i = 0; i < WORDS; i++) if (words[i] != frame) { lost++; break; }
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = textures[slot];
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> render = [commands renderCommandEncoderWithDescriptor:pass];
        [render setRenderPipelineState:draw];
        [render setFragmentBuffer:ring offset:slot * STEP atIndex:0];
        [render drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [render endEncoding];
        if (gpuWrites) {
            const uint32_t value = frame * 100;
            id<MTLComputeCommandEncoder> compute = [commands computeCommandEncoder];
            [compute setComputePipelineState:write];
            [compute setBuffer:ring offset:slot * STEP + GPU_OFFSET atIndex:0];
            [compute setBytes:&value length:sizeof value atIndex:1];
            [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [compute endEncoding];
        }
        id<MTLBuffer> pixel = pixels[slot];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        [blit copyFromTexture:textures[slot] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(5, 5, 0) sourceSize:MTLSizeMake(1, 1, 1)
                     toBuffer:pixel destinationOffset:0 destinationBytesPerRow:256 destinationBytesPerImage:256];
        [blit endEncoding];
        [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
            if (done.error || *(uint32_t *)pixel.contents != frame) stale++;
            const uint32_t *written = (uint32_t *)((char *)ring.contents + slot * STEP + GPU_OFFSET);
            if (gpuWrites) for (uint32_t i = 0; i < 16; i++) if (written[i] != frame * 100 + i) { missing++; break; }
            dispatch_semaphore_signal(free_slots);
        }];
        [commands commit];
    }
    for (int i = 0; i < SLOTS; i++) dispatch_semaphore_wait(free_slots, DISPATCH_TIME_FOREVER);
    for (int i = 0; i < SLOTS; i++) dispatch_semaphore_signal(free_slots);
    printf("%s %s: %d frames, %d drawn with stale data, %d CPU writes lost, %d GPU writes missing\n",
           stale || lost || missing ? "FAIL" : "PASS", gpuWrites ? "drawing and GPU writes" : "drawing", FRAMES, stale, lost, missing);
    return stale || lost || missing;
}

int main(void)
{
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return 2;
        const int drawing = run(device, NO), writing = run(device, YES);
        return drawing ?: writing;
    }
}
