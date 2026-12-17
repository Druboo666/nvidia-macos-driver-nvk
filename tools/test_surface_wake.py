from pathlib import Path
import argparse,os,re,subprocess,sys,tempfile
repo=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(repo/'tools/rotation'))
from test_support import method
parser=argparse.ArgumentParser()
parser.add_argument('--sanitizer',choices=('address','thread'),default='address')
args=parser.parse_args()
s=(repo/'kexts/NVRM/accel/nvrm-accel.cpp').read_text()
def verify_copy_sysctls(source):
    names=re.findall(r'NVACCEL_CNT\((nvaccel_iop_copy_\w+),',source)
    begin=source.index('sysctl_register_oid(&sysctl__debug_nvaccel_iop_copy_retry);')
    end=source.index('#endif',begin)
    region=source[begin:end]
    expected={f'nvaccel_iop_copy_peer{k}' for k in ('','_ok','_late_ok','_busy','_expired','_check')}
    expected.update(f'nvaccel_iop_copy_tail{k}_h{h}' for k in ('','_ok','_busy','_expired','_cancelled') for h in (0,1))
    assert expected.issubset(names)
    for name in set(names)-{'nvaccel_iop_copy_skip','nvaccel_iop_copy_us','nvaccel_iop_copy_unwritten'}:
        call=f'sysctl_register_oid(&sysctl__debug_{name});'
        assert names.count(name)==1 and source.count(call)==1 and region.count(call)==1,name
verify_copy_sysctls(s)
for suffix in ('','_ok','_late_ok','_busy','_expired','_check'):
    entry=f'sysctl_register_oid(&sysctl__debug_nvaccel_iop_copy_peer{suffix});'
    for replacement in ('',entry+entry):
        try:
            verify_copy_sysctls(s.replace(entry,replacement))
        except AssertionError:
            continue
        raise AssertionError(entry)
print('PASS copy retry OID registration with twelve missing and duplicate controls')
for suffix in ('','_ok','_busy','_expired','_cancelled'):
    for h in (0,1):
        entry=f'sysctl_register_oid(&sysctl__debug_nvaccel_iop_copy_tail{suffix}_h{h});'
        for replacement in ('',entry+entry):
            try:
                verify_copy_sysctls(s.replace(entry,replacement))
            except AssertionError:
                continue
            raise AssertionError(entry)
