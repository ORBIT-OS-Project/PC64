/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#pragma once

#include <limine.h>
#include <stdbool.h>

extern volatile struct limine_memmap_request limine_mmap_request;
extern volatile struct limine_hhdm_request limine_hhdm_request;
extern volatile struct limine_executable_address_request limine_kernel_address_request;
extern volatile struct limine_paging_mode_request limine_paging_request;
extern volatile struct limine_module_request limine_module_request;
extern volatile struct limine_framebuffer_request limine_framebuffer_request;
extern volatile struct limine_rsdp_request limine_rsdp_request;

bool boot_validate(void);
bool boot_init_memory_map(void);
