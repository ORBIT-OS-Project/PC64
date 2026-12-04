/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/hal.h>

#include <asm.h>
#include <memory/heap.h>
#include <sse.h>
#include <stdint.h>

#define HAL_CONTEXT_SIZE (16u * 1024u)

struct _hal_context
{
    uintptr_t stack_pointer;
    void (*entry)(void *);
    void *argument;
    uint8_t sse_state[512] __attribute__((aligned(16)));
};

extern void task_context_switch(uintptr_t *old_stack_pointer, uintptr_t new_stack_pointer);
extern void hal_context_bootstrap(void);

__attribute__((noreturn)) void hal_context_entry(void *argument)
{
    hal_context_t *context = argument;
    context->entry(context->argument);
    for (;;)
        asm_hlt();
}

hal_context_t *hal_context_create(void (*entry)(void *), void *argument)
{
    uintptr_t *stack;
    hal_context_t *context = mem_alloc(heap_allocator(), HAL_CONTEXT_SIZE);
    if (context == NULL)
        return NULL;
    sse_save(context->sse_state);
    if (entry == NULL)
        return context;
    stack = (uintptr_t *) ((uint8_t *) context + HAL_CONTEXT_SIZE);

    /* Layout consumed by task_context_switch before it reaches the bootstrap. */
    *--stack = 0; /* Unused return address; preserves SysV stack alignment. */
    *--stack = (uintptr_t) hal_context_bootstrap;
    *--stack = asm_read_rflags() | (1U << 9); /* RFLAGS.IF */
    *--stack = 0;                             /* RBP */
    *--stack = 0;                             /* RBX */
    *--stack = (uintptr_t) context;           /* R12: bootstrap argument */
    *--stack = 0;                             /* R13 */
    *--stack = 0;                             /* R14 */
    *--stack = 0;                             /* R15 */

    context->stack_pointer = (uintptr_t) stack;
    context->entry = entry;
    context->argument = argument;
    return context;
}

void hal_context_destroy(hal_context_t *context)
{
    mem_free(heap_allocator(), context, HAL_CONTEXT_SIZE);
}

void hal_context_switch(hal_context_t *from, hal_context_t *to)
{
    sse_save(from->sse_state);
    sse_restore(to->sse_state);
    task_context_switch(&from->stack_pointer, to->stack_pointer);
}
