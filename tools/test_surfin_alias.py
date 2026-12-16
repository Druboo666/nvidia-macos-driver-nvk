from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
vk = (root / 'plugin/nvmtl_vk.c').read_text()
objects = (root / 'plugin/NVMTLObjects.m').read_text()
begin = vk.index('static int nvmtl_surfin_alias_format(')
last = vk.index('int nvmtl_vk_write_surface_alias(', begin)
code = vk[begin:vk.index('\n}', last) + 2]
assert '->layout =' not in code
assert 'total == 1 && nitems == 1' in objects
assert 'nvmtl_try_shared_upload(&cb->_queue->_q, texs[item_slot[0]], &items[0])' in objects
assert 'if (rc && !submissionFailed)' in objects
assert 'VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT' in vk[vk.index('int nvmtl_vk_surface_vram('):].split('\n}',1)[0]
fixture = r'''
#include <vulkan/vulkan_core.h>
#include <assert.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include "nvmtl_vk.h"
#include "nvmtl_surfin_linear.h"
#define nvlog(...) ((void)0)
#define os_log_with_type(...) ((void)0)
static size_t g_host_align = 4096;
static _Atomic int g_surfin_linear_busy;
enum { pitch=15360, length=pitch*2160 };
static int g_linmod, order, policy, parked, bad, state, releases;
static VkDevice g_dev;
static nvk_buffer host;
static int nvmtl_surfin_ordered_on(void){return order;}
static int nvmtl_surfin_linear_on(void){return policy;}
static int bpark_on(void){return parked;}
int nvmtl_compositor_wait_trace_enabled(void){return 0;}
static void layout(VkDevice d, VkImage i, const VkImageSubresource *p, VkSubresourceLayout *out) {
    assert(d==g_dev && i==(VkImage)1 && !p->mipLevel && !p->arrayLayer);
    assert(p->aspectMask==(g_linmod ? VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT : VK_IMAGE_ASPECT_COLOR_BIT));
    *out=(VkSubresourceLayout){bad==2?128:0, bad==3?length-1:length, bad==4?pitch+128:pitch,0,0};
}
static PFN_vkVoidFunction pvkGetDeviceProcAddr(VkDevice d,const char *name) {
    assert(!strcmp(name,"vkGetImageSubresourceLayout") && d==g_dev);
    return bad==1 ? NULL : (PFN_vkVoidFunction)layout;
}
void nvmtl_vk_image_upload_barrier(nvk_image *img){assert(!state && img->img==(void *)1);state=1;}
static nvk_buffer *nvmtl_host_pages(nvk_buffer *cache, void *base, size_t bytes, nvk_buffer *tmp) {
    assert(state==1 && cache && tmp && base==host.map && bytes==length);
    state=2;
    return bad==5 ? NULL : &host;
}
static void nvmtl_host_pages_done(nvk_buffer *cache,nvk_buffer *hp) {
    assert(hp==&host && cache && (state==2||state==9));
    ++releases;
}
int nvmtl_vk_cmd_begin(nvk_queue *q,nvk_cmdbuf *cmd) {
    assert(q && state==2);
    if (bad==6)return -1;
    state=3;
    cmd->cb=(void *)4;
    return 0;
}
static void pvkCmdPipelineBarrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst, VkDependencyFlags flags,
                                uint32_t nm, const VkMemoryBarrier *mem, uint32_t nb, const VkBufferMemoryBarrier *buf,
                                uint32_t ni, const VkImageMemoryBarrier *img) {
    assert(cmd==(VkCommandBuffer)4 && !flags && !nb && !buf);
    if (state==3 || state==7) {
        assert(ni==1 && img && img->image==(VkImage)1 && !nm && !mem);
        assert(img->subresourceRange.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT && img->subresourceRange.layerCount==1 &&
               img->subresourceRange.levelCount==1 && !img->subresourceRange.baseArrayLayer && !img->subresourceRange.baseMipLevel);
        if (state==3) {
            assert(img->oldLayout==VK_IMAGE_LAYOUT_UNDEFINED && img->newLayout==VK_IMAGE_LAYOUT_GENERAL);
            assert(src==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT && dst==VK_PIPELINE_STAGE_TRANSFER_BIT);
        } else {
            assert(img->oldLayout==VK_IMAGE_LAYOUT_GENERAL && img->newLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            assert(img->srcAccessMask==VK_ACCESS_TRANSFER_WRITE_BIT && (img->dstAccessMask&VK_ACCESS_MEMORY_READ_BIT));
        }
    } else {
        assert(!ni && !img && nm==1 && mem);
        if (state==4) {
            assert((src&VK_PIPELINE_STAGE_HOST_BIT) && dst==VK_PIPELINE_STAGE_TRANSFER_BIT);
            assert((mem->srcAccessMask&VK_ACCESS_HOST_WRITE_BIT) && (mem->dstAccessMask&VK_ACCESS_TRANSFER_READ_BIT));
        } else {
            assert(state==6 && src==VK_PIPELINE_STAGE_TRANSFER_BIT && dst==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            assert(mem->srcAccessMask==VK_ACCESS_TRANSFER_WRITE_BIT && (mem->dstAccessMask&VK_ACCESS_MEMORY_READ_BIT));
        }
    }
    ++state;
}
static void pvkCmdCopyBuffer(VkCommandBuffer cmd,VkBuffer from,VkBuffer to,uint32_t count,const VkBufferCopy *r) {
    assert(state==5 && cmd==(VkCommandBuffer)4 && from==(VkBuffer)2 && to==(VkBuffer)3);
    assert(count==1 && !r->srcOffset && !r->dstOffset && r->size==length);
    ++state;
}
int nvmtl_vk_submit_wait_at(nvk_cmdbuf *c,const char *label) {
    assert(state==8 && c->cb==(void *)4 && label && !releases);
    state=9;
    return bad==7?-1:0;
}
@@SPAN@@
@@BODY@@
int main(void) {
    nvk_queue q={0};
    for (int i=0;i<40;++i) {
        order=policy=parked=1;bad=state=releases=0;g_linmod=i&1;
        nvk_buffer dst={.buf=(void *)3,.mem=(void *)9,.imported=1,.size=length};
        nvk_image img={.img=(void *)1,.mem=dst.mem,.placed=1,.linear=1,.bpp=4,.mips=1,.layers=1,.mtl_type=2,
                       .is_surface=1,.fmt=VK_FORMAT_B8G8R8A8_UNORM,.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       .w=3840,.h=2160,.hz_len=length,.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        host=(nvk_buffer){.buf=(void *)2,.mem=(void *)10,.map=(void *)0x10000,.size=length,.imported=1};
        nvmtl_host_upload_item item={&img,host.map,pitch,length,&host};
        switch(i) {
        case 0:case 1:break;
        case 2:order=0;break;
        case 3:policy=0;break;
        case 4:parked=0;break;
        case 5:img.mem=(void *)10;break;
        case 6:img.linear=2;break;
        case 7:img.hz_off=128;break;
        case 8:img.hz_len--;break;
        case 9:img.fmt=VK_FORMAT_D32_SFLOAT;break;
        case 10:img.is_surface=0;break;
        case 11:img.sysmem=1;break;
        case 12:img.layers=2;break;
        case 13:img.samples=4;break;
        case 14:dst.imported=0;break;
        case 15:dst.size++;break;
        case 16:dst.moff=128;break;
        case 17:dst.sparse=1;break;
        case 18:dst.pool=(void *)1;break;
        case 19:dst.bind_lost=1;break;
        case 20:item.base=(void *)0x10080;break;
        case 21:item.row_bytes+=128;break;
        case 22:item.bytes--;break;
        case 23:img.w=UINT32_MAX;break;
        case 24:img.h=UINT32_MAX;break;
        case 25:host.mem=dst.mem;break;
        case 26:host.buf=dst.buf;break;
        case 27:host.imported=0;break;
        case 28:host.size--;break;
        case 29:img.mips=2;break;
        case 30:img.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;break;
        case 31:img.bw=4;break;
        case 39:g_surfin_linear_busy=1;break;
        default:bad=i-31;break;
        }
        int rc=nvmtl_vk_write_surface_alias(&q,&item,&dst);
        assert(rc==(i<2?NVMTL_SURFACE_UPLOAD_QUEUED:bad==7?NVMTL_SURFACE_UPLOAD_FAILED:NVMTL_SURFACE_UPLOAD_FALLBACK));
        assert(releases==(i<2 || (i>=25&&i<=28) || bad==6 || bad==7));
        assert(img.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert((state==9)==(i<2||bad==7));
        assert(g_surfin_linear_busy==(i==39));
    }
    puts("PASS 40 surface alias cases, layout, whole span, ordered barriers, fallback and submission failures");
}
'''
first = vk.index('static int nvmtl_host_page_span(')
page = vk[first:vk.index('\n}',first)+2]
with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    source = p/'test.c'
    source.write_text(fixture.replace('@@SPAN@@',page).replace('@@BODY@@',code))
    inc = Path(os.environ.get('VULKAN_HEADERS',Path.home()/'Vulkan-Headers/include'))
    for opts in [['-O2'], ['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all']]:
        subprocess.run(['clang','-Wall','-Wextra','-Werror','-std=c11','-I',str(root/'plugin'),'-I',str(inc),*opts,str(source),'-o',str(p/'test')],check=True)
        subprocess.run([str(p/'test')],check=True)
