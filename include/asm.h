/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_ASM_H
#define PC_ASM_H

#include <stdint.h>

void asm_hlt(void);
void asm_outb(uint8_t value, uint16_t port);
uint8_t asm_inb(uint16_t port);
void asm_outw(uint16_t value, uint16_t port);
uint16_t asm_inw(uint16_t port);
void asm_outl(uint32_t value, uint16_t port);
uint32_t asm_inl(uint16_t port);
void asm_sti(void);
void asm_cli(void);
uintptr_t asm_read_cr2(void);
void asm_write_cr3(uintptr_t value);
uintptr_t asm_read_rflags(void);
void asm_write_rflags(uintptr_t flags);
void asm_pause(void);

#endif
