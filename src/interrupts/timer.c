/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <interrupts/idt.h>
#include <interrupts/timer.h>
#include <tasking/scheduler.h>

#include <asm.h>
#include <stdint.h>

#define PIT_INPUT_HZ 1193182U
#define PIT_CHANNEL0 0x40
#define PIT_COMMAND 0x43
#define PIT_RATE_GENERATOR 0x34
#define PIT_DIVISOR (PIT_INPUT_HZ / TIMER_FREQUENCY_HZ)

static volatile uint64_t _ticks;

static void timer_irq(interrupt_registers_t *regs)
{
    (void) regs;
    _ticks++;
    scheduler_tick(_ticks);
}

void timer_init(void)
{
    _ticks = 0;
    asm_outb(PIT_RATE_GENERATOR, PIT_COMMAND);
    asm_outb((uint8_t) PIT_DIVISOR, PIT_CHANNEL0);
    asm_outb((uint8_t) (PIT_DIVISOR >> 8), PIT_CHANNEL0);
    irq_register_handler(0, timer_irq);
}

uint64_t timer_get_ticks(void)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    uint64_t ticks = _ticks;
    asm_write_rflags(flags);
    return ticks;
}

void sleep(uint64_t milliseconds)
{
    if (milliseconds != 0)
        scheduler_sleep_until(timer_get_ticks() + milliseconds);
}
