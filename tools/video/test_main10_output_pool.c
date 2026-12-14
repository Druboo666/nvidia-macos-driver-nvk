#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <dispatch/dispatch.h>
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
enum { HEVC_SURFACES=16 };
typedef uint32_t NvU32;
typedef struct {
    bool local, busy[HEVC_SURFACES], failed;
    unsigned err_status,auN,semval,chan;
    struct { void *cpu; } sem;
} HevcDec;
typedef struct {
    unsigned codec, pf, frames, errors, thrOn, qh, qt;
    int w,h;
    CVPixelBufferPoolRef ownPool;
    CFDictionaryRef localLimit;
    CMVideoFormatDescriptionRef fmt;
    HevcDec *hevc;
} DState;
static bool hevcdec_local_failed(HevcDec *d){return d->failed;}
static int chan_error(unsigned *c){return (int)*c;}
static pthread_mutex_t gParkLock=PTHREAD_MUTEX_INITIALIZER;
static const char *client="direct";
#define getprogname() client
#define DLOG(...) ((void)0)
#include "local_output.inc"
#undef getprogname
static bool has_slot(void)
{
    pthread_mutex_lock(&gParkLock);
    const bool present=gLocalOutputPool.pool!=NULL;
    pthread_mutex_unlock(&gParkLock);
    return present;
}
static void drop(DState *s)
{
    if (s->ownPool) CVPixelBufferPoolRelease(s->ownPool);
    if (s->localLimit) CFRelease(s->localLimit);
    s->ownPool=NULL;
    s->localLimit=NULL;
}
int main(void)
{
    int width=3840,height=2160;
    uint32_t fmt=kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange;
    CFNumberRef w=CFNumberCreate(NULL,kCFNumberIntType,&width);
    CFNumberRef h=CFNumberCreate(NULL,kCFNumberIntType,&height);
    CFNumberRef pf=CFNumberCreate(NULL,kCFNumberSInt32Type,&fmt);
    CFDictionaryRef ios=CFDictionaryCreate(NULL,NULL,NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    const void *keys[]={kCVPixelBufferPixelFormatTypeKey,kCVPixelBufferWidthKey,kCVPixelBufferHeightKey,kCVPixelBufferIOSurfacePropertiesKey,kCVPixelBufferMetalCompatibilityKey};
    const void *values[]={pf,w,h,ios,kCFBooleanTrue};
    CFDictionaryRef a=CFDictionaryCreate(NULL,keys,values,5,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef req=CFDictionaryCreateMutable(NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(req,kCVPixelBufferIOSurfaceCoreAnimationCompatibilityKey,kCFBooleanTrue);
    uint32_t done=42;
    HevcDec d={.local=true,.semval=42,.sem={&done}};
    DState s={.codec=kCMVideoCodecType_HEVC,.pf=fmt,.frames=10,.w=width,.h=height,.hevc=&d};
    CMVideoFormatDescriptionRef f=NULL,other=NULL;
    assert(!CMVideoFormatDescriptionCreate(NULL,s.codec,width,height,NULL,&f));
    assert(!CMVideoFormatDescriptionCreate(NULL,s.codec,width,height-2,NULL,&other));
    s.fmt=f;
    setenv("NVDEC_MAIN10_POOL_CACHE","0",1);
    setup_local_output(&s,a,req);
    assert(!s.ownPool);
    setenv("NVDEC_MAIN10_POOL_CACHE","1",1);
    for(int i=0;i<9;i++){
        DState invalid=s;
        switch(i){
            case 0: invalid.w=1920;break;
            case 1: invalid.h=2048;break;
            case 2: invalid.pf=kCVPixelFormatType_420YpCbCr10BiPlanarFullRange;break;
            case 3: invalid.hevc=NULL;break;
            case 4: client="VTDecoderXPCService";break;
            case 5: client="WindowServer";break;
            case 6: client="com.apple.WebKit.GPU";break;
            case 7: CFDictionarySetValue(req,kCVPixelBufferPixelFormatTypeKey,pf);break;
            case 8: setenv("NVDEC_NOOWNPOOL","1",1);break;
        }
        setup_local_output(&invalid,a,req);
        assert(!invalid.ownPool && !invalid.localLimit);
        client="direct";
        CFDictionaryRemoveValue(req,kCVPixelBufferPixelFormatTypeKey);
        unsetenv("NVDEC_NOOWNPOOL");
    }
    setup_local_output(&s,a,req);
    assert(s.ownPool && s.localLimit);
    CVPixelBufferPoolRef first=CVPixelBufferPoolRetain(s.ownPool);
    for(int i=0;i<8;i++){
        switch(i){
           case 0:d.failed=true;break;
           case 1:d.busy[4]=true;break;
           case 2:s.errors=1;break;
           case 3:d.auN=1;break;
           case 4:s.qt=1;break;
           case 5:s.thrOn=1;break;
           case 6:d.chan=1;break;
           case 7:done=43;break;
        }
        park_local_output(&s);
        assert(s.ownPool && !has_slot());
        d.failed=d.busy[4]=false;
        s.errors=s.qt=s.thrOn=d.chan=d.auN=0;
        done=42;
    }
    park_local_output(&s);
    assert(!s.ownPool && has_slot());
    drop(&s);
    setup_local_output(&s,a,req);
    assert(s.ownPool==first && !has_slot());
    park_local_output(&s);
    drop(&s);
    s.fmt=other;
    setup_local_output(&s,a,req);
    assert(s.ownPool && s.ownPool!=first && !has_slot());
    drop(&s);
    s.fmt=f;
    setup_local_output(&s,a,req);
    park_local_output(&s);
    drop(&s);
    assert(has_slot());
    for (int i=0;i<150 && has_slot();i++) usleep(10000);
    assert(!has_slot());
    CVPixelBufferPoolRelease(first);
    CFRelease(f);CFRelease(other);CFRelease(ios);CFRelease(a);CFRelease(req);
    CFRelease(w);CFRelease(h);CFRelease(pf);
    puts("PASS client and attribute filters, frame ownership, failed and busy sessions, reuse, format mismatch, expiry");
    return 0;
}
