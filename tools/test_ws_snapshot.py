from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
objects = (root / "plugin/NVMTLObjects.m").read_text()
backend = (root / "plugin/nvmtl_vk.c").read_text()

def body(source, name):
    start = source.index(name)
    return source[start:source.index("\n}", start) + 2]

fixture = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
typedef struct { float coords[6]; } VkViewport;
typedef struct { int dims[4]; } VkRect2D;
#include "nvmtl_vk.h"
enum {
    VK_FORMAT_B8G8R8A8_UNORM = 44, VK_FORMAT_B8G8R8A8_SRGB = 50,
    VK_FORMAT_R8G8B8A8_UNORM = 37, VK_FORMAT_R8G8B8A8_SRGB = 43,
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL = 5, VK_IMAGE_USAGE_TRANSFER_DST_BIT = 2,
    MTLTextureUsageShaderRead = 1
};
@interface NVMTLTexture : NSObject {
@public
    unsigned *_surf;
    BOOL _vramOn;
    nvk_image _surfaceLinear;
    NSUInteger _plane, _usage;
}
@end
@implementation NVMTLTexture
@end
static unsigned IOSurfaceGetPlaneCount(unsigned *s) { return *s; }
static BOOL g_process_is_windowserver;
static int stage = 1, ordered = 1, barriers, calls, rc;
static int nvmtl_surfin_stage_batch_on(void) { return stage; }
static int nvmtl_surfin_ordered_on(void) { return ordered; }
void nvmtl_vk_image_upload_barrier(nvk_image *img) { assert(img->img); ++barriers; }
int nvmtl_vk_image_write_host_planes_async(nvk_queue *q, nvk_image *const images[2],
                                           const void *const bases[2], const size_t pitches[2],
                                           const size_t spans[2], uint32_t count) {
    ++calls;
    assert(q && count && count <= 2 && barriers == count);
    for (int i = 0; i < count; ++i)
        assert(images[i] && bases[i] && pitches[i] == 32 && spans[i] == 48);
    return rc;
}
'''
production = "\n".join([
    body(objects, "static BOOL nvmtl_ws_snapshot_enabled(void) {"),
    body(objects, "static BOOL nvmtl_ws_snapshot_candidate("),
    body(backend, "static int nvmtl_surfin_item_stageable("),
    body(backend, "int nvmtl_vk_ws_snapshot_batch(")
])
checks = r'''
static void reject(nvk_queue *q, nvmtl_host_upload_item *it, unsigned count) {
    calls = barriers = 0;
    assert(nvmtl_vk_ws_snapshot_batch(q, it, count) == NVMTL_SURFACE_UPLOAD_FALLBACK);
    assert(!calls && !barriers);
}
int main(int argc, char **argv) { @autoreleasepool {
    assert(!nvmtl_ws_snapshot_enabled());
    g_process_is_windowserver = YES;
    assert(nvmtl_ws_snapshot_enabled() == atoi(argv[1]));
    unsigned planes = 0;
    NVMTLTexture *r = [NVMTLTexture new];
    r->_surf = &planes; r->_usage = MTLTextureUsageShaderRead;
    assert(nvmtl_ws_snapshot_candidate(r));
    planes=2; assert(!nvmtl_ws_snapshot_candidate(r)); planes=0;
    r->_vramOn=YES; assert(!nvmtl_ws_snapshot_candidate(r)); r->_vramOn=NO;
    r->_usage=3; assert(!nvmtl_ws_snapshot_candidate(r)); r->_usage=1;
    r->_plane=1; assert(!nvmtl_ws_snapshot_candidate(r)); r->_plane=0;
    r->_surfaceLinear.img=&planes; assert(!nvmtl_ws_snapshot_candidate(r));
    nvk_queue q={0};
    unsigned char src[2][48]={0};
    nvk_image a={.img=src[0],.fmt=44,.layout=5,.usage=2,.w=4,.h=2,.bpp=4,.samples=1},
              b=a;
    b.img=src[1];
    nvmtl_host_upload_item it[2]={{&a,src[0],32,48,NULL},{&b,src[1],32,48,NULL}};
    reject(NULL,it,1); reject(&q,NULL,1); reject(&q,it,0); reject(&q,it,3);
    stage=0; reject(&q,it,2); stage=1; ordered=0; reject(&q,it,2); ordered=1;
    b.img=a.img; reject(&q,it,2); b.img=src[1];
    nvk_image saved=b;
#define REJECT_FIELD(k,v) do { b.k=v; reject(&q,it,2); b=saved; } while(0)
    REJECT_FIELD(placed,1); REJECT_FIELD(sparse,&q); REJECT_FIELD(linear,1);
    REJECT_FIELD(mips,2); REJECT_FIELD(layers,2); REJECT_FIELD(samples,2);
    REJECT_FIELD(fmt,99); REJECT_FIELD(usage,0); REJECT_FIELD(layout,1);
    REJECT_FIELD(bpp,2); REJECT_FIELD(bw,4); REJECT_FIELD(w,0);
    it[1].bytes=47; reject(&q,it,2); it[1].bytes=48;
    it[1].row_bytes=SIZE_MAX; reject(&q,it,2); it[1].row_bytes=32;
    nvk_buffer cached={.buf=&q}; it[1].cache=&cached; reject(&q,it,2); it[1].cache=NULL;
    b.placed=1; b.pool=&q; reject(&q,it,2);
    b.poollen=4096;
    for (rc=-1; rc<=1; ++rc) for(unsigned count=1; count<=2; ++count) {
        calls=barriers=0;
        assert(nvmtl_vk_ws_snapshot_batch(&q,it,count)==rc);
        assert(calls==1 && barriers==count && a.layout==5 && b.layout==5);
    }
    return 0;
}}
'''
with tempfile.TemporaryDirectory() as d:
    f = Path(d) / "snapshot.m"
    exe = Path(d) / "check"
    f.write_text(fixture + "\n#define NVMTL_SURFIN_STAGE_ITEM_MAX (8u << 20)\n" + production + checks)
    subprocess.run(["xcrun", "clang", "-fobjc-arc", "-fblocks", "-O1", "-I", str(root/"plugin"),
                    "-framework", "Foundation", str(f), "-o", str(exe)], check=True)
    for flag in ("", "0", "false", "10", "1"):
        subprocess.run([str(exe), str(int(flag == "1"))], check=True,
                       env=dict(os.environ, NVMTL_WS_SNAPSHOT=flag))

flush = body(objects, "void nvmtl_flush_surfin_batch(")
assert flush.index("if (result == NVMTL_SURFACE_UPLOAD_FALLBACK)") < flush.index("nvmtl_vk_image_write_host_batch(")
assert "if (rc && !submissionFailed)" in flush
assert flush.index("IOSurfaceUnlock(") < flush.index("if (submissionFailed) return;")
assert flush.index("while (nmons) objc_sync_exit") < flush.index("if (submissionFailed) return;")
print("PASS WindowServer snapshot eligibility, batch validation, single submit, error propagation and cleanup")
