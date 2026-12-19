#include <dlfcn.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <limits.h>
#include <pthread.h>
typedef struct CMBaseProtocolVTable CMBaseProtocolVTable;
typedef struct CMBaseProtocolTable CMBaseProtocolTable;
#include "CMBaseObjectSPI.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "nvtypes.h"
#include "nvos.h"
#include "nvstatus.h"
#include "class/cl0000.h"
#include "class/cl0080.h"
#include "class/cl2080.h"
#include "ctrl/ctrl0000/ctrl0000gpu.h"
#include "ctrl/ctrl2080/ctrl2080perf.h"

typedef struct {
    int fd;
    NvHandle hClient;
    const char *nodeName;
} NvRmApi;
typedef NvU32 (*AllocFn)(NvRmApi *, NvU32, NvU32 *, NvU32, void *);
typedef NvU32 (*CtlFn)(NvRmApi *, NvU32, NvU32, void *, NvU32);
typedef int (*OpenFn)(const char *);
typedef int (*CloseFn)(int);

typedef OSStatus (*Factory)(FourCharCode,CFAllocatorRef,CMBaseObjectRef *);
extern CMBaseClassID VTVideoEncoderGetClassID(void);
#pragma pack(push,4)
typedef struct {
    uint32_t version;
    OSStatus (*start)(CMBaseObjectRef,void *,CMVideoDimensions);
    OSStatus (*frame)(CMBaseObjectRef,void *,CVImageBufferRef,CMTime,CMTime,CFDictionaryRef,VTEncodeInfoFlags *);
    OSStatus (*complete)(CMBaseObjectRef,CMTime);
    OSStatus (*dictionary)(CMBaseObjectRef,CFDictionaryRef *);
    void *reserved[8];
} EncoderMethods;
#pragma pack(pop)
typedef struct {
    CMBaseVTable base;
    const EncoderMethods *encoder;
} EncoderTable;
typedef struct {
    CMBaseObjectRef inner;
    const EncoderTable *table;
    pthread_mutex_t lock;
    NvRmApi rm;
    void *module;
    CloseFn closeRM;
    CtlFn ctl;
    NvHandle device,sub;
    uint64_t lastSubmit,lastReturn,lastRenew,epoch;
    unsigned streak, workload, inflight;
    bool unavailable, eligible, realTime, hevc;
} ProxyState;
static pthread_mutex_t factoryLock=PTHREAD_MUTEX_INITIALIZER;
static void *avcModule,*hevcModule;
static Factory avcNative,hevcNative;

static ProxyState *state(CMBaseObjectRef o)
{ return *(ProxyState **)CMBaseObjectGetDerivedStorage(o); }

