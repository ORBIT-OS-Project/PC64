/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#pragma once

#include <libmemory.h>
#include <stdbool.h>

bool heap_init(void);
mem_allocator_t heap_allocator(void);
