/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/hal.h>
#include <asm.h>
#include <boot/boot.h>
#include <interrupts/idt.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <libmemory.h>
#include <memory/heap.h>
#include <memory/vmm.h>
#include <pci/pci.h>
#include <tasking/scheduler.h>
#include <tasking/spinlock.h>
#include <tasking/task.h>
#include <uacpi/kernel_api.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IO_DELAY_PORT 0x80
#define IRQ_SLOT_COUNT 16
#define RFLAGS_IF_MASK 0x200U
#define PCI_HANDLE_VALID_BIT (1ULL << 40)

typedef struct
{
    spinlock_t lock;
    uacpi_u32 units;
} uacpi_semaphore_t;

typedef struct
{
    uint8_t irq;
    bool active;
    uacpi_interrupt_handler handler;
    uacpi_handle ctx;
} uacpi_irq_slot_t;

typedef struct uacpi_work_item
{
    uacpi_work_handler handler;
    uacpi_handle ctx;
    struct uacpi_work_item *next;
} uacpi_work_item_t;

static mem_freelist_t _uacpi_heap;
static bool _uacpi_heap_ready;
static spinlock_t _uacpi_heap_lock = SPINLOCK_INIT;
static spinlock_t _irq_lock = SPINLOCK_INIT;
static spinlock_t _work_lock = SPINLOCK_INIT;

static uacpi_irq_slot_t _irq_slots[IRQ_SLOT_COUNT];
static volatile uint32_t _irq_in_flight;

static uacpi_work_item_t *_work_head;
static uacpi_work_item_t *_work_tail;
static volatile uint32_t _work_pending;
static hal_signal_t *_work_signal;
static bool _work_worker_started;

static void _work_worker(void *context)
{
    (void) context;
    for (;;) {
        bool interrupts = spinlock_lock_irqsave(&_work_lock);
        uacpi_work_item_t *item = _work_head;
        if (item != NULL) {
            _work_head = item->next;
            if (_work_head == NULL)
                _work_tail = NULL;
            uacpi_work_handler handler = item->handler;
            uacpi_handle ctx = item->ctx;
            item->next = NULL;
            spinlock_unlock_irqrestore(&_work_lock, interrupts);

            if (handler != NULL)
                handler(ctx);

            interrupts = spinlock_lock_irqsave(&_work_lock);
            if (_work_pending > 0)
                _work_pending--;
            spinlock_unlock_irqrestore(&_work_lock, interrupts);
            continue;
        }
        spinlock_unlock_irqrestore(&_work_lock, interrupts);

        if (_work_signal != NULL)
            hal_signal_wait(_work_signal, UINT64_MAX);
        else
            asm_hlt();
    }
}

void uacpi_kernel_glue_init(void)
{
    if (_work_worker_started)
        return;
    _work_signal = hal_signal_create();
    if (_work_signal != NULL && task_create(_work_worker, NULL))
        _work_worker_started = true;
}

static void _uacpi_irq_dispatch(interrupt_registers_t *regs)
{
    uint8_t irq = (uint8_t) (regs->isr_number - 32);
    if (irq >= IRQ_SLOT_COUNT)
        return;

    bool interrupts = spinlock_lock_irqsave(&_irq_lock);
    uacpi_interrupt_handler handler = _irq_slots[irq].active ? _irq_slots[irq].handler : NULL;
    uacpi_handle ctx = _irq_slots[irq].ctx;
    if (handler != NULL)
        _irq_in_flight++;
    spinlock_unlock_irqrestore(&_irq_lock, interrupts);

    if (handler != NULL) {
        handler(ctx);
        interrupts = spinlock_lock_irqsave(&_irq_lock);
        if (_irq_in_flight > 0)
            _irq_in_flight--;
        spinlock_unlock_irqrestore(&_irq_lock, interrupts);
    }
}

uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr *out_rsdp_address)
{
    if (out_rsdp_address == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    if (limine_rsdp_request.response == NULL || limine_rsdp_request.response->address == NULL)
        return UACPI_STATUS_NOT_FOUND;

    uintptr_t addr = (uintptr_t) limine_rsdp_request.response->address;
    if (addr >= limine_hhdm_request.response->offset)
        addr = (uintptr_t) vmm_get_lhdm_addr((void *) addr);
    *out_rsdp_address = (uacpi_phys_addr) addr;
    return UACPI_STATUS_OK;
}

void *uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len)
{
    void *mapped = vmm_map_hhdm(
        (uintptr_t) addr, (size_t) len, PTFLAG_P | PTFLAG_RW | PTFLAG_PCD | PTFLAG_PWT);
    if (mapped == NULL)
        return UACPI_MAP_FAILED;
    return mapped;
}