static void releaseLease(ProxyState *p)
{
    if(p->rm.fd<0)return;
    if(p->lastRenew){
        NV2080_CTRL_PERF_BOOST_PARAMS clear={.flags=NV2080_CTRL_PERF_BOOST_FLAGS_CMD_CLEAR};
        p->ctl(&p->rm,p->sub,NV2080_CTRL_CMD_PERF_BOOST,&clear,sizeof clear);
    }
    p->closeRM(p->rm.fd);p->rm.fd=-1;p->lastRenew=0;p->streak=0;
}
static bool openLease(ProxyState *p)
{
    OpenFn op=(OpenFn)dlsym(p->module,"nvrm_xnu_open");
    AllocFn alloc=(AllocFn)dlsym(p->module,"nvRmApiAlloc");
    p->ctl=(CtlFn)dlsym(p->module,"nvRmApiControl");
    p->closeRM=(CloseFn)dlsym(p->module,"nvrm_xnu_close");
    if(!op||!alloc||!p->ctl||!p->closeRM)return false;
    p->rm=(NvRmApi){.fd=op("/dev/nvidiactl")};
    if(p->rm.fd<0)return false;
    p->device=0;p->sub=0;
    NvHandle cl=0;
    if(alloc(&p->rm,0,&cl,NV01_ROOT_CLIENT,NULL)!=NV_OK)goto fail;
    p->rm.hClient=cl;
    NV0000_CTRL_GPU_GET_ATTACHED_IDS_PARAMS ids;
    memset(&ids,0xff,sizeof ids);
    if(p->ctl(&p->rm,cl,NV0000_CTRL_CMD_GPU_GET_ATTACHED_IDS,&ids,sizeof ids)!=NV_OK)goto fail;
    NvU32 gpu=NV0000_CTRL_GPU_INVALID_ID,count=0;
    for(unsigned i=0;i<NV0000_CTRL_GPU_MAX_ATTACHED_GPUS;i++)
        if(ids.gpuIds[i]!=NV0000_CTRL_GPU_INVALID_ID){gpu=ids.gpuIds[i];count++;}
    if(count!=1)goto fail;
    NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info={.gpuId=gpu};
    if(p->ctl(&p->rm,cl,NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2,&info,sizeof info)!=NV_OK)goto fail;
    NV0080_ALLOC_PARAMETERS dp={.deviceId=info.deviceInstance,.hClientShare=cl};
    NV2080_ALLOC_PARAMETERS sp={.subDeviceId=info.subDeviceInstance};
    if(alloc(&p->rm,cl,&p->device,NV01_DEVICE_0,&dp)!=NV_OK ||
       alloc(&p->rm,p->device,&p->sub,NV20_SUBDEVICE_0,&sp)!=NV_OK)goto fail;
    return true;
fail:
    releaseLease(p);return false;
}
static void resetBurst(ProxyState *p)
{
    p->epoch++;
    p->lastSubmit=0;
    p->lastReturn=0;
    p->inflight=0;
    p->streak=0;
}

typedef struct {
    uint64_t epoch;
    bool active;
} Submission;

static Submission observe(ProxyState *p,unsigned workload)
{
    Submission ticket={0};
    pthread_mutex_lock(&p->lock);
    if(p->eligible && !p->realTime && !p->unavailable){
        const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        const bool queued=p->hevc || workload==2160;
        const bool demand=queued
            ? (p->inflight || (p->lastReturn && now>=p->lastReturn && now-p->lastReturn<3000000ull))
            : (p->lastSubmit && now>=p->lastSubmit && now-p->lastSubmit<11000000ull);
        if(!demand || p->workload!=workload) resetBurst(p);
        p->workload=workload;
        p->lastSubmit=now;
        p->inflight++;
        ticket=(Submission){.epoch=p->epoch,.active=true};
    }
    pthread_mutex_unlock(&p->lock);
    return ticket;
}

