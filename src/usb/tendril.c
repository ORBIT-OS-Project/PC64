/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include "tendril.h"

#include <asm.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <libmemory.h>
#include <memory/heap.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <pci/pci.h>
#include <tasking/scheduler.h>
#include <tendril/glue.h>

#define DMA32_LIMIT 0x100000000ULL
#define NS_PER_SEC 1000000000ULL
#define NS_PER_MS 1000000ULL
#define TSC_CALIBRATION_MS 20ULL

static uint64_t _tsc_base;
static uint64_t _ns_per_tsc_fp32;

static inline uint64_t _rdtsc(void)
{
    uint32_t low, high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
    return ((uint64_t) high << 32) | low;
}

static inline void _cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static uint64_t _detect_tsc_hz(void)
{
    uint32_t max_leaf, eax, ebx, ecx, edx;
    _cpuid(0, &max_leaf, &ebx, &ecx, &edx);
    if (max_leaf >= 0x15U) {
        _cpuid(0x15U, &eax, &ebx, &ecx, &edx);
        if (eax != 0 && ebx != 0 && ecx != 0)
            return ((uint64_t) ecx * ebx) / eax;
    }

    uint64_t start_tick = timer_get_ticks();
    while (timer_get_ticks() == start_tick)
        asm_pause();

    uint64_t t0 = _rdtsc();
    uint64_t target_tick = timer_get_ticks() + TSC_CALIBRATION_MS;
    while (timer_get_ticks() < target_tick)
        asm_pause();
    uint64_t t1 = _rdtsc();

    if (t1 <= t0)
        return 0;
    return (t1 - t0) * (1000ULL / TSC_CALIBRATION_MS);
}

void usb_clock_init(void)
{
    uint64_t tsc_hz = _detect_tsc_hz();
    _tsc_base = _rdtsc();
    if (tsc_hz != 0)
        _ns_per_tsc_fp32 = (NS_PER_SEC << 32) / tsc_hz;
    else
        _ns_per_tsc_fp32 = 0;
}

void *tendril_glue_alloc(size_t size)
{
    return mem_alloc(heap_allocator(), size == 0 ? 1 : size);
}

void tendril_glue_free(void *ptr, size_t size)
{
    if (ptr == NULL)
        return;
    mem_free(heap_allocator(), ptr, size == 0 ? 1 : size);
}

void *tendril_glue_dma_alloc(void *ctx, size_t size, size_t align, bool dma32, uint64_t *dma)
{
    (void) ctx;
    if (dma == NULL)
        return NULL;

    size_t pages = size == 0 ? 1 : (size + PAGE_SIZE - 1) / PAGE_SIZE;
    size_t align_pages = align > PAGE_SIZE ? align / PAGE_SIZE : 1;
    uintptr_t max_phys = dma32 ? (uintptr_t) DMA32_LIMIT : 0;

    void *phys = pmm_alloc_aligned(pages, align_pages, max_phys);
    if (phys == NULL)
        return NULL;

    *dma = (uint64_t) (uintptr_t) phys;
    return vmm_get_hhdm_addr(phys);
}

void tendril_glue_dma_free(void *ctx, void *ptr, size_t size)
{
    (void) ctx;
    if (ptr == NULL)
        return;

    size_t pages = size == 0 ? 1 : (size + PAGE_SIZE - 1) / PAGE_SIZE;
    pmm_free(vmm_get_lhdm_addr(ptr), pages);
}

size_t tendril_glue_dma_map(void *ctx, void *ptr, size_t size, int dir, uint64_t *dma)
{
    (void) ctx;
    (void) dir;
    if (ptr == NULL || size == 0 || dma == NULL)
        return 0;

    uintptr_t phys;
    if (!vmm_virt_to_phys(ptr, &phys))
        return 0;

    *dma = (uint64_t) phys;
    size_t room = PAGE_SIZE - ((uintptr_t) ptr & (PAGE_SIZE - 1));
    return size < room ? size : room;
}

void tendril_glue_dma_unmap(void *ctx, void *ptr, size_t size, int dir, uint64_t dma)
{
    (void) ctx;
    (void) ptr;
    (void) size;
    (void) dir;
    (void) dma;
}

void tendril_glue_dma_barrier(void)
{
    __asm__ volatile("mfence" ::: "memory");
}

uint8_t tendril_glue_read8(void *ctx, uint32_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    uint8_t value = hc->pio ? asm_inb((uint16_t) (hc->port + offset))
                            : *(volatile uint8_t *) (hc->mmio + offset);
    __asm__ volatile("" ::: "memory");
    return value;
}

