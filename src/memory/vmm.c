/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <asm.h>
#include <io/debug.h>
#include <limine.h>
#include <memory/mmap.h>
#include <memory/paging.h>
#include <memory/pmm.h>
#include <memory/vmm.h>
#include <stdint.h>
#include <string.h>
#include <tasking/spinlock.h>

__attribute__((used, section(".limine_requests"))) volatile struct limine_hhdm_request
    limine_hhdm_request = {.id = LIMINE_HHDM_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests"))) volatile struct limine_executable_address_request
    limine_kernel_address_request = {.id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID, .revision = 0};

__attribute__((used, section(".limine_requests"))) volatile struct limine_paging_mode_request
    limine_paging_request
    = {.id = LIMINE_PAGING_MODE_REQUEST_ID,
       .revision = 1,
       .mode = LIMINE_PAGING_MODE_X86_64_4LVL,
       .min_mode = LIMINE_PAGING_MODE_X86_64_4LVL,
       .max_mode = LIMINE_PAGING_MODE_X86_64_4LVL};

static page_table_t *_pt_top_level;
static bool _pat_supported;
static bool _mapping_failed;
static spinlock_t _vmm_lock = SPINLOCK_INIT;

static void vmm_map_range(
    uintptr_t cr3, uintptr_t virt_addr, uintptr_t phys_addr, size_t size, size_t flags);

extern void *_limine_requests_start;
extern void *_limine_requests_end;
extern void *_text_start;
extern void *_text_end;
extern void *_data_start;
extern void *_data_end;
extern void *_rodata_start;
extern void *_rodata_end;

void *vmm_get_hhdm_addr(void *phys_addr)
{
    return (void *) (limine_hhdm_request.response->offset + (uintptr_t) phys_addr);
}

void *vmm_get_lhdm_addr(void *virt_addr)
{
    return (void *) ((uintptr_t) virt_addr - limine_hhdm_request.response->offset);
}

static uintptr_t vmm_get_kernel_cr3(void)
{
    return (uintptr_t) vmm_get_lhdm_addr(_pt_top_level);
}

static inline void _asm_write_msr(uint32_t msr, uint64_t value)
{
    uint32_t low = (uint32_t) value;
    uint32_t high = (uint32_t) (value >> 32);
    __asm__ volatile("wrmsr" : : "a"(low), "d"(high), "c"(msr));
}

static inline void _asm_cpuid(uint32_t eax, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(eax));
}

static void _set_pat(void)
{
    uint32_t eax, ebx, ecx, edx;
    _asm_cpuid(1, &eax, &ebx, &ecx, &edx);
    if (!(edx & (1 << 16))) {
        debug_log("PAT not supported. WC mappings may not work.\n");
        return;
    }

    /*
     * Configure PAT entries:
     * PAT0: WB (0x06), PAT1: WT (0x04), PAT2: UC- (0x07), PAT3: UC (0x00)
     * PAT4: WC (0x01), PAT5: WP (0x05), PAT6: UC- (0x07), PAT7: UC (0x00)
     */
    uint64_t pat_value = 0x0007050100070406;
    _asm_write_msr(0x277, pat_value);
    _pat_supported = true;
    debug_log("PAT enabled\n");
}

static inline void *_get_next_level(page_table_t *pt, uint64_t index)
{
    page_table_entry_t *entry = &pt->entries[index];
    void *next_pt;
    if (!entry->flags.present) {
        next_pt = pmm_alloc(1);
        if (next_pt == NULL)
            return NULL;
        entry->raw = ((uint64_t) next_pt) | 0x3;
        page_table_t *next_pt_hhdm = vmm_get_hhdm_addr(next_pt);
        memset(next_pt_hhdm, 0, PAGE_SIZE);
        return next_pt_hhdm;
    }
    return vmm_get_hhdm_addr((void *) (entry->raw & ~0xFFF));
}

