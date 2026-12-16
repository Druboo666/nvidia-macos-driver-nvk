#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../plugin/nvmtl_ws_gap.h"
static _Thread_local nvmtl_ws_gap_state stream;
static void *exercise(void *ctx) {
    uint64_t t=UINT64_C(10000000000)+(uintptr_t)ctx*10000, cpu=7200;
    nvmtl_ws_gap_record r={0};
    nvmtl_ws_gap_state *s=&stream;
    assert(!s->bound);
    for(unsigned i=0;i<10000;i++) {
        int emit=nvmtl_ws_gap_observe(s,t,cpu,4,i,&r);
        if(i<4)assert(!emit);
        else assert(emit==((i-4)%512==0));
        assert(!nvmtl_ws_gap_observe(s,t+5,cpu+4,4,i,&r));
        assert(s->bound==t && s->cpu==cpu);
        nvmtl_ws_gap_note(s,t+8000000,cpu+123000,NVG_WAIT);
        nvmtl_ws_gap_note(s,t+8500000,cpu+140000,NVG_SCHEDULED);
        t+=16666666;cpu+=900000;
    }
    uint64_t origin=s->bound, started=s->cpu;
    nvmtl_ws_gap_note(s,origin+9500000,started+340000,NVG_COMMIT);
    nvmtl_ws_gap_note(s,origin+45297000,started+400000,NVG_COMMITTED);
    assert(nvmtl_ws_gap_observe(s,origin+50989480,started+1200000,55,1,&r));
    assert(r.span==50989480 && r.cpu==1200000 && r.peak==35797000);
    assert(r.peakCpu==60000 && r.from==NVG_COMMIT && r.to==NVG_COMMITTED);
    assert(r.offset==9500000 && r.events==6);
    t=s->bound;cpu=s->cpu;
    for(unsigned k=0;k<3;k++) {
        t+=16666666;cpu+=700000;
        assert(!nvmtl_ws_gap_observe(s,t,cpu,45+k,1,&r));
    }
    nvmtl_ws_gap_note(s,t+12000000,cpu+1777000,NVG_PREPARED);
    nvmtl_ws_gap_note(s,t+43040000,cpu+32517000,NVG_END);
    assert(nvmtl_ws_gap_observe(s,t+49161000,cpu+32913000,33,0,&r));
    assert(r.peak==31040000 && r.peakCpu==30740000 && r.from==NVG_PREPARED && r.to==NVG_END);
    t=s->bound;cpu=s->cpu;
    nvmtl_ws_gap_note(s,t+250000001,cpu+400,NVG_IMPORTED);
    assert(!s->bound && !s->stable && !s->record.peak);
    assert(!nvmtl_ws_gap_observe(s,t+300000000,cpu+440,1,1,&r));
    assert(!nvmtl_ws_gap_observe(s,t+290000000,cpu+450,2,1,&r));
    assert(!s->stable);
    nvmtl_ws_gap_note(s,t+291000000,cpu-1,NVG_END);
    assert(!s->bound);
    assert(!nvmtl_ws_gap_observe(s,t,cpu,0,1,&r) && !s->bound);
    assert(!nvmtl_ws_gap_observe(s,t,UINT64_MAX,1,1,&r) && !s->bound);
    for(unsigned n=0;n<20;n++){
        t+=8000000;cpu+=200000;
        assert(!nvmtl_ws_gap_observe(s,t,cpu,20,n,&r));
    }
    assert(!nvmtl_ws_gap_observe(s,t+60000000,cpu+1000000,22,1,&r));
    return NULL;
}
int main(void) {
    pthread_t threads[4];
    for(uintptr_t i=0;i<4;i++)assert(!pthread_create(&threads[i],NULL,exercise,(void*)i));
    for(unsigned i=0;i<4;i++)assert(!pthread_join(threads[i],NULL));
    assert(!stream.bound && !stream.counted);
    puts("PASS 40000 frame steps, duplicate planes, independent threads, blocked and running intervals, resets");
}
