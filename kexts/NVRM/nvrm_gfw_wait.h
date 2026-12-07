// nvrm_gfw_wait.h - whether the GPU's own firmware boot (GFW_BOOT, devinit run by FWSEC) has finished after the slot
// lost power in system sleep. Pure C, so tools/test_gfw_wait.c checks it without a GPU.
//
// A desktop slot loses power in S3. On wake the GPU boots itself from its VBIOS, which takes up to about 2 s
// (NVIDIA's FWSECLIC_PROG_START_TIMEOUT + FWSECLIC_PROG_COMPLETE_TIMEOUT). RM's gpuWaitForGfwBootComplete_TU102
// waits for the GSP falcon to halt and then requires GFW_BOOT_PROGRESS == COMPLETED, but straight after power-up
// the falcon is already halted, so the check ran 1 ms into the wake and failed at progress 0x1 (2026-12-07 14:59:19,
// RTX 2080): RM resume then waited on a dead GSP (Xid 119) and the Mac had to be reset. Waiting here until the
// firmware reports COMPLETED, before rm_power_management(RESUME), gives RM the GPU state it expects.
//
// Registers (open-gpu-kernel-modules, turing/tu102/dev_gc6_island.h; the same on Ampere and Ada):
//   NV_PGC6_AON_SECURE_SCRATCH_GROUP_05_PRIV_LEVEL_MASK 0x00118128, bit 0 = READ_PROTECTION_LEVEL0 (1: readable;
//   FWSEC lowers this when it is done, so 0 means "not finished")
//   NV_PGC6_AON_SECURE_SCRATCH_GROUP_05_0_GFW_BOOT      0x00118234, bits 7:0 = PROGRESS, 0xFF = COMPLETED
#pragma once
#include <stdint.h>

#define NVRM_GFW_PLM_REG        0x00118128u
#define NVRM_GFW_BOOT_REG       0x00118234u
#define NVRM_GFW_PAGE           0x00118000u   // both registers lie in this 4 KiB page of BAR0
#define NVRM_GFW_WAIT_MS        5000u         // NVIDIA's own bound is 2.05 s; allow more for a slow VBIOS
#define NVRM_GFW_POLL_MS        10u

enum nvrm_gfw_state {
    NVRM_GFW_DONE = 0,       // PLM lowered and PROGRESS == COMPLETED: RM can resume
    NVRM_GFW_RUNNING = 1,    // still booting (PLM not lowered yet, or PROGRESS below COMPLETED): keep waiting
    NVRM_GFW_NO_ANSWER = 2,  // the reads came back all ones or all zeroes: the GPU does not answer, do not wait
};

static inline enum nvrm_gfw_state nvrm_gfw_state(uint32_t plm, uint32_t boot)
{
    if (plm == 0xffffffffu || boot == 0xffffffffu) return NVRM_GFW_NO_ANSWER;
    if ((plm & 1u) == 0) return NVRM_GFW_RUNNING;          // FWSEC still holds the scratch group
    if ((boot & 0xffu) != 0xffu) return NVRM_GFW_RUNNING;  // devinit not finished
    return NVRM_GFW_DONE;
}
