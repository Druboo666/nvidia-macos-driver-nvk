#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <CoreVideo/CoreVideo.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef OSStatus (*Factory)(FourCharCode, CFAllocatorRef, void **);
typedef struct { CVPixelBufferRef buffer; CMTime time; int count; } Result;
static Factory factories[2];
static int creating,created[2];
static void check(int ok,const char *where) { if (!ok) {fprintf(stderr,"failed %s\n",where);exit(2);} }
static OSStatus makeInstance(FourCharCode codec, CFAllocatorRef a, void **v) {
    const int k=creating;
    ++created[k];
    return factories[k](codec,a,v);
}
static void receive(void *context,void *tag,OSStatus r,VTDecodeInfoFlags fl,CVImageBufferRef buffer,CMTime pts,CMTime duration) {
    Result *v=tag;
    check(!r && v && buffer && !v->count && !(fl&kVTDecodeInfo_FrameDropped),"missing frame");
    check(CVPixelBufferGetPixelFormatType(buffer)=='x420' && CVPixelBufferGetPlaneCount(buffer)==2 &&
          CVPixelBufferGetWidth(buffer)==3840 && CVPixelBufferGetHeight(buffer)==2160,"pixel format");
    v->time=pts; v->buffer=CVPixelBufferRetain(buffer);v->count++;
}
static uint64_t compare(Result *a,Result *b,int frame) {
    check(a->count==1&&b->count==1&&CMTimeCompare(a->time,b->time)==0,"callback/PTS");
    check(!CVPixelBufferLockBaseAddress(a->buffer,kCVPixelBufferLock_ReadOnly),"lockA");
    check(!CVPixelBufferLockBaseAddress(b->buffer,kCVPixelBufferLock_ReadOnly),"lockB");
    uint64_t count=0;
    for(int i=0;i<2;++i) {
        const uint8_t *p=CVPixelBufferGetBaseAddressOfPlane(a->buffer,i),*q=CVPixelBufferGetBaseAddressOfPlane(b->buffer,i);
        size_t u=CVPixelBufferGetBytesPerRowOfPlane(a->buffer,i),v=CVPixelBufferGetBytesPerRowOfPlane(b->buffer,i),rows=2160u>>i;
        check(p && q && u>=7680 && v>=7680 && rows==CVPixelBufferGetHeightOfPlane(a->buffer,i) &&
            rows==CVPixelBufferGetHeightOfPlane(b->buffer,i),"pspan");
        for(size_t y=0;y<rows;++y) {
            if(memcmp(p+y*u,q+y*v,7680)){fprintf(stderr,"pixel mismatch frame=%d plane=%d row=%zu\n",frame,i,y);exit(5);}
            count+=7680;
        }
    }
    check(!CVPixelBufferUnlockBaseAddress(b->buffer,kCVPixelBufferLock_ReadOnly),"unlockB");
    check(!CVPixelBufferUnlockBaseAddress(a->buffer,kCVPixelBufferLock_ReadOnly),"unlockA");
    CVPixelBufferRelease(a->buffer);CVPixelBufferRelease(b->buffer);
    return count;
}
int main(int argc,char **argv){ @autoreleasepool{
    check(argc==5,"ref candidate clip frames");
    int limit=atoi(argv[4]);
    setvbuf(stdout,NULL,_IONBF,0);
    setenv("NVENCVT_LOG","1",1);
    setenv("NVDEC_MAIN10_REUSE","1",1);
    setenv("NVDEC_MAIN10_LOCAL","1",1);
    for(int k=0;k<2;k++){
        void *lib=dlopen(argv[k+1],RTLD_NOW|RTLD_LOCAL);
        check(lib!=NULL,"dlopen");
        factories[k]=dlsym(lib,"NVDecVT_CreateInstance");
        OSStatus (*reg)(int,unsigned)=dlsym(lib,"NVEncVT_RegisterCodecs");
        check(reg && factories[k] && !reg(1200,1),"register");
    }
    check(factories[0]!=factories[1],"separate decoder libraries");
    OSStatus (*install)(FourCharCode,CFDictionaryRef,void*)=dlsym(RTLD_DEFAULT,"VTRegisterVideoDecoderWithInfo");
    NSDictionary *info=@{@"CMClassImplementationID":@"org.nvenc.test.fullcheck",@"CMClassImplementationName":@"Main10 comparison",@"VTRating":@1000000,@"VTIsHardwareAccelerated":@YES};
    check(install && !install(kCMVideoCodecType_HEVC,(__bridge CFDictionaryRef)info,(void *)makeInstance),"install");
    AVAsset *asset=[AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:@(argv[3])] options:nil];
    AVAssetTrack *trk=[asset tracksWithMediaType:AVMediaTypeVideo].firstObject;
    AVAssetReader *reader=[AVAssetReader assetReaderWithAsset:asset error:nil];
    AVAssetReaderTrackOutput *output=[AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:trk outputSettings:nil];
    [reader addOutput:output];
    check([reader startReading],"reader");
    VTDecompressionOutputCallbackRecord cb={receive,NULL};
    VTDecompressionSessionRef vt[2]={NULL,NULL};
    NSDictionary *spec=@{(id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder:@YES};
    NSDictionary *attrs=@{@"IOSurfaceCoreAnimationCompatibility":@YES};
    enum { batch=6 };
    Result frames[2][batch]={0};int n=0,used=0;uint64_t bytes=0;BOOL done=NO;
    while(!done) @autoreleasepool {
        CMSampleBufferRef s=(limit && n>=limit)?NULL:[output copyNextSampleBuffer];
        if(s && CMSampleBufferGetNumSamples(s)) {
            if (!n) for(int k=0;k<2;k++) {
                creating=k;
                check(!VTDecompressionSessionCreate(NULL,CMSampleBufferGetFormatDescription(s),(__bridge CFDictionaryRef)spec,(__bridge CFDictionaryRef)attrs,&cb,&vt[k])&&vt[k]&&created[k]==1,"session");
            }
            for(int k=0;k<2;k++) {
                creating=k;
                check(!VTDecompressionSessionDecodeFrame(vt[k],s,kVTDecodeFrame_EnableAsynchronousDecompression,&frames[k][used],NULL),"decode");
            }
            ++n;++used;
        }
        if (s) CFRelease(s);else done=YES;
        if ((used==batch||done)&&used){
            for(int k=0;k<2;k++)check(!VTDecompressionSessionWaitForAsynchronousFrames(vt[k]),"drain");
            for(int i=0;i<used;i++)bytes+=compare(&frames[0][i],&frames[1][i],n-used+i);
            if(n%600==0)printf("verified %d\n",n);
            memset(frames,0,sizeof frames);used=0;
        }
    }
    if(limit)[reader cancelReading];else check(reader.status==AVAssetReaderStatusCompleted,"end");
    check(n>0 && created[0]==1 && created[1]==1,"session count");
    for(int k=0;k<2;++k){VTDecompressionSessionInvalidate(vt[k]);CFRelease(vt[k]);}
    printf("PASS frames=%d plane_bytes=%llu callbacks=%d PTS and visible luma and chroma match\n",n,(unsigned long long)bytes,2*n);
    return 0;
}}