void uacpi_kernel_unmap(void *addr, uacpi_size len)
{
    (void) addr;
    (void) len;
}

void uacpi_kernel_log(uacpi_log_level level, const uacpi_char *msg)
{
    const char *level_str;
    switch (level) {
    case UACPI_LOG_ERROR:
        level_str = "ERROR";
        break;
    case UACPI_LOG_WARN:
        level_str = "WARN";
        break;
    case UACPI_LOG_INFO:
        level_str = "INFO";
        break;
    case UACPI_LOG_TRACE:
        level_str = "TRACE";
        break;
    case UACPI_LOG_DEBUG:
        level_str = "DEBUG";
        break;
    default:
        level_str = "LOG";
        break;
    }
    debug_log("uACPI [%s]: %s", level_str, msg);
}

static pci_address_t _pci_address_from_handle(uacpi_handle handle)
{
    uint64_t raw = (uint64_t) (uintptr_t) handle;
    pci_address_t address = {
        .segment = (uint16_t) ((raw >> 24) & 0xFFFFU),
        .bus = (uint8_t) ((raw >> 16) & 0xFFU),
        .device = (uint8_t) ((raw >> 8) & 0xFFU),
        .function = (uint8_t) (raw & 0xFFU),
    };
    return address;
}

uacpi_status uacpi_kernel_pci_device_open(uacpi_pci_address address, uacpi_handle *out_handle)
{
    if (out_handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t pci_addr = {
        .segment = address.segment,
        .bus = address.bus,
        .device = address.device,
        .function = address.function,
    };
    if (!pci_config_can_access(pci_addr, 0, 4))
        return UACPI_STATUS_NOT_FOUND;

    uint64_t encoded = PCI_HANDLE_VALID_BIT | ((uint64_t) pci_addr.segment << 24)
                       | ((uint64_t) pci_addr.bus << 16) | ((uint64_t) pci_addr.device << 8)
                       | (uint64_t) pci_addr.function;
    *out_handle = (uacpi_handle) (uintptr_t) encoded;
    return UACPI_STATUS_OK;
}

void uacpi_kernel_pci_device_close(uacpi_handle handle)
{
    (void) handle;
}

uacpi_status uacpi_kernel_pci_read8(uacpi_handle device, uacpi_size offset, uacpi_u8 *value)
{
    if (device == NULL || value == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 1))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read8(address, (uint16_t) offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read16(uacpi_handle device, uacpi_size offset, uacpi_u16 *value)
{
    if (device == NULL || value == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 2))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read16(address, (uint16_t) offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read32(uacpi_handle device, uacpi_size offset, uacpi_u32 *value)
{
    if (device == NULL || value == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 4))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read32(address, (uint16_t) offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write8(uacpi_handle device, uacpi_size offset, uacpi_u8 value)
{
    if (device == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 1))
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_config_write8(address, (uint16_t) offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write16(uacpi_handle device, uacpi_size offset, uacpi_u16 value)
{
    if (device == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 2))
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_config_write16(address, (uint16_t) offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write32(uacpi_handle device, uacpi_size offset, uacpi_u32 value)
{
    if (device == NULL || offset > UINT16_MAX)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_address_t address = _pci_address_from_handle(device);
    if (!pci_config_can_access(address, (uint16_t) offset, 4))
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_config_write32(address, (uint16_t) offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_map(uacpi_io_addr base, uacpi_size len, uacpi_handle *out_handle)
{
    if (out_handle == NULL || base > 0xFFFFU || len > 0x10000U || base + len > 0x10000U)
        return UACPI_STATUS_INVALID_ARGUMENT;
    *out_handle = (uacpi_handle) (uintptr_t) (base + 1U);
    return UACPI_STATUS_OK;
}

void uacpi_kernel_io_unmap(uacpi_handle handle)
{
    (void) handle;
}

uacpi_status uacpi_kernel_io_read8(uacpi_handle handle, uacpi_size offset, uacpi_u8 *out_value)
{
    if (handle == NULL || out_value == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    *out_value = asm_inb(port);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_read16(uacpi_handle handle, uacpi_size offset, uacpi_u16 *out_value)
{
    if (handle == NULL || out_value == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    *out_value = asm_inw(port);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_read32(uacpi_handle handle, uacpi_size offset, uacpi_u32 *out_value)
{
    if (handle == NULL || out_value == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    *out_value = asm_inl(port);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write8(uacpi_handle handle, uacpi_size offset, uacpi_u8 in_value)
{
    if (handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    asm_outb(in_value, port);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write16(uacpi_handle handle, uacpi_size offset, uacpi_u16 in_value)
{
    if (handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    asm_outw(in_value, port);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write32(uacpi_handle handle, uacpi_size offset, uacpi_u32 in_value)
{
    if (handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint16_t port = (uint16_t) (((uintptr_t) handle - 1U) + offset);
    asm_outl(in_value, port);
    return UACPI_STATUS_OK;
}

void *uacpi_kernel_alloc(uacpi_size size)
{
    bool interrupts = spinlock_lock_irqsave(&_uacpi_heap_lock);
    if (!_uacpi_heap_ready) {
        mem_freelist_init(&_uacpi_heap, heap_allocator());
        _uacpi_heap_ready = true;
    }
    void *ptr = mem_freelist_alloc(&_uacpi_heap, size == 0 ? 1 : (size_t) size);
    spinlock_unlock_irqrestore(&_uacpi_heap_lock, interrupts);
    return ptr;
}

void uacpi_kernel_free(void *mem)
{
    if (mem == NULL)
        return;
    bool interrupts = spinlock_lock_irqsave(&_uacpi_heap_lock);
    if (_uacpi_heap_ready)
        mem_freelist_free(&_uacpi_heap, mem);
    spinlock_unlock_irqrestore(&_uacpi_heap_lock, interrupts);
}

uacpi_u64 uacpi_kernel_get_nanoseconds_since_boot(void)
{
    return timer_get_ticks() * 1000000ULL;
}

void uacpi_kernel_stall(uacpi_u8 usec)
{
    for (uacpi_u8 i = 0; i < usec; i++)
        asm_outb(0, IO_DELAY_PORT);
}

void uacpi_kernel_sleep(uacpi_u64 msec)
{
    if (msec == 0)
        return;
    uint64_t target = timer_get_ticks() + msec;
    while (timer_get_ticks() < target) {
        if ((asm_read_rflags() & RFLAGS_IF_MASK) != 0)
            asm_hlt();
        else
            asm_pause();
    }
}

uacpi_handle uacpi_kernel_create_semaphore(uacpi_u32 initial_units)
{
    uacpi_semaphore_t *sem = uacpi_kernel_alloc(sizeof(uacpi_semaphore_t));
    if (sem == NULL)
        return NULL;
    sem->lock.locked = 0;
    sem->units = initial_units;
    return sem;
}

void uacpi_kernel_free_semaphore(uacpi_handle handle)
{
    uacpi_kernel_free(handle);
}

uacpi_thread_id uacpi_kernel_get_thread_id(void)
{
    task_t *task = scheduler_current_task();
    return task != NULL ? (uacpi_thread_id) task : (uacpi_thread_id) (uintptr_t) 1U;
}

uacpi_interrupt_state uacpi_kernel_disable_interrupts(void)
{
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    return (uacpi_interrupt_state) flags;
}

void uacpi_kernel_restore_interrupts(uacpi_interrupt_state state)
{
    if ((state & RFLAGS_IF_MASK) != 0)
        asm_sti();
}

uacpi_status uacpi_kernel_wait_for_semaphore(uacpi_handle handle, uacpi_u16 timeout)
{
    if (handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uacpi_semaphore_t *sem = handle;
    uint64_t deadline = timeout != 0xFFFFU ? timer_get_ticks() + timeout : UINT64_MAX;

    for (;;) {
        bool interrupts = spinlock_lock_irqsave(&sem->lock);
        if (sem->units > 0) {
            sem->units--;
            spinlock_unlock_irqrestore(&sem->lock, interrupts);
            return UACPI_STATUS_OK;
        }
        spinlock_unlock_irqrestore(&sem->lock, interrupts);

        if (timeout == 0)
            return UACPI_STATUS_TIMEOUT;
        if (timeout != 0xFFFFU && timer_get_ticks() >= deadline)
            return UACPI_STATUS_TIMEOUT;

        if ((asm_read_rflags() & RFLAGS_IF_MASK) != 0)
            asm_hlt();
        else
            asm_pause();
    }
}

void uacpi_kernel_signal_semaphore(uacpi_handle handle)
{
    if (handle == NULL)
        return;
    uacpi_semaphore_t *sem = handle;
    bool interrupts = spinlock_lock_irqsave(&sem->lock);
    if (sem->units < UINT32_MAX)
        sem->units++;
    spinlock_unlock_irqrestore(&sem->lock, interrupts);
}

uacpi_status uacpi_kernel_handle_firmware_request(uacpi_firmware_request *req)
{
    if (req == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;

    switch (req->type) {
    case UACPI_FIRMWARE_REQUEST_TYPE_BREAKPOINT:
        debug_log("uACPI firmware breakpoint requested\n");
        break;
    case UACPI_FIRMWARE_REQUEST_TYPE_FATAL:
        debug_log(
            "uACPI firmware fatal error: type=%u code=%u arg=0x%lx\n",
            (unsigned int) req->fatal.type,
            (unsigned int) req->fatal.code,
            (uintptr_t) req->fatal.arg);
        break;
    default:
        break;
    }
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_install_interrupt_handler(
    uacpi_u32 irq, uacpi_interrupt_handler handler, uacpi_handle ctx, uacpi_handle *out_irq_handle)
{
    if (irq >= IRQ_SLOT_COUNT || handler == NULL || out_irq_handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;

    bool interrupts = spinlock_lock_irqsave(&_irq_lock);
    if (_irq_slots[irq].active) {
        spinlock_unlock_irqrestore(&_irq_lock, interrupts);
        return UACPI_STATUS_ALREADY_EXISTS;
    }
    _irq_slots[irq].irq = (uint8_t) irq;
    _irq_slots[irq].handler = handler;
    _irq_slots[irq].ctx = ctx;
    _irq_slots[irq].active = true;
    irq_register_handler((uint8_t) irq, _uacpi_irq_dispatch);
    *out_irq_handle = &_irq_slots[irq];
    spinlock_unlock_irqrestore(&_irq_lock, interrupts);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_uninstall_interrupt_handler(
    uacpi_interrupt_handler handler, uacpi_handle irq_handle)
{
    if (irq_handle == NULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uacpi_irq_slot_t *slot = irq_handle;

    bool interrupts = spinlock_lock_irqsave(&_irq_lock);
    if (!slot->active || slot->handler != handler) {
        spinlock_unlock_irqrestore(&_irq_lock, interrupts);
        return UACPI_STATUS_NOT_FOUND;
    }
    irq_unregister_handler(slot->irq);
    slot->active = false;
    slot->handler = NULL;
    slot->ctx = NULL;
    spinlock_unlock_irqrestore(&_irq_lock, interrupts);
    return UACPI_STATUS_OK;
}

uacpi_handle uacpi_kernel_create_spinlock(void)
{
    spinlock_t *lock = uacpi_kernel_alloc(sizeof(spinlock_t));
    if (lock == NULL)
        return NULL;
    lock->locked = 0;
    return lock;
}

void uacpi_kernel_free_spinlock(uacpi_handle handle)
{
    uacpi_kernel_free(handle);
}

uacpi_cpu_flags uacpi_kernel_lock_spinlock(uacpi_handle handle)
{
    return (uacpi_cpu_flags) spinlock_lock_irqsave((spinlock_t *) handle);
}

void uacpi_kernel_unlock_spinlock(uacpi_handle handle, uacpi_cpu_flags flags)
{
    spinlock_unlock_irqrestore((spinlock_t *) handle, flags != 0);
}

uacpi_handle uacpi_kernel_create_work_item(void)
{
    uacpi_work_item_t *item = uacpi_kernel_alloc(sizeof(uacpi_work_item_t));
    if (item == NULL)
        return NULL;
    item->handler = NULL;
    item->ctx = NULL;
    item->next = NULL;
    return item;
}

void uacpi_kernel_free_work_item(uacpi_handle handle)
{
    uacpi_kernel_free(handle);
}

void uacpi_kernel_schedule_work(
    uacpi_work_type type, uacpi_handle work_item, uacpi_work_handler handler, uacpi_handle ctx)
{
    (void) type;
    if (work_item == NULL || handler == NULL)
        return;

    if (!_work_worker_started) {
        handler(ctx);
        return;
    }

    uacpi_work_item_t *item = work_item;
    bool interrupts = spinlock_lock_irqsave(&_work_lock);
    item->handler = handler;
    item->ctx = ctx;
    item->next = NULL;
    if (_work_tail != NULL)
        _work_tail->next = item;
    else
        _work_head = item;
    _work_tail = item;
    _work_pending++;
    spinlock_unlock_irqrestore(&_work_lock, interrupts);

    if (_work_signal != NULL)
        hal_signal_raise(_work_signal);
}

uacpi_status uacpi_kernel_wait_for_work_completion(void)
{
    for (;;) {
        bool interrupts = spinlock_lock_irqsave(&_irq_lock);
        uint32_t in_flight = _irq_in_flight;
        spinlock_unlock_irqrestore(&_irq_lock, interrupts);
        if (in_flight == 0)
            break;
        if ((asm_read_rflags() & RFLAGS_IF_MASK) != 0)
            asm_hlt();
        else
            asm_pause();
    }

    for (;;) {
        bool interrupts = spinlock_lock_irqsave(&_work_lock);
        uint32_t pending = _work_pending;
        spinlock_unlock_irqrestore(&_work_lock, interrupts);
        if (pending == 0)
            break;
        if ((asm_read_rflags() & RFLAGS_IF_MASK) != 0)
            asm_hlt();
        else
            asm_pause();
    }

    return UACPI_STATUS_OK;
}
