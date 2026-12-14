#include <vulkan/vulkan_core.h>
#include "../plugin/nvmtl_vk.h"

#include <dlfcn.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { Width = 1280, Height = 720, Frames = 20, Batch = 4, InputCount = 2 };
enum { ResetFrame = 0x5a10, InvalidFrame = 0x5a20 };

static int fail(int line) {
    fprintf(stderr, "snapshot GPU check failed at line %d\n", line);
    return -1;
}

typedef int (*snapshot_batch_fn)(nvk_queue *, const nvmtl_host_upload_item *, unsigned);
typedef int (*host_batch_fn)(nvk_queue *, const nvmtl_host_upload_item *, unsigned, int *);

typedef struct {
    __typeof__(&nvmtl_vk_init) init;
    __typeof__(&nvmtl_vk_vendor) vendor;
    __typeof__(&nvmtl_vk_device_name) device_name;
    __typeof__(&nvmtl_vk_queue_create) queue_create;
    __typeof__(&nvmtl_vk_queue_destroy) queue_destroy;
    __typeof__(&nvmtl_vk_image_create_typed) image_create;
    __typeof__(&nvmtl_vk_image_destroy) image_destroy;
    __typeof__(&nvmtl_vk_buffer_create) buffer_create;
    __typeof__(&nvmtl_vk_buffer_destroy) buffer_destroy;
    __typeof__(&nvmtl_vk_buffer_readback) buffer_readback;
    __typeof__(&nvmtl_vk_cmd_begin) cmd_begin;
    __typeof__(&nvmtl_vk_cmd_abandon) cmd_abandon;
    __typeof__(&nvmtl_vk_cmd_copy_image_to_buffer_layer) copy_image_to_buffer;
    __typeof__(&nvmtl_vk_submit_begin_at) submit_begin;
    __typeof__(&nvmtl_vk_submit_finish) submit_finish;
    __typeof__(&nvmtl_vk_inflight_new) inflight_new;
    __typeof__(&nvmtl_vk_inflight_free) inflight_free;
    host_batch_fn host_batch;
    snapshot_batch_fn snapshot_batch;
} backend_api;

typedef struct {
    nvk_cmdbuf command;
    nvmtl_inflight *flight;
    int submitted;
} pending_consumer;

typedef struct {
    nvk_image images[Batch][InputCount];
    nvk_buffer outputs[Batch][InputCount];
    void *sources[InputCount];
    uint8_t *readbacks[InputCount];
    size_t strides[InputCount];
    size_t source_sizes[InputCount];
    size_t image_sizes[InputCount];
    uint32_t formats[InputCount];
    pending_consumer consumers[Batch];
} phase_state;

typedef struct {
    double wall_ms[Frames];
    double cpu_ms[Frames];
    double wall_total_ms;
    double cpu_total_ms;
    unsigned calls;
} phase_stats;

static double now_ms(void) {
    static mach_timebase_info_data_t timebase;
    if (!timebase.denom) mach_timebase_info(&timebase);
    return (double)mach_absolute_time() * (double)timebase.numer /
           (double)timebase.denom / 1000000.0;
}

