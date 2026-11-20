/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <tasking/scheduler.h>

#include <asm.h>
#include <sse.h>
#include <stdbool.h>
#include <stddef.h>

#define TASK_TIME_SLICE_TICKS 10U

static task_t *_current;
static uint32_t _slice_ticks;
static volatile uint64_t _current_tick;
static volatile uint32_t _lock_depth;

extern void task_context_switch(uintptr_t *old_stack_pointer, uintptr_t new_stack_pointer);

static task_t *next_ready_task(void)
{
    task_t *candidate = _current->next;
    while (candidate != _current) {
        if (candidate->state == TASK_SLEEPING && candidate->wake_tick != 0
            && candidate->wake_tick <= _current_tick) {
            candidate->state = TASK_READY;
        }
        if (candidate->state == TASK_READY)
            return candidate;
        candidate = candidate->next;
    }
    return NULL;
}

void scheduler_init(void)
{
    _current = task_list();
    _current->state = TASK_RUNNING;
    sse_save(_current->sse_state);
}

static bool scheduler_switch(void)
{
    task_t *next = next_ready_task();
    if (next == NULL) {
        _slice_ticks = 0;
        return false;
    }

    task_t *previous = _current;
    if (previous->state == TASK_RUNNING)
        previous->state = TASK_READY;
    next->state = TASK_RUNNING;
    _current = next;
    _slice_ticks = 0;

    sse_save(previous->sse_state);
    sse_restore(next->sse_state);
    task_context_switch(&previous->stack_pointer, next->stack_pointer);
    return true;
}

void scheduler_lock_acquire(scheduler_lock_t *lock)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    ++_lock_depth;
    asm_write_rflags(flags);
    while (__sync_lock_test_and_set(lock, 1))
        asm_pause();
}

void scheduler_lock_release(scheduler_lock_t *lock)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    __sync_lock_release(lock);
    --_lock_depth;
    asm_write_rflags(flags);
}

void scheduler_tick(uint64_t tick)
{
    _current_tick = tick;
    ++_slice_ticks;
    if ((_current == task_list() || _current->state != TASK_RUNNING
         || _slice_ticks >= TASK_TIME_SLICE_TICKS)
        && _lock_depth == 0)
        scheduler_switch();
}

task_t *scheduler_current_task(void)
{
    return _current;
}

void scheduler_exit(void)
{
    asm_cli();
    _current->state = TASK_UNUSED;
    if (!scheduler_switch()) {
        for (;;)
            asm_hlt();
    }
    __builtin_unreachable();
}

void scheduler_sleep_until(uint64_t wake_tick)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    _current->wake_tick = wake_tick;
    _current->state = TASK_SLEEPING;

    if (!scheduler_switch()) {
        asm_write_rflags(flags);
        while (_current_tick < wake_tick)
            asm_hlt();
        asm_cli();
        _current->state = TASK_RUNNING;
    }
    asm_write_rflags(flags);
}
