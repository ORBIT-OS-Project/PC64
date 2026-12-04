/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <tasking/scheduler.h>

#include <asm.h>
#include <memory/heap.h>
#include <sse.h>
#include <stddef.h>
#include <stdint.h>

static task_t _main_task = {.next = &_main_task};

__attribute__((noreturn)) static void task_bootstrap(void)
{
    task_t *task = scheduler_current_task();
    task->entry(task->context);
    scheduler_exit();
}

task_t *task_list(void)
{
    return &_main_task;
}

bool task_create(void (*entry)(void *), void *context)
{
    if (entry == NULL)
        return false;

    uintptr_t flags = asm_read_rflags();
    asm_cli();

    task_t *task = _main_task.next;
    while (task != &_main_task && task->state != TASK_UNUSED)
        task = task->next;

    if (task == &_main_task) {
        task = mem_alloc(heap_allocator(), sizeof(*task));
        if (task == NULL) {
            asm_write_rflags(flags);
            return false;
        }
        task->next = _main_task.next;
        _main_task.next = task;
    }

    uintptr_t *stack = (uintptr_t *) (void *) &task->stack[TASK_STACK_SIZE];

    /* Layout consumed by task_context_switch before it returns into bootstrap. */
    *--stack = 0; /* Bootstrap never returns. */
    *--stack = (uintptr_t) task_bootstrap;
    /* Workers may be created before boot enables interrupts. */
    *--stack = flags | (1U << 9); /* RFLAGS.IF */
    *--stack = 0;                 /* RBP */
    *--stack = 0;                 /* RBX */
    *--stack = 0;                 /* R12 */
    *--stack = 0;                 /* R13 */
    *--stack = 0;                 /* R14 */
    *--stack = 0;                 /* R15 */

    task->stack_pointer = (uintptr_t) stack;
    task->entry = entry;
    task->context = context;
    task->state = TASK_READY;
    task->wake_tick = 0;
    sse_save(task->sse_state);

    asm_write_rflags(flags);
    return true;
}
