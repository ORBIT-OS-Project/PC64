/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PTFLAG_PAT ((uintptr_t) 1 << 7)
#define PTFLAG_PCD ((uintptr_t) 1 << 4)
#define PTFLAG_PWT ((uintptr_t) 1 << 3)
#define PTFLAG_RW ((uintptr_t) 1 << 1)
#define PTFLAG_P ((uintptr_t) 1 << 0)

void vmm_init(void);
void *vmm_get_hhdm_addr(void *phys_addr);
void *vmm_get_lhdm_addr(void *virt_addr);
void *vmm_map_hhdm(uintptr_t phys_addr, size_t size, size_t flags);
bool vmm_virt_to_phys(const void *virt_addr, uintptr_t *phys_addr);
