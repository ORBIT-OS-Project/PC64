/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <boot/boot.h>
#include <interrupts/idt.h>
#include <interrupts/pic.h>
#include <io/debug.h>
#include <memory/heap.h>

#include <asm.h>
#include <flanterm.h>
#include <flanterm_backends/fb.h>
#include <string.h>

typedef struct
{
    uint16_t offset0;
    uint16_t selector;
    uint8_t ist;
    uint8_t flags;
    uint16_t offset1;
    uint32_t offset2;
    uint32_t zero;
} __attribute__((packed)) idt_entry_t;

static struct
{
    uint16_t limit;
    uintptr_t base;
} __attribute__((packed)) _idtr;

static idt_entry_t _idt_entries[256];
static irq_routine_t _irq_routines[16] = {NULL};

extern void _isr0(void);
extern void _isr1(void);
extern void _isr2(void);
extern void _isr3(void);
extern void _isr4(void);
extern void _isr5(void);
extern void _isr6(void);
extern void _isr7(void);
extern void _isr8(void);
extern void _isr9(void);
extern void _isr10(void);
extern void _isr11(void);
extern void _isr12(void);
extern void _isr13(void);
extern void _isr14(void);
extern void _isr15(void);
extern void _isr16(void);
extern void _isr17(void);
extern void _isr18(void);
extern void _isr19(void);
extern void _isr20(void);
extern void _isr21(void);
extern void _isr22(void);
extern void _isr23(void);
extern void _isr24(void);
extern void _isr25(void);
extern void _isr26(void);
extern void _isr27(void);
extern void _isr28(void);
extern void _isr29(void);
extern void _isr30(void);
extern void _isr31(void);

extern void _irq0(void);
extern void _irq1(void);
extern void _irq2(void);
extern void _irq3(void);
extern void _irq4(void);
extern void _irq5(void);
extern void _irq6(void);
extern void _irq7(void);
extern void _irq8(void);
extern void _irq9(void);
extern void _irq10(void);
extern void _irq11(void);
extern void _irq12(void);
extern void _irq13(void);
extern void _irq14(void);
extern void _irq15(void);

static void idt_set_gate(uint8_t num, void *handler, uint8_t flags)
{
    uintptr_t address = (uintptr_t) handler;
    _idt_entries[num].offset0 = address & 0xFFFF;
    _idt_entries[num].selector = 0x08;
    _idt_entries[num].ist = 0;
    _idt_entries[num].offset2 = address >> 32;
    _idt_entries[num].zero = 0;
    _idt_entries[num].flags = flags;
    _idt_entries[num].offset1 = (address >> 16) & 0xFFFF;
}

static void idt_flush(void)
{
    __asm__ volatile("lidt %0" : : "m"(_idtr));
}

