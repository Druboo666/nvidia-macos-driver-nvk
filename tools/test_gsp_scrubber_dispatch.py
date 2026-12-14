import os
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
pristine = os.getenv('NVRM_PRISTINE_OGKM')
if not pristine:
    print('SKIP set NVRM_PRISTINE_OGKM to NVIDIA 620.70.06')
    raise SystemExit(0)
name = 'src/nvidia/src/kernel/gpu/gsp/kernel_gsp_booter.c'
patch = root / 'kexts/NVRM/patches/620-gsp-sec2-scrubber-dispatch.patch'
stub = r'''
#include <cassert>
#include <cstddef>
using NV_STATUS = int;
enum { NV_OK, NV_ERR_INVALID_STATE, NV_ERR_INVALID_ARGUMENT, NV_ERR_NOT_SUPPORTED };
struct BINDATA_ARCHIVE {};
struct KernelGsp { unsigned bootAttempts; };
struct KernelGspFlcnUcode {};
struct KernelSec2 { bool supported; };
struct OBJGPU { KernelSec2 *sec2; };
#define GPU_GET_KERNEL_SEC2(g) ((g)->sec2)
#define NV_ASSERT_OR_RETURN(test, status) if (!(test)) return (status)
#define NV_PRINTF(...) ((void)0)
#define ksec2GetBinArchiveSecurescrubUcode_FNPTR(s) ((s)->supported ? &dispatch : nullptr)
static int calls, loads;
static const BINDATA_ARCHIVE *dispatch(OBJGPU *, KernelSec2 *) {
    static BINDATA_ARCHIVE archive;
    ++calls;
    return &archive;
}
static const BINDATA_ARCHIVE *ksec2GetBinArchiveSecurescrubUcode_HAL(OBJGPU *g, KernelSec2 *s) {
    return dispatch(g,s);
}
static int s_allocateUcodeFromBinArchive(OBJGPU *, KernelGsp *, const BINDATA_ARCHIVE *, KernelGspFlcnUcode **) {
    ++loads;
    return NV_OK;
}
'''
cases = r'''
int main() {
    KernelGsp gsp{2};
    KernelSec2 sec{false};
    OBJGPU gpu{nullptr};
    KernelGspFlcnUcode *image = nullptr;
    auto prepare = [&] { return kgspAllocateScrubberUcodeImage_IMPL(&gpu,&gsp,&image); };
    assert(prepare() == NV_ERR_INVALID_STATE);
    gpu.sec2 = &sec;
    assert(kgspAllocateScrubberUcodeImage_IMPL(&gpu,&gsp,nullptr) == NV_ERR_INVALID_ARGUMENT);
    int status = prepare();
    if (calls) return 42;
    assert(status == NV_ERR_NOT_SUPPORTED && !loads);
    sec.supported = true;
    assert(prepare() == NV_OK && calls == 1 && loads == 1);
}
'''
with tempfile.TemporaryDirectory() as folder:
    w = pathlib.Path(folder)
    src = w / name
    src.parent.mkdir(parents=True)
    src.write_bytes((pathlib.Path(pristine) / name).read_bytes())
    for patched in (False, True):
        if patched:
            subprocess.run(['patch','-p1','--fuzz=0','--batch'], cwd=w, input=patch.read_bytes(), check=True)
        code = src.read_text()
        a = code.index('NV_STATUS\nkgspAllocateScrubberUcodeImage_IMPL')
        b = code.index('\n}',a)+2
        exe = w / 'attempt'
        subprocess.run(['clang++','-std=c++17','-x','c++','-','-o',str(exe)],
                       input=stub+code[a:b]+cases, text=True, check=True)
        result = subprocess.run([str(exe)])
        assert result.returncode == (0 if patched else 42)
print('PASS original reaches absent callback, patched rejects it and preserves supported dispatch')
