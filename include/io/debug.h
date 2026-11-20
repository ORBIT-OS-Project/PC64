/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_DEBUG_H
#define PC_DEBUG_H

#include <limine.h>
#include <io/serial.h>

#include <stdbool.h>

/*
 * Start the serial port for debugging.
 * Returns true if serial port debugging was started successfully, false otherwise.
 */
bool start_debug_serial(serial_port_t port);

/*
 * Start the console for debugging.
 * Returns true if console debugging was started successfully, false otherwise.
 */
bool start_debug_console(struct limine_framebuffer *fb);

/*
 * Stop the console for debugging.
 */
void stop_debug_console(void);

#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)

/*
 * Print a formatted debug message.
 */
#define debug_log(...) _debug_log_fmt(__FILE__ ":" TOSTRING(__LINE__) ": " __VA_ARGS__)

#define debug_assert(expr) _debug_assert(expr, __FILE__ ":" TOSTRING(__LINE__), #expr)

void _debug_log_fmt(const char *format, ...);

bool _debug_assert(bool expr, const char *line, const char *expr_str);

#endif
