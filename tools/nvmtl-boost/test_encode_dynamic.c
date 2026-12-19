#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>

static uint64_t now;
static uint64_t mockClock(clockid_t clock) { (void)clock; return now; }
#define clock_gettime_nsec_np mockClock
#include "nvenc_dynamic.c"
#undef clock_gettime_nsec_np

static unsigned renews,clears,closes;
static bool refuse;
static NvU32 control(NvRmApi *rm,NvU32 object,NvU32 key,void *data,NvU32 size)
{
    assert(rm->fd==3 && object==7 && key==NV2080_CTRL_CMD_PERF_BOOST);
    assert(size==sizeof(NV2080_CTRL_PERF_BOOST_PARAMS));
    const NV2080_CTRL_PERF_BOOST_PARAMS *req=data;
    if(req->flags==NV2080_CTRL_PERF_BOOST_FLAGS_CMD_CLEAR)clears++;
    else{
        assert(req->flags==NV2080_CTRL_PERF_BOOST_FLAGS_CMD_BOOST_TO_MAX);
        assert(req->duration==3);
        renews++;
        if(refuse)return NV_ERR_GENERIC;
    }
    return NV_OK;
}
static int closed(int fd){assert(fd==3);closes++;return 0;}
static void init(ProxyState *p,bool hevc)
{
    *p=(ProxyState){.rm={.fd=3},.sub=7,.ctl=control,.closeRM=closed,.eligible=true,.hevc=hevc};
    assert(!pthread_mutex_init(&p->lock,NULL));
    now=10000000000ull;renews=clears=closes=0;refuse=false;
}
static void finish(ProxyState *p)
{
    releaseLease(p);
    releaseLease(p);
    assert(closes==1 && !p->lastRenew);
    assert(!pthread_mutex_destroy(&p->lock));
}
static void submit(ProxyState *p,unsigned height,OSStatus status)
{
    now+=1000000ull;
    Submission s=observe(p,height);
    returned(p,s,status);
}
static void *parallel(void *arg)
{
    ProxyState *p=arg;
    for(int i=0;i<32;i++){
        Submission s=observe(p,2160);
        returned(p,s,noErr);
    }
    return NULL;
}
static void test(bool hevc,unsigned height)
{
    ProxyState p;
    init(&p,hevc);
    for(unsigned i=0;i<40;i++)submit(&p,height,kVTParameterErr);
    assert(!renews && !p.inflight && !p.streak);
    for(int i=0;i<4;i++)submit(&p,height,noErr);
    submit(&p,height,kVTParameterErr);
    assert(!renews);
    for(int i=0;i<4;i++)submit(&p,height,noErr);
    assert(!renews);
    submit(&p,height,noErr);
    assert(renews==1);
    uint64_t first=p.lastRenew;
    for(int i=0;i<999;i++)submit(&p,height,noErr);
    assert(renews==1);
    submit(&p,height,noErr);
    assert(renews==2 && p.lastRenew==first+1000000000ull);
    Submission delayed=observe(&p,height);
    now=p.lastRenew-100;
    returned(&p,delayed,noErr);
    assert(renews==2);
    finish(&p);
    assert(clears==1);
    init(&p,hevc);
    p.realTime=true;
    for(int i=0;i<10;i++)submit(&p,height,noErr);
    assert(!renews && !p.streak);
    p.realTime=false;
    uint64_t limit=(hevc || height==2160)?3000000ull:11000000ull;
    for(int i=0;i<12;i++){now+=limit-1000000ull;submit(&p,height,noErr);}
    assert(!renews);
    for(int i=0;i<3;i++)submit(&p,height,noErr);
    delayed=observe(&p,height);
    resetBurst(&p);
    Submission newer=observe(&p,height);
    returned(&p,delayed,noErr);
    assert(!renews && p.inflight==1 && !p.streak);
    returned(&p,newer,noErr);
    assert(p.streak==1 && !p.inflight);
    for(int i=0;i<3;i++)submit(&p,height,noErr);
    submit(&p,height==1080?2160:1080,noErr);
    assert(!renews && p.streak==1);
    finish(&p);
    assert(!clears);
    init(&p,hevc);
    refuse=true;
    for(int i=0;i<10;i++)submit(&p,height,noErr);
    assert(renews==1 && p.unavailable && p.rm.fd==-1);
    finish(&p);
    assert(!clears);
    printf("PASS %s %u failures, streak, cooldown, lifecycle, realtime, dimensions and refusal\n",hevc?"HEVC":"H.264",height);
}
int main(void)
{
    for(int i=0;i<4;i++)test(i>=2,i%2?2160:1080);
    ProxyState p;
    init(&p,true);
    pthread_t threads[12];
    for(int i=0;i<12;i++)assert(!pthread_create(&threads[i],NULL,parallel,&p));
    for(int i=0;i<12;i++)assert(!pthread_join(threads[i],NULL));
    assert(renews==1 && !p.inflight);
    finish(&p);
    puts("PASS 384 concurrent submissions, one renewal");
}
