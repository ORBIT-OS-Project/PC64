/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_TASK_H
#define PC_TASK_H

#include <stdbool.h>
#include <stdint.h>

#define TASK_STACK_SIZE (16 * 1024)

typedef enum {
    TASK_UNUSED,
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
} task_state_t;

typedef struct task
{
    uintptr_t stack_pointer;
    void (*entry)(void *);
    void *context;
    task_state_t state;
    uint64_t wake_tick;
    uint8_t sse_state[512] __attribute__((aligned(16)));
    uint8_t stack[TASK_STACK_SIZE] __attribute__((aligned(16)));
    struct task *next;
} task_t;

bool task_create(void (*entry)(void *), void *context);

task_t *task_list(void);

#endif
