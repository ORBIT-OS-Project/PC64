/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <interrupts/timer.h>
#include <io/debug.h>
#include <tasking/spinlock.h>

#include <stdarg.h>
#include <stdint.h>

static serial_port_t _debug_port = 0;
static spinlock_t _debug_lock = SPINLOCK_INIT;

static inline void _debug_write_char(char c)
{
    if (_debug_port)
        write_serial(_debug_port, c);
}

static inline void _debug_write_string(const char *str)
{
    if (_debug_port)
        write_string(_debug_port, str);
}

static inline void _debug_logu64(uint64_t value)
{
    char buffer[21];
    int i = 0;

    if (value == 0) {
        buffer[i++] = '0';
    } else {
        while (value > 0) {
            buffer[i++] = '0' + (value % 10);
            value /= 10;
        }
    }

    for (int j = 0; j < i / 2; j++) {
        char tmp = buffer[j];
        buffer[j] = buffer[i - j - 1];
        buffer[i - j - 1] = tmp;
    }

    buffer[i] = '\0';
    _debug_write_string(buffer);
}

bool start_debug_serial(serial_port_t port)
{
    if (init_serial(port)) {
        _debug_port = port;
        return true;
    }
    return false;
}

static inline void _debug_logd(int d)
{
    char buffer[16];
    int i = 0, is_negative = 0;

    if (d < 0) {
        is_negative = 1;
        d = -d;
    }

    if (d == 0) {
        buffer[i++] = '0';
    } else {
        while (d > 0) {
            buffer[i++] = '0' + (d % 10);
            d /= 10;
        }

        if (is_negative)
            buffer[i++] = '-';
    }

    for (int j = 0; j < i / 2; j++) {
        char tmp = buffer[j];
        buffer[j] = buffer[i - j - 1];
        buffer[i - j - 1] = tmp;
    }

    buffer[i] = '\0';
    _debug_write_string(buffer);
}

static inline void _debug_logx(uintptr_t x)
{
    char buffer[2 * sizeof(uintptr_t) + 1];
    int i = 0;

    if (x == 0) {
        buffer[i++] = '0';
    } else {
        while (x > 0) {
            uint8_t digit = x % 16;
            if (digit < 10)
                buffer[i++] = '0' + digit;
            else
                buffer[i++] = 'a' + (digit - 10);
            x /= 16;
        }
    }

    for (int j = 0; j < i / 2; j++) {
        char tmp = buffer[j];
        buffer[j] = buffer[i - j - 1];
        buffer[i - j - 1] = tmp;
    }

    buffer[i] = '\0';
    _debug_write_string(buffer);
}

void _debug_log_fmt(const char *format, ...)
{
    va_list args;

    if (!_debug_port)
        return;

    bool interrupts_enabled = spinlock_lock_irqsave(&_debug_lock);
    va_start(args, format);
    uint64_t ticks = timer_get_ticks();
    _debug_write_char('[');
    _debug_logu64(ticks);
    _debug_write_string(" ms] ");
    while (*format != '\0') {
        if (*format == '%') {
            format++;
            switch (*format) {
            case 's': {
                const char *str = va_arg(args, const char *);
                _debug_write_string(str);
            } break;
            case 'c': {
                char c = va_arg(args, int);
                _debug_write_char(c);
            } break;
            case 'd':
                _debug_logd(va_arg(args, int));
                break;
            case 'u':
                _debug_logu64(va_arg(args, unsigned int));
                break;
            case 'l':
                if (format[1] == 'u') {
                    format++;
                    _debug_logu64(va_arg(args, uint64_t));
                } else if (format[1] == 'x') {
                    format++;
                    _debug_logx(va_arg(args, uintptr_t));
                }
                break;
            case 'x':
                _debug_logx(va_arg(args, uintptr_t));
                break;
            case '%': {
                _debug_write_char('%');
            } break;
            }
        } else {
            _debug_write_char(*format);
        }
        format++;
    }

    va_end(args);
    spinlock_unlock_irqrestore(&_debug_lock, interrupts_enabled);
}

bool _debug_assert(bool expr, const char *line, const char *expr_str)
{
    if (!expr)
        _debug_log_fmt("%s: Assertion \"%s\" failed\n", line, expr_str);
    return expr;
}