void idt_init(void)
{
    _idtr.limit = sizeof(_idt_entries) - 1;
    _idtr.base = (uintptr_t) &_idt_entries;
    memset(&_idt_entries, 0, sizeof(_idt_entries));

    idt_set_gate(0, (void *) _isr0, IDT_TYPE_INTERRUPT);
    idt_set_gate(1, (void *) _isr1, IDT_TYPE_INTERRUPT);
    idt_set_gate(2, (void *) _isr2, IDT_TYPE_INTERRUPT);
    idt_set_gate(3, (void *) _isr3, IDT_TYPE_INTERRUPT);
    idt_set_gate(4, (void *) _isr4, IDT_TYPE_INTERRUPT);
    idt_set_gate(5, (void *) _isr5, IDT_TYPE_INTERRUPT);
    idt_set_gate(6, (void *) _isr6, IDT_TYPE_INTERRUPT);
    idt_set_gate(7, (void *) _isr7, IDT_TYPE_INTERRUPT);
    idt_set_gate(8, (void *) _isr8, IDT_TYPE_INTERRUPT);
    idt_set_gate(9, (void *) _isr9, IDT_TYPE_INTERRUPT);
    idt_set_gate(10, (void *) _isr10, IDT_TYPE_INTERRUPT);
    idt_set_gate(11, (void *) _isr11, IDT_TYPE_INTERRUPT);
    idt_set_gate(12, (void *) _isr12, IDT_TYPE_INTERRUPT);
    idt_set_gate(13, (void *) _isr13, IDT_TYPE_INTERRUPT);
    idt_set_gate(14, (void *) _isr14, IDT_TYPE_INTERRUPT);
    idt_set_gate(15, (void *) _isr15, IDT_TYPE_INTERRUPT);
    idt_set_gate(16, (void *) _isr16, IDT_TYPE_INTERRUPT);
    idt_set_gate(17, (void *) _isr17, IDT_TYPE_INTERRUPT);
    idt_set_gate(18, (void *) _isr18, IDT_TYPE_INTERRUPT);
    idt_set_gate(19, (void *) _isr19, IDT_TYPE_INTERRUPT);
    idt_set_gate(20, (void *) _isr20, IDT_TYPE_INTERRUPT);
    idt_set_gate(21, (void *) _isr21, IDT_TYPE_INTERRUPT);
    idt_set_gate(22, (void *) _isr22, IDT_TYPE_INTERRUPT);
    idt_set_gate(23, (void *) _isr23, IDT_TYPE_INTERRUPT);
    idt_set_gate(24, (void *) _isr24, IDT_TYPE_INTERRUPT);
    idt_set_gate(25, (void *) _isr25, IDT_TYPE_INTERRUPT);
    idt_set_gate(26, (void *) _isr26, IDT_TYPE_INTERRUPT);
    idt_set_gate(27, (void *) _isr27, IDT_TYPE_INTERRUPT);
    idt_set_gate(28, (void *) _isr28, IDT_TYPE_INTERRUPT);
    idt_set_gate(29, (void *) _isr29, IDT_TYPE_INTERRUPT);
    idt_set_gate(30, (void *) _isr30, IDT_TYPE_INTERRUPT);
    idt_set_gate(31, (void *) _isr31, IDT_TYPE_INTERRUPT);

    idt_set_gate(32, (void *) _irq0, IDT_TYPE_INTERRUPT);
    idt_set_gate(33, (void *) _irq1, IDT_TYPE_INTERRUPT);
    idt_set_gate(34, (void *) _irq2, IDT_TYPE_INTERRUPT);
    idt_set_gate(35, (void *) _irq3, IDT_TYPE_INTERRUPT);
    idt_set_gate(36, (void *) _irq4, IDT_TYPE_INTERRUPT);
    idt_set_gate(37, (void *) _irq5, IDT_TYPE_INTERRUPT);
    idt_set_gate(38, (void *) _irq6, IDT_TYPE_INTERRUPT);
    idt_set_gate(39, (void *) _irq7, IDT_TYPE_INTERRUPT);
    idt_set_gate(40, (void *) _irq8, IDT_TYPE_INTERRUPT);
    idt_set_gate(41, (void *) _irq9, IDT_TYPE_INTERRUPT);
    idt_set_gate(42, (void *) _irq10, IDT_TYPE_INTERRUPT);
    idt_set_gate(43, (void *) _irq11, IDT_TYPE_INTERRUPT);
    idt_set_gate(44, (void *) _irq12, IDT_TYPE_INTERRUPT);
    idt_set_gate(45, (void *) _irq13, IDT_TYPE_INTERRUPT);
    idt_set_gate(46, (void *) _irq14, IDT_TYPE_INTERRUPT);
    idt_set_gate(47, (void *) _irq15, IDT_TYPE_INTERRUPT);

    idt_flush();
    pic_init();
    debug_log("IDT and PIC initialized\n");
}

static const char *error_messages[] = {
    "Divide by zero",
    "Debug",
    "NMI",
    "Breakpoint",
    "Overflow",
    "Bound Range Exceeded",
    "Invalid Opcode",
    "Device Not Available",
    "Double fault",
    "Co-processor Segment Overrun",
    "Invalid TSS",
    "Segment not present",
    "Stack-Segment Fault",
    "GPF",
    "Page Fault",
    "Reserved",
    "x87 Floating Point Exception",
    "alignment check",
    "Machine check",
    "SIMD floating-point exception",
    "Virtualization Exception",
    "Deadlock",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Security Exception",
    "Reserved",
};

static void panic(const char *message, struct interrupt_registers *regs);

void isr_handler(struct interrupt_registers *regs)
{
    if (regs->isr_number < 32) {
        char error_message[128];
        switch (regs->isr_number) {
        case 14: {
            uintptr_t address = asm_read_cr2();
            strcpy(error_message, "Page fault at 0x");
            itohex(address, error_message + strlen("Page fault at 0x"));
        } break;
        case 13: {
            uintptr_t address = regs->rip;
            strcpy(error_message, "General Protection Fault at 0x");
            itohex(address, error_message + strlen("General Protection Fault at 0x"));
        } break;
        default:
            strcpy(error_message, error_messages[regs->isr_number]);
        }
        debug_log(
            "System panic!\n%s\nRIP = 0x%x\nError code = 0x%x\n",
            error_message,
            (uint64_t) regs->rip,
            (uint64_t) regs->error_code);
        panic(error_messages[regs->isr_number], regs);
        while (1)
            asm_hlt();
    }
}

void irq_handler(struct interrupt_registers *regs)
{
    uint8_t irq = regs->isr_number - 32;
    pic_eoi(irq);
    irq_routine_t handler = _irq_routines[irq];
    if (handler != NULL)
        handler(regs);
}

void irq_register_handler(uint8_t num, irq_routine_t handler)
{
    if (num >= 16)
        return;
    _irq_routines[num] = handler;
    pic_set_mask(num, false);
}

