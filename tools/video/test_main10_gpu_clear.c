#include "channel.h"
#include <time.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "class/clc56f.h"
static double now_ms(void) {return clock_gettime_nsec_np(CLOCK_MONOTONIC)*1e-6;}
#include "class/cl2080_notification.h"
#include "nvdec_copy.inc"
int main(void)
{
    Rm r={0};
    Chan c={0};
    RmMem f={0},sys={0},got={0};
    int ok=0;
    enum { MaxSlots=19, MaxParts=24, Chunk=25198592 };
    RmMem blocks[MaxSlots]={0}, piece[MaxParts]={0};
    const RmMem *target[MaxParts]={0};
    size_t sizes[MaxSlots]={0};
    uint32_t serial=0;
    unsigned count=0;
    if (rm_open(&r)) return 1;
    if (r.card.pci_info.device_id!=0x2206 || rm_class(&r,RM_CLS_NVDEC)!=0xc7b0) {
        fprintf(stderr,"expected PCI 2206 and NVDEC C7B0\n");
        rm_close(&r);
        return 2;
    }
    if (rm_va_init(&r) || !hevc_ce_open(&r,&c,&f)) goto done;
    if(rm_mem_alloc(&r,&sys,Chunk,4096,true,true,true)||rm_mem_alloc(&r,&got,Chunk,4096,true,true,true))goto done;
    for(unsigned i=0;i<MaxSlots;i++){
        size_t size=i<16?Chunk:i==16?4481024:i==17?66846720:61440;
        sizes[i]=size;
        if (rm_mem_alloc(&r,&blocks[i],size+8192,4096,false,false,true))goto done;
        for(size_t off=0;off<size;off+=Chunk){
            assert(count<MaxParts);
            piece[count]=(RmMem){.gpu=blocks[i].gpu+4096+off,.size=size-off<Chunk?size-off:Chunk};
            target[count]=&piece[count];
            ++count;
        }
    }
    assert(count==21);
    if (hevc_ce_clear_many(&c,&f,&serial,&sys,target,0) ||
        hevc_ce_clear_many(&c,&f,&serial,&sys,target,MaxParts+1)) goto done;
    const RmMem *wrong[]={ &sys };
    if (hevc_ce_clear_many(&c,&f,&serial,&sys,wrong,1) || serial) goto done;
    RmMem invalid=piece[0];
    invalid.size -= 1;
    wrong[0]=&invalid;
    if (hevc_ce_clear_many(&c,&f,&serial,&sys,wrong,1) || serial) goto done;
    const RmMem *last = target[count-1];
    target[count-1] = &invalid;
    if (hevc_ce_clear_many(&c,&f,&serial,&sys,target,count) || serial) goto done;
    target[count-1] = last;
    for(unsigned i=0;i<7;i++){
        for(unsigned j=0;j<MaxSlots;++j){
            memset(sys.cpu,0x53+j+i,Chunk);
            for(size_t off=0;off<blocks[j].size;off+=Chunk) {
                size_t n=blocks[j].size-off;
                RmMem block=(RmMem){.gpu=blocks[j].gpu+off,.size=n<Chunk?n:Chunk};
                if(!hevc_ce_copy(&c,&f,&serial,&sys,&block,block.size))goto done;
            }
        }
        const uint32_t prior=serial;
        const double t=now_ms();
        if(!hevc_ce_clear_many(&c,&f,&serial,&sys,target,count))goto done;
        double elapsed=now_ms()-t;
        if (serial-prior != (count+1)/2) goto done;
        uint64_t bytes=0;
        for(int j=MaxSlots-1;j>=0;j--){
            for(size_t off=0;off<blocks[j].size;off+=Chunk){
                size_t n=blocks[j].size-off;
                RmMem block=(RmMem){.gpu=blocks[j].gpu+off,.size=n<Chunk?n:Chunk};
                if(!hevc_ce_copy(&c,&f,&serial,&block,&got,block.size))goto done;
                memset(sys.cpu,0,block.size);
                if(!off)memset(sys.cpu,0x53+j+i,4096);
                if(off+block.size==blocks[j].size)memset((uint8_t *)sys.cpu+block.size-4096,0x53+j+i,4096);
                if(memcmp(sys.cpu,got.cpu,block.size)) {
                    fprintf(stderr,"bad clear region %d + %zu\n",j,off);
                    goto done;
                }
                bytes+=block.size;
            }
            assert(blocks[j].size==sizes[j]+8192);
        }
        printf("verified batch=%u regions=%u bytes=%llu guard_bytes=%d duration_ms=%.3f\n",i,count,(unsigned long long)bytes,MaxSlots*8192,elapsed);
    }
    ok=1;
done:
    if(c.rm)printf("completed=%d notifier=%u\n",ok,chan_error(&c));
    chan_destroy(&c);
    rm_mem_free(&r,&f);rm_mem_free(&r,&sys);rm_mem_free(&r,&got);
    for(unsigned i=0;i<MaxSlots;i++)rm_mem_free(&r,&blocks[i]);
    rm_close(&r);
    return ok?0:1;
}
