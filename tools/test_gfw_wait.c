/* test_gfw_wait: the wake-time GPU firmware-boot check (kexts/NVRM/nvrm_gfw_wait.h).
 * cc -I kexts/NVRM tools/test_gfw_wait.c -o /tmp/tgw && /tmp/tgw */
#include <stdio.h>
#include "nvrm_gfw_wait.h"
static int fails;
static void arm(const char *n, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", n); fails += !ok; }
int main(void)
{
    arm("the 2026-12-07 wake (PLM readable, progress 0x1) keeps waiting", nvrm_gfw_state(0x1, 0x1) == NVRM_GFW_RUNNING);
    arm("FWSEC still holding the scratch group keeps waiting, whatever progress reads", nvrm_gfw_state(0x0, 0xff) == NVRM_GFW_RUNNING);
    arm("progress COMPLETED with PLM lowered is done", nvrm_gfw_state(0x1, 0xff) == NVRM_GFW_DONE);
    arm("only bits 7:0 are progress", nvrm_gfw_state(0x1, 0x123456ff) == NVRM_GFW_DONE && nvrm_gfw_state(0x1, 0x1234ff01) == NVRM_GFW_RUNNING);
    arm("other PLM bits do not matter", nvrm_gfw_state(0xfffffff1u, 0xff) == NVRM_GFW_DONE && nvrm_gfw_state(0xfffffff0u, 0xff) == NVRM_GFW_RUNNING);
    arm("all-ones reads mean the GPU does not answer (no wait)", nvrm_gfw_state(0xffffffffu, 0x1) == NVRM_GFW_NO_ANSWER && nvrm_gfw_state(0x1, 0xffffffffu) == NVRM_GFW_NO_ANSWER);
    arm("the register page holds both registers", (NVRM_GFW_PLM_REG & ~0xfffu) == NVRM_GFW_PAGE && (NVRM_GFW_BOOT_REG & ~0xfffu) == NVRM_GFW_PAGE);
    arm("the wait is bounded and longer than NVIDIA's 2.05 s", NVRM_GFW_WAIT_MS >= 2050 && NVRM_GFW_WAIT_MS <= 10000);
    printf(fails ? "FAILED %d\n" : "ok\n", fails);
    return fails != 0;
}
