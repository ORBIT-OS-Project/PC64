/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_SSE_H
#define PC_SSE_H

void sse_init(void);
void sse_save(void *context);
void sse_restore(void *context);

#endif
