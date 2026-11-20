/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#pragma once

#include <stdint.h>

#define PTFLAG_PAT ((uintptr_t) 1 << 7)
#define PTFLAG_RW ((uintptr_t) 1 << 1)
#define PTFLAG_P ((uintptr_t) 1 << 0)

void vmm_init(void);
void *vmm_get_hhdm_addr(void *phys_addr);
void *vmm_get_lhdm_addr(void *virt_addr);
