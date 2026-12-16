#include <vulkan/vulkan_core.h>
#include "../plugin/nvmtl_vk.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed at %d %s\n", __LINE__, #expr); return 1; } } while (0)
#define LOAD(name) __typeof__(&nvmtl_vk_##name) name = dlsym(lib, "nvmtl_vk_" #name); CHECK(name)

static int compare_ticks(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    if ((argc != 2 && argc != 3) || (argc == 3 && strcmp(argv[2], "alias")) || argv[1][0] != '/') return 2;
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    CHECK(lib);
    LOAD(init);
    LOAD(vendor);
    LOAD(device_name);
    LOAD(queue_create);
    LOAD(queue_destroy);
    LOAD(image_create_typed);
    LOAD(image_create_buffer_alias);
    LOAD(buffer_create);
    LOAD(buffer_destroy);
    LOAD(buffer_readback);
    LOAD(image_destroy);
    LOAD(image_read);
    LOAD(image_write_host_batch);
    LOAD(host_pages_drop);
    LOAD(host_import_align);
    if (init() || vendor() != 0x10de) return 77;
    const size_t align = host_import_align();
    CHECK(align && !(align & (align - 1)));
    printf("GPU %s align=%zu\n", device_name(), align);
    nvk_queue q = {0};
    CHECK(!queue_create(&q));
    enum { W = 3840, H = 2160, Frames = 32, Cold = 8 };
    const size_t row = W * 4u, bytes = row * H;
    uint8_t *expected = malloc(bytes), *actual = malloc(bytes);
    CHECK(expected && actual);
    const uint32_t formats[] = {
        VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32,
        VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32
    };
    for (unsigned mode = argc == 3 ? 5 : 0; mode < sizeof formats / sizeof *formats; ++mode) {
        const size_t pitch = mode == 2 ? row + 128 : row;
        const size_t offset = mode == 1 || mode == 2 || mode == 6 ? 256u : 0u;
        const size_t alloc = (offset + pitch * H + align - 1u) & ~(align - 1u);
        const uint32_t fmt = formats[mode];
        uint8_t *mem = NULL;
        CHECK(!posix_memalign((void **)&mem, align, alloc));
        uint8_t *base = mem + offset;
        nvk_buffer cache = {0};
        nvk_image img = {0};
        nvk_buffer backing = {0};
        if (mode >= 5) {
            CHECK(!buffer_create(32u << 20, 0, &backing));
            CHECK(!backing.sysmem && backing.mem);
            CHECK(!image_create_buffer_alias(W, H, fmt, 4, 0, 0, 1, &backing, 0, row, &img));
            CHECK(img.placed && img.linear == 1 && img.mem == backing.mem);
            CHECK(img.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        } else {
            CHECK(!image_create_typed(W, H, fmt, 4, 0, 1, 0, 2, 1, &img));
        }
        nvmtl_host_upload_item item = { &img, base, pitch, alloc - offset, &cache };
        uint64_t wall[Frames], cpu[Frames], cold[Cold];
        for (unsigned i = 0; i < Cold + Frames; ++i) {
            if (i < Cold && cache.buf) host_pages_drop(&cache);
            memset(mem, 0xa3, alloc);
            for (unsigned y = 0; y < H; ++y) {
                uint8_t *line = base + y * pitch;
                for (unsigned x = 0; x < row; ++x)
                    line[x] = (uint8_t)(i * 31u + y * 19u + x * 17u + (x >> 6));
                memcpy(expected + y * row, line, row);
            }
            int status = -1;
            const uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            const uint64_t s = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            CHECK(!image_write_host_batch(&q, &item, 1, &status) && status == 0);
            const uint64_t work = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - s;
            const uint64_t elapsed = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t;
            if (i < Cold) cold[i] = elapsed;
            else { wall[i - Cold] = elapsed; cpu[i - Cold] = work; }
            memset(mem, 0x7c, alloc);
            CHECK(!image_read(&q, &img, actual, row));
            CHECK(!memcmp(expected, actual, bytes));
            if (backing.buf) {
                CHECK(!buffer_readback(&backing, 0, bytes, actual));
                CHECK(!memcmp(expected, actual, bytes));
            }
        }
        qsort(cold, Cold, sizeof *cold, compare_ticks);
        qsort(wall, Frames, sizeof *wall, compare_ticks);
        qsort(cpu, Frames, sizeof *cpu, compare_ticks);
        printf("PASS mode=%u format=%u offset=%zu pitch=%zu frames=%u cold_p50=%.3f warm_p50=%.3f warm_p95=%.3f peak=%.3f cpu_p50=%.3f cpu_p95=%.3f\n",
            mode, fmt, offset, pitch, Cold + Frames, cold[(Cold - 1) / 2] / 1e6, wall[(Frames - 1) / 2] / 1e6,
            wall[(95 * Frames - 1) / 100] / 1e6, wall[Frames - 1] / 1e6,
            cpu[(Frames - 1) / 2] / 1e6, cpu[(95 * Frames - 1) / 100] / 1e6);
        if (cache.buf) host_pages_drop(&cache);
        image_destroy(&img);
        if (backing.buf) buffer_destroy(&backing);
        free(mem);
    }
    queue_destroy(&q);
    free(expected);
    free(actual);
    return 0;
}
