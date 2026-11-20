/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <interrupts/pic.h>

#include <asm.h>

#define PIC1_COMMAND 0x20
#define PIC1_DATA 0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI 0x20

static void pic_write(uint16_t port, uint8_t value)
{
    asm_outb(value, port);
    asm_outb(0, 0x80);
}

void pic_init(void)
{
    pic_write(PIC1_COMMAND, 0x11);
    pic_write(PIC2_COMMAND, 0x11);
    pic_write(PIC1_DATA, 0x20);
    pic_write(PIC2_DATA, 0x28);
    pic_write(PIC1_DATA, 0x04);
    pic_write(PIC2_DATA, 0x02);
    pic_write(PIC1_DATA, 0x01);
    pic_write(PIC2_DATA, 0x01);

    asm_outb(0xFF, PIC1_DATA);
    asm_outb(0xFF, PIC2_DATA);
}

void pic_eoi(uint8_t irq)
{
    if (irq >= 8)
        asm_outb(PIC_EOI, PIC2_COMMAND);
    asm_outb(PIC_EOI, PIC1_COMMAND);
}

void pic_set_mask(uint8_t irq, bool masked)
{
    if (irq >= 16)
        return;

    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = irq < 8 ? irq : irq - 8;
    uint8_t value = asm_inb(port);

    if (masked)
        value |= (uint8_t) (1U << bit);
    else
        value &= (uint8_t) ~(1U << bit);
    asm_outb(value, port);

    /* Slave IRQs also need the master's cascade line to be enabled. */
    if (irq >= 8 && !masked) {
        value = asm_inb(PIC1_DATA);
        value &= (uint8_t) ~(1U << 2);
        asm_outb(value, PIC1_DATA);
    }
}
