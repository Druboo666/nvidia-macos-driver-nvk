#include <initializer_list>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "nvrmfb_t2751u.h"

using UInt64 = uint64_t;
using UInt32 = uint32_t;
using IODisplayModeID = unsigned;
using IOReturn = int;
enum { kModeId = 1, kIOScaleRotateFlags = 15, kIOTimingIDInvalid = 0,
       kIODetailedTimingValid = 1, kIOScalingInfoValid = 2,
       kIOReturnSuccess = 0, kIOReturnUnsupportedMode = -1 };
#define FBLOG(...) ((void)0)
struct NvKmsKapiDisplayModeTimings {
    unsigned refreshRate, pixelClockHz, hVisible, hSyncStart, hSyncEnd, hTotal, hSkew;
    unsigned vVisible, vSyncStart, vSyncEnd, vTotal;
    struct { unsigned interlaced, doubleScan, hSyncPos, hSyncNeg, vSyncPos, vSyncNeg; } flags;
};
struct Mode { NvKmsKapiDisplayModeTimings timings; };
struct IODetailedTimingInformationV2 {
    UInt64 pixelClock, minPixelClock, maxPixelClock;
    unsigned horizontalActive, horizontalBlanking, horizontalSyncOffset, horizontalSyncPulseWidth;
    unsigned verticalActive, verticalBlanking, verticalSyncOffset, verticalSyncPulseWidth;
    unsigned horizontalSyncConfig, verticalSyncConfig, signalConfig;
    unsigned detailedTimingModeID, verticalBlankingExtension, horizontalScaled, verticalScaled;
};
struct IOTimingInformation {
    unsigned appleTimingID, flags;
    struct { IODetailedTimingInformationV2 v2; } detailedInfo;
};
static void nvu_zero(void *v, size_t n) { memset(v,0,n); }
static void nvu_copy(void *d,const void *s,size_t n) { memcpy(d,s,n); }
static unsigned nvrmVrrBlankExtension(unsigned,unsigned,unsigned,unsigned) { return 4; }
static bool nvrmVrrListed(unsigned,unsigned) { return true; }
static constexpr Mode mode = {{60000,533278000,3840,3888,3920,4000,0,2160,2163,2168,2222,{0,0,1,0,0,1}}};
static constexpr IODetailedTimingInformationV2 exact = {533278000,533278000,533278000,3840,160,48,32,2160,62,3,5,1,0,1,2,0,0,0};
struct NVRMNVDAFramebuffer {
    bool fRotationEnabled = false, fT2751UAttempted = true, fT2751UActive = true, fT2751UTrimmed = true;
    bool fInternal = false, fStandby = false, fDpyLost = false, fHeadSlept = false, fHidden = false;
    bool fConsoleAperture = false, fSurActive = false, fSurBuilding = false, fVrrOn = false;
    bool fHdrActive = false, fSubmissionFaulted = false, fVrrSupported = false;
    unsigned fHead = 0, fIndex = 0, fTransform = 0, fVrrMinHz = 0, fVrrMaxHz = 0;
    unsigned vrrHdrRate(const IODetailedTimingInformationV2 &) const { return 0; }
    unsigned fCurId = kModeId, fBootW = 3840;
    Mode fMode=mode, fBootMode=mode;
    IODetailedTimingInformationV2 fDT[1]={exact}, fSurTiming=exact;
    bool inSurroundMode(unsigned m) const { return m==3; }
    int dtIndex(unsigned m) const { return m==2?0:-1; }
    IOReturn getTimingInfoForDisplayMode(IODisplayModeID,IOTimingInformation *);
};
#include "timing.inc"

