#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <CommonCrypto/CommonDigest.h>
#include <dlfcn.h>
#include <unistd.h>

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

static void receive(void *ctx, void *tag, OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef pb, CMTime pts, CMTime duration)
{
    require(!status && pb && !(flags & kVTDecodeInfo_FrameDropped), "decoded frame missing");
    require(CVPixelBufferGetPixelFormatType(pb) == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange &&
            CVPixelBufferGetPlaneCount(pb) == 2 && CVPixelBufferGetWidth(pb) == 3840 && CVPixelBufferGetHeight(pb) == 2160, "unexpected pixel format");
    Result *r = tag;
    require(!r->seen++, "duplicate output");
    r->pts = CMTimeConvertScale(pts, 60000, kCMTimeRoundingMethod_Default).value;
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
    CC_SHA256_Final(r->sha, &sha);
    require(!CVPixelBufferUnlockBaseAddress(pb,kCVPixelBufferLock_ReadOnly), "unlock");
}

static void decode(NSArray *samples, NSUInteger start, unsigned pass)
{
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
    require(argc==3, "usage: vt_main10_restart LIBRARY MAIN10_MOV_WITH_TWO_IDR_GROUPS");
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
    decode(samples,0,0);
    decode(samples,Frames,1);
    decode(samples,0,2);
    usleep(500000);
    decode(samples,Frames,3);
    usleep(500000);
    return 0;
}}
