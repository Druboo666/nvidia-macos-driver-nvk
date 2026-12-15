#include <cassert>
#include <cstdio>
#include <cstring>
#include "nvrmfb_t2751u.h"

struct Timing {
    unsigned refreshRate, pixelClockHz, hVisible, hSyncStart, hSyncEnd, hTotal, hSkew;
    unsigned vVisible, vSyncStart, vSyncEnd, vTotal;
    struct { unsigned interlaced, doubleScan, hSyncPos, hSyncNeg, vSyncPos, vSyncNeg; } flags;
};
struct Detail {
    unsigned long long pixelClock, minPixelClock, maxPixelClock;
    unsigned horizontalActive, horizontalBlanking, horizontalSyncOffset, horizontalSyncPulseWidth;
    unsigned verticalActive, verticalBlanking, verticalSyncOffset, verticalSyncPulseWidth;
    unsigned horizontalSyncConfig, verticalSyncConfig;
};
struct NvKmsKapiDisplayMode { Timing timings; char name[32]; };
struct NvKmsKapiRequestedModeSetConfig {
    struct { struct { NvKmsKapiDisplayMode mode; } modeSetConfig; } headRequestedConfig[2];
};
struct NvKmsKapiModeSetReplyConfig { unsigned value; };
static const Timing native = {59997,533250000,3840,3888,3920,4000,0,2160,2163,2168,2222,{0,0,1,0,0,1}};
static const Timing secondary = {75000,175500000,1920,2008,2052,2080,0,1080,1084,1089,1125,{0,0,0,1,1,0}};
static const Detail original = {533250000,533250000,533250000,3840,160,48,32,2160,62,3,5,1,0};
static unsigned NVRMFB_T2751U_60;
static int gNDpy = 2;
static struct { bool mst; } gDpy[2];
static unsigned calls, deny, trimCalls, denyTrim;
static bool fatalTrim;
static bool validate(int, int, const NvKmsKapiDisplayMode *m)
{
    if (nvrmT2751UTiming(m->timings,true,true)) {
        assert(!calls && !trimCalls);
        return ++trimCalls != denyTrim;
    }
    assert(nvrmT2751UTiming(m->timings, true) && calls == 0);
    ++calls;
    return deny != calls;
}
using NvBool = bool;
static unsigned advertised = 3;
static int modeAt(int, int, unsigned index, NvKmsKapiDisplayMode *mode, NvBool *valid, NvBool *preferred)
{
    assert(index <= 4);
    if (index == 4) return 0;
    *mode = {index == 0 ? secondary : native, "panel"};
    if (index == 2) nvrmT2751UClock(mode->timings, true);
    if (index == 3) nvrmT2751UClock(mode->timings,true,true);
    *valid = index == 0 || (advertised & (index == 3 ? 4 : index));
    *preferred = index == 1;
    return 1;
}
static struct Kms {
    bool (*validateDisplayMode)(int,int,const NvKmsKapiDisplayMode *);
    decltype(&modeAt) getDisplayMode;
} driver = {validate,modeAt};
enum { NV_FALSE = 0, NV_TRUE = 1 };
static void nvu_zero(void *p, unsigned size) { memset(p, 0, size); }
struct NVRMNVDAFramebuffer {
    bool fT2751UAttempted = false, fT2751UActive = false;
    unsigned fIndex = 0, fHead = 0;
    bool fInternal = false, fStandby = false, fDpyLost = false, fConsoleAperture = false;
    bool fHidden = false, fSurActive = false, fSurBuilding = false, fDviModeValidation = false;
    bool fHdrActive = false, fVrrOn = false, fHaveKmsMode = true;
    int fDev = 1, fDisplay = 1;
    Kms *fKms = &driver;
    NvKmsKapiDisplayMode fKmsMode = {native, "panel"}, fBootMode = fKmsMode;
    unsigned char fEdid[384] = {};
    unsigned fEdidSize = 256, result = 0, trimResult = 0, modes = 0;
    bool fT2751UTrimmed = false, fSubmissionFaulted = false;
    bool tryT2751UTiming(NvKmsKapiRequestedModeSetConfig *, NvKmsKapiModeSetReplyConfig *);
    void setProperty(const char *key, unsigned long long value, unsigned) {
        if (!strcmp(key,"NVRMT2751UTrimResult")) trimResult = (unsigned)value;
        if (!strcmp(key,"NVRMT2751U60Modes")) modes = (unsigned)value;
        if (!strcmp(key,"NVRMT2751U60Result")) result = (unsigned)value;
    }
    void setT2751UTiming(bool value) {
        assert(value && (fT2751UTrimmed ? trimCalls==3 && !denyTrim : calls==3 && !deny));
        fT2751UActive = value;
        nvrmT2751UClock(fBootMode.timings, value, fT2751UTrimmed);
    }
    bool submitConfig(NvKmsKapiRequestedModeSetConfig *cfg, NvKmsKapiModeSetReplyConfig *reply,
                      int commit, bool bootstrap) {
        assert(bootstrap && !reply->value);
        if (nvrmT2751UTiming(cfg->headRequestedConfig[0].modeSetConfig.mode.timings,true,true)) {
            assert(!calls && trimCalls == (unsigned)(commit ? 2 : 1));
            assert(!strcmp(cfg->headRequestedConfig[0].modeSetConfig.mode.name,"panel"));
            reply->value=++trimCalls;
            if (fatalTrim && trimCalls==denyTrim) fSubmissionFaulted=true;
            return denyTrim!=trimCalls;
        }
        assert(calls == (unsigned)(commit ? 2 : 1));
        assert(nvrmT2751UTiming(cfg->headRequestedConfig[0].modeSetConfig.mode.timings,true));
        assert(!strcmp(cfg->headRequestedConfig[0].modeSetConfig.mode.name,"panel"));
        ++calls;
        reply->value = calls;
        return deny != calls;
    }
};
#include "clock_attempt.inc"

