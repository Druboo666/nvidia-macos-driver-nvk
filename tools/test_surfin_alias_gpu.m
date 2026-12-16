#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#include <vulkan/vulkan_core.h>
#include "../plugin/nvmtl_vk.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"failed line %d %s\n",__LINE__,#x); return 1; } } while (0)
#define LOAD(name) __typeof__(&nvmtl_vk_##name) name = dlsym(lib,"nvmtl_vk_" #name); CHECK(name)

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 4 || argv[1][0] != '/') return 2;
    const unsigned loops = (unsigned)atoi(argv[2]);
    const int select = atoi(argv[3]);
    if (loops < 2 || loops > 100 || select < 0 || select > 1) return 2;
    void *lib = dlopen(argv[1],RTLD_NOW | RTLD_LOCAL);
    CHECK(lib);
    LOAD(init);
    LOAD(vendor);
    LOAD(device_name);
    LOAD(queue_create);
    LOAD(queue_destroy);
    LOAD(image_create_buffer_alias);
    LOAD(image_destroy);
    LOAD(buffer_destroy);
    LOAD(image_read);
    LOAD(buffer_readback);
    LOAD(host_pages_drop);
    LOAD(surface_vram);
    LOAD(image_write_host_batch);
    __typeof__(&nvmtl_vk_write_surface_alias) alias = dlsym(lib,"nvmtl_vk_write_surface_alias");
    CHECK(!select || alias);
    if (init() || vendor() != 0x10de) return 77;
    fprintf(stderr,"GPU %s\n",device_name());
    nvk_queue q = {0};
    CHECK(!queue_create(&q));
    enum { W=3840,H=2160 };
    const size_t pitch = W*4u, bytes = pitch * H;
    uint32_t *expected = malloc(bytes), *actual = malloc(bytes);
    CHECK(expected && actual);
    const uint32_t formats[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                 VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM };
    puts("format,iteration,cold,path,wall_ns,cpu_ns,bytes,image_ok,buffer_ok");
    for (unsigned n=0;n<sizeof formats/sizeof *formats;++n) @autoreleasepool {
        IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{
            (id)kIOSurfaceWidth:@(W), (id)kIOSurfaceHeight:@(H), (id)kIOSurfaceBytesPerElement:@4,
            (id)kIOSurfaceBytesPerRow:@(pitch), (id)kIOSurfacePixelFormat:@(0x42475241u) });
        CHECK(surface && IOSurfaceGetAllocSize(surface)>=bytes);
        nvk_buffer backing = {0}, cache = {0};
        nvk_image image = {0};
        CHECK(!surface_vram(IOSurfaceGetID(surface),0,bytes,&backing));
        CHECK(backing.mem && backing.buf && backing.imported && !backing.map);
        CHECK(!image_create_buffer_alias(W,H,formats[n],4,0,0,1,&backing,0,pitch,&image));
        CHECK(image.linear==1 && image.mem==backing.mem && image.placed);
        image.is_surface = 1;
        for (unsigned i=0;i<loops;++i) {
            const uint32_t initial = image.layout;
            const int cold = !(i&1);
            if (cold && cache.buf) host_pages_drop(&cache);
            CHECK(!IOSurfaceLock(surface,0,NULL));
            uint32_t *base = IOSurfaceGetBaseAddress(surface);
            CHECK(base);
            for (size_t k=0;k<bytes/4;++k)
                expected[k] = (uint32_t)(k*0x9023bb51u ^ ((k>>7)+i*127+n*23));
            memcpy(base,expected,bytes);
            CHECK(!IOSurfaceUnlock(surface,0,NULL));
            CHECK(!IOSurfaceLock(surface,kIOSurfaceLockReadOnly,NULL));
            nvmtl_host_upload_item item = {&image,IOSurfaceGetBaseAddress(surface),pitch,IOSurfaceGetAllocSize(surface),&cache};
            CHECK(item.base==base);
            if (select && !i) {
                nvk_buffer alternate = backing;
                alternate.moff = 128;
                CHECK(alias(&q,&item,&alternate)==NVMTL_SURFACE_UPLOAD_FALLBACK);
                nvmtl_host_upload_item bad = item;
                bad.bytes = bytes-1;
                CHECK(alias(&q,&bad,&backing)==NVMTL_SURFACE_UPLOAD_FALLBACK);
                bad = item;
                bad.row_bytes += 128;
                CHECK(alias(&q,&bad,&backing)==NVMTL_SURFACE_UPLOAD_FALLBACK);
            }
            const uint64_t start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW), t=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            int status = -1;
            if (select) status = alias(&q,&item,&backing);
            else CHECK(!image_write_host_batch(&q,&item,1,&status));
            const uint64_t cpu=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-t;
            const uint64_t wall=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-start;
            CHECK(!status && image.layout==initial);
            CHECK(!IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,NULL));
            CHECK(!IOSurfaceLock(surface,0,NULL));
            memset(base,0xa7,bytes);
            CHECK(!IOSurfaceUnlock(surface,0,NULL));
            CHECK(!image_read(&q,&image,actual,pitch));
            CHECK(!memcmp(expected,actual,bytes));
            memset(actual,0,bytes);
            CHECK(!buffer_readback(&backing,0,bytes,actual));
            CHECK(!memcmp(expected,actual,bytes));
            printf("%u,%u,%d,%d,%llu,%llu,%zu,1,1\n",formats[n],i,cold,select,wall,cpu,bytes);
            fflush(stdout);
        }
        if (cache.buf) host_pages_drop(&cache);
        image_destroy(&image);
        buffer_destroy(&backing);
        CFRelease(surface);
    }
    queue_destroy(&q);
    free(expected);
    free(actual);
    fprintf(stderr,"PASS surface aliases, paired full readbacks after CPU reuse, %u frames\n",4*loops);
    return 0;
}}
