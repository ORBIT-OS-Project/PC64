/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_SERIAL_H
#define PC_SERIAL_H

#include <CORE/core.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Serial port addresses.
 * https://wiki.osdev.org/Serial_Ports#Port_Addresses
 */
typedef enum {
    SERIAL_COM1 = 0x3F8,
    SERIAL_COM2 = 0x2F8,
    SERIAL_COM3 = 0x3E8,
    SERIAL_COM4 = 0x2E8,
    SERIAL_COM5 = 0x2E0,
    SERIAL_COM6 = 0x360,
    SERIAL_COM7 = 0x3E0,
    SERIAL_COM8 = 0x2A0,
} serial_port_t;

/*
 * Initialize the selected serial port.
 * Returns true if the initialization was successful, false otherwise.
 */
bool init_serial(serial_port_t port);

/*
 * Write a character to the selected serial port.
 */
void write_serial(serial_port_t port, char c);

/*
 * Writes a null-terminated string to the selected serial port.
 */
void write_string(serial_port_t port, const char *str);

/*
 * Mounts the serial device on resource tree.
 */
core_status_t serial_device_mount(core_t *core);

#endif
