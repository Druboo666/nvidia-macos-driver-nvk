#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <CommonCrypto/CommonDigest.h>
#include <dlfcn.h>
#include <unistd.h>
#import <IOSurface/IOSurface.h>
#include <stdatomic.h>
#include <string.h>

static OSStatus (*factory)(FourCharCode, CFAllocatorRef, void **);
static unsigned created;

static OSStatus isolated(FourCharCode codec, CFAllocatorRef allocator, void **out)
{
    ++created;
    return factory(codec, allocator, out);
}

static void require(BOOL ok, const char *message)
{
    if (!ok) { fprintf(stderr, "%s\n", message); exit(2); }
}

enum { Frames = 32 };
typedef struct { unsigned char sha[CC_SHA256_DIGEST_LENGTH]; int64_t pts; unsigned seen; } Result;

static CVPixelBufferRef held[32];
static Result originals[32];
static atomic_uint count;
static int currentPass;
static unsigned limit;
static void read_hash(CVPixelBufferRef pb,unsigned char *digest)
{
    require(!CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly), "lock");
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    for (int p=0; p<2; ++p) {
        const uint8_t *base = CVPixelBufferGetBaseAddressOfPlane(pb,p);
        size_t stride = CVPixelBufferGetBytesPerRowOfPlane(pb,p);
        size_t rows = 2160u >> p;
        require(base && stride >= 7680 && CVPixelBufferGetHeightOfPlane(pb,p) == rows, "plane");
        for (size_t i=0; i<rows; ++i) CC_SHA256_Update(&sha, base+i*stride, 7680);
    }
    CC_SHA256_Final(digest, &sha);
    require(!CVPixelBufferUnlockBaseAddress(pb,kCVPixelBufferLock_ReadOnly), "unlock");
}

static void verify_held(void)
{
    for(unsigned k=0;k<limit;++k) {
        unsigned char sha[CC_SHA256_DIGEST_LENGTH];
        require(held[k] != NULL,"held buffer missing");
        read_hash(held[k],sha);
        require(!memcmp(sha,originals[k].sha,sizeof sha),"held pixels modified");
    }
}

static void receive(void *ctx, void *tag, OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef pb, CMTime pts, CMTime duration)
{
    require(!status && pb && !(flags & kVTDecodeInfo_FrameDropped), "decoded frame missing");
    require(CVPixelBufferGetPixelFormatType(pb) == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange &&
            CVPixelBufferGetPlaneCount(pb) == 2 && CVPixelBufferGetWidth(pb) == 3840 && CVPixelBufferGetHeight(pb) == 2160, "unexpected pixel format");
    Result *r = tag;
    require(!r->seen++, "duplicate output");
    r->pts = CMTimeConvertScale(pts, 60000, kCMTimeRoundingMethod_Default).value;
    read_hash(pb,r->sha);
    IOSurfaceRef surface=CVPixelBufferGetIOSurface(pb);
    require(surface!=NULL,"missing IOSurface");
    unsigned index=atomic_fetch_add(&count,1);
    if(currentPass==0 && index<limit) {
        held[index]=CVPixelBufferRetain(pb);
        originals[index]=*r;
    }
    if(currentPass==1 || currentPass==2) {
        for(unsigned k=0;k<limit;++k)
            require(IOSurfaceGetID(surface)!=IOSurfaceGetID(CVPixelBufferGetIOSurface(held[k])),"held surface checked out");
    }
}

static void decode(NSArray *samples, NSUInteger start, unsigned pass)
{
    currentPass=pass;
    atomic_store(&count,0);
    Result result[Frames] = {0};
    VTDecompressionOutputCallbackRecord cb = { receive, NULL };
    NSDictionary *spec = @{(id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder:@YES};
    NSDictionary *attrs = @{@"IOSurfaceCoreAnimationCompatibility":@YES};
    CMFormatDescriptionRef fmt = CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)samples[start]);
    VTDecompressionSessionRef vt = NULL;
    unsigned prior = created;
    require(!VTDecompressionSessionCreate(NULL,fmt,(__bridge CFDictionaryRef)spec,(__bridge CFDictionaryRef)attrs,&cb,&vt) &&
            vt && created == prior+1, "candidate not selected");
    for (unsigned i=0; i<Frames; ++i)
        require(!VTDecompressionSessionDecodeFrame(vt,(__bridge CMSampleBufferRef)samples[start+i],
            kVTDecodeFrame_EnableAsynchronousDecompression,&result[i],NULL), "decode");
    require(!VTDecompressionSessionWaitForAsynchronousFrames(vt), "drain");
    VTDecompressionSessionInvalidate(vt);
    CFRelease(vt);
    for (unsigned i=0; i<Frames; ++i) {
        require(result[i].seen == 1, "missing callback");
        printf("%u,%u,%lld,",pass,i,(long long)result[i].pts);
        for (unsigned j=0; j<sizeof result[i].sha; ++j) printf("%02x", result[i].sha[j]);
        putchar('\n');
    }
}

int main(int argc, char **argv) { @autoreleasepool {
    require(argc==3, "usage: vt_main10_pool_holds LIBRARY MAIN10_MOV_WITH_TWO_IDR_GROUPS");
    void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    require(lib!=NULL,"codec library");
    OSStatus (*registrar)(int,unsigned) = dlsym(lib,"NVEncVT_RegisterCodecs");
    factory=dlsym(lib,"NVDecVT_CreateInstance");
    OSStatus (*install)(FourCharCode, CFDictionaryRef, void *) = dlsym(RTLD_DEFAULT,"VTRegisterVideoDecoderWithInfo");
    NSDictionary *info=@{@"CMClassImplementationID":@"org.nvenc.test.restart",@"CMClassImplementationName":@"Main10 restart",
                         @"VTRating":@1000000,@"VTIsHardwareAccelerated":@YES};
    require(factory && registrar && install && !registrar(1200,1) &&
            !install(kCMVideoCodecType_HEVC,(__bridge CFDictionaryRef)info,(void *)isolated),"register");
    AVAsset *movie = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:@(argv[2])] options:nil];
    AVAssetTrack *track = [movie tracksWithMediaType:AVMediaTypeVideo].firstObject;
    AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:movie error:nil];
    AVAssetReaderTrackOutput *out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil];
    [reader addOutput:out];
    require([reader startReading],"reader");
    NSMutableArray *samples=[NSMutableArray array];
    while (samples.count<2*Frames) {
        CMSampleBufferRef sb=[out copyNextSampleBuffer];
        require(sb!=NULL,"two groups required");
        NSArray *a=(__bridge NSArray *)CMSampleBufferGetSampleAttachmentsArray(sb,NO);
        if (CMSampleBufferGetNumSamples(sb) && (samples.count%Frames || ![a.firstObject[(__bridge NSString *)kCMSampleAttachmentKey_NotSync] boolValue]))
            [samples addObject:(__bridge id)sb];
        CFRelease(sb);
    }
    [reader cancelReading];
    limit=getenv("HOLD_FRAMES") ? (unsigned)atoi(getenv("HOLD_FRAMES")) : 30;
    require(limit<=Frames,"hold limit");
    decode(samples,0,0);
    decode(samples,Frames,1);
    decode(samples,0,2);
    verify_held();
    for(unsigned i=0;i<limit;++i){CVPixelBufferRelease(held[i]);held[i]=NULL;}
    fprintf(stderr,"checked %u held surfaces and full pixel hashes across two subsequent opens\n",limit);
    usleep(500000);
    decode(samples,Frames,3);
    usleep(500000);
    return 0;
}}