static unsigned tests;
static void check(NVRMNVDAFramebuffer &fb,unsigned id,bool eligible,bool enabled){
    IOTimingInformation info={};
    const NVRMNVDAFramebuffer prior=fb;
    assert(fb.getTimingInfoForDisplayMode(id,&info)==0);
    assert(!memcmp(&fb,&prior,sizeof fb));
    const auto &d=info.detailedInfo.v2;
    const auto &raw = id==3 ? fb.fSurTiming : fb.fDT[0];
    const unsigned requested=id==1 ? (fb.fBootW?fb.fBootMode:fb.fMode).timings.pixelClockHz : raw.pixelClock;
    assert(d.pixelClock==requested);
    assert(d.minPixelClock==((enabled&&eligible)?533280000u:(id==1?requested:raw.minPixelClock)));
    assert(d.maxPixelClock==((enabled&&eligible)?533280000u:(id==1?requested:raw.maxPixelClock)));
    if (eligible&&enabled) {
        assert((d.horizontalActive+d.horizontalBlanking)*(d.verticalActive+d.verticalBlanking)==8888000u);
        const uint64_t ns=8888000ull*1000000000ull/d.minPixelClock;
        assert(ns==16666666);
        auto input=d;
        nvrmT2751URestoreVblInput(input);
        assert(input.minPixelClock==requested && input.maxPixelClock==requested);
    }
    ++tests;
}
int main(int argc,char **argv) {
    assert(argc==2);
    const bool enabled=std::atoi(argv[1])!=0;
    for(unsigned id: {1u,2u}) {
        for(int j=0;j<23;j++){
            NVRMNVDAFramebuffer fb;
            fb.fCurId=id;
            switch(j){
            case 0:break;
            case 1:fb.fT2751UAttempted=false;break;
            case 2:fb.fT2751UActive=false;break;
            case 3:fb.fT2751UTrimmed=false;break;
            case 4:fb.fIndex=1;break;
            case 5:fb.fHead=1;break;
            case 6:fb.fDpyLost=true;break;
            case 7:fb.fSurActive=true;break;
            case 8:fb.fVrrOn=true;break;
            case 9:fb.fHdrActive=true;break;
            case 10:fb.fStandby=true;break;
            case 11:fb.fInternal=true;break;
            case 12:fb.fHeadSlept=true;break;
            case 13:fb.fConsoleAperture=true;break;
            case 14:fb.fSurBuilding=true;break;
            case 15:fb.fSubmissionFaulted=true;break;
            case 16:fb.fCurId=9;break;
            case 17:fb.fMode.timings.pixelClockHz=533250000;break;
            case 18:fb.fMode.timings.pixelClockHz=533280000;break;
            case 19:fb.fRotationEnabled=true;fb.fTransform=1;break;
            case 20:fb.fHidden=true;break;
            case 21:fb.fMode.timings.flags.interlaced=1;break;
            case 22:fb.fBootW=0;break;
            }
            check(fb,id,j==0 || j==22,enabled);
        }
    }
    for(int j=0;j<10;j++) {
        NVRMNVDAFramebuffer fb;
        fb.fCurId=2;
        auto &d=fb.fDT[0];
        switch(j){
        case 0:d.minPixelClock--;break;
        case 1:d.maxPixelClock++;break;
        case 2:d.pixelClock=533250000;break;
        case 3:d.horizontalBlanking++;break;
        case 4:d.verticalSyncOffset++;break;
        case 5:d.signalConfig=4;break;
        case 6:d.horizontalSyncConfig=0;break;
        case 7:d.verticalSyncConfig=1;break;
        case 8:d.horizontalScaled=1920;d.verticalScaled=1080;break;
        case 9:d.signalConfig=0;break;
        }
        check(fb,2,j>=8,enabled);
    }
    NVRMNVDAFramebuffer fb;
    fb.fCurId=3;check(fb,3,false,enabled);
    fb.fCurId=1;fb.fBootMode.timings.pixelClockHz=533250000;check(fb,1,false,enabled);
    IOTimingInformation info={};
    assert(fb.getTimingInfoForDisplayMode(4,&info)==kIOReturnUnsupportedMode);
    assert(fb.getTimingInfoForDisplayMode(1,nullptr)==kIOReturnUnsupportedMode);
    printf("PASS %u reports, option=%d, KMS and cached timings unchanged\n",tests,enabled);
}