static double process_cpu_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts)) return -1.0;
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static size_t align_up(size_t value, size_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

static int load_symbol(void *library, const char *name, void *out, size_t size) {
    void *symbol = dlsym(library, name);
    if (!symbol) {
        fprintf(stderr, "missing candidate backend symbol %s: %s\n", name, dlerror());
        return fail(__LINE__);
    }
    if (size != sizeof symbol) return fail(__LINE__);
    memcpy(out, &symbol, size);
    return 0;
}

#define LOAD(api, field, symbol) \
    do { if (load_symbol(library, symbol, &api.field, sizeof api.field)) return 2; } while (0)

static uint8_t pixel(uint32_t x, uint32_t y, uint32_t frame, uint32_t target, uint32_t lane) {
    return (uint8_t)(x * (13u + lane * 2u) + y * (19u + target * 3u) +
                     frame * (29u + lane * 7u) + target * 61u + lane * 43u);
}

static void fill_source(uint8_t *base, size_t stride, size_t allocation,
                        uint32_t frame, uint32_t target) {
    memset(base, 0xa7, allocation);
    for (uint32_t y = 0; y < Height; y++) {
        uint8_t *row = base + (size_t)y * stride;
        for (uint32_t x = 0; x < Width; x++)
            for (uint32_t lane = 0; lane < 4; lane++)
                row[(size_t)x * 4 + lane] = pixel(x, y, frame, target, lane);
    }
}

static unsigned verify_pixels(const uint8_t *base, size_t stride,
                              uint32_t frame, uint32_t target) {
    unsigned errors = 0;
    for (uint32_t y = 0; y < Height; y++) {
        const uint8_t *row = base + (size_t)y * stride;
        for (uint32_t x = 0; x < Width; x++)
            for (uint32_t lane = 0; lane < 4; lane++)
                errors += row[(size_t)x * 4 + lane] != pixel(x, y, frame, target, lane);
    }
    return errors;
}

static int init_phase(backend_api *api, phase_state *state,
                      uint32_t bgra_format, uint32_t rgba_format) {
    memset(state, 0, sizeof *state);
    state->formats[0] = bgra_format;
    state->formats[1] = rgba_format;
    const size_t tight = (size_t)Width * 4;
    for (uint32_t target = 0; target < InputCount; target++) {
        state->strides[target] = tight + 64;
        state->source_sizes[target] = align_up(state->strides[target] * Height, 4096);
        state->image_sizes[target] = tight * Height;
        if (posix_memalign(&state->sources[target], 4096, state->source_sizes[target])) return fail(__LINE__);
        memset(state->sources[target], 0, state->source_sizes[target]);
        state->readbacks[target] = malloc(state->image_sizes[target]);
        if (!state->readbacks[target]) return fail(__LINE__);
        for (uint32_t slot = 0; slot < Batch; slot++) {
            nvk_image *image = &state->images[slot][target];
            if (api->image_create(Width, Height, state->formats[target], 4, 0, 1, 0, 2, 1, image)) return fail(__LINE__);
            if (!image->img || image->w != Width || image->h != Height || image->fmt != state->formats[target] ||
                image->bpp != 4 || image->mips != 1 || image->layers != 1 || image->samples > 1 ||
                (image->placed && (!image->pool || !image->poollen)) || image->sparse || image->linear || image->bw > 1 || image->bh > 1 ||
                image->layout != VK_IMAGE_LAYOUT_UNDEFINED ||
                !(image->usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return fail(__LINE__);
            if (api->buffer_create(state->image_sizes[target], 0,
                                   &state->outputs[slot][target])) return fail(__LINE__);
            if (!state->outputs[slot][target].buf ||
                state->outputs[slot][target].size < state->image_sizes[target]) return fail(__LINE__);
        }
    }
    return 0;
}

static void destroy_phase(backend_api *api, phase_state *state) {
    for (uint32_t slot = 0; slot < Batch; slot++) {
        for (uint32_t target = 0; target < InputCount; target++) {
            if (state->outputs[slot][target].buf)
                api->buffer_destroy(&state->outputs[slot][target]);
            if (state->images[slot][target].img)
                api->image_destroy(&state->images[slot][target]);
        }
    }
    for (uint32_t target = 0; target < InputCount; target++) {
        free(state->readbacks[target]);
        free(state->sources[target]);
    }
}

static int write_host(backend_api *api, nvk_queue *queue, nvk_image *images,
                      void *const sources[InputCount], const size_t strides[InputCount],
                      const size_t sizes[InputCount],
                      uint32_t frame, int single) {
    nvmtl_host_upload_item items[InputCount];
    int per_rc[InputCount] = {-1, -1};
    const unsigned count = single ? 1u : InputCount;
    for (uint32_t target = 0; target < count; target++) {
        images[target].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        fill_source(sources[target], strides[target], sizes[target], frame, target);
        items[target] = (nvmtl_host_upload_item){
            .img = &images[target], .base = sources[target],
            .row_bytes = strides[target], .bytes = sizes[target], .cache = NULL
        };
    }
    if (api->host_batch(queue, items, count, per_rc)) return fail(__LINE__);
    for (uint32_t target = 0; target < count; target++)
        if (per_rc[target] != 0 || images[target].layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            return fail(__LINE__);
    return 0;
}

static int record_consumer(backend_api *api, nvk_queue *queue,
                           nvk_image *images, nvk_buffer outputs[InputCount],
                           pending_consumer *consumer) {
    consumer->flight = api->inflight_new();
    if (!consumer->flight || api->cmd_begin(queue, &consumer->command)) return fail(__LINE__);
    for (uint32_t target = 0; target < InputCount; target++) {
        if (api->copy_image_to_buffer(&consumer->command, &images[target],
                                      0, 0, Width, Height, &outputs[target], 0,
                                      Width * 4, 0)) {
            api->cmd_abandon(&consumer->command);
            return fail(__LINE__);
        }
    }
    const int rc = api->submit_begin(&consumer->command, consumer->flight,
                                     "WindowServer snapshot batch test consumer");
    consumer->submitted = rc == 0;
    return rc;
}

static int finish_consumers(backend_api *api, pending_consumer *consumers,
                            size_t count) {
    int result = 0;
    for (size_t slot = 0; slot < count; slot++) {
        if (!consumers[slot].flight) continue;
        if (consumers[slot].submitted && api->submit_finish(consumers[slot].flight)) result = -1;
        api->inflight_free(consumers[slot].flight);
        consumers[slot].flight = NULL;
        consumers[slot].submitted = 0;
    }
    return result;
}

static int verify_consumer(backend_api *api, phase_state *state, uint32_t slot,
                           uint32_t frame) {
    for (uint32_t target = 0; target < InputCount; target++) {
        if (api->buffer_readback(&state->outputs[slot][target], 0,
                                 state->image_sizes[target], state->readbacks[target])) return fail(__LINE__);
        const unsigned errors = verify_pixels(state->readbacks[target],
                                              (size_t)Width * 4, frame, target);
        if (errors) {
            fprintf(stderr, "frame %u target %u has %u incorrect BGRA/RGBA pixels\n",
                    frame, target, errors);
            return fail(__LINE__);
        }
    }
    return 0;
}

static int prime_slot(backend_api *api, nvk_queue *queue, phase_state *state,
                      uint32_t slot, uint32_t frame) {
    if (write_host(api, queue, state->images[slot], state->sources,
                   state->strides, state->source_sizes, frame, 0)) return fail(__LINE__);
    for (uint32_t target = 0; target < InputCount; target++)
        if (state->images[slot][target].layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            return fail(__LINE__);
    return 0;
}

static int submit_snapshot(backend_api *api, nvk_queue *queue,
                           phase_state *state, uint32_t slot, uint32_t frame,
                           int snapshot, double *wall_ms, double *cpu_ms) {
    nvmtl_host_upload_item items[InputCount];
    for (uint32_t target = 0; target < InputCount; target++) {
        fill_source(state->sources[target], state->strides[target],
                    state->source_sizes[target], frame, target);
        items[target] = (nvmtl_host_upload_item){
            .img = &state->images[slot][target], .base = state->sources[target],
            .row_bytes = state->strides[target], .bytes = state->source_sizes[target],
            .cache = NULL
        };
        if (items[target].img->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return fail(__LINE__);
    }
    const double wall_before = now_ms();
    const double cpu_before = process_cpu_ms();
    int rc;
    if (snapshot) {
        rc = api->snapshot_batch(queue, items, InputCount);
    } else {
        int per_rc[InputCount] = {-1, -1};
        rc = api->host_batch(queue, items, InputCount, per_rc);
        if (!rc && (per_rc[0] || per_rc[1])) rc = -1;
    }
    *wall_ms = now_ms() - wall_before;
    const double cpu_after = process_cpu_ms();
    *cpu_ms = cpu_before >= 0 && cpu_after >= cpu_before ? cpu_after - cpu_before : -1;
    if (rc) {
        fprintf(stderr, "%s frame %u returned %d\n",
                snapshot ? "snapshot" : "host batch", frame, rc);
        return fail(__LINE__);
    }
    for (uint32_t target = 0; target < InputCount; target++)
        memset(state->sources[target], 0x3c, state->source_sizes[target]);
    return 0;
}

static int run_valid_phase(backend_api *api, nvk_queue *queue, int snapshot,
                           uint32_t bgra_format, uint32_t rgba_format,
                           phase_stats *stats) {
    phase_state state;
    memset(stats, 0, sizeof *stats);
    if (init_phase(api, &state, bgra_format, rgba_format)) {
        destroy_phase(api, &state);
        return fail(__LINE__);
    }
    const double wall_before = now_ms();
    const double cpu_before = process_cpu_ms();
    int result = 0;
    for (uint32_t slot = 0; slot < Batch; slot++)
        if (prime_slot(api, queue, &state, slot, ResetFrame + slot)) { result = -1; goto done; }
    for (uint32_t frame = 0; frame < Frames; frame++) {
        const uint32_t slot = frame % Batch;
        if (frame >= Batch && prime_slot(api, queue, &state, slot, ResetFrame + frame)) {
            result = -1;
            goto done;
        }
        if (submit_snapshot(api, queue, &state, slot, frame + 1, snapshot,
                            &stats->wall_ms[frame], &stats->cpu_ms[frame])) {
            result = -1;
            goto done;
        }
        stats->calls++;
        nvk_buffer outputs[InputCount] = {
            state.outputs[slot][0], state.outputs[slot][1]
        };
        if (record_consumer(api, queue, state.images[slot], outputs,
                            &state.consumers[slot])) {
            result = -1;
            goto done;
        }
        if ((frame + 1) % Batch == 0) {
            if (finish_consumers(api, state.consumers, Batch)) { result = -1; goto done; }
            const uint32_t first = frame + 1 - Batch;
            for (uint32_t i = 0; i < Batch; i++)
                if (verify_consumer(api, &state, i, first + i + 1)) { result = -1; goto done; }
        }
    }
    stats->wall_total_ms = now_ms() - wall_before;
    {
        const double cpu_after = process_cpu_ms();
        stats->cpu_total_ms = cpu_before >= 0 && cpu_after >= cpu_before ? cpu_after - cpu_before : -1;
    }
    if (!result) {
        printf("%s %s/%s verified %u frames x 2 targets at %ux%u\n",
               snapshot ? "snapshot" : "host batch",
               bgra_format == VK_FORMAT_B8G8R8A8_SRGB ? "BGRA8_SRGB" : "BGRA8_UNORM",
               rgba_format == VK_FORMAT_R8G8B8A8_SRGB ? "RGBA8_SRGB" : "RGBA8_UNORM",
               stats->calls, Width, Height);
    }
done:
    finish_consumers(api, state.consumers, Batch);
    destroy_phase(api, &state);
    return result;
}

static int run_rejection_tests(backend_api *api, nvk_queue *queue) {
    phase_state state;
    pending_consumer consumer = {0};
    if (init_phase(api, &state, VK_FORMAT_B8G8R8A8_UNORM,
                   VK_FORMAT_R8G8B8A8_UNORM)) {
        destroy_phase(api, &state);
        return fail(__LINE__);
    }
    int result = -1;
    nvk_image *images = state.images[0];
    if (write_host(api, queue, images, state.sources, state.strides,
                   state.source_sizes, ResetFrame, 0)) goto done;
    nvmtl_host_upload_item duplicate[InputCount];
    for (uint32_t target = 0; target < InputCount; target++) {
        fill_source(state.sources[target], state.strides[target],
                    state.source_sizes[target], InvalidFrame + target, target);
        duplicate[target] = (nvmtl_host_upload_item){
            .img = &images[0], .base = state.sources[target],
            .row_bytes = state.strides[target], .bytes = state.source_sizes[target],
            .cache = NULL
        };
    }
    const int duplicate_rc = api->snapshot_batch(queue, duplicate, InputCount);
    if (duplicate_rc != NVMTL_SURFACE_UPLOAD_FALLBACK) {
        fprintf(stderr, "duplicate image target returned %d, expected fallback\n", duplicate_rc);
        goto done;
    }
    nvk_buffer outputs[InputCount] = { state.outputs[0][0], state.outputs[0][1] };
    if (record_consumer(api, queue, images, outputs, &consumer) ||
        finish_consumers(api, &consumer, 1)) goto done;
    if (verify_consumer(api, &state, 0, ResetFrame)) goto done;
    if (write_host(api, queue, images, state.sources, state.strides,
                   state.source_sizes, ResetFrame + 1, 0)) goto done;
    fill_source(state.sources[0], state.strides[0], state.source_sizes[0], InvalidFrame, 0);
    const size_t tight = (size_t)Width * 4;
    const size_t required = (size_t)(Height - 1) * state.strides[0] + tight;
    nvmtl_host_upload_item outside = {
        .img = &images[0], .base = state.sources[0],
        .row_bytes = state.strides[0], .bytes = required - 1, .cache = NULL
    };
    const int span_rc = api->snapshot_batch(queue, &outside, 1);
    if (span_rc != NVMTL_SURFACE_UPLOAD_FALLBACK) {
        fprintf(stderr, "out-of-span input returned %d, expected fallback\n", span_rc);
        goto done;
    }
    memset(state.sources[0], 0x3c, state.source_sizes[0]);
    consumer = (pending_consumer){0};
    outputs[0] = state.outputs[0][0]; outputs[1] = state.outputs[0][1];
    if (record_consumer(api, queue, images, outputs, &consumer) ||
        finish_consumers(api, &consumer, 1)) goto done;
    if (verify_consumer(api, &state, 0, ResetFrame + 1)) goto done;
    puts("PASS: duplicate target and out-of-span inputs fell back without changing either image");
    result = 0;
done:
    if (consumer.flight) finish_consumers(api, &consumer, 1);
    destroy_phase(api, &state);
    return result;
}

static int compare_double(const void *left, const void *right) {
    const double a = *(const double *)left, b = *(const double *)right;
    return (a > b) - (a < b);
}

static void report_stats(const char *label, const phase_stats *stats) {
    double wall[Frames], cpu[Frames];
    memcpy(wall, stats->wall_ms, sizeof wall);
    memcpy(cpu, stats->cpu_ms, sizeof cpu);
    qsort(wall, Frames, sizeof wall[0], compare_double);
    qsort(cpu, Frames, sizeof cpu[0], compare_double);
    const size_t p50 = (Frames - 1) / 2;
    const size_t p95 = (Frames * 95 + 99) / 100 - 1;
    printf("%s API wall ms: n=%u p50=%.3f p95=%.3f max=%.3f\n",
           label, stats->calls, wall[p50], wall[p95], wall[Frames - 1]);
    printf("%s API process CPU ms: p50=%.3f p95=%.3f max=%.3f phase_cpu_ms=%.3f\n",
           label, cpu[p50], cpu[p95], cpu[Frames - 1], stats->cpu_total_ms);
    printf("%s phase wall ms: %.3f\n", label, stats->wall_total_ms);
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] != '/') {
        fprintf(stderr, "usage: %s /absolute/path/to/candidate/NVMTLDriver\n", argv[0]);
        return 2;
    }
    void *library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        fprintf(stderr, "candidate plugin load failed: %s\n", dlerror());
        return 2;
    }
    backend_api api = {0};
    LOAD(api, init, "nvmtl_vk_init");
    LOAD(api, vendor, "nvmtl_vk_vendor");
    LOAD(api, device_name, "nvmtl_vk_device_name");
    LOAD(api, queue_create, "nvmtl_vk_queue_create");
    LOAD(api, queue_destroy, "nvmtl_vk_queue_destroy");
    LOAD(api, image_create, "nvmtl_vk_image_create_typed");
    LOAD(api, image_destroy, "nvmtl_vk_image_destroy");
    LOAD(api, buffer_create, "nvmtl_vk_buffer_create");
    LOAD(api, buffer_destroy, "nvmtl_vk_buffer_destroy");
    LOAD(api, buffer_readback, "nvmtl_vk_buffer_readback");
    LOAD(api, cmd_begin, "nvmtl_vk_cmd_begin");
    LOAD(api, cmd_abandon, "nvmtl_vk_cmd_abandon");
    LOAD(api, copy_image_to_buffer, "nvmtl_vk_cmd_copy_image_to_buffer_layer");
    LOAD(api, submit_begin, "nvmtl_vk_submit_begin_at");
    LOAD(api, submit_finish, "nvmtl_vk_submit_finish");
    LOAD(api, inflight_new, "nvmtl_vk_inflight_new");
    LOAD(api, inflight_free, "nvmtl_vk_inflight_free");
    LOAD(api, host_batch, "nvmtl_vk_image_write_host_batch");
    LOAD(api, snapshot_batch, "nvmtl_vk_ws_snapshot_batch");
    if (api.init()) return 77;
    printf("candidate GPU: %s, vendor 0x%04x\n", api.device_name(), api.vendor());
    if (api.vendor() != 0x10de) return 77;
    nvk_queue queue = {0};
    if (api.queue_create(&queue)) return 2;
    phase_stats stats[4] = {0};
    const uint32_t bgra[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB };
    const uint32_t rgba[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB };
    int result = 0;
    for (uint32_t format = 0; format < 2 && !result; format++) {
        const int first_snapshot = (format & 1u) != 0;
        for (uint32_t order = 0; order < 2 && !result; order++) {
            const int snapshot = first_snapshot ? order == 0 : order == 1;
            const unsigned index = format * 2 + order;
            result = run_valid_phase(&api, &queue, snapshot, bgra[format],
                                     rgba[format], &stats[index]);
            if (!result) report_stats(snapshot ? "snapshot" : "host batch", &stats[index]);
        }
    }
    if (!result) result = run_rejection_tests(&api, &queue);
    api.queue_destroy(&queue);
    return result;
}
