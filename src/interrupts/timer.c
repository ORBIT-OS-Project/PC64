/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/timer.h>
#include <interrupts/idt.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <tasking/scheduler.h>

#include <asm.h>
#include <stddef.h>
#include <stdint.h>

#define PIT_INPUT_HZ 1193182U
#define PIT_CHANNEL0 0x40
#define PIT_COMMAND 0x43
#define PIT_RATE_GENERATOR 0x34
#define PIT_DIVISOR (PIT_INPUT_HZ / TIMER_FREQUENCY_HZ)

static volatile uint64_t _ticks;
static core_t *_core;

static void _timer_irq(interrupt_registers_t *regs)
{
    (void) regs;
    _ticks++;
    if (_core != NULL)
        core_timer_tick(_core, 1);
    scheduler_tick(_ticks);
}

void timer_init(void)
{
    _ticks = 0;
    _core = NULL;
    asm_outb(PIT_RATE_GENERATOR, PIT_COMMAND);
    asm_outb((uint8_t) PIT_DIVISOR, PIT_CHANNEL0);
    asm_outb((uint8_t) (PIT_DIVISOR >> 8), PIT_CHANNEL0);
    irq_register_handler(0, _timer_irq);
    debug_log("PIT timer initialized at %u Hz\n", TIMER_FREQUENCY_HZ);
}

void timer_attach_core(core_t *core)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    _core = core;
    if (core != NULL)
        core_timer_set_frequency(core, TIMER_FREQUENCY_HZ);
    asm_write_rflags(flags);
    if (core != NULL)
        debug_log("Timer attached to SYSTEM core\n");
}

uint64_t timer_get_ticks(void)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    uint64_t ticks = _ticks;
    asm_write_rflags(flags);
    return ticks;
}