print('PASS ten tail counter registrations and twenty negative controls')
declarations=s[s.index('static int gSurfGpuOn ='):s.index('static IOLock *gSurfTransitionLock;')]
pieces=['static bool nvSurfOtherSleeping(','static void nvSurfPendOverflowReapLocked()', 'static void nvSurfPendOverflowAddLocked(', 'static bool nvSurfPendOverflowRemoveLocked(', 'static bool nvSurfMarkIf(', 'static bool nvSurfWaitReady(unsigned int id, bool keepPending)\n{','static int nvAccelSurfaceGpuOnSysctl SYSCTL_HANDLER_ARGS\n{']
operations='\n'.join(method(s,k) for k in pieces)
program=r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include <chrono>
#include <vector>
#include <cerrno>
#include <cstring>
using SInt64=int64_t;
enum { kMillisecondScale=1000000,THREAD_UNINT=0 };
struct IOLock {std::mutex m;};
static IOLock lock,transition;
static IOLock *nvSurfLock(){return &lock;}
static IOLock *nvSurfTransitionLock(){return &transition;}
static bool IOLockTryLock(IOLock *l){return l->m.try_lock();}
static void IOLockLock(IOLock *l){l->m.lock();}
static void IOLockUnlock(IOLock *l){l->m.unlock();}
static void OSAddAtomic64(SInt64 d,SInt64 *p){__atomic_fetch_add(p,d,__ATOMIC_RELAXED);}
static int gNmFrameTrace;
static void nvSurfWriterReset(){}
static void nvSurfWriterInvalidate(unsigned){}
static uint64_t nvSurfWriterGenerationFor(unsigned){return 0;}
static void nvSurfWriterInvalidateIfGeneration(unsigned,uint64_t){}
static std::atomic<uint64_t> ticks;
static uint64_t mach_absolute_time(){return ticks.load();}
static void clock_interval_to_deadline(unsigned n,unsigned scale,uint64_t *p){*p=ticks+n*scale;}
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t;}
struct Request { const int *newptr; };
#define SYSCTL_HANDLER_ARGS (void *oidp,Request *req)
static int sysctl_handle_int(void *,int *value,int,Request *req){*value=*req->newptr;return 0;}
struct Entry {std::condition_variable cv;unsigned generation=0;};
static std::unordered_map<void *,Entry> entries;
static std::condition_variable state;
static unsigned sleeps,wakes;
static void IOLockWakeup(IOLock *l,void *event,bool one){
    assert(l==&lock && event && !one);
    auto &e=entries[event];
    ++wakes;++e.generation;e.cv.notify_all();
}
static void IOLockSleepDeadline(IOLock *l,void *event,uint64_t deadline,unsigned){
    assert(l==&lock && event && deadline>ticks);
    std::unique_lock<std::mutex> g(l->m,std::adopt_lock);
    auto &e=entries[event];const unsigned before=e.generation;
    ++sleeps;state.notify_all();
    assert(e.cv.wait_for(g,std::chrono::seconds(4),[&]{return before!=e.generation;}));
    g.release();
}
'''+declarations+'\n'+operations+r'''
static void until(unsigned expected){
    std::unique_lock<std::mutex> g(lock.m);
    assert(state.wait_for(g,std::chrono::seconds(4),[&]{return sleeps>=expected;}));
}
static void setMode(int v){__atomic_store_n(&gSurfWakeScope,v,__ATOMIC_RELEASE);}
static void mark(unsigned id,bool pending){assert(nvSurfMarkIf(id,pending,false));}
static void fresh(){
    assert(!gSurfSleepCount);
    for(unsigned k=0;k<=kSurfCommon;k++)assert(!gSurfSleepers[k]);
    for(auto &v:gSurfPend)v={};
    for(auto &v:gSurfPendOverflow)v=0;
    gSurfPendOverflowUnknownUntil=0;
    gSurfGpuOn=1;
    ticks=1000;
    sleeps=0;wakes=0;
}
int main(){
    assert(!nvSurfOtherSleeping(1));
    gSurfPendLock=&lock;
    fresh();setMode(1);
    mark(17,true);assert(!nvSurfOtherSleeping(2));
    std::thread peer([]{assert(nvSurfWaitReady(17,true));});
    until(1);
    assert(!nvSurfOtherSleeping(0) && !nvSurfOtherSleeping(17) && !nvSurfOtherSleeping(273));
    assert(nvSurfOtherSleeping(2));
    IOLockLock(&lock);
    std::thread blocked([]{assert(!nvSurfOtherSleeping(2));});
    blocked.join();
    gSurfPendOverflowUnknownUntil=3000;
    IOLockUnlock(&lock);
    assert(!nvSurfOtherSleeping(2));
    IOLockLock(&lock);gSurfPendOverflowUnknownUntil=0;IOLockUnlock(&lock);
    setMode(0);assert(!nvSurfOtherSleeping(2));setMode(1);
    ticks+=3000000000ull;assert(!nvSurfOtherSleeping(2));ticks-=3000000000ull;
    mark(17,false);peer.join();
    assert(!nvSurfOtherSleeping(2));
    puts("PASS distinct GPU waiter required, lock contention, same bucket, disabled policy and overflow decline");
    for(int mode=0;mode<2;mode++){
        fresh();setMode(mode);
        const auto prior=gCntSurfAgain;
        std::atomic<unsigned> done{0};
        std::vector<std::thread> threads;
        for(unsigned k=0;k<8;k++){
            mark(k+1,true);
            threads.emplace_back([&,k]{assert(nvSurfWaitReady(k+1,true));++done;});
        }
        until(8);
        for(unsigned z=0;z<16;z++){
            mark(100+z,true);mark(100+z,false);
            if(!mode)until(8*(z+2));
        }
        assert(!done);
        for(unsigned k=0;k<8;k++)mark(k+1,false);
        for(auto &t:threads)t.join();
        assert(done==8 && gSurfSleepCount==0);
        if(mode)assert(sleeps==8 && gCntSurfAgain==prior);
        else assert(sleeps>=136 && gCntSurfAgain-prior>=128);
        std::printf("mode=%d waits=%u kernel_wakes=%u completed=%u\n",mode,sleeps,wakes,done.load());
    }
    for(int n=0;n<64;n++){
        fresh();setMode(1);
        mark(7,true);mark(263,true);
        std::atomic<unsigned> done{0};
        std::thread a([&]{assert(nvSurfWaitReady(7,true));++done;});
        std::thread b([&]{assert(nvSurfWaitReady(263,true));++done;});
        until(2);setMode(0);
        mark(7,false);
        until(3);
        assert(done<=1);
        mark(263,false);a.join();b.join();assert(done==2);
        fresh();setMode(0);mark(17,true);
        std::thread old([&]{assert(nvSurfWaitReady(17,false));});
        until(1);setMode(1);
        std::thread current([&]{assert(nvSurfWaitReady(17,false));});
        until(2);mark(17,false);
        old.join();current.join();assert(wakes==2);
    }
    fresh();setMode(1);mark(41,true);
    std::thread displaced([&]{assert(nvSurfWaitReady(41,true));});
    until(1);
    for(unsigned k=50;k<82;k++)mark(k,true);
    mark(41,false);displaced.join();
    fresh();setMode(1);
    mark(1,true);mark(2,true);
    std::thread x([]{assert(nvSurfWaitReady(1,false));});
    std::thread y([]{assert(nvSurfWaitReady(2,false));});
    until(2);
    int v=0;Request req{&v};
    assert(!nvAccelSurfaceGpuOnSysctl(nullptr,&req));
    x.join();y.join();assert(!gSurfSleepCount && !gSurfGpuOn && wakes==2);
    fresh();setMode(1);
    mark(33,true);
    std::thread timeout([]{assert(!nvSurfWaitReady(33,true));});
    until(1);IOLockLock(&lock);ticks+=101000000;
    nvSurfWakeLocked(&lock,33);IOLockUnlock(&lock);
    timeout.join();
    assert(gCntSurfTimeouts==1 && gSurfPend[0].id==33);
    mark(33,false);assert(nvSurfWaitReady(33,true));
    fresh();setMode(1);mark(17,true);mark(17,false);assert(!wakes);
    assert(nvSurfWaitReady(17,false));
    assert(!gSurfSleepCount && gCntSurfEmpty && gCntSurfIsolated>=16);
    puts("PASS keyed wait, collisions, live policy transitions, shared writers, overflow, disable and timeout");
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)/'test.cpp'
    exe=Path(d)/'test'
    p.write_text(program)
    flags='address,undefined' if args.sanitizer=='address' else 'thread'
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Werror','-Wno-unused-function','-Wno-unused-variable','-fsanitize='+flags,'-fno-sanitize-recover=all',p,'-o',exe],check=True)
    subprocess.run([exe],timeout=40,check=True)
