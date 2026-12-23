#pragma once
/* Memory temperature and the second and third fan of EVGA GeForce RTX 20 cards with iCX2. TU10x has no memory temperature of its own: RM's shared data
 * reports none, and the GA102 register NVAccel reads is specific to that chip. These cards carry a microcontroller on a GPU
 * I2C port (address 0x2B, identity registers 0x02/0x03 = 0x74/0xF9) with thermistors on the board; 0x32 to 0x34 are the
 * three beside the memory. It also drives fans 2 and 3, measured in units of 30 RPM in 0x54 and 0x49; RM only knows fan 1.
 * Register map: SMCNvidiaGPU tools/icx2. Only SMBus reads are issued, on ports that are not a
 * display's, and only on a card whose PCI IDs say EVGA and Turing. */
#include <stdbool.h>
#include <string.h>
#include "nvtypes.h"
#include "class/cl402c.h"
#include "ctrl/ctrl402c.h"

#define EVGA_ICX_ADDRESS 0x2Bu
typedef NvU32 (*icx_control_fn)(void *context, NvU32 command, void *params, NvU32 size);

static inline bool evga_icx_card(unsigned vendor, unsigned device, unsigned subvendor)
{
    return vendor == 0x10de && subvendor == 0x3842 && device >= 0x1e00 && device <= 0x1fff;
}

static inline bool icx_read(icx_control_fn control, void *context, unsigned port, unsigned reg, unsigned *value)
{
    NV402C_CTRL_I2C_TRANSACTION_PARAMS t;
    memset(&t, 0, sizeof t);
    t.portId = (NvU8)port;
    t.deviceAddress = EVGA_ICX_ADDRESS << 1;
    t.transType = NV402C_CTRL_I2C_TRANSACTION_TYPE_SMBUS_BYTE_RW;
    t.transData.smbusByteData.bWrite = NV_FALSE;
    t.transData.smbusByteData.registerAddress = (NvU8)reg;
    if (control(context, NV402C_CTRL_CMD_I2C_TRANSACTION, &t, sizeof t)) return false;
    *value = t.transData.smbusByteData.message;
    return true;
}

struct evga_icx_reading {
    unsigned memoryCelsius;   /* the hottest of the three memory thermistors; 0 without a complete, plausible reading */
    bool haveFans;
    unsigned fanRpm[2];       /* fans 2 and 3; 0 = stopped */
};

static inline struct evga_icx_reading evga_icx_read(icx_control_fn control, void *context)
{
    struct evga_icx_reading out = {0};
    NV402C_CTRL_I2C_GET_PORT_INFO_PARAMS info;
    memset(&info, 0, sizeof info);
    if (control(context, NV402C_CTRL_CMD_I2C_GET_PORT_INFO, &info, sizeof info)) return out;
    for (unsigned port = 0; port < NV402C_CTRL_NUM_I2C_PORTS; ++port) {
        unsigned a = 0, b = 0, hottest = 0;
        if (!(info.info[port] & 0x10) || (info.info[port] & 0x04)) continue;   /* VALID, and not DDC_CHANNEL */
        if (!icx_read(control, context, port, 0x02, &a) || a != 0x74 ||
            !icx_read(control, context, port, 0x03, &b) || b != 0xF9) continue;
        for (unsigned reg = 0x32; reg <= 0x34; ++reg) {
            unsigned c = 0;
            if (!icx_read(control, context, port, reg, &c) || c < 1 || c > 125) { hottest = 0; break; }
            if (c > hottest) hottest = c;
        }
        out.memoryCelsius = hottest;
        out.haveFans = icx_read(control, context, port, 0x54, &a) && icx_read(control, context, port, 0x49, &b) &&
                       a != 0xFF && b != 0xFF;
        if (out.haveFans) { out.fanRpm[0] = a * 30; out.fanRpm[1] = b * 30; }
        break;
    }
    return out;
}
