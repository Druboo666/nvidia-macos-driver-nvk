import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
header = (root / "plugin/nvmtl_surfin_copy.h").read_text()
source = (root / "plugin/nvmtl_vk.c").read_text()
start = source.index('#if defined(__x86_64__)\n#include <immintrin.h>')
copy_start = source.index("static void nvmtl_copy_from_surface", start)
copy_end = source.index("\n}", copy_start) + 2
original = source[start:copy_end]

fixture = r'''
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>
#include "nvmtl_surfin_copy.h"

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#define SURFIN_POISON(p, n) __asan_poison_memory_region((p), (n))
#define SURFIN_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#define SURFIN_POISON(p, n) ((void)(p), (void)(n))
#define SURFIN_UNPOISON(p, n) ((void)(p), (void)(n))
#endif
#else
#define SURFIN_POISON(p, n) ((void)(p), (void)(n))
#define SURFIN_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

typedef struct { uint8_t *mapping; size_t bytes; uint8_t *data; uint8_t *limit; } guarded_buffer;

static guarded_buffer guarded(size_t bytes)
{
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    const size_t usable = (bytes + page - 1) / page * page;
    uint8_t *mapping = mmap(NULL, usable + page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    assert(mapping != MAP_FAILED);
    assert(mprotect(mapping + usable, page, PROT_NONE) == 0);
    uint8_t *data = (uint8_t *)((uintptr_t)(mapping + usable - bytes) & ~(uintptr_t)31u);
    assert(!((uintptr_t)data & 31u));
    return (guarded_buffer){mapping, usable + page, data, mapping + usable};
}

static void release_guarded(guarded_buffer *buffer)
{
    assert(munmap(buffer->mapping, buffer->bytes) == 0);
}

static uint8_t pattern(size_t row, size_t offset)
{
    return (uint8_t)(row * 29u + offset * 37u + (offset >> 3) + 11u);
}

static void check_copy(size_t pitch, size_t tight, size_t rows)
{
    const size_t span = (rows - 1) * pitch + tight;
    const size_t bytes = tight * rows;
    guarded_buffer input = guarded(span);
    guarded_buffer output = guarded(bytes);
    memset(input.data, 0xa7, span);
    memset(output.data, 0x91, bytes);
    const size_t output_padding = (size_t)(output.limit - (output.data + bytes));
    memset(output.data + bytes, 0x91, output_padding);
    const size_t input_padding = (size_t)(input.limit - (input.data + span));
    SURFIN_POISON(input.data + span, input_padding);
    for (size_t y = 0; y < rows; ++y)
        for (size_t x = 0; x < tight; ++x)
            input.data[y * pitch + x] = pattern(y, x);
    assert(nvmtl_surfin_stream_rows(output.data, input.data, pitch, tight, rows) == 1);
    for (size_t y = 0; y < rows; ++y)
        for (size_t x = 0; x < tight; ++x)
            assert(output.data[y * tight + x] == pattern(y, x));
    for (size_t x = 0; x < output_padding; ++x) assert(output.data[bytes + x] == 0x91);
    SURFIN_UNPOISON(input.data + span, input_padding);
    release_guarded(&output);
    release_guarded(&input);
}

static void check_padded(size_t tight, size_t rows)
{
    const size_t stride = (tight + 31u) & ~(size_t)31u;
    const size_t pitch = stride + 32u;
    const size_t span = (rows - 1) * pitch + tight;
    const size_t capacity = stride * rows;
    guarded_buffer in = guarded(span), out = guarded(capacity);
    memset(in.data, 0x72, span);
    memset(out.data, 0xca, capacity);
    for (size_t y = 0; y < rows; ++y) {
        for (size_t x = 0; x < tight; ++x) in.data[pitch*y+x] = pattern(y,x);
        SURFIN_POISON(in.data + pitch*y + tight, y + 1 == rows ? stride - tight : pitch - tight);
    }
    assert(nvmtl_surfin_padded_stride(in.data,pitch,tight,rows,span,capacity)==stride);
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,tight,rows,span-1,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,tight,rows,span,capacity-1));
    assert(!nvmtl_surfin_padded_stride(in.data+1,pitch,tight,rows,span,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch-1,tight,rows,span,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,tight,1,span,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,stride,rows,span,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,tight-1,rows,span,capacity));
    assert(!nvmtl_surfin_padded_stride(in.data,pitch,tight,SIZE_MAX,span,SIZE_MAX));
    assert(!nvmtl_surfin_padded_stride((void *)(uintptr_t)(UINTPTR_MAX-31u),pitch,tight,rows,span,capacity));
    assert(!nvmtl_surfin_stream_padded(out.data+1,capacity,in.data,span,pitch,tight,rows,stride));
    assert(!nvmtl_surfin_stream_padded(out.data,capacity-1,in.data,span,pitch,tight,rows,stride));
    assert(!nvmtl_surfin_stream_padded(out.data,capacity,in.data,span,pitch,tight,rows,stride+32u));
    assert(!nvmtl_surfin_stream_padded(out.data,capacity,in.data,span-1,pitch,tight,rows,stride));
    for (size_t i=0;i<capacity;i++) assert(out.data[i]==0xca);
    assert(nvmtl_surfin_stream_padded(out.data,capacity,in.data,span,pitch,tight,rows,stride));
    for (size_t y=0;y<rows;y++) {
        assert(!memcmp(out.data+stride*y,in.data+pitch*y,tight));
        for(size_t x=tight;x<stride;++x) assert(out.data[stride*y+x]==0);
    }
    SURFIN_UNPOISON(in.data, (size_t)(in.limit - in.data));
    release_guarded(&in);
    release_guarded(&out);
}

static void check_rejected(void *dst, const void *src, size_t pitch, size_t tight, size_t rows)
{
    assert(nvmtl_surfin_stream_rows(dst, src, pitch, tight, rows) == 0);
}

static void nvmtl_copy_from_surface(void *dst, const void *src, size_t bytes);

static uint64_t thread_ns(void)
{
    struct timespec value;
    assert(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) == 0);
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}

static void check_performance(void)
{
    const size_t tight = 3840u * 4u;
    const size_t rows = 2160u;
    const size_t bytes = tight * rows;
    void *source = NULL, *destination = NULL;
    assert(posix_memalign(&source, 64, bytes) == 0);
    assert(posix_memalign(&destination, 64, bytes) == 0);
    for (size_t x = 0; x < bytes; ++x) ((uint8_t *)source)[x] = (uint8_t)(x * 17u + (x >> 9) + 3u);

    double legacy_ms[7], avx_ms[7], memcpy_ms[7];
    for (unsigned round = 0; round < 7; ++round) {
        const uint64_t a = thread_ns();
        nvmtl_copy_from_surface(destination, source, bytes);
        const uint64_t b = thread_ns();
        assert(memcmp(source, destination, bytes) == 0);
        const uint64_t c = thread_ns();
        assert(nvmtl_surfin_stream_rows(destination, source, tight, tight, rows) == 1);
        const uint64_t d = thread_ns();
        assert(memcmp(source, destination, bytes) == 0);
        const uint64_t e = thread_ns();
        memcpy(destination, source, bytes);
        const uint64_t f = thread_ns();
        assert(memcmp(source, destination, bytes) == 0);
        legacy_ms[round] = (double)(b - a) / 1000000.0;
        avx_ms[round] = (double)(d - c) / 1000000.0;
        memcpy_ms[round] = (double)(f - e) / 1000000.0;
    }
    for (unsigned i = 0; i < 7; ++i)
        for (unsigned j = i + 1; j < 7; ++j) {
            if (legacy_ms[j] < legacy_ms[i]) { double x = legacy_ms[i]; legacy_ms[i] = legacy_ms[j]; legacy_ms[j] = x; }
            if (avx_ms[j] < avx_ms[i]) { double x = avx_ms[i]; avx_ms[i] = avx_ms[j]; avx_ms[j] = x; }
            if (memcpy_ms[j] < memcpy_ms[i]) { double x = memcpy_ms[i]; memcpy_ms[i] = memcpy_ms[j]; memcpy_ms[j] = x; }
        }
    printf("benchmark: frame=3840x2160x4 median_ms legacy_sse41=%.3f candidate_avx2=%.3f memcpy=%.3f legacy_to_candidate=%.3f\n",
           legacy_ms[3], avx_ms[3], memcpy_ms[3], legacy_ms[3] / avx_ms[3]);
    free(destination);
    free(source);
}

int main(int argc, char **argv)
{
    (void)argv;
    const size_t large = 256u * 1024u;
    check_copy(4128, 4096, 65);
    check_copy(262181, 262181, 1);
    check_padded(1810u*4u,875);
    for (size_t tail=4;tail<32;tail+=4) check_padded(4096u+tail,65);
    puts("PASS: single image padded staging reads only visible bytes and zeroes each tail");

    guarded_buffer input = guarded(large);
    guarded_buffer output = guarded(large);
    memset(input.data, 0x4d, large);
    memset(output.data, 0x91, large);
    check_rejected(output.data, input.data, 4096, 4096, 63);
    check_rejected(output.data + 1, input.data, 4096, 4096, 64);
    check_rejected(output.data, input.data + 1, 4096, 4096, 64);
    check_rejected(output.data, input.data, 4097, 4096, 64);
    check_rejected(output.data, input.data, 4128, 4097, 64);
    check_rejected(output.data, input.data, 31, 32, 64);
    check_rejected(output.data, input.data, 4096, 4097, 64);
    check_rejected(output.data, input.data, SIZE_MAX / 2 + 1, 1, 3);
    check_rejected((void *)(uintptr_t)(UINTPTR_MAX - 31u), input.data, large, large, 1);
    check_rejected(output.data, (const void *)(uintptr_t)(UINTPTR_MAX - 31u), large, large, 1);
    assert(nvmtl_surfin_stream_rows(NULL, input.data, large, large, 1) == 0);
    assert(nvmtl_surfin_stream_rows(output.data, NULL, large, large, 1) == 0);
    for (size_t i = 0; i < large; ++i) assert(output.data[i] == 0x91);
    release_guarded(&output);
    release_guarded(&input);
    puts("PASS: padded rows, row tails, guarded source and destination, alignments, thresholds and overflows");
    if (argc > 1) check_performance();
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="nvmtl-surfin-copy-") as directory:
    folder = pathlib.Path(directory)
    (folder / "nvmtl_surfin_copy.h").write_text(header)
    test = folder / "test.c"
    test.write_text(fixture + "\n" + original + "\n")
    for name, flags in (("asan", ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]),
                        ("optimized", ["-O2"])):
        executable = folder / name
        subprocess.run(["xcrun", "clang", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        *flags, "-I", str(folder), str(test), "-o", str(executable)], check=True)
        subprocess.run([str(executable), "benchmark"] if name == "optimized" else [str(executable)], check=True)
