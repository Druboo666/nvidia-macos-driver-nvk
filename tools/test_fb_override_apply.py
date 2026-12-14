#!/usr/bin/env python3
import subprocess
import tempfile
from pathlib import Path

fb = Path(__file__).resolve().parents[1] / "kexts/NVRMFB/fb"
source = (fb / "nvrm-fb.cpp").read_text()
begin = source.index("static NvBool nvrmDynamicDisplayInfo(")
query = source[begin:source.index("\n}\n", begin) + 3]
test = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include "nvrm-fb-safety.h"

using NvU8 = uint8_t;
using NvU16 = uint16_t;
using NvBool = bool;
constexpr bool NV_TRUE = true, NV_FALSE = false;
struct NvKmsKapiDevice {};
struct NvKmsKapiDynamicDisplayParams {
    unsigned handle;
    bool connected, overrideEdid;
    struct { unsigned bufferSize; NvU8 buffer[256]; } edid;
};
using Info = NvKmsKapiDynamicDisplayParams;
struct NvKmsKapiFunctionsTable { bool (*getDynamicDisplayInfo)(NvKmsKapiDevice *, Info *); };
static int state, queries, allocations;
static uint8_t product;
static void *IOMalloc(size_t n) {
    if (state == 1) return nullptr;
    ++allocations;
    return malloc(n);
}
static void IOFree(void *p, size_t n) { assert(n == sizeof(Info)); --allocations; free(p); }
static void nvu_zero(void *p, size_t n) { memset(p,0,n); }
static void nvu_copy(void *p, const void *q, size_t n) { memcpy(p,q,n); }
#define IOLog(...) ((void)0)
static void make(NvU8 *b, bool replacement) {
    memset(b,0,128);
    memset(b+1,255,6);
    b[8]=0x12; b[9]=0x34; b[10]=product; b[11]=0x56; b[40]=replacement;
    for(unsigned i=0;i<127;++i) b[127]-=b[i];
}
static bool nvrmRootFile(const char *p) {
    assert(strstr(p,product == 0x78 ? "1234-5678.bin" : "1234-5679.bin"));
    return state != 2;
}
static bool nvrmTrustedDisplayFile(const char *, NvU8 *out, unsigned n, unsigned *bytes) {
    assert(n==256);
    make(out,true); *bytes=128;
    if(state==3) out[43]^=1;
    if(state==4){++out[10];--out[127];}
    return state!=5;
}
static bool lookup(NvKmsKapiDevice *, Info *dd) {
    ++queries;
    assert(dd->handle==32);
    if(!dd->overrideEdid) {
        dd->connected=state!=6;
        make(dd->edid.buffer,false);dd->edid.bufferSize=state==7?120:128;
        return state!=8;
    }
    assert(dd->edid.buffer[40]==1);
    if(state==9) {dd->edid.buffer[40]=23; return false;}
    dd->connected=state!=10;
    if(state==11) ++dd->handle;
    if(state==12) dd->edid.buffer[30]^=1;
    return true;
}
''' + query + r'''
int main() {
    NvKmsKapiDevice dev;
    NvKmsKapiFunctionsTable api={lookup};
    for(state=0;state<=12;++state) for(product=0x78;product<=0x79;++product){
        Info dd={};dd.handle=32;queries=0;
        const bool ok=nvrmDynamicDisplayInfo(&api,&dev,&dd);
        assert(ok==(state!=8) && !allocations);
        assert(queries==((!state || state>=9)?2:1));
        assert(dd.handle==32 && dd.overrideEdid==(state==0));
        assert(dd.edid.buffer[10]==product && dd.edid.buffer[40]==(state==0));
    }
    unsigned delay=0;
    assert(!nvrmTryUntil([]{return false;},[&](unsigned k){delay+=k;},11,6) && delay==11);
    assert(nvrmScalerLoad(UINT32_MAX,UINT32_MAX,1,1,2)==~0ull);
    unsigned x=0,y=0;
    assert(!nvrmDsrSize(UINT32_MAX,100,1,UINT32_MAX,UINT32_MAX,&x,&y));
    assert(!nvrmRotatedDesktop(2560,1600,0,nullptr,&y));
    puts("PASS override acceptance and refusal, same-handle sink changes, allocation and gate bounds");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / 'check.cpp').write_text(test)
    subprocess.run(['clang++', '-std=c++17', '-fsanitize=address,undefined', '-Wall', '-Werror',
                    '-I', str(fb), str(p / 'check.cpp'), '-o', str(p / 'check')], check=True)
    subprocess.run([str(p / 'check')], check=True)