void vmm_init(void)
{
    _pt_top_level = pmm_alloc(1);
    if (_pt_top_level == NULL) {
        debug_log("Failed to initialize the VMM\n");
        while (1)
            __asm__("hlt");
    }
    _pt_top_level = vmm_get_hhdm_addr(_pt_top_level);
    memset(_pt_top_level, 0, PAGE_SIZE);

    uintptr_t kernel_cr3 = vmm_get_kernel_cr3();

    _set_pat();

    for (size_t i = 0; i < mmap_entry_count; i++) {
        const mmap_entry_t entry = mmap_entries[i];
        if (entry.type != MMAP_BAD_MEMORY && entry.type != MMAP_RESERVED && entry.length != 0) {
            vmm_map_range(
                kernel_cr3,
                (uintptr_t) vmm_get_hhdm_addr((void *) entry.base),
                entry.base,
                entry.length,
                PTFLAG_P | PTFLAG_RW
                    | (entry.type == MMAP_FRAMEBUFFER && _pat_supported ? PTFLAG_PAT : 0));
        }
    }

    uintptr_t kernel_paddr = limine_kernel_address_request.response->physical_base;
    uintptr_t kernel_vaddr = limine_kernel_address_request.response->virtual_base;

    uintptr_t limine_requests_start_vaddr = (uintptr_t) &_limine_requests_start;
    uintptr_t limine_requests_start_paddr = limine_requests_start_vaddr - kernel_vaddr
                                            + kernel_paddr;
    uintptr_t limine_requests_size = (uintptr_t) &_limine_requests_end
                                     - limine_requests_start_vaddr;
    uintptr_t text_start_vaddr = (uintptr_t) &_text_start;
    uintptr_t text_start_paddr = text_start_vaddr - kernel_vaddr + kernel_paddr;
    uintptr_t text_size = (uintptr_t) &_text_end - text_start_vaddr;
    uintptr_t rodata_start_vaddr = (uintptr_t) &_rodata_start;
    uintptr_t rodata_start_paddr = rodata_start_vaddr - kernel_vaddr + kernel_paddr;
    uintptr_t rodata_size = (uintptr_t) &_rodata_end - rodata_start_vaddr;
    uintptr_t data_start_vaddr = (uintptr_t) &_data_start;
    uintptr_t data_start_paddr = data_start_vaddr - kernel_vaddr + kernel_paddr;
    uintptr_t data_size = (uintptr_t) &_data_end - data_start_vaddr;

    vmm_map_range(
        kernel_cr3,
        limine_requests_start_vaddr,
        limine_requests_start_paddr,
        limine_requests_size,
        0x03);
    vmm_map_range(kernel_cr3, text_start_vaddr, text_start_paddr, text_size, 0x03);
    vmm_map_range(kernel_cr3, rodata_start_vaddr, rodata_start_paddr, rodata_size, 0x03);
    vmm_map_range(kernel_cr3, data_start_vaddr, data_start_paddr, data_size, 0x03);

    if (_mapping_failed) {
        debug_log("Failed to initialize the kernel mappings\n");
        while (1)
            __asm__("hlt");
    }
    asm_write_cr3(kernel_cr3);
    debug_log("VMM initialized: CR3 = 0x%x\n", kernel_cr3);
}

static void vmm_map(uintptr_t cr3, uintptr_t virt, uintptr_t phys, size_t flags)
{
    page_table_t *pml4 = vmm_get_hhdm_addr((void *) cr3);

    uint64_t pml4_index = PML4_GET_INDEX(virt);
    uint64_t pdpt_index = PML3_GET_INDEX(virt);
    uint64_t pdt_index = PML2_GET_INDEX(virt);
    uint64_t pt_index = PML1_GET_INDEX(virt);

    page_table_t *pdpt, *pdt, *pt;

    pdpt = _get_next_level(pml4, pml4_index);
    if (pdpt == NULL)
        goto failure;

    pdt = _get_next_level(pdpt, pdpt_index);
    if (pdt == NULL)
        goto failure;

    pt = _get_next_level(pdt, pdt_index);
    if (pt == NULL)
        goto failure;

    pt->entries[pt_index].raw = (uintptr_t) phys | flags;
    return;

failure:
    _mapping_failed = true;
    debug_log(
        "Failed to map virtual address 0x%x to physical address 0x%x in address space 0x%x\n",
        virt,
        phys,
        cr3);
}

static void vmm_map_range(
    uintptr_t cr3, uintptr_t virt_addr, uintptr_t phys_addr, size_t size, size_t flags)
{
    debug_log(
        "Mapping 0x%x - 0x%x to 0x%x - 0x%x in address space 0x%x\n",
        phys_addr,
        phys_addr + size,
        virt_addr,
        virt_addr + size,
        cr3);
    size_t num_pages = (size + (virt_addr & (PAGE_SIZE - 1)) + PAGE_SIZE - 1) / PAGE_SIZE;
    virt_addr &= ~(uintptr_t) (PAGE_SIZE - 1);
    phys_addr &= ~(uintptr_t) (PAGE_SIZE - 1);
    for (size_t i = 0; i < num_pages; i++)
        vmm_map(cr3, virt_addr + i * PAGE_SIZE, phys_addr + i * PAGE_SIZE, flags);
}

