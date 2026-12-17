#include <unistd.h>
#include <mach/mach_time.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#ifdef NDEBUG
#error Assertions are required for the GPU and callback checks
#endif
#include <assert.h>
#include <dlfcn.h>
#include <pthread/qos.h>
#include <stdatomic.h>
#include <sys/resource.h>
#include <time.h>

@protocol Submitted <MTLCommandBuffer>
- (BOOL)commitAndWaitUntilSubmitted;
@end

static uint64_t now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static uint64_t cpu(void) {
    struct rusage u;
    assert(!getrusage(RUSAGE_SELF, &u));
    return (u.ru_utime.tv_sec + u.ru_stime.tv_sec) * UINT64_C(1000000) +
           u.ru_utime.tv_usec + u.ru_stime.tv_usec;
}
int main(int argc, char **argv) { @autoreleasepool {
    const BOOL paired=argc==7 && !strcmp(argv[6],"paired");
    const BOOL sharedInput=argc==7 && !strcmp(argv[6],"reuse");
    const BOOL distinct=argc==7 && !strcmp(argv[6],"distinct");
    const BOOL mixed=argc==7 && !strcmp(argv[6],"mixed");
    const BOOL alias=argc==7 && !strcmp(argv[6],"alias");
    const BOOL checked=mixed || alias;
    if((argc!=6 && !paired && !sharedInput && !distinct && !checked) || argv[1][0]!='/')return 2;
    unsigned n=(unsigned)atoi(argv[2]),count=(unsigned)atoi(argv[3]),managed=(unsigned)atoi(argv[4]),pace=(unsigned)atoi(argv[5]);
    if(distinct && (managed || count!=3))return 2;
    if(checked && (managed || (count!=3 && count!=4)))return 2;
    if(sharedInput && (managed || count!=4))return 2;
    if((paired && count<4) || n<10 || n>4096 || count<2 || count>8 || managed>1 || pace>30000)return 2;
    assert(!pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0));
    assert(dlopen(argv[1],RTLD_LOCAL|RTLD_NOW));
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NVAccel"));
    if(!service)return 77;
    Class cls=NSClassFromString(@"NVMTLDevice");
    id<MTLDevice> d=((id(*)(id,SEL,mach_port_t))objc_msgSend)([cls alloc],NSSelectorFromString(@"initWithAcceleratorPort:"),service);
    IOObjectRelease(service);
    if(!d)return 77;
    fprintf(stderr,"GPU %s\n",d.name.UTF8String);
    id<MTLCommandQueue> a=[d newCommandQueue], b=[d newCommandQueue];
    void *allocation=NULL;
    assert(!posix_memalign(&allocation,4096,1179648+4096));
    unsigned char *cpuData=(unsigned char *)allocation+32;
    memset(cpuData,87,1179648);
    id<MTLBuffer> host=[d newBufferWithBytesNoCopy:cpuData length:1179648 options:MTLResourceStorageModeShared deallocator:^(void *bytes, NSUInteger len) {
        assert(bytes==cpuData && len==1179648);
        free(allocation);
    }];
    const size_t bytes=24883200;
    id<MTLBuffer> src=[d newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    id<MTLBuffer> dest=[d newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
    id<MTLBuffer> staging=[d newBufferWithLength:65536 options:MTLResourceStorageModeManaged];
    id<MTLBuffer> checks=[d newBufferWithLength:8*4096 options:MTLResourceStorageModeShared];
    id<MTLBuffer> tail=alias ? staging : mixed ? [d newBufferWithLength:65536 options:MTLResourceStorageModeManaged] : nil;
    assert(!checked || tail);
    id<MTLBuffer> bridge=paired?[d newBufferWithLength:4096 options:MTLResourceStorageModePrivate]:nil;
    assert(!paired || bridge);
    assert(a && b && src && dest && staging && checks && host && host.contents==cpuData);
    memset(src.contents,31,bytes);
    memset(staging.contents,94,staging.length);
    [staging didModifyRange:NSMakeRange(0,staging.length)];
    puts("i,start,lag_ns,submit_ns,submit_cpu_ns,drain_ns,cpu_us,s0,s1,s2,s3,s4,s5,s6,s7");
    const uint64_t start=getenv("EPOCH_NS")?strtoull(getenv("EPOCH_NS"),NULL,10):now()+20000000;
    const uint64_t tick=1000ull*pace;
    uint64_t processStart=0;
    for(unsigned i=0;i<n+24;i++)@autoreleasepool {
        const uint64_t due=start+i*tick;
        if(pace)mach_wait_until(due);
        if(i==24)processStart=cpu();
        unsigned char v=(unsigned char)(29*i+7);
        if (distinct || checked) {
            memset(staging.contents,(unsigned char)(v+17),4096);
            [staging didModifyRange:NSMakeRange(0,4096)];
        }
        memset(cpuData,v,4096);
        if (checked) {
            memset((unsigned char *)tail.contents+4096,(unsigned char)(v+31),4096);
            [tail didModifyRange:NSMakeRange(4096,4096)];
        }
        id<Submitted> list[8];
        __block atomic_uint mask=0;
        for(unsigned j=0;j<count;j++){
            id<MTLCommandBuffer> cb=[(j&1 || (paired && j==2)?b:a) commandBuffer];
            id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];
            assert(blit);
            if(j==0){
                [blit copyFromBuffer:src sourceOffset:0 toBuffer:dest destinationOffset:0 size:bytes];
                [blit copyFromBuffer:(distinct || checked) ? staging : host sourceOffset:0 toBuffer:checks destinationOffset:0 size:4096];
            }else if(checked && j+1==count){
                [blit copyFromBuffer:host sourceOffset:0 toBuffer:checks destinationOffset:4096*j size:4096];
                [blit copyFromBuffer:tail sourceOffset:4096 toBuffer:checks destinationOffset:4*4096 size:4096];
            }else if(paired && j==2){
                [blit fillBuffer:checks range:NSMakeRange(4096*j,4096) value:(uint8_t)(v+66)];
            }else if((sharedInput && j==3) || (distinct && j==2)){
                [blit copyFromBuffer:host sourceOffset:0 toBuffer:checks destinationOffset:4096*j size:4096];
            }else if(managed && j==3){
                [blit copyFromBuffer:staging sourceOffset:0 toBuffer:checks destinationOffset:4096*j size:4096];
            }else{
                [blit fillBuffer:checks range:NSMakeRange(4096*j,4096) value:(uint8_t)(v+j)];
            }
            if(paired && j==2)
                [blit fillBuffer:bridge range:NSMakeRange(0,4096) value:(uint8_t)(v+2)];
            if(paired && j==3)
                [blit copyFromBuffer:bridge sourceOffset:0 toBuffer:checks destinationOffset:8192 size:4096];
            [blit endEncoding];
            [cb addScheduledHandler:^(id<MTLCommandBuffer> x){(void)x;atomic_fetch_or(&mask,1u<<j);}];
            list[j]=(id<Submitted>)cb;
        }
        uint64_t costs[8]={0};
        uint64_t t=now(),user=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        for(unsigned j=0;j<count;j++){
            uint64_t begin=now();
            if((paired && j==2) || (checked && j==1)) [list[j] commit];
            else {
                assert([list[j] commitAndWaitUntilSubmitted]);
                assert(atomic_load(&mask)&(1u<<j));
                if(paired && j==3) assert(atomic_load(&mask)&(1u<<2));
                if(checked && j>=2) assert(atomic_load(&mask)&(1u<<(j-2)));
            }
            costs[j]=now()-begin;
        }
        const uint64_t sent=now(),caller=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-user;
        for(unsigned j=0;j<count;j++){
            [list[j] waitUntilCompleted];
            assert(list[j].status==MTLCommandBufferStatusCompleted && !list[j].error);
        }
        const uint64_t end=now();
        if(checked){
            for(unsigned j=0;j<count;j++)[list[j] waitUntilScheduled];
            assert(atomic_load(&mask)==(1u<<count)-1);
            const unsigned char *p=(const unsigned char *)checks.contents+4096*4;
            for(unsigned k=0;k<4096;k++)assert(p[k]==(unsigned char)(v+31));
        }
        for(unsigned j=0;j<count;j++){
            const unsigned char *ptr=(const unsigned char*)checks.contents+4096*j;
            const unsigned char expected=(distinct || checked) && j==0 ? (unsigned char)(v+17) : (sharedInput && j==3) || (distinct && j==2) || (checked && j+1==count) ? v : managed && j==3 ? 94 : (unsigned char)(v+j);
            for(unsigned k=0;k<4096;k++)assert(ptr[k]==expected);
        }
        if(i>=24){
            printf("%u,%llu,%llu,%llu,%llu,%llu,%llu",i-24,t,pace && t>due?t-due:0,sent-t,caller,end-sent,cpu()-processStart);
            for(unsigned j=0;j<8;j++)printf(",%llu",costs[j]);
            putchar('\n');
        }
    }
    fprintf(stderr,"PASS batches=%u count=%u managed=%u cpu_us=%llu\n",n,count,managed,cpu()-processStart);
    return 0;
}}
