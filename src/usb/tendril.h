/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_USB_TENDRIL_H
#define PC_USB_TENDRIL_H

#include <pci/pci.h>
#include <stdbool.h>
#include <stdint.h>
#include <tasking/scheduler.h>

typedef struct
{
    bool pio;
    uint16_t port;
    volatile uint8_t *mmio;
    pci_address_t pci_address;
    scheduler_lock_t lock;
} usb_hc_ctx_t;

void usb_clock_init(void);

#endif