static void returned(ProxyState *p,Submission ticket,OSStatus rc)
{
    if(!ticket.active)return;
    pthread_mutex_lock(&p->lock);
    if(ticket.epoch!=p->epoch)goto done;
    if(p->inflight)p->inflight--;
    if(rc!=noErr){
        resetBurst(p);
        goto done;
    }
    const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    p->lastReturn=now;
    if(p->streak<5)p->streak++;
    if(!p->eligible || p->realTime || p->unavailable || p->streak<5)goto done;
    if(p->lastRenew && (now<p->lastRenew || now-p->lastRenew<1000000000ull))goto done;
    if(p->rm.fd<0 && !openLease(p)){
        p->unavailable=true;
        goto done;
    }
    NV2080_CTRL_PERF_BOOST_PARAMS request={.flags=NV2080_CTRL_PERF_BOOST_FLAGS_CMD_BOOST_TO_MAX,.duration=3};
    NvU32 status=p->ctl(&p->rm,p->sub,NV2080_CTRL_CMD_PERF_BOOST,&request,sizeof request);
    if(getenv("NVENC_DYNAMIC_LEASE_TRACE")) fprintf(stderr,"NVENC dynamic lease: %u\n",status);
    if(status==NV_OK)p->lastRenew=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    else {p->unavailable=true;releaseLease(p);}
done:
    pthread_mutex_unlock(&p->lock);
}
static OSStatus start(CMBaseObjectRef o,void *session,CMVideoDimensions dim)
{
    ProxyState *p=state(o);
    OSStatus rc=p->table->encoder->start(p->inner,session,dim);
    pthread_mutex_lock(&p->lock);
    releaseLease(p);
    p->eligible=rc==noErr;
    resetBurst(p);
    pthread_mutex_unlock(&p->lock);
    return rc;
}
static OSStatus frame(CMBaseObjectRef o,void *f,CVImageBufferRef buf,CMTime pt,CMTime dur,CFDictionaryRef options,VTEncodeInfoFlags *flags)
{
    ProxyState *p=state(o);
    Submission ticket={0};
    if(buf && CFGetTypeID(buf)==CVPixelBufferGetTypeID() &&
       (!p->hevc || CVPixelBufferGetPixelFormatType(buf)==kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                    CVPixelBufferGetPixelFormatType(buf)==kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)) {
        size_t width=CVPixelBufferGetWidth(buf), height=CVPixelBufferGetHeight(buf);
        if(width==1920 && height==1080) ticket=observe(p,1080);
        else if(width==3840 && height==2160) ticket=observe(p,2160);
    }
    OSStatus rc=p->table->encoder->frame(p->inner,f,buf,pt,dur,options,flags);
    returned(p,ticket,rc);
    return rc;
}
static OSStatus complete(CMBaseObjectRef o,CMTime end)
{
    ProxyState *p=state(o);
    OSStatus result=p->table->encoder->complete(p->inner,end);
    if(!CMTIME_IS_VALID(end)){
        pthread_mutex_lock(&p->lock);
        releaseLease(p);resetBurst(p);
        pthread_mutex_unlock(&p->lock);
    }
    return result;
}
static OSStatus supported(CMBaseObjectRef o,CFDictionaryRef *out)
{ ProxyState *p=state(o);return p->table->encoder->dictionary(p->inner,out); }
static OSStatus copyProperty(CMBaseObjectRef o,CFStringRef k,CFAllocatorRef a,void *out)
{
    ProxyState *p=state(o);
    return p->table->base.baseClass->copyProperty?p->table->base.baseClass->copyProperty(p->inner,k,a,out):kCMBaseObjectError_ValueNotAvailable;
}
static OSStatus setProperty(CMBaseObjectRef o,CFStringRef k,CFTypeRef v)
{
    ProxyState *p=state(o);
    OSStatus rc=p->table->base.baseClass->setProperty?p->table->base.baseClass->setProperty(p->inner,k,v):kCMBaseObjectError_ValueNotAvailable;
    if(rc==noErr && k && v && CFEqual(k,kVTCompressionPropertyKey_RealTime) &&
        CFGetTypeID(v)==CFBooleanGetTypeID()) {
        pthread_mutex_lock(&p->lock);
        p->realTime=CFBooleanGetValue((CFBooleanRef)v);
        if(p->realTime){releaseLease(p);resetBurst(p);}
        pthread_mutex_unlock(&p->lock);
    }
    return rc;
}
static OSStatus invalidate(CMBaseObjectRef o)
{
    ProxyState *p=state(o);
    if(!p)return noErr;
    OSStatus result=p->table->base.baseClass->invalidate?p->table->base.baseClass->invalidate(p->inner):noErr;
    pthread_mutex_lock(&p->lock);p->eligible=false;releaseLease(p);resetBurst(p);pthread_mutex_unlock(&p->lock);
    return result;
}
static void finalize(CMBaseObjectRef o)
{
    ProxyState *p=state(o);if(!p)return;
    pthread_mutex_lock(&p->lock);releaseLease(p);pthread_mutex_unlock(&p->lock);
    CFRelease(p->inner);
    pthread_mutex_destroy(&p->lock);free(p);*(ProxyState **)CMBaseObjectGetDerivedStorage(o)=NULL;
}
static const struct { uint32_t padding; CMBaseClass table; } __attribute__((aligned(8))) baseHeld={
    0,{.version=1,.derivedStorageSize=sizeof(void *),.invalidate=invalidate,.finalize=finalize,.copyProperty=copyProperty,.setProperty=setProperty}
};
static const struct { uint32_t padding; EncoderMethods table; } __attribute__((aligned(8))) methodsHeld={
    0,{.version=1,.start=start,.frame=frame,.complete=complete,.dictionary=supported}
};
static const EncoderTable proxyTable={.base={.baseClass=&baseHeld.table},.encoder=&methodsHeld.table};
static OSStatus factory(FourCharCode codec,CFAllocatorRef allocator,CMBaseObjectRef *out,bool hevc)
{
    pthread_mutex_lock(&factoryLock);
    Factory nativeFactory=hevc?hevcNative:avcNative;
    void *module=hevc?hevcModule:avcModule;
    pthread_mutex_unlock(&factoryLock);
    if(!nativeFactory || !module)return kVTCouldNotFindVideoEncoderErr;
    CMBaseObjectRef inner=NULL;
    OSStatus rc=nativeFactory(codec,allocator,&inner);
    if(rc||!inner)return rc?rc:kVTCouldNotFindVideoEncoderErr;
    const EncoderTable *table=(const EncoderTable *)CMBaseObjectGetVTable(inner);
    if(!table||!table->base.baseClass||table->base.baseClass->version!=1||
        table->base.baseClass->protocolTable||!table->encoder||table->encoder->version!=1||
        !table->encoder->start||!table->encoder->frame||!table->encoder->complete||!table->encoder->dictionary){
        *out=inner;return noErr;
    }
    ProxyState *p=calloc(1,sizeof(*p));
    if(!p){*out=inner;return noErr;}
    p->inner=inner;p->table=table;p->rm.fd=-1;p->module=module;p->hevc=hevc;
    if(pthread_mutex_init(&p->lock,NULL)){free(p);*out=inner;return noErr;}
    rc=CMDerivedObjectCreate(allocator,&proxyTable.base,VTVideoEncoderGetClassID(),out);
    if(rc){pthread_mutex_destroy(&p->lock);free(p);*out=inner;return noErr;}
    *(ProxyState **)CMBaseObjectGetDerivedStorage(*out)=p;
    return noErr;
}
static OSStatus factoryAVC(FourCharCode codec,CFAllocatorRef allocator,CMBaseObjectRef *out)
{ return factory(codec,allocator,out,false); }

