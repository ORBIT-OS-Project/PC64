/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_SPINLOCK_H
#define PC_SPINLOCK_H

#include <stdbool.h>

typedef struct
{
    volatile int locked;
} spinlock_t;

#define SPINLOCK_INIT {0}

bool spinlock_lock_irqsave(spinlock_t *lock);
void spinlock_unlock_irqrestore(spinlock_t *lock, bool interrupts_enabled);

#endif
