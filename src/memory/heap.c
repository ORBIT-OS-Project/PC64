/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <io/debug.h>
#include <memory/heap.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <tasking/spinlock.h>

#define HEAP_RESERVED_PAGES 1024u
#define HEAP_MIN_REGION_PAGES 64u

static mem_buddy_t _buddy;
static spinlock_t _heap_lock = SPINLOCK_INIT;

static void *_heap_proc(void *data, mem_mode_t mode, void *old, size_t old_size, size_t size)
{
    mem_allocator_t buddy = mem_buddy_allocator(&_buddy);
    bool interrupts = spinlock_lock_irqsave(&_heap_lock);
    void *pointer = buddy.proc(buddy.data, mode, old, old_size, size);
    (void) data;
    spinlock_unlock_irqrestore(&_heap_lock, interrupts);
    return pointer;
}

bool heap_init(void)
{
    size_t available = pmm_free_pages(), pages = 1, total = 0;
    void *memory;
    if (available <= HEAP_RESERVED_PAGES)
        return false;
    available -= HEAP_RESERVED_PAGES;
    while (pages * 2u <= available)
        pages *= 2u;
    while (pages >= HEAP_MIN_REGION_PAGES) {
        if (pages <= available - total && (memory = pmm_alloc(pages)) != NULL
            && mem_buddy_add_region(&_buddy, vmm_get_hhdm_addr(memory), pages * PAGE_SIZE))
            total += pages;
        else
            pages /= 2u;
    }
    if (total != 0)
        debug_log(
            "Kernel heap initialized: %lu pages (%lu KiB)\n",
            (uint64_t) total,
            (uint64_t) (total * (PAGE_SIZE / 1024)));
    return total != 0;
}

mem_allocator_t heap_allocator(void)
{
    return (mem_allocator_t){_heap_proc, NULL};
}