static OSStatus factoryHEVC(FourCharCode codec,CFAllocatorRef allocator,CMBaseObjectRef *out)
{ return factory(codec,allocator,out,true); }

static void *bindFactory(void *module,void *implementation,bool hevc)
{
    if(!module||!implementation)return NULL;
    pthread_mutex_lock(&factoryLock);
    void **boundModule=hevc?&hevcModule:&avcModule;
    Factory *boundFactory=hevc?&hevcNative:&avcNative;
    void *result=NULL;
    if(!*boundFactory || (*boundModule==module && *boundFactory==(Factory)implementation)){
        *boundModule=module;
        *boundFactory=(Factory)implementation;
        result=(void *)(hevc?factoryHEVC:factoryAVC);
    }
    pthread_mutex_unlock(&factoryLock);
    return result;
}
__attribute__((visibility("default")))
const char NVMTL_NVENC_DYNAMIC_BOOST_ABI_V1[]="NVMTL_NVENC_DYNAMIC_BOOST_ABI_V1";

__attribute__((visibility("default")))
void *NVEncDynamicWrapFactory(void *module,void *implementation)
{ return bindFactory(module,implementation,false); }

__attribute__((visibility("default")))
void *NVEncDynamicWrapHEVCFactory(void *module,void *implementation)
{ return bindFactory(module,implementation,true); }