uint16_t tendril_glue_read16(void *ctx, uint32_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    uint16_t value = hc->pio ? asm_inw((uint16_t) (hc->port + offset))
                             : *(volatile uint16_t *) (hc->mmio + offset);
    __asm__ volatile("" ::: "memory");
    return value;
}

uint32_t tendril_glue_read32(void *ctx, uint32_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    uint32_t value = hc->pio ? asm_inl((uint16_t) (hc->port + offset))
                             : *(volatile uint32_t *) (hc->mmio + offset);
    __asm__ volatile("" ::: "memory");
    return value;
}

void tendril_glue_write8(void *ctx, uint32_t offset, uint8_t value)
{
    usb_hc_ctx_t *hc = ctx;
    __asm__ volatile("" ::: "memory");
    if (hc->pio)
        asm_outb(value, (uint16_t) (hc->port + offset));
    else
        *(volatile uint8_t *) (hc->mmio + offset) = value;
}

void tendril_glue_write16(void *ctx, uint32_t offset, uint16_t value)
{
    usb_hc_ctx_t *hc = ctx;
    __asm__ volatile("" ::: "memory");
    if (hc->pio)
        asm_outw(value, (uint16_t) (hc->port + offset));
    else
        *(volatile uint16_t *) (hc->mmio + offset) = value;
}

void tendril_glue_write32(void *ctx, uint32_t offset, uint32_t value)
{
    usb_hc_ctx_t *hc = ctx;
    __asm__ volatile("" ::: "memory");
    if (hc->pio)
        asm_outl(value, (uint16_t) (hc->port + offset));
    else
        *(volatile uint32_t *) (hc->mmio + offset) = value;
}

uint8_t tendril_glue_pci_read8(void *ctx, uint16_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    return pci_config_read8(hc->pci_address, offset);
}

uint16_t tendril_glue_pci_read16(void *ctx, uint16_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    return pci_config_read16(hc->pci_address, offset);
}

uint32_t tendril_glue_pci_read32(void *ctx, uint16_t offset)
{
    usb_hc_ctx_t *hc = ctx;
    return pci_config_read32(hc->pci_address, offset);
}

void tendril_glue_pci_write8(void *ctx, uint16_t offset, uint8_t value)
{
    usb_hc_ctx_t *hc = ctx;
    pci_config_write8(hc->pci_address, offset, value);
}

void tendril_glue_pci_write16(void *ctx, uint16_t offset, uint16_t value)
{
    usb_hc_ctx_t *hc = ctx;
    pci_config_write16(hc->pci_address, offset, value);
}

void tendril_glue_pci_write32(void *ctx, uint16_t offset, uint32_t value)
{
    usb_hc_ctx_t *hc = ctx;
    pci_config_write32(hc->pci_address, offset, value);
}

bool tendril_glue_pci_find_read8(
    void *ctx, uint16_t vendor, uint16_t device, uint16_t offset, uint8_t *value)
{
    (void) ctx;
    if (value == NULL)
        return false;

    const pci_device_t *pci_dev = pci_find_device(vendor, device);
    if (pci_dev == NULL || !pci_config_can_access(pci_dev->address, offset, 1))
        return false;

    *value = pci_config_read8(pci_dev->address, offset);
    return true;
}

uint64_t tendril_glue_time_ns(void)
{
    if (_ns_per_tsc_fp32 == 0)
        return timer_get_ticks() * NS_PER_MS;

    uint64_t delta = _rdtsc() - _tsc_base;
    __extension__ unsigned __int128 ns = (__extension__(unsigned __int128) delta)
                                         * _ns_per_tsc_fp32;
    return (uint64_t) (ns >> 32);
}

void tendril_glue_lock(void *ctx)
{
    usb_hc_ctx_t *hc = ctx;
    scheduler_lock_acquire(&hc->lock);
}

void tendril_glue_unlock(void *ctx)
{
    usb_hc_ctx_t *hc = ctx;
    scheduler_lock_release(&hc->lock);
}

void tendril_glue_log(int level, const char *message)
{
    const char *level_str;
    switch (level) {
    case TENDRIL_LOG_ERROR:
        level_str = "ERROR";
        break;
    case TENDRIL_LOG_WARN:
        level_str = "WARN";
        break;
    case TENDRIL_LOG_INFO:
        level_str = "INFO";
        break;
    case TENDRIL_LOG_DEBUG:
        level_str = "DEBUG";
        break;
    case TENDRIL_LOG_TRACE:
        level_str = "TRACE";
        break;
    default:
        level_str = "LOG";
        break;
    }
    debug_log("USB [%s]: %s\n", level_str, message);
}
