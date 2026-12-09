/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <boot/boot.h>
#include <io/debug.h>
#include <memory/mmap.h>

#include <stddef.h>

__attribute__((used, section(".limine_requests"))) static volatile uint64_t limine_base_revision[]
    = LIMINE_BASE_REVISION(4);

__attribute__((used, section(".limine_requests_start"))) static volatile uint64_t
    limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests"))) volatile struct limine_framebuffer_request
    limine_framebuffer_request = {.id = LIMINE_FRAMEBUFFER_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests"))) volatile struct limine_memmap_request
    limine_mmap_request = {.id = LIMINE_MEMMAP_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests"))) volatile struct limine_module_request
    limine_module_request = {.id = LIMINE_MODULE_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests"))) volatile struct limine_rsdp_request
    limine_rsdp_request = {.id = LIMINE_RSDP_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests_end"))) static volatile uint64_t
    limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

__attribute__((used, section(".limine_requests"))) static volatile struct limine_stack_size_request
    limine_stack_request = {.id = LIMINE_STACK_SIZE_REQUEST_ID, .stack_size = 64 * 1024};

bool boot_validate(void)
{
    return LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)
           && limine_mmap_request.response != NULL && limine_hhdm_request.response != NULL
           && limine_kernel_address_request.response != NULL
           && limine_paging_request.response != NULL
           && limine_paging_request.response->mode == LIMINE_PAGING_MODE_X86_64_4LVL
           && limine_framebuffer_request.response != NULL
           && limine_framebuffer_request.response->framebuffer_count > 0
           && limine_module_request.response != NULL
           && limine_module_request.response->module_count > 0
           && limine_rsdp_request.response != NULL && limine_rsdp_request.response->address != NULL;
}

static mmap_type_t _map_type_from_limine_type(uint64_t type)
{
    switch (type) {
    case LIMINE_MEMMAP_USABLE:
        return MMAP_USABLE;
    case LIMINE_MEMMAP_RESERVED:
        return MMAP_RESERVED;
    case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
        return MMAP_ACPI_RECLAIMABLE;
    case LIMINE_MEMMAP_ACPI_NVS:
        return MMAP_ACPI_NVS;
    case LIMINE_MEMMAP_BAD_MEMORY:
        return MMAP_BAD_MEMORY;
    case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
        return MMAP_BOOTLOADER_RECLAIMABLE;
    case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
        return MMAP_EXECUTABLE_AND_MODULES;
    case LIMINE_MEMMAP_FRAMEBUFFER:
        return MMAP_FRAMEBUFFER;
    case LIMINE_MEMMAP_RESERVED_MAPPED:
        return MMAP_RESERVED_MAPPED;
    default:
        return MMAP_RESERVED;
    }
}

bool boot_init_memory_map(void)
{
    for (uint64_t i = 0; i < limine_mmap_request.response->entry_count; i++) {
        struct limine_memmap_entry *entry = limine_mmap_request.response->entries[i];
        if (entry->base > UINT64_MAX - entry->length
            || !mmap_add_entry(entry->base, entry->length, _map_type_from_limine_type(entry->type)))
            return false;
    }
    debug_log("Memory map initialized with %u entries\n", mmap_entry_count);
    return true;
}
