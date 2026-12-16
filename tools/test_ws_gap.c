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
static void exercise_upload(void) {
    uint64_t t = 991000000, cpu = 923;
    nvmtl_ws_gap_state s = {0};
    nvmtl_ws_gap_record r = {0};
    for (unsigned i = 0; i < 7; ++i) {
        int rc = nvmtl_ws_gap_observe(&s, t, cpu, 5, i, &r);
        assert(rc == (i == 4));
        if (i < 6) nvmtl_ws_gap_note(&s, t + 6000000, cpu + 100000, NVG_WAIT);
        t += 16666666;
        cpu += 1024000;
    }
    t = s.bound;
    cpu = s.cpu;
    nvmtl_ws_gap_note(&s, t + 1000, cpu + 900, NVG_UPLOAD);
    nvmtl_ws_gap_note(&s, t + 2000, cpu + 1000, NVG_LOCKING);
    assert(!nvmtl_ws_gap_observe(&s, t + 3000, cpu + 1200, 5, 6, &r));
    assert(!s.record.upload.start);
    nvmtl_ws_gap_note(&s, t + 1000000, cpu + 100000, NVG_SCHEDULED);
    nvmtl_ws_gap_note(&s, t + 11500000, cpu + 200000, NVG_CREATE);
    nvmtl_ws_gap_note(&s, t + 14500000, cpu + 230000, NVG_UPLOAD);
    nvmtl_ws_gap_note(&s, t + 14600000, cpu + 270000, NVG_WARM);
    nvmtl_ws_gap_note(&s, t + 14640000, cpu + 300000, NVG_SOURCE);
    nvmtl_ws_gap_note(&s, t + 14679000, cpu + 311000, NVG_MUTEX);
    nvmtl_ws_gap_note(&s, t + 16569000, cpu + 315000, NVG_SUBMIT);
    nvmtl_ws_gap_note(&s, t + 16600000, cpu + 325000, NVG_ACCEPTED);
    assert(nvmtl_ws_gap_observe(&s, t + 16666666, cpu + 351000, 42, 5, &r));
    assert(r.peak == 10500000 && r.from == NVG_SCHEDULED);
    assert(r.upload.peak == 1890000 && r.upload.peakCpu == 4000);
    assert(r.upload.from == NVG_MUTEX && r.upload.to == NVG_SUBMIT);
    assert(r.upload.path == 5 && r.upload.offset == 179000);
    assert(r.upload.start == t + 14500000 && r.upload.cpuStart == cpu + 230000);
    assert(!s.record.upload.start);
    t = s.bound;
    cpu = s.cpu;
    nvmtl_ws_gap_note(&s, t + 365000, cpu + 70160, NVG_UPLOAD);
    nvmtl_ws_gap_note(&s, t + 381000, cpu + 71000, NVG_COLD);
    nvmtl_ws_gap_note(&s, t + 391000, cpu + 74000, NVG_SNAPSHOT);
    nvmtl_ws_gap_note(&s, t + 23746500, cpu + 23311650, NVG_STAGE);
    assert(nvmtl_ws_gap_observe(&s, t + 23900000, cpu + 23400000, 55, 10, &r));
    assert(r.upload.peak == 23355500 && r.upload.peakCpu == 23237650 && r.upload.path == 10);
    assert(r.upload.from == NVG_SNAPSHOT && r.upload.to == NVG_STAGE);
    t = s.bound;
    cpu = s.cpu;
    nvmtl_ws_gap_note(&s, t + 1000, cpu + 100, NVG_UPLOAD);
    nvmtl_ws_gap_note(&s, t + 1100, cpu + 150, NVG_COLD);
    nvmtl_ws_gap_note(&s, t + 1200, cpu + 200, NVG_COMMIT);
    assert(!s.record.upload.start && !s.record.upload.path);
    nvmtl_ws_gap_note(&s, t + 1500, cpu + 300, NVG_UPLOAD);
    nvmtl_ws_gap_note(&s, t + 1300, cpu + 400, NVG_LOCKING);
    assert(!s.bound && !s.record.upload.start);
}
static void exercise_calls(void) {
    nvmtl_ws_gap_state s = {0};
    nvmtl_ws_gap_record r = {0};
    uint64_t tick = 3000000000, cpu = 93000;
    for (unsigned i = 0; i < 7; ++i) {
        if (i) {
            nvmtl_ws_gap_note(&s, tick - 8000000, cpu - 14000, NVG_COMMITTED);
            nvmtl_ws_gap_note(&s, tick - 7900000, cpu - 13000, NVG_SCHEDULED);
        }
        nvmtl_ws_gap_observe(&s, tick, cpu, 330, i, &r);
        assert(!r.commit.peak && !r.schedule.peak);
        tick += 16666666; cpu += 40000;
    }
    tick=s.bound;
    cpu=s.cpu;
    nvmtl_ws_gap_note(&s, tick+1100000, cpu+10000, NVG_COMMIT);
    nvmtl_ws_gap_note(&s, tick+1200000, cpu+20000, NVG_COMMIT);
    nvmtl_ws_gap_note(&s, tick+1300000, cpu+90000, NVG_COMMITTED);
    nvmtl_ws_gap_note(&s, tick+1400000, cpu+120000, NVG_COMMITTED);
    nvmtl_ws_gap_note(&s, tick+1500000, cpu+125000, NVG_WAIT);
    nvmtl_ws_gap_note(&s, tick+1800000, cpu+126000, NVG_WAIT);
    nvmtl_ws_gap_note(&s, tick+1900000, cpu+129000, NVG_SCHEDULED);
    nvmtl_ws_gap_note(&s, tick+10161034, cpu+178000, NVG_SCHEDULED);
    nvmtl_ws_gap_note(&s, tick+10200000, cpu+190000, NVG_COMMIT);
    nvmtl_ws_gap_note(&s, tick+10300000, cpu+208000, NVG_COMMITTED);
    assert(nvmtl_ws_gap_observe(&s,tick+16666666,cpu+500000,330,7,&r));
    assert(r.commit.peak==300000 && r.commit.offset==1100000 && r.commit.peakCPU==110000);
    assert(r.schedule.peak==8661034 && r.schedule.offset==1500000 && r.schedule.peakCPU==53000);
    assert(!s.record.commit.depth && !s.record.schedule.depth);
    tick=s.bound;
    cpu=s.cpu;
    nvmtl_ws_gap_note(&s, tick+30000, cpu+5000, NVG_COMMIT);
    nvmtl_ws_gap_note(&s, tick+6100000, cpu+300000, NVG_COMMITTED);
    nvmtl_ws_gap_note(&s, tick+8100000, cpu+600000, NVG_WAIT);
    nvmtl_ws_gap_note(&s, tick+8200000, cpu+670000, NVG_SCHEDULED);
    assert(nvmtl_ws_gap_observe(&s,tick+26100000,cpu+1710000,331,5,&r));
    assert(r.peak==17900000 && r.from==NVG_SCHEDULED && r.to==NVG_BIND);
    assert(r.commit.peak==6070000 && r.schedule.peak==100000 && r.schedule.peakCPU==70000);
    assert(!s.record.commit.peak && !s.record.schedule.peak);
    puts("PASS nested and incomplete submissions, independent queue waits and reset at a frame boundary");
}
int main(void) {
    exercise_calls();
    exercise_upload();
    puts("PASS upload tracker duplicate, CPU cost, lock wait, fallback, cancellation and timer reset");
    pthread_t threads[4];
    for(uintptr_t i=0;i<4;i++)assert(!pthread_create(&threads[i],NULL,exercise,(void*)i));
    for(unsigned i=0;i<4;i++)assert(!pthread_join(threads[i],NULL));
    assert(!stream.bound && !stream.counted);
    puts("PASS 40000 frame steps, duplicate planes, independent threads, blocked and running intervals, resets");
}
