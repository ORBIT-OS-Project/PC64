/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_ACPI_H
#define PC_ACPI_H

#include <stdbool.h>

bool acpi_init(void);
void acpi_shutdown(void);
void acpi_reboot(void);

#endif
