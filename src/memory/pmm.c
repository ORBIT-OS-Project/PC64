/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <io/debug.h>
#include <memory/mmap.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <tasking/spinlock.h>

static uint8_t *_bitmap;
static uint8_t *_bitmap_end;
static size_t _bitmap_size;
static size_t _bitmap_page_count;
static size_t _next_alloc_byte;

static spinlock_t _pmm_lock = SPINLOCK_INIT;

static uintptr_t _align_up(uintptr_t value, uintptr_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

static void _mark_pages_used(size_t start_page, size_t number_of_pages)
{
    for (size_t j = start_page; j < start_page + number_of_pages; j++) {
        size_t byte_idx = j / 8;
        size_t bit_idx = j % 8;
        _bitmap[byte_idx] |= (1 << bit_idx);
    }
}

static void *_allocate_pages(size_t start_page, size_t number_of_pages)
{
    void *base_addr = (void *) (start_page * PAGE_SIZE);
    _mark_pages_used(start_page, number_of_pages);
    return (void *) base_addr;
}

static inline void *_process_byte(
    size_t byte, size_t *free_pages, size_t *start_page, size_t number_of_pages)
{
    size_t page_index = byte * 8;

    /* Skip scanning fully free bytes */
    if (_bitmap[byte] == 0x00 && page_index + 8 <= _bitmap_page_count) {
        if (*free_pages == 0) {
            *start_page = page_index;
        }
        *free_pages += 8;
        if (*free_pages >= number_of_pages) {
            return _allocate_pages(*start_page, number_of_pages);
        } else {
            return NULL;
        }
    }

    for (size_t bit = 0; bit < 8 && page_index + bit < _bitmap_page_count; bit++) {
        size_t i = page_index + bit;
        uint8_t bit_mask = 1 << bit;

        if (!(_bitmap[byte] & bit_mask)) {
            if (*free_pages == 0) {
                *start_page = i;
            }
            (*free_pages)++;

            if (*free_pages == number_of_pages) {
                return _allocate_pages(*start_page, number_of_pages);
            }
        } else {
            *free_pages = 0;
        }
    }

    return NULL;
}

void pmm_init(void)
{
    const mmap_entry_t *biggest = NULL;
    uintptr_t physical_memory_end = 0;
    for (size_t i = 0; i < mmap_entry_count; i++) {
        const mmap_entry_t *entry = &mmap_entries[i];
        if (entry->type == MMAP_USABLE) {
            if (biggest == NULL || entry->length > biggest->length)
                biggest = entry;
            if (entry->base + entry->length > physical_memory_end)
                physical_memory_end = entry->base + entry->length;
        }
    }

    _bitmap_page_count = physical_memory_end / PAGE_SIZE;
    _bitmap_size = (_bitmap_page_count + 7) / 8;
    uintptr_t bitmap_phys = biggest != NULL ? _align_up(biggest->base, PAGE_SIZE) : 0;
    if (biggest == NULL || bitmap_phys == 0
        || bitmap_phys + _align_up(_bitmap_size, PAGE_SIZE) > biggest->base + biggest->length) {
        debug_log("Failed to reserve the PMM bitmap\n");
        while (1)
            __asm__("hlt");
    }

    _bitmap = vmm_get_hhdm_addr((void *) bitmap_phys);
    _bitmap_end = _bitmap + _bitmap_size;

    for (size_t i = 0; i < _bitmap_size; i++)
        _bitmap[i] = 0xFF;
    for (size_t i = 0; i < mmap_entry_count; i++) {
        const mmap_entry_t *entry = &mmap_entries[i];
        if (entry->type != MMAP_USABLE)
            continue;
        size_t first_page = _align_up(entry->base, PAGE_SIZE) / PAGE_SIZE;
        size_t last_page = (entry->base + entry->length) / PAGE_SIZE;
        for (size_t j = first_page; j < last_page; j++)
            _bitmap[j / 8] &= ~(1 << (j % 8));
    }
    _mark_pages_used(0, 1);
    _mark_pages_used(bitmap_phys / PAGE_SIZE, _align_up(_bitmap_size, PAGE_SIZE) / PAGE_SIZE);
    _next_alloc_byte = 0;
    size_t free_pages = pmm_free_pages();
    debug_log(
        "PMM initialized: %lu free pages (%lu KiB), bitmap at 0x%x (%lu bytes)\n",
        (uint64_t) free_pages,
        (uint64_t) (free_pages * (PAGE_SIZE / 1024)),
        bitmap_phys,
        (uint64_t) _bitmap_size);
}

void *pmm_alloc(size_t pages)
{
    if (pages == 0 || pages > _bitmap_page_count)
        return NULL;

    bool pmm_interrupts = spinlock_lock_irqsave(&_pmm_lock);
    size_t current_free_pages = 0;
    size_t start_page = 0;
    void *result = NULL;

    for (size_t scanned = 0; scanned < _bitmap_size; scanned++) {
        size_t byte = (_next_alloc_byte + scanned) % _bitmap_size;
        if (scanned > 0 && byte == 0)
            current_free_pages = 0;

        /* Skip fully used bytes */
        if (_bitmap[byte] == 0xFF) {
            current_free_pages = 0;
            continue;
        }

        result = _process_byte(byte, &current_free_pages, &start_page, pages);
        if (result) {
            size_t next_page = start_page + pages;
            _next_alloc_byte = next_page / 8;
            if (_next_alloc_byte >= _bitmap_size)
                _next_alloc_byte = 0;
            spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
            return result;
        }
    }

    spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
    debug_log("pmm_alloc failed: Could not find %d contiguous pages\n", pages);
    return NULL;
}

void *pmm_alloc_aligned(size_t pages, size_t align_pages, uintptr_t max_phys)
{
    if (pages == 0 || pages > _bitmap_page_count)
        return NULL;
    if (align_pages == 0)
        align_pages = 1;
    if ((align_pages & (align_pages - 1)) != 0)
        return NULL;

    size_t max_pages = _bitmap_page_count;
    if (max_phys != 0 && max_phys / PAGE_SIZE < max_pages)
        max_pages = max_phys / PAGE_SIZE;
    if (pages > max_pages)
        return NULL;

    bool pmm_interrupts = spinlock_lock_irqsave(&_pmm_lock);
    size_t page = 0;
    while (page + pages <= max_pages) {
        if ((page & (align_pages - 1)) != 0) {
            page = (page + align_pages - 1) & ~(align_pages - 1);
            continue;
        }
        bool ok = true;
        for (size_t i = 0; i < pages; i++) {
            size_t p = page + i;
            if ((_bitmap[p / 8] & (1U << (p % 8))) != 0) {
                page = (p + 1 + align_pages - 1) & ~(align_pages - 1);
                ok = false;
                break;
            }
        }
        if (ok) {
            void *result = _allocate_pages(page, pages);
            spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
            return result;
        }
    }

    spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
    return NULL;
}

size_t pmm_free_pages(void)
{
    size_t count = 0;
    bool pmm_interrupts = spinlock_lock_irqsave(&_pmm_lock);
    for (size_t i = 0; i < _bitmap_page_count; i++)
        if (!(_bitmap[i / 8] & (1 << (i % 8))))
            count++;
    spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
    return count;
}

void pmm_free(void *ptr, size_t pages)
{
    if (ptr == NULL)
        return;

    uintptr_t base_addr = (uint64_t) ptr;
    if (base_addr % PAGE_SIZE != 0) {
        debug_log("[!] pmm_free: Pointer 0x%x is not page-aligned\n", (uintptr_t) ptr);
        return;
    }
    size_t start_page = base_addr / PAGE_SIZE;
    if (pages == 0 || start_page >= _bitmap_page_count || pages > _bitmap_page_count - start_page) {
        debug_log("[!] pmm_free: Freeing %d pages at 0x%x exceeds bitmap\n", pages, (uintptr_t) ptr);
        return;
    }

    uintptr_t bitmap_phys = (uintptr_t) vmm_get_lhdm_addr(_bitmap);
    uintptr_t bitmap_end = _align_up((uintptr_t) vmm_get_lhdm_addr(_bitmap_end), PAGE_SIZE);
    if (base_addr < bitmap_end && bitmap_phys < base_addr + pages * PAGE_SIZE)
        return;
    bool usable = false;
    for (size_t i = 0; i < mmap_entry_count; i++) {
        const mmap_entry_t *entry = &mmap_entries[i];
        if (entry->type == MMAP_USABLE && base_addr >= entry->base
            && base_addr + pages * PAGE_SIZE <= entry->base + entry->length)
            usable = true;
    }
    if (!usable)
        return;

    bool pmm_interrupts = spinlock_lock_irqsave(&_pmm_lock);
    /* Mark the pages as free */
    for (size_t i = start_page; i < start_page + pages; i++) {
        size_t byte_idx = i / 8;
        size_t bit_idx = i % 8;
        _bitmap[byte_idx] &= ~(1 << bit_idx);
    }

    size_t freed_byte = start_page / 8;
    if (freed_byte < _next_alloc_byte)
        _next_alloc_byte = freed_byte;
    spinlock_unlock_irqrestore(&_pmm_lock, pmm_interrupts);
}
