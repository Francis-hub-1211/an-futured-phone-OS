/* Francis's OS - register access shared by the UMS9117 drivers. */
#ifndef T117_REGS_H
#define T117_REGS_H

#include "mos_types.h"

#define MEM1(a) (*(volatile u8 *)(a))
#define MEM2(a) (*(volatile u16 *)(a))
#define MEM4(a) (*(volatile u32 *)(a))

/* AON APB: clock gates and resets. +0x1000 sets bits, +0x2000 clears them. */
#define APB_CR(x) MEM4(0x402e0000u + (x))

#endif
