#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile
import os

root = Path(__file__).resolve().parents[1]
source = (root / 'plugin/NVMTLObjects.m').read_text()
assert 'nvmtl_stream_host_input(b->_b.map, b->_b.size, b->_hostPtr, b->_hostLen)' in source
program = r'''
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include "nvmtl_ws_host_stream.h"
int main(void) {
    const size_t len = 1u << 20;
    const size_t page = (size_t)getpagesize();
    const size_t avail = len + page;
    const size_t allocated = avail + page;
    unsigned char *x = mmap(0,allocated,PROT_READ|PROT_WRITE,MAP_ANON|MAP_PRIVATE,-1,0);
    unsigned char *y = mmap(0,allocated,PROT_READ|PROT_WRITE,MAP_ANON|MAP_PRIVATE,-1,0);
    assert(x!=MAP_FAILED && y!=MAP_FAILED);
    assert(!mprotect(x+avail,page,PROT_NONE) && !mprotect(y+avail,page,PROT_NONE));
    int want = 0;
#if defined(__x86_64__)
    want = __builtin_cpu_supports("avx2") && getenv("EXPECT") && !strcmp(getenv("EXPECT"),"1");
#endif
    for(size_t n=0;n<avail;n++)x[n]=(unsigned char)(n*93u+17u);
    memset(y,31,avail);
    assert(!nvmtl_stream_host_input(y,len,x,len-1));
    assert(!nvmtl_stream_host_input(y,len-1,x,len));
    assert(!nvmtl_stream_host_input(y+1,len,x,len));
    assert(!nvmtl_stream_host_input(y,len,y+1,len));
    assert(!nvmtl_stream_host_input(y,len,0,len));
    assert(!nvmtl_stream_host_input(y,len,(void *)(UINTPTR_MAX-10),len));
    assert(!nvmtl_stream_host_input((void *)(UINTPTR_MAX-63),len,x,len));
    assert(!nvmtl_stream_host_input(0,len,x,len));
    for(size_t t=0;t<163;t++){
        const size_t n=len+t;
        unsigned char *src=x+avail-n;
        src[t]^=55;
        memset(y,31,avail);
        assert(nvmtl_stream_host_input(y,n,src,n)==want);
        if(want)assert(!memcmp(y,src,n));
        for(size_t k=want?n:0;k<avail;k++)assert(y[k]==31);
    }
    assert(nvmtl_stream_host_input(y+page,len,x+page,len)==want);
    if(want)assert(!memcmp(y+page,x+page,len));
    assert(!munmap(y,allocated) && !munmap(x,allocated));
    printf("PASS host upload enabled=%d, protected ends, alignment, overlap, exact tails and opt-in\n",want);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    work=Path(tmp)
    (work/'host.c').write_text(program)
    exe=work/'HostInputTest'
    subprocess.run(['clang','-O2','-Wall','-Werror','-fsanitize=address,undefined','-I',str(root/'plugin'),str(work/'host.c'),'-o',str(exe)],check=True)
    for selected in ['', 'NotHostInputTest', exe.name]:
        env=dict(os.environ,NVMTL_WS_STREAM_INPUT=selected,EXPECT='1' if selected==exe.name else '0')
        subprocess.run([str(exe)],check=True,env=env)
