/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_PIC_H
#define PC_PIC_H

#include <stdbool.h>
#include <stdint.h>

void pic_init(void);
void pic_eoi(uint8_t irq);
void pic_set_mask(uint8_t irq, bool masked);

#endif