void irq_unregister_handler(uint8_t num)
{
    if (num >= 16)
        return;
    pic_set_mask(num, true);
    _irq_routines[num] = NULL;
}

static uint32_t _interrupt_disable_count = 1;
void interrupts_disable(void)
{
    if (_interrupt_disable_count++ == 0)
        asm_cli();
}

void interrupts_enable(void)
{
    if (_interrupt_disable_count == 0)
        return;
    if (--_interrupt_disable_count == 0)
        asm_sti();
}

static struct flanterm_context *_fb_ctx = NULL;
static size_t _rows, _cols;

static void *_bsod_alloc(size_t size)
{
    return mem_alloc(heap_allocator(), size);
}

static void _bsod_free(void *pointer, size_t size)
{
    mem_free(heap_allocator(), pointer, size);
}

static bool _bsod_init(void)
{
    if (_fb_ctx != NULL)
        return true;
    if (limine_framebuffer_request.response == NULL
        || limine_framebuffer_request.response->framebuffer_count == 0)
        return false;
    struct limine_framebuffer *fb = limine_framebuffer_request.response->framebuffers[0];
    _fb_ctx = flanterm_fb_init(
        _bsod_alloc,
        _bsod_free,
        (uint32_t *) fb->address,
        fb->width,
        fb->height,
        fb->pitch,
        fb->red_mask_size,
        fb->red_mask_shift,
        fb->green_mask_size,
        fb->green_mask_shift,
        fb->blue_mask_size,
        fb->blue_mask_shift,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        0,
        0,
        1,
        0,
        0,
        0,
        0,
        true);
    return _fb_ctx != NULL;
}

static const char _start_escape[] = "\033[38;5;250;48;5;21m\033[2J\033[H\033[?25l";
static const char _text_color[] = "\x1b[38;5;250;48;5;21m";

static void _center_text(const char *text, size_t width)
{
    size_t text_len = vstrlen(text);
    size_t padding = (width > text_len) ? (width - text_len) / 2 : 0;
    for (size_t i = 0; i < padding; i++)
        flanterm_write(_fb_ctx, " ", 1);
    flanterm_write(_fb_ctx, text, strlen(text));

    flanterm_write(_fb_ctx, _text_color, sizeof(_text_color));
    for (size_t i = 0; i < width - text_len - padding; i++)
        flanterm_write(_fb_ctx, " ", 1);
}

static void _empty_line(void)
{
    flanterm_write(_fb_ctx, _text_color, sizeof(_text_color));
    for (size_t i = 0; i < _cols; i++)
        flanterm_write(_fb_ctx, " ", 1);
}

static void _print(const char *text)
{
    flanterm_write(_fb_ctx, text, strlen(text));
}

static void _print_hex(char *buffer, uint64_t value)
{
    itohex(value, buffer);
    _print(buffer);
}

static void _dump_registers(struct interrupt_registers *regs)
{
    char buffer[32];
    _print("\r\n    Registers state:");
    _print("\r\n\tRIP = 0x");
    _print_hex(buffer, regs->rip);
    _print("\r\n\tRAX = 0x");
    _print_hex(buffer, regs->rax);
    _print("\r\n\tRBX = 0x");
    _print_hex(buffer, regs->rbx);
    _print("\r\n\tRCX = 0x");
    _print_hex(buffer, regs->rcx);
    _print("\r\n\tRDX = 0x");
    _print_hex(buffer, regs->rdx);
    _print("\r\n\tRSP = 0x");
    _print_hex(buffer, regs->rsp);
    _print("\r\n\tRBP = 0x");
    _print_hex(buffer, regs->rbp);
    _print("\r\n\tRSI = 0x");
    _print_hex(buffer, regs->rsi);
    _print("\r\n\tRDI = 0x");
    _print_hex(buffer, regs->rdi);
    _print("\r\n\tRFLAGS = 0x");
    _print_hex(buffer, regs->rflags);
    _print("\r\n\tError code = 0x");
    _print_hex(buffer, regs->error_code);
    _print("\r\n\tCS = 0x");
    _print_hex(buffer, regs->cs);
    _print("\r\n\tSS = 0x");
    _print_hex(buffer, regs->ss);
}

static void panic(const char *message, struct interrupt_registers *regs)
{
    if (!_bsod_init())
        return;

    flanterm_get_dimensions(_fb_ctx, &_cols, &_rows);
    flanterm_write(_fb_ctx, _start_escape, sizeof(_start_escape));

    _empty_line();
    _center_text("\x1b[38;5;21;48;5;250m ORBIT Panic! ", _cols);
    _print("\x1b[38;5;250;48;5;21m\r\n\r\n");
    _print("    ");
    _print(message);
    _dump_registers(regs);
}
