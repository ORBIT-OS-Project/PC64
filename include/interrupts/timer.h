/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_TIMER_H
#define PC_TIMER_H

#include <CORE/core.h>
#include <stdint.h>

#define TIMER_FREQUENCY_HZ 1000U

void timer_init(void);
void timer_attach_core(core_t *core);
uint64_t timer_get_ticks(void);

#endif
