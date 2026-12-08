/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <gdt.h>
#include <io/debug.h>

static gdt_t gdt = {0};
gdtr_t gdtr = {0};

static void gdt_set_gate(int index, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran);

void gdt_init(void)
{
    gdt_set_gate(0, 0, 0, 0, 0);
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0x20);
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xC0);

    gdtr.limit = sizeof(gdt) - 1;
    gdtr.base = (uint64_t) &gdt;

    gdt_flush();
    debug_log("GDT initialized\n");
}

static void gdt_set_gate(int index, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran)
{
    gdt.entries[index].base_low = (base & 0xFFFF);
    gdt.entries[index].base_middle = (base >> 16) & 0xFF;
    gdt.entries[index].base_high = (base >> 24) & 0xFF;
    gdt.entries[index].limit_low = (limit & 0xFFFF);
    gdt.entries[index].granularity = (limit >> 16) & 0x0F;
    gdt.entries[index].granularity |= gran & 0xF0;
    gdt.entries[index].access = access;
}
