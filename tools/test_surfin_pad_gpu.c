#include <vulkan/vulkan_core.h>
#include "../plugin/nvmtl_vk.h"
#include "../plugin/nvmtl_surfin_copy.h"
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef int (*Batch)(nvk_queue *, const nvmtl_host_upload_item *, unsigned, int *);

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "check failed line %u: %s\n", __LINE__, #x); return 1; } } while (0)
#define ENTRY(name) __typeof__(&nvmtl_vk_##name) name = dlsym(lib, "nvmtl_vk_" #name); CHECK(name)

static int compare(const void *a, const void *b)
{
    const double first = *(const double *)a, second = *(const double *)b;
    return (first > second) - (first < second);
}

int main(int argc, char **argv)
{
    if ((argc != 2 && argc != 3) || argv[1][0] != '/' || (argc == 3 && strcmp(argv[2],"snapshot"))) return 2;
    const int snapshot = argc == 3;
    const char *padded = getenv("NVMTL_SURFIN_PAD_ROWS");
    CHECK(padded && (!strcmp(padded,"0") || !strcmp(padded,"1")));
    const char mode = padded[0];
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr,"%s\n",dlerror()); return 2; }
    ENTRY(init);
    ENTRY(vendor);
    ENTRY(device_name);
    ENTRY(queue_create);
    ENTRY(queue_destroy);
    ENTRY(image_create_typed);
    ENTRY(image_destroy);
    ENTRY(image_read);
    ENTRY(ws_snapshot_batch);
    Batch batch = dlsym(lib,"nvmtl_vk_image_write_host_batch");
    CHECK(batch);
    if (init() || vendor() != 0x10de) return 77;
    const char *active = getenv("NVMTL_SURFIN_PAD_ROWS");
    CHECK(active && active[0] == mode && !active[1]);
    printf("GPU %s pad=%s\n", device_name(), active);
    const uint32_t formats[] = {VK_FORMAT_B8G8R8A8_UNORM,VK_FORMAT_R8G8B8A8_UNORM,
                                VK_FORMAT_B8G8R8A8_SRGB,VK_FORMAT_R8G8B8A8_SRGB};
    const uint32_t widths[] = {1810,1809,1815,1920};
    printf("path=%s\n", snapshot ? "snapshot" : "synchronous");
    nvk_queue queue = {0};
    CHECK(queue_create(&queue) == 0);
    enum { Frames = 20, Height = 875 };
    for (unsigned j=0; j<4; ++j) {
        const uint32_t width = widths[j];
        const size_t tight = 4 * width, pitch = (tight+63u) & ~(size_t)63u;
        const size_t span = (Height - 1)*pitch + tight;
        uint8_t *src = NULL, *ref = malloc(tight*Height), *dst = malloc(tight*Height);
        CHECK(ref && dst && !posix_memalign((void **)&src, 4096, span));
        const size_t stride = nvmtl_surfin_padded_stride(src,pitch,tight,Height,span,8u << 20);
        CHECK(stride == (j == 3 ? 0u : ((tight + 31u) & ~(size_t)31u)));
        nvk_image image = {0};
        CHECK(!image_create_typed(width, Height, formats[j], 4, 0, 1, 0, 2, 1, &image));
        CHECK(image.img && image.w == width && image.h == Height && image.bpp == 4);
        const nvmtl_host_upload_item item = { &image, src, pitch, span, NULL };
        double wall[Frames], cpu[Frames];
        for (unsigned frame=0; frame<Frames+2; ++frame) {
            memset(src,0x5d,span);
            for (unsigned y=0; y<Height; ++y) {
                for (unsigned x=0; x<tight; ++x)
                    src[y*pitch+x]=(uint8_t)(frame*19u+y*37u+x*11u+(x>>6));
                memcpy(ref+y*tight,src+y*pitch,tight);
            }
            image.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            int rc=-1;
            const uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            const uint64_t c = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            if (snapshot) {
                const int status = ws_snapshot_batch(&queue,&item,1);
                CHECK(status == NVMTL_SURFACE_UPLOAD_QUEUED);
                rc=0;
            } else CHECK(!batch(&queue,&item,1,&rc));
            const uint64_t thread = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-c;
            const uint64_t elapsed = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-start;
            if (frame >= 2) { cpu[frame-2] = thread*1e-3; wall[frame-2] = elapsed*1e-3; }
            CHECK(!rc && image.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            memset(src,0x38,span);
            memset(dst,0xee,tight*Height);
            CHECK(!image_read(&queue,&image,dst,tight));
            CHECK(!memcmp(ref,dst,tight*Height));
        }
        qsort(cpu,Frames,sizeof(double),compare);
        qsort(wall,Frames,sizeof(double),compare);
        printf("PASS %ux%u fmt=%u pitch=%zu stride=%zu checked=%d cpu_p50_us=%.2f cpu_p95_us=%.2f wall_p50_us=%.2f wall_p95_us=%.2f\n",
               width, Height, formats[j], pitch, stride, Frames+2, cpu[Frames/2], cpu[Frames-2], wall[Frames/2], wall[Frames-2]);
        image_destroy(&image);
        free(dst);
        free(ref);
        free(src);
    }
    queue_destroy(&queue);
    return 0;
}