static bool _vmm_ensure_mapped(uintptr_t virt, uintptr_t phys, size_t flags)
{
    uint64_t pml4_index = PML4_GET_INDEX(virt);
    uint64_t pdpt_index = PML3_GET_INDEX(virt);
    uint64_t pdt_index = PML2_GET_INDEX(virt);
    uint64_t pt_index = PML1_GET_INDEX(virt);
    page_table_t *pdpt = _get_next_level(_pt_top_level, pml4_index);
    if (pdpt == NULL)
        return false;
    page_table_t *pdt = _get_next_level(pdpt, pdpt_index);
    if (pdt == NULL)
        return false;
    page_table_t *pt = _get_next_level(pdt, pdt_index);
    if (pt == NULL)
        return false;
    if (!pt->entries[pt_index].flags.present) {
        pt->entries[pt_index].raw = phys | flags;
        __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    }
    return true;
}

void *vmm_map_hhdm(uintptr_t phys_addr, size_t size, size_t flags)
{
    if (_pt_top_level == NULL)
        return NULL;
    if (size == 0)
        return vmm_get_hhdm_addr((void *) phys_addr);
    uintptr_t offset = phys_addr & (PAGE_SIZE - 1);
    if (size > SIZE_MAX - offset || size + offset > SIZE_MAX - (PAGE_SIZE - 1))
        return NULL;
    size_t num_pages = (size + offset + PAGE_SIZE - 1) / PAGE_SIZE;
    uintptr_t aligned_phys = phys_addr & ~(uintptr_t) (PAGE_SIZE - 1);
    uintptr_t aligned_virt = (uintptr_t) vmm_get_hhdm_addr((void *) aligned_phys);
    bool interrupts = spinlock_lock_irqsave(&_vmm_lock);
    for (size_t i = 0; i < num_pages; i++) {
        if (!_vmm_ensure_mapped(aligned_virt + i * PAGE_SIZE, aligned_phys + i * PAGE_SIZE, flags)) {
            spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
            return NULL;
        }
    }
    spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
    return vmm_get_hhdm_addr((void *) phys_addr);
}

bool vmm_virt_to_phys(const void *virt_addr, uintptr_t *phys_addr)
{
    if (_pt_top_level == NULL || phys_addr == NULL)
        return false;

    uintptr_t virt = (uintptr_t) virt_addr;
    bool interrupts = spinlock_lock_irqsave(&_vmm_lock);

    page_table_entry_t pml4e = _pt_top_level->entries[PML4_GET_INDEX(virt)];
    if (!pml4e.flags.present) {
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return false;
    }

    page_table_t *pdpt = vmm_get_hhdm_addr((void *) (pml4e.raw & 0x000FFFFFFFFFF000ULL));
    page_table_entry_t pdpte = pdpt->entries[PML3_GET_INDEX(virt)];
    if (!pdpte.flags.present) {
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return false;
    }
    if (pdpte.flags.huge_page) {
        *phys_addr = (uintptr_t) ((pdpte.raw & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL));
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return true;
    }

    page_table_t *pdt = vmm_get_hhdm_addr((void *) (pdpte.raw & 0x000FFFFFFFFFF000ULL));
    page_table_entry_t pdte = pdt->entries[PML2_GET_INDEX(virt)];
    if (!pdte.flags.present) {
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return false;
    }
    if (pdte.flags.huge_page) {
        *phys_addr = (uintptr_t) ((pdte.raw & 0x000FFFFFFFE00000ULL) | (virt & 0x1FFFFFULL));
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return true;
    }

    page_table_t *pt = vmm_get_hhdm_addr((void *) (pdte.raw & 0x000FFFFFFFFFF000ULL));
    page_table_entry_t pte = pt->entries[PML1_GET_INDEX(virt)];
    if (!pte.flags.present) {
        spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
        return false;
    }

    *phys_addr = (uintptr_t) ((pte.raw & 0x000FFFFFFFFFF000ULL) | (virt & 0xFFFULL));
    spinlock_unlock_irqrestore(&_vmm_lock, interrupts);
    return true;
}
