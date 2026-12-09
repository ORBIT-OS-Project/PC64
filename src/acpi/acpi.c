/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <acpi/acpi.h>
#include <interrupts/idt.h>
#include <io/debug.h>
#include <uacpi/event.h>
#include <uacpi/sleep.h>
#include <uacpi/uacpi.h>

extern void uacpi_kernel_glue_init(void);

bool acpi_init(void)
{
    uacpi_kernel_glue_init();

    uacpi_status status = uacpi_initialize(0);
    if (uacpi_unlikely_error(status)) {
        debug_log("uacpi_initialize failed: %s\n", uacpi_status_to_string(status));
        return false;
    }

    status = uacpi_namespace_load();
    if (uacpi_unlikely_error(status)) {
        debug_log("uacpi_namespace_load failed: %s\n", uacpi_status_to_string(status));
        return false;
    }

    status = uacpi_namespace_initialize();
    if (uacpi_unlikely_error(status)) {
        debug_log("uacpi_namespace_initialize failed: %s\n", uacpi_status_to_string(status));
        return false;
    }

    status = uacpi_finalize_gpe_initialization();
    if (uacpi_unlikely_error(status))
        debug_log("uacpi_finalize_gpe_initialization failed: %s\n", uacpi_status_to_string(status));

    debug_log("uACPI initialized\n");
    return true;
}

void acpi_shutdown(void)
{
    uacpi_status status = uacpi_prepare_for_sleep_state(UACPI_SLEEP_STATE_S5);
    if (uacpi_unlikely_error(status)) {
        debug_log("uacpi_prepare_for_sleep_state(S5) failed: %s\n", uacpi_status_to_string(status));
        return;
    }

    interrupts_disable();
    status = uacpi_enter_sleep_state(UACPI_SLEEP_STATE_S5);
    if (uacpi_unlikely_error(status))
        debug_log("uacpi_enter_sleep_state(S5) failed: %s\n", uacpi_status_to_string(status));
}

void acpi_reboot(void)
{
    uacpi_status status = uacpi_reboot();
    if (uacpi_unlikely_error(status))
        debug_log("uacpi_reboot failed: %s\n", uacpi_status_to_string(status));
}
