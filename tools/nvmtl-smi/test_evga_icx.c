#include <assert.h>
#include <stdio.h>
#include "evga_icx.h"

struct card { unsigned port, failReg, regs[256], transactions; bool noInfo; unsigned char info[NV402C_CTRL_NUM_I2C_PORTS]; };

static NvU32 control(void *context, NvU32 command, void *params, NvU32 size)
{
    struct card *card = context;
    if (command == NV402C_CTRL_CMD_I2C_GET_PORT_INFO) {
        NV402C_CTRL_I2C_GET_PORT_INFO_PARAMS *p = params;
        assert(size == sizeof *p);
        if (card->noInfo) return 0x56;
        memcpy(p->info, card->info, sizeof card->info);
        return 0;
    }
    assert(command == NV402C_CTRL_CMD_I2C_TRANSACTION);
    NV402C_CTRL_I2C_TRANSACTION_PARAMS *t = params;
    assert(size == sizeof *t && t->deviceAddress == 0x56 && !t->flags);
    assert(t->transType == NV402C_CTRL_I2C_TRANSACTION_TYPE_SMBUS_BYTE_RW && !t->transData.smbusByteData.bWrite);
    assert((card->info[t->portId] & 0x14) == 0x10);   /* never a monitor's port */
    ++card->transactions;
    unsigned reg = t->transData.smbusByteData.registerAddress;
    if (t->portId != card->port || reg == card->failReg) return 0x65;
    t->transData.smbusByteData.message = (NvU8)card->regs[reg];
    return 0;
}

static struct card evga(void)
{
    struct card c = { .port = 1, .failReg = ~0u, .info = { 0x14, 0x10, 0x10, 0x00 } };
    c.regs[0x02] = 0x74; c.regs[0x03] = 0xF9;
    c.regs[0x31] = 90; c.regs[0x32] = 47; c.regs[0x33] = 49; c.regs[0x34] = 48; c.regs[0x35] = 91;
    return c;
}

int main(void)
{
    assert(evga_icx_card(0x10de, 0x1e87, 0x3842));
    assert(!evga_icx_card(0x10de, 0x1e87, 0x1458) && !evga_icx_card(0x10de, 0x2206, 0x3842) && !evga_icx_card(0x1002, 0x1e87, 0x3842));
    struct card c = evga();
    assert(evga_icx_memory_celsius(control, &c) == 49 && c.transactions == 5);
    c = evga(); c.regs[0x03] = 0; assert(!evga_icx_memory_celsius(control, &c));
    c = evga(); c.info[1] = 0x14; assert(!evga_icx_memory_celsius(control, &c));
    c = evga(); c.noInfo = true; assert(!evga_icx_memory_celsius(control, &c) && !c.transactions);
    for (unsigned reg = 0x32; reg <= 0x34; ++reg) {
        c = evga(); c.failReg = reg; assert(!evga_icx_memory_celsius(control, &c));
        c = evga(); c.regs[reg] = 0; assert(!evga_icx_memory_celsius(control, &c));
        c = evga(); c.regs[reg] = 255; assert(!evga_icx_memory_celsius(control, &c));
    }
    puts("PASS iCX2 card gate, identity, monitor ports, read failures, implausible values");
    return 0;
}
