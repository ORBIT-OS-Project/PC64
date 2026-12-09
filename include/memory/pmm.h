/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define PAGE_SIZE 4096

void pmm_init(void);
void *pmm_alloc(size_t pages);
void *pmm_alloc_aligned(size_t pages, size_t align_pages, uintptr_t max_phys);
void pmm_free(void *, size_t);
size_t pmm_free_pages(void);
