/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_IDT_H
#define PC_IDT_H

#include <stdint.h>

#define IDT_TYPE_INTERRUPT 0x8E

typedef struct interrupt_registers
{
    uintptr_t r15;
    uintptr_t r14;
    uintptr_t r13;
    uintptr_t r12;
    uintptr_t r11;
    uintptr_t r10;
    uintptr_t r9;
    uintptr_t r8;
    uintptr_t rsi;
    uintptr_t rdi;
    uintptr_t rbp;
    uintptr_t rdx;
    uintptr_t rcx;
    uintptr_t rbx;
    uintptr_t rax;
    uintptr_t isr_number;
    uintptr_t error_code;
    uintptr_t rip;
    uintptr_t cs;
    uintptr_t rflags;
    uintptr_t rsp;
    uintptr_t ss;
} __attribute__((packed)) interrupt_registers_t;

typedef void (*irq_routine_t)(interrupt_registers_t *regs);

void idt_init(void);
void isr_handler(struct interrupt_registers *);
void irq_handler(struct interrupt_registers *);
void irq_register_handler(uint8_t num, irq_routine_t handler);
void irq_unregister_handler(uint8_t num);
void interrupts_disable(void);
void interrupts_enable(void);

#endif
