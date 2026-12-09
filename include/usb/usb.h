/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_USB_H
#define PC_USB_H

#include <CORE/core.h>
#include <stdbool.h>

bool usb_init(core_t *core);
void usb_stop(void);

#endif
