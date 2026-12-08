/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <tasking/scheduler.h>

#include <CORE/hal.h>
#include <asm.h>
#include <io/debug.h>
#include <memory/heap.h>
#include <sse.h>
#include <stdbool.h>
#include <stddef.h>

#define TASK_TIME_SLICE_TICKS 10U

struct _hal_signal
{
    bool pending;
    task_t *waiter;
};

static task_t *_current;
static uint32_t _slice_ticks;
static volatile uint64_t _current_tick;
static volatile uint32_t _lock_depth;

extern void task_context_switch(uintptr_t *old_stack_pointer, uintptr_t new_stack_pointer);

static task_t *_next_ready_task(void)
{
    task_t *candidate = _current->next;
    while (candidate != _current) {
        if (candidate->state == TASK_SLEEPING && candidate->wake_tick != UINT64_MAX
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
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    _current = task_list();
    _current->state = TASK_RUNNING;
    sse_save(_current->sse_state);
    asm_write_rflags(flags);
    debug_log("Scheduler initialized (time slice: %u ms)\n", TASK_TIME_SLICE_TICKS);
}

static bool _switch_task(void)
{
    task_t *next = _next_ready_task();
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
    if (_current == NULL)
        return;
    ++_slice_ticks;
    if ((_current == task_list() || _current->state != TASK_RUNNING
         || _slice_ticks >= TASK_TIME_SLICE_TICKS)
        && _lock_depth == 0)
        _switch_task();
}

task_t *scheduler_current_task(void)
{
    return _current;
}

static void _halt_until_interrupt(void)
{
    __asm__ volatile("sti; hlt; cli" ::: "memory");
}

void scheduler_exit(void)
{
    asm_cli();
    _current->state = TASK_UNUSED;
    while (!_switch_task())
        _halt_until_interrupt();
    __builtin_unreachable();
}

hal_signal_t *hal_signal_create(void)
{
    return mem_alloc(heap_allocator(), sizeof(hal_signal_t));
}

void hal_signal_destroy(hal_signal_t *signal)
{
    mem_free(heap_allocator(), signal, sizeof(*signal));
}

void hal_signal_raise(hal_signal_t *signal)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    signal->pending = true;
    if (signal->waiter != NULL && signal->waiter->state == TASK_SLEEPING)
        signal->waiter->state = TASK_READY;
    asm_write_rflags(flags);
}

void hal_signal_wait(hal_signal_t *signal, uint64_t deadline_ms)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    if (!signal->pending && _current_tick < deadline_ms) {
        task_t *task = _current;
        signal->waiter = task;
        task->wake_tick = deadline_ms;
        task->state = TASK_SLEEPING;
        if (!_switch_task()) {
            while (task->state == TASK_SLEEPING && _current_tick < deadline_ms)
                _halt_until_interrupt();
            task->state = TASK_RUNNING;
        }
        signal->waiter = NULL;
    }
    signal->pending = false;
    asm_write_rflags(flags);
}
