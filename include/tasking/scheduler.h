/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_SCHEDULER_H
#define PC_SCHEDULER_H

#include <tasking/task.h>

typedef uintptr_t scheduler_lock_t;

void scheduler_init(void);
void scheduler_tick(uint64_t tick);
void scheduler_lock_acquire(scheduler_lock_t *lock);
void scheduler_lock_release(scheduler_lock_t *lock);
void scheduler_exit(void) __attribute__((noreturn));
void scheduler_sleep_until(uint64_t wake_tick);
task_t *scheduler_current_task(void);

#endif
