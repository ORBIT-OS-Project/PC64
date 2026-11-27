/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <GUI/desktop.h>
#include <INPUT/input.h>
#include <boot/boot.h>
#include <interrupts/idt.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <io/framebuffer.h>
#include <io/ps2.h>
#include <memory/heap.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <tasking/scheduler.h>

#include <CORE/hal.h>
#include <CORE/rsmgr.h>
#include <TMPFS/tmpfs.h>
#include <asm.h>
#include <flanterm.h>
#include <gdt.h>
#include <sse.h>

#define RESET_CONTROL_PORT 0xcf9
#define RESET_CONTROL_SYSTEM_RESET 0x06

void hal_lock_acquire(hal_lock_t *lock)
{
    scheduler_lock_acquire(lock);
}

void hal_lock_release(hal_lock_t *lock)
{
    scheduler_lock_release(lock);
}

void *core_malloc(size_t size)
{
    return kmalloc(size);
}

void core_free(void *pointer)
{
    kfree(pointer);
}

void *core_realloc(void *pointer, size_t size)
{
    return krealloc(pointer, size);
}

core_status_t hal_worker_start(void (*run)(void *), void *context)
{
    if (run == NULL)
        return CORE_ERROR_INVALID_ARGUMENT;
    if (!task_create(run, context))
        return CORE_ERROR_NO_MEMORY;
    return CORE_OK;
}

uint64_t hal_monotonic_ms(void)
{
    return timer_get_ticks();
}

void hal_shutdown(core_t *core)
{
    core_stop(core);
}

void hal_reboot(core_t *core)
{
    (void) core;
    asm_outb(RESET_CONTROL_SYSTEM_RESET, RESET_CONTROL_PORT);
    for (;;)
        asm_hlt();
}

__attribute__((noreturn)) static void _shutdown(struct limine_framebuffer *framebuffer)
{
    extern struct flanterm_context *_fb_ctx;
    static const char message[] = "It's now safe to turn off your computer.";
    size_t rows, cols;

    interrupts_disable();

    if (!start_debug_console(framebuffer))
        goto halt;

    flanterm_get_dimensions(_fb_ctx, &cols, &rows);
    flanterm_set_text_bg(_fb_ctx, 0, false);
    flanterm_set_text_fg(_fb_ctx, 3, false);
    flanterm_clear(_fb_ctx, true);
    flanterm_write(_fb_ctx, "\033[?25l", sizeof("\033[?25l") - 1);
    flanterm_set_cursor_pos(_fb_ctx, (cols - sizeof(message) - 1) / 2, rows / 2);
    flanterm_write(_fb_ctx, message, sizeof(message) - 1);
    flanterm_flush(_fb_ctx);

halt:
    for (;;)
        asm_hlt();
}

__attribute__((noreturn)) void kmain(void)
{
    core_t core;
    const struct limine_file *initrd;
    core_tmpfs_t *tmpfs_root;

    sse_init();

    start_debug_serial(SERIAL_COM1);
    if (!boot_validate() || !boot_init_memory_map()) {
        debug_log("Missing or unsupported Limine boot responses\n");
        for (;;)
            asm_hlt();
    }
    struct limine_framebuffer *tag = limine_framebuffer_request.response->framebuffers[0];

    pmm_init();
    vmm_init();
    if (!heap_init(10)) {
        debug_log("Failed to initialize the kernel heap\n");
        for (;;)
            asm_hlt();
    }
    debug_log("Initialized x86_64 PMM, VMM and heap\n");
    start_debug_console(tag);
    gdt_init();
    idt_init();

    if (!core_init(&core)) {
        debug_log("%s", "Failed to initialize SYSTEM\n");
        for (;;)
            asm_hlt();
    }
    if (!framebuffer_mount_displays(&core)) {
        debug_log("Failed to mount display devices\n");
        for (;;)
            asm_hlt();
    }
    tmpfs_root = core_tmpfs_mount(&core, "/file/system");
    initrd = limine_module_request.response->modules[0];
    if (tmpfs_root == NULL || initrd == NULL || initrd->size == 0
        || core_tmpfs_from_initrd(tmpfs_root, initrd->address, initrd->size) != CORE_OK) {
        debug_log("%s", "Failed to initialize tmpfs from initrd\n");
        for (;;)
            asm_hlt();
    }
    debug_log("Loaded %s into tmpfs\n", initrd->path);
    scheduler_init();

    stop_debug_console();

    if (input_init(&core) != CORE_OK || !ps2_init(&core)) {
        debug_log("Failed to initialize input devices\n");
        for (;;)
            asm_hlt();
    }
    timer_init();
    interrupts_enable();

    if (serial_device_mount(&core) != CORE_OK) {
        debug_log("%s", "Failed to mount serial device\n");
        for (;;)
            asm_hlt();
    }

    if (!gui_desktop_launch(&core, "/device/display/0")) {
        debug_log("%s", "Failed to launch the SYSTEM desktop\n");
        for (;;)
            asm_hlt();
    }

    ps2_stop();
    core_deinit(&core);
    _shutdown(tag);
}
