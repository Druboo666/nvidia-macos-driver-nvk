#include "../plugin/nvmtl_p010_linear.h"
#include <stdio.h>

static unsigned calls;
static int active(void) { ++calls; return 1; }
static int inactive(void) { ++calls; return 0; }
static int checked;

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "failed line %d %s\n", __LINE__, #e); return 1; } ++checked; } while (0)

int main(void)
{
    const char *ws = "WindowServer";
    CHECK(!nvmtl_p010_linear_enabled(NULL, ws, active));
    CHECK(!nvmtl_p010_linear_enabled("", ws, active));
    CHECK(!nvmtl_p010_linear_enabled("0", ws, active));
    CHECK(!nvmtl_p010_linear_enabled("11", ws, active));
    CHECK(!nvmtl_p010_linear_enabled("applevtd ", ws, active));
    CHECK(!nvmtl_p010_linear_enabled("applevtd", NULL, active));
    CHECK(!nvmtl_p010_linear_enabled("applevtd", "WindowServerHelper", active));
    CHECK(!nvmtl_p010_linear_enabled("applevtd", "Safari", active));
    CHECK(!nvmtl_p010_linear_enabled("applevtd", ws, NULL));
    CHECK(nvmtl_p010_linear_enabled("1", "probe", inactive));
    CHECK(!calls);
    CHECK(!nvmtl_p010_linear_enabled("applevtd", ws, inactive));
    CHECK(nvmtl_p010_linear_enabled("applevtd", ws, active));
    CHECK(calls == 2);
    const size_t y = 3840u * 2160u * 2u, uv = y / 2, total = y + uv, cap = 32u << 20;
    CHECK(nvmtl_p010_linear_bytes(total, 0, y, y, uv) == total);
    CHECK(nvmtl_p010_linear_bytes(total + 8192, 128, y, y + 8192, uv) == total);
    CHECK(nvmtl_p010_linear_bytes(cap, 0, y, y, cap-y) == cap);
    CHECK(!nvmtl_p010_linear_bytes(cap + 4, 0, y, y, cap-y+4));
    CHECK(!nvmtl_p010_linear_bytes(total - 1, 0, y, y, uv));
    CHECK(!nvmtl_p010_linear_bytes(total, 0, y, y - 4, uv));
    CHECK(!nvmtl_p010_linear_bytes(total, 0, y, y + 4, uv));
    CHECK(!nvmtl_p010_linear_bytes(total, 0, y, 0, uv));
    CHECK(!nvmtl_p010_linear_bytes(total, y, y, 0, uv));
    CHECK(!nvmtl_p010_linear_bytes(cap, 1, y, y + 4, uv));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, y, y + 2, uv));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, y - 2, y, uv));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, y, y, uv - 2));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, y, y, 0));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, 0, y, uv));
    CHECK(!nvmtl_p010_linear_bytes(cap, 0, 4096, 4096, 2048));
    CHECK(!nvmtl_p010_linear_bytes(SIZE_MAX, UINT64_MAX - 3, y, 0, uv));
    CHECK(!nvmtl_p010_linear_bytes(SIZE_MAX, 0, y, UINT64_MAX - 3, uv));
    CHECK(!nvmtl_p010_linear_bytes(SIZE_MAX, 0, SIZE_MAX - 3, 0, uv));
    CHECK(!nvmtl_p010_linear_bytes(SIZE_MAX, 0, y, y, SIZE_MAX - 3));
    printf("PASS %d process, service and layout checks\n", checked);
    return 0;
}