static unsigned fingerprint(const unsigned char *data) {
    unsigned hash = 2166136261u;
    for (unsigned i=0; i<256; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}
static void finish(unsigned char *data) {
    unsigned sum = 0;
    for (unsigned i=0; i<127; ++i) sum += data[i];
    data[127] = (unsigned char)(0u-sum);
}
static void attempt(NVRMNVDAFramebuffer fb, unsigned failure, bool eligible) {
    NvKmsKapiRequestedModeSetConfig req = {};
    NvKmsKapiModeSetReplyConfig rep = {};
    req.headRequestedConfig[0].modeSetConfig.mode = {native,"panel"};
    req.headRequestedConfig[1].modeSetConfig.mode = {secondary,"side"};
    const auto saved = req;
    deny = failure;
    calls = 0;
    bool ok = fb.tryT2751UTiming(&req, &rep);
    assert(ok == (eligible && !failure));
    assert(fb.fT2751UActive == ok && fb.fT2751UAttempted == eligible);
    assert(calls == (eligible ? (failure ? failure : 3) : 0));
    assert(!memcmp(&fb.fKmsMode.timings, &native, sizeof native));
    assert(!memcmp(&req.headRequestedConfig[1], &saved.headRequestedConfig[1], sizeof req.headRequestedConfig[1]));
    if (ok) {
        assert(fb.result == (unsigned)NvrmT2751UResult::Applied);
        assert(nvrmT2751UTiming(fb.fBootMode.timings,true));
        assert(!fb.tryT2751UTiming(&req,&rep));
    } else {
        assert(!memcmp(&saved,&req,sizeof req) && !rep.value);
        assert(!memcmp(&fb.fBootMode.timings, &native, sizeof native));
        if (eligible) assert(fb.result==failure && !fb.tryT2751UTiming(&req,&rep));
    }
}
static void extendedAttempt(NVRMNVDAFramebuffer fb,unsigned valid,unsigned fail,unsigned failNominal,bool fault) {
    calls=0;trimCalls=0;deny=failNominal;denyTrim=fail;
    fatalTrim=fault;advertised=valid;
    NvKmsKapiRequestedModeSetConfig cfg={};
    NvKmsKapiModeSetReplyConfig reply={};
    cfg.headRequestedConfig[0].modeSetConfig.mode={native,"panel"};
    cfg.headRequestedConfig[1].modeSetConfig.mode={secondary,"side"};
    const auto saved=cfg;
    const bool ok=fb.tryT2751UTiming(&cfg,&reply);
    const bool attempted=(valid&3)==3;
    const bool tuned=valid==7 && !fail;
    const bool fatal=fault && valid==7 && fail>=2;
    const bool nominal=attempted && !tuned && !fatal;
    const bool success=tuned || (nominal && !failNominal);
    assert(fb.modes==valid && fb.fT2751UAttempted);
    assert(ok==success && fb.fT2751UActive==success && fb.fT2751UTrimmed==tuned);
    assert(fb.fSubmissionFaulted==fatal);
    assert(trimCalls==(valid==7 ? (fail?fail:3) : 0));
    assert(calls==(nominal ? (failNominal?failNominal:3) : 0));
    assert(!memcmp(&saved.headRequestedConfig[1],&cfg.headRequestedConfig[1],sizeof cfg.headRequestedConfig[1]));
    assert(!memcmp(&fb.fKmsMode.timings,&native,sizeof native));
    if (valid==7) assert(fb.trimResult==(fail ? fail : (unsigned)NvrmT2751UResult::Applied));
    if (ok) {
        assert(fb.result==(unsigned)NvrmT2751UResult::Applied && reply.value==3);
        assert(nvrmT2751UTiming(fb.fBootMode.timings,true,tuned));
        assert(nvrmT2751UTiming(cfg.headRequestedConfig[0].modeSetConfig.mode.timings,true,tuned));
    } else {
        assert(!memcmp(&saved,&cfg,sizeof cfg) && reply.value==0);
        assert(!memcmp(&fb.fBootMode.timings,&native,sizeof native));
    }
    assert(!fb.tryT2751UTiming(&cfg,&reply));
}
static void extensionTests(NVRMNVDAFramebuffer panel,const unsigned char *raw) {
    auto e=panel.fEdid;
    e[126]=2;finish(e);
    const unsigned char payload[] = {
        0x70,0x20,0x79,0x04,0x00,0x22,0x00,0x14,0x1d,0x23,0x08,0x04,
        0xff,0x0e,0x9f,0x00,0x2f,0x80,0x1f,0x00,0x6f,0x08,0x3d,0x00,
        0x02,0x00,0x04,0x00
    };
    memcpy(e+256,payload,sizeof payload);
    unsigned sum=0;
    for(unsigned i=257;i<382;i++)sum+=e[i];
    e[382]=(unsigned char)(0u-sum);
    finish(e+256);
    panel.fEdidSize=384;
    assert(nvrmT2751USupplement(e,384,NVRMFB_T2751U_60));
    assert(nvrmT2751UOverride(raw,256,e,384,NVRMFB_T2751U_60));
    assert(!nvrmT2751UOverride(raw,256,e,383,NVRMFB_T2751U_60));
    assert(!nvrmT2751UOverride(raw,256,e,384,NVRMFB_T2751U_60^1));
    for (unsigned i=0;i<384;i++) {
        auto damaged=panel;
        damaged.fEdid[i]^=1;
        assert(!nvrmT2751UOverride(raw,256,damaged.fEdid,384,NVRMFB_T2751U_60));
        if ((i%128)!=127) {
            finish(damaged.fEdid+(i/128)*128);
            assert(!nvrmT2751UOverride(raw,256,damaged.fEdid,384,NVRMFB_T2751U_60));
        }
    }
    for(unsigned modes=0;modes<8;modes++)
        for(unsigned fail=0;fail<4;fail++)
            for(unsigned fallback=0;fallback<4;fallback++)
                for(unsigned fault=0;fault<2;fault++)
                    extendedAttempt(panel,modes,fail,fallback,fault);
    Timing t=native;
    nvrmT2751UClock(t,true,true);assert(t.pixelClockHz==533278000 && t.refreshRate==60000);
    nvrmT2751UClock(t,true);assert(t.pixelClockHz==533280000);
    nvrmT2751UClock(t,false);assert(!memcmp(&t,&native,sizeof t));
    Detail d=original;
    assert(nvrmT2751UDetail(d,true,true) && d.pixelClock==533278000);
    assert(nvrmT2751UDetail(d,true) && d.pixelClock==533280000);
    assert(nvrmT2751UDetail(d,false) && !memcmp(&d,&original,sizeof d));
    t=secondary;nvrmT2751UClock(t,true,true);assert(!memcmp(&t,&secondary,sizeof t));
    fatalTrim=false;denyTrim=trimCalls=deny=calls=0;advertised=3;
    puts("PASS 384 corruptions, 256 validation and fallback combinations, exact clock transitions and secondary isolation");
}
int main(int argc, char **) {
    NVRMNVDAFramebuffer f;
    auto e = f.fEdid;
    if (argc>1) assert(fread(e,1,256,stdin)==256);
    else {
        e[8]=0x21; e[9]=0x63; e[10]=0x51; e[11]=0x27;
        e[54]=0x4d; e[55]=0xd0; e[126]=1;
        e[128]=2; e[129]=3; e[130]=38; e[131]=0x74;
        finish(e); finish(e+128);
    }
    NVRMFB_T2751U_60=fingerprint(e);
    assert(nvrmT2751USink(e,256,NVRMFB_T2751U_60));
    assert(!nvrmT2751USink(e,128,NVRMFB_T2751U_60));
    assert(!nvrmT2751USink(nullptr,256,NVRMFB_T2751U_60));
    assert(!nvrmT2751USink(e,256,0));
    assert(!nvrmT2751USink(e,256,NVRMFB_T2751U_60^1));
    for (int i=0; i<256; ++i) {
        e[i]^=1;
        assert(!nvrmT2751USink(e,256,fingerprint(e)));
        e[i]^=1;
    }
    attempt(f,0,false);
    unsigned char raw[256];
    memcpy(raw,e,sizeof raw);
    memcpy(e+220,e+54,18);
    e[220]=0x50;
    finish(e+128);
    assert(nvrmT2751USupplement(e,256,NVRMFB_T2751U_60));
    assert(!nvrmT2751USupplement(raw,256,NVRMFB_T2751U_60));
    assert(!nvrmT2751USupplement(e,255,NVRMFB_T2751U_60));
    assert(!nvrmT2751USupplement(nullptr,256,NVRMFB_T2751U_60));
    assert(nvrmT2751UOverride(raw,256,e,256,NVRMFB_T2751U_60));
    extensionTests(f,raw);
    assert(!nvrmT2751UOverride(raw,256,e,256,NVRMFB_T2751U_60^1));
    assert(!nvrmT2751UOverride(raw,256,raw,256,NVRMFB_T2751U_60));
    raw[42]^=1; finish(raw);
    assert(!nvrmT2751UOverride(raw,256,e,256,NVRMFB_T2751U_60));
    raw[42]^=1; finish(raw);
    for (unsigned i=0; i<256; ++i) {
        auto changed=f;
        changed.fEdid[i]^=1;
        assert(!nvrmT2751USupplement(changed.fEdid,256,NVRMFB_T2751U_60));
        if (i%128==127) continue;
        finish(changed.fEdid+(i/128)*128);
        assert(!nvrmT2751USupplement(changed.fEdid,256,NVRMFB_T2751U_60));
        assert(!nvrmT2751UOverride(raw,256,changed.fEdid,256,NVRMFB_T2751U_60));
    }
    for (advertised=0; advertised<3; ++advertised) {
        auto unmatched=f;
        NvKmsKapiRequestedModeSetConfig req={};
        req.headRequestedConfig[0].modeSetConfig.mode={native,"panel"};
        NvKmsKapiModeSetReplyConfig rep={};
        const auto before=req;
        assert(!unmatched.tryT2751UTiming(&req,&rep));
        assert(unmatched.result==(unsigned)NvrmT2751UResult::NotEnumerated);
        assert(!calls && !rep.value && !unmatched.fT2751UActive && !memcmp(&before,&req,sizeof req));
    }
    for (unsigned i=0; i<4; ++i) attempt(f,i,true);
    for (unsigned i=0; i<18; ++i) {
        auto bad=f;
        switch(i) {
        case 0: bad.fHead=1; break;
        case 1: bad.fIndex=1; break;
        case 2: bad.fInternal=true; break;
        case 3: bad.fStandby=true; break;
        case 4: bad.fDpyLost=true; break;
        case 5: bad.fConsoleAperture=true; break;
        case 6: bad.fHidden=true; break;
        case 7: bad.fSurActive=true; break;
        case 8: bad.fSurBuilding=true; break;
        case 9: bad.fDviModeValidation=true; break;
        case 10: bad.fHdrActive=true; break;
        case 11: bad.fVrrOn=true; break;
        case 12: bad.fHaveKmsMode=false; break;
        case 13: bad.fKms=nullptr; break;
        case 14: bad.fDev=0; break;
        case 15: bad.fDisplay=0; break;
        case 16: bad.fEdid[43]^=1; break;
        case 17: bad.fEdidSize=128; break;
        }
        attempt(bad,0,false);
    }
    gDpy[0].mst=true; attempt(f,0,false); gDpy[0].mst=false;
    gNDpy=0; attempt(f,0,false); gNDpy=2;
    unsigned members[]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    for (auto idx : members) {
        Timing t=native;
        static_assert(sizeof t==sizeof members);
        reinterpret_cast<unsigned char *>(&t)[idx*sizeof(unsigned)]^=1;
        assert(!nvrmT2751UTiming(t,false));
        auto changed=t;
        nvrmT2751UClock(changed,true);
        assert(!memcmp(&t,&changed,sizeof t));
    }
    Timing t=native;
    nvrmT2751UClock(t,true);
    assert(t.pixelClockHz==533280000 && t.refreshRate==60000);
    nvrmT2751UClock(t,false);
    assert(!memcmp(&t,&native,sizeof t));
    t=secondary; nvrmT2751UClock(t,true);
    assert(!memcmp(&t,&secondary,sizeof t));
    Detail d=original;
    assert(nvrmT2751UDetail(d,true));
    assert(d.maxPixelClock==533280000 && d.minPixelClock==d.maxPixelClock && d.pixelClock==d.maxPixelClock);
    assert(nvrmT2751UDetail(d,false) && !memcmp(&d,&original,sizeof d));
    d.horizontalActive=1920;
    assert(!nvrmT2751UDetail(d,true));
    printf("PASS fingerprint %08x, native + supplemental EDID corruption, missing and ineligible modes, refusal, commit and timing restoration\n",NVRMFB_T2751U_60);
}
