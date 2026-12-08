/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/fs.h>
#include <CORE/hal.h>
#include <CORE/rsmgr.h>
#include <io/debug.h>
#include <io/serial.h>

#include <asm.h>
#include <stdint.h>
#include <string.h>
#include <tasking/spinlock.h>

static spinlock_t _serial_lock = SPINLOCK_INIT;

bool init_serial(serial_port_t port)
{
    /* https://wiki.osdev.org/Serial_Ports#Initialization */
    asm_outb(0x00, port + 1); /* Disable all interrupts */
    asm_outb(0x80, port + 3); /* Enable DLAB (set baud rate divisor) */
    asm_outb(0x03, port + 0); /* Set divisor to 3 (lo byte) 38400 baud */
    asm_outb(0x00, port + 1); /* (hi byte) */
    asm_outb(0x03, port + 3); /* 8 bits, no parity, one stop bit */
    asm_outb(0xC7, port + 2); /* Enable FIFO */
    asm_outb(0x0B, port + 4); /* IRQs enabled, RTS/DSR set */
    asm_outb(0x1E, port + 4); /* Set in loopback mode, test the serial chip */
    asm_outb(0xAE, port + 0); /* Test serial chip */

    /* Check if serial is faulty (i.e: not same byte as sent) */
    if (asm_inb(port + 0) != 0xAE) {
        return 0;
    }

    /* If serial is not faulty set it in normal operation mode
	(not-loopback with IRQs enabled and OUT#1 and OUT#2 bits enabled) */
    asm_outb(0x0F, port + 4);
    return 1;
}

void write_serial(serial_port_t port, char c)
{
    /* https://wiki.osdev.org/Serial_Ports#Sending_data */
    while ((asm_inb(port + 5) & 0x20) == 0)
        ;
    asm_outb(c, port);
}

void write_string(serial_port_t port, const char *str)
{
    for (size_t i = 0; str[i] != '\0'; i++)
        write_serial(port, str[i]);
}

static uint32_t _serial_read(void *buffer, uint32_t capacity)
{
    uint8_t *bytes = buffer;
    uint32_t count = 0;
    bool interrupts_enabled;
    interrupts_enabled = spinlock_lock_irqsave(&_serial_lock);
    while (count < capacity && (asm_inb(SERIAL_COM1 + 5) & 0x01) != 0)
        bytes[count++] = asm_inb(SERIAL_COM1);
    spinlock_unlock_irqrestore(&_serial_lock, interrupts_enabled);
    return count;
}

static uint32_t _serial_write(const void *buffer, uint32_t count)
{
    const uint8_t *bytes = buffer;
    uint32_t written = 0;
    bool interrupts_enabled;
    interrupts_enabled = spinlock_lock_irqsave(&_serial_lock);
    while (written < count && (asm_inb(SERIAL_COM1 + 5) & 0x20) != 0)
        asm_outb(bytes[written++], SERIAL_COM1);
    spinlock_unlock_irqrestore(&_serial_lock, interrupts_enabled);
    return written;
}

static int _device_root;
static int _device_serial;

static core_status_t _resolve(
    void *context,
    vm_task_t *caller,
    const char *path,
    void **out_resource,
    core_rsrc_kind_t *out_kind)
{
    const char *name = path + (path[0] == '/');
    size_t size = strlen(name);
    (void) context;
    (void) caller;
    while (size > 0u && name[size - 1u] == '/')
        size--;
    if (size == 0u) {
        *out_resource = &_device_root;
        *out_kind = CORE_RSRC_KIND_DIRECTORY;
        return CORE_OK;
    }
    if (size == sizeof("serial") - 1u && memcmp(name, "serial", size) == 0) {
        *out_resource = &_device_serial;
        *out_kind = CORE_RSRC_KIND_RESOURCE;
        return CORE_OK;
    }
    return CORE_ERROR_NOT_FOUND;
}

static core_status_t _describe(
    core_rsrc_job_t *job, void *context, void *resource, void **out_bytes, uint32_t *out_size)
{
    core_fs_info_t info = {0};
    (void) context;
    if (resource == &_device_root) {
        info.kind = CORE_RSRC_KIND_DIRECTORY;
        info.child_count = 1;
    } else if (resource == &_device_serial)
        info.kind = CORE_RSRC_KIND_RESOURCE;
    else
        return CORE_ERROR_NOT_FOUND;
    return core_rsrc_copy_out(job, &info, sizeof(info), out_bytes, out_size);
}

static core_status_t _list(
    core_rsrc_job_t *job,
    void *context,
    void *resource,
    uint64_t cursor,
    uint32_t max_bytes,
    void **out_bytes,
    uint32_t *out_size)
{
    uint8_t entry[8u + sizeof("serial") - 1u];
    uint32_t written = 0;
    uint64_t position = 0;
    (void) context;
    if (resource != &_device_root)
        return CORE_ERROR_NOT_DIRECTORY;
    if (max_bytes < sizeof(entry)
        || core_rsrc_list_add(
               entry, sizeof(entry), &written, &position, cursor, CORE_RSRC_KIND_RESOURCE, "serial")
               < 0)
        return core_rsrc_copy_out(job, NULL, 0, out_bytes, out_size);
    return core_rsrc_copy_out(job, entry, written, out_bytes, out_size);
}

static core_status_t _control(
    core_rsrc_job_t *job,
    void *context,
    vm_task_t *caller,
    void *resource,
    uint32_t op,
    const void *input,
    uint32_t input_size,
    uint32_t max_bytes,
    void **out_bytes,
    uint32_t *out_size)
{
    uint32_t count;
    (void) context;
    (void) caller;
    *out_bytes = NULL;
    *out_size = 0;
    if (resource != &_device_serial)
        return CORE_ERROR_NOT_SUPPORTED;
    if (op == CORE_FS_OP_READ) {
        uint8_t *buffer;
        if (input_size != 12u)
            return CORE_ERROR_INVALID_ARGUMENT;
        memcpy(&count, (const uint8_t *) input + 8u, 4u);
        if (count > max_bytes)
            return CORE_ERROR_OUT_OF_RANGE;
        if (count == 0)
            return CORE_OK;
        buffer = core_rsrc_job_alloc(job, count);
        if (buffer == NULL)
            return CORE_ERROR_NO_MEMORY;
        count = _serial_read(buffer, count);
        if (count == 0) {
            return CORE_OK;
        }
        *out_bytes = buffer;
        *out_size = count;
        return CORE_OK;
    }
    if (op == CORE_FS_OP_WRITE) {
        if (input_size < 8u)
            return CORE_ERROR_INVALID_ARGUMENT;
        if (max_bytes < sizeof(count))
            return CORE_ERROR_OUT_OF_RANGE;
        count = _serial_write((const uint8_t *) input + 8u, input_size - 8u);
        return core_rsrc_copy_out(job, &count, sizeof(count), out_bytes, out_size);
    }
    return CORE_ERROR_NOT_SUPPORTED;
}

static const core_rsrc_ops_t _ops = {
    .resolve = _resolve,
    .describe = _describe,
    .list = _list,
    .control = _control,
};

core_status_t serial_device_mount(core_t *core)
{
    core_status_t status = core_rsrc_mount(core, "device://", &_ops, NULL);
    if (status == CORE_OK)
        debug_log("Mounted device://serial\n");
    return status;
}
