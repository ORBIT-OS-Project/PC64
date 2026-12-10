/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <GFX/gfx.h>
#include <GUI/desktop.h>
#include <INPUT/input.h>
#include <acpi/acpi.h>
#include <boot/boot.h>
#include <i2c/i2c_hid.h>
#include <interrupts/idt.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <io/framebuffer.h>
#include <io/ps2.h>
#include <memory/heap.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <pci/pci.h>
#include <tasking/scheduler.h>
#include <usb/usb.h>

#include <CORE/hal.h>
#include <CORE/rsmgr.h>
#include <TMPFS/tmpfs.h>
#include <asm.h>
#include <gdt.h>
#include <sse.h>
#include <string.h>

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
    debug_log("Shutdown requested\n");
    core_stop(core);
}

void hal_reboot(core_t *core)
{
    (void) core;
    debug_log("Reboot requested\n");
    acpi_reboot();
    asm_outb(RESET_CONTROL_SYSTEM_RESET, RESET_CONTROL_PORT);
    for (;;)
        asm_hlt();
}

__attribute__((noreturn)) static void _shutdown(struct limine_framebuffer *framebuffer)
{
    static const char message[] = "It's now safe to turn off your computer.";
    display_settings_t settings = {
        .mode = DISPLAY_MODE_TRUECOLOR,
        .width = framebuffer->width,
        .height = framebuffer->height,
        .pitch = framebuffer->pitch,
        .bpp = framebuffer->bpp,
        .scale = 1,
        .format.truecolor = {
            .red_shift = framebuffer->red_mask_shift,
            .red_size = framebuffer->red_mask_size,
            .green_shift = framebuffer->green_mask_shift,
            .green_size = framebuffer->green_mask_size,
            .blue_shift = framebuffer->blue_mask_shift,
            .blue_size = framebuffer->blue_mask_size,
        },
    };
    gfx_framebuffer_t fb;

    acpi_shutdown();
    interrupts_disable();

    if (gfx_framebuffer_init(&fb, &settings, (uint8_t *) framebuffer->address)) {
        int text_w = gfx_text_width(message);
        int x = fb.ui_width > text_w ? (fb.ui_width - text_w) / 2 : 0;
        int y = fb.ui_height > GFX_TEXT_HEIGHT ? (fb.ui_height - GFX_TEXT_HEIGHT) / 2 : 0;
        memset((uint8_t *) framebuffer->address, 0, framebuffer->pitch * framebuffer->height);
        gfx_draw_text(&fb, x, y, message, 0x00ffaa00u);
    }

    debug_log("System halted\n");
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
    debug_log("ORBIT PC64 booting\n");
    gdt_init();
    idt_init();
    timer_init();
    interrupts_enable();
    debug_log("Interrupts enabled\n");

    if (!boot_validate() || !boot_init_memory_map()) {
        debug_log("Missing or unsupported Limine boot responses\n");
        for (;;)
            asm_hlt();
    }
    struct limine_framebuffer *tag = limine_framebuffer_request.response->framebuffers[0];

    pmm_init();
    vmm_init();
    if (!heap_init()) {
        debug_log("Failed to initialize the kernel heap\n");
        for (;;)
            asm_hlt();
    }

    if (!core_init(&core, heap_allocator())) {
        debug_log("%s", "Failed to initialize SYSTEM\n");
        for (;;)
            asm_hlt();
    }
    debug_log("SYSTEM core initialized\n");
    timer_attach_core(&core);

    if (!framebuffer_mount_displays(&core)) {
        debug_log("Failed to mount display devices\n");
        for (;;)
            asm_hlt();
    }
    tmpfs_root = core_tmpfs_mount(&core, "file://system");
    initrd = limine_module_request.response->modules[0];
    if (tmpfs_root == NULL || initrd == NULL || initrd->size == 0
        || core_tmpfs_from_initrd(tmpfs_root, initrd->address, initrd->size) != CORE_OK) {
        debug_log("%s", "Failed to initialize tmpfs from initrd\n");
        for (;;)
            asm_hlt();
    }
    debug_log("Mounted file://system from initrd (%lu bytes)\n", (uint64_t) initrd->size);
    scheduler_init();
    if (!acpi_init()) {
        debug_log("Failed to initialize ACPI\n");
        for (;;)
            asm_hlt();
    }
    pci_init();

    if (input_init(&core) != CORE_OK || !ps2_init(&core)) {
        debug_log("Failed to initialize input devices\n");
        for (;;)
            asm_hlt();
    }

    if (!usb_init(&core))
        debug_log("Failed to initialize USB\n");

    if (!i2c_hid_init(&core))
        debug_log("Failed to initialize I2C HID\n");

    if (serial_device_mount(&core) != CORE_OK) {
        debug_log("%s", "Failed to mount serial device\n");
        for (;;)
            asm_hlt();
    }

    debug_log("Launching SYSTEM desktop on device://display/0\n");
    if (!gui_desktop_launch(&core, "device://display/0")) {
        debug_log("%s", "Failed to launch the SYSTEM desktop\n");
        for (;;)
            asm_hlt();
    }

    i2c_hid_stop();
    usb_stop();
    ps2_stop();
    timer_attach_core(NULL);
    core_deinit(&core);
    _shutdown(tag);
}
