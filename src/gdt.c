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
    debug_log("Initializing the GDT...\n");

    /* https://wiki.osdev.org/GDT_Tutorial#Flat_/_Long_Mode_Setup */
    gdt_set_gate(0, 0, 0, 0, 0);                /* Null segment */
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0x20); /* Code segment */
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xC0); /* Data segment */

    gdtr.limit = sizeof(gdt) - 1;
    gdtr.base = (uint64_t) &gdt;

    debug_log("Flushing the GDT...\n");
    gdt_flush();
    debug_log("Initialized the GDT\n");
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
