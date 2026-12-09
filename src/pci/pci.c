/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <asm.h>
#include <io/debug.h>
#include <memory/vmm.h>
#include <pci/pci.h>
#include <string.h>
#include <tasking/spinlock.h>
#include <uacpi/acpi.h>
#include <uacpi/tables.h>

#define PCI_CONFIG_ADDRESS_PORT 0xCF8U
#define PCI_CONFIG_DATA_PORT 0xCFCU
#define PCI_MAX_DEVICES 256U
#define PCI_MAX_ECAM_REGIONS 16U
#define PCI_LEGACY_CONFIG_SIZE 256U
#define PCI_ECAM_CONFIG_SIZE 4096U

#define PCI_CLASS_BRIDGE 0x06U
#define PCI_SUBCLASS_PCI_BRIDGE 0x04U

typedef struct
{
    uint64_t base_address;
    uint16_t segment;
    uint8_t start_bus;
    uint8_t end_bus;
} pci_ecam_region_t;

static spinlock_t _pci_lock = SPINLOCK_INIT;
static pci_ecam_region_t _ecam_regions[PCI_MAX_ECAM_REGIONS];
static size_t _ecam_region_count;
static pci_device_t _devices[PCI_MAX_DEVICES];
static size_t _device_count;

static const pci_ecam_region_t *_find_ecam_region(uint16_t segment, uint8_t bus)
{
    for (size_t i = 0; i < _ecam_region_count; i++) {
        if (_ecam_regions[i].segment == segment && bus >= _ecam_regions[i].start_bus
            && bus <= _ecam_regions[i].end_bus)
            return &_ecam_regions[i];
    }
    return NULL;
}

static uintptr_t _ecam_config_vaddr(pci_address_t address, uint16_t offset)
{
    const pci_ecam_region_t *region = _find_ecam_region(address.segment, address.bus);
    if (region == NULL || offset >= PCI_ECAM_CONFIG_SIZE)
        return 0;

    uint64_t bus_offset = (uint64_t) (address.bus - region->start_bus) << 20;
    uint64_t dev_offset = (uint64_t) address.device << 15;
    uint64_t func_offset = (uint64_t) address.function << 12;
    uintptr_t phys_base = (uintptr_t) (region->base_address + bus_offset + dev_offset + func_offset);
    void *mapped = vmm_map_hhdm(
        phys_base, PCI_ECAM_CONFIG_SIZE, PTFLAG_P | PTFLAG_RW | PTFLAG_PCD | PTFLAG_PWT);
    if (mapped == NULL)
        return 0;
    return (uintptr_t) mapped + offset;
}

static uint32_t _legacy_config_address(pci_address_t address, uint16_t offset)
{
    return ((uint32_t) 1U << 31) | ((uint32_t) address.bus << 16)
           | ((uint32_t) (address.device & 0x1FU) << 11)
           | ((uint32_t) (address.function & 0x07U) << 8) | ((uint32_t) offset & 0xFCU);
}

bool pci_config_can_access(pci_address_t address, uint16_t offset, uint8_t width)
{
    if (address.device >= 32U || address.function >= 8U)
        return false;
    if (width != 1U && width != 2U && width != 4U)
        return false;
    if ((offset & (width - 1U)) != 0)
        return false;
    if (_find_ecam_region(address.segment, address.bus) != NULL)
        return (uint32_t) offset + width <= PCI_ECAM_CONFIG_SIZE;
    return address.segment == 0 && (uint32_t) offset + width <= PCI_LEGACY_CONFIG_SIZE;
}

uint8_t pci_config_read8(pci_address_t address, uint16_t offset)
{
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0)
        return *(volatile uint8_t *) ecam;
    if (address.segment != 0 || offset >= PCI_LEGACY_CONFIG_SIZE)
        return 0xFFU;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    uint8_t value = asm_inb((uint16_t) (PCI_CONFIG_DATA_PORT + (offset & 3U)));
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
    return value;
}

uint16_t pci_config_read16(pci_address_t address, uint16_t offset)
{
    if ((offset & 1U) != 0)
        return 0xFFFFU;
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0)
        return *(volatile uint16_t *) ecam;
    if (address.segment != 0 || offset + 2U > PCI_LEGACY_CONFIG_SIZE)
        return 0xFFFFU;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    uint16_t value = asm_inw((uint16_t) (PCI_CONFIG_DATA_PORT + (offset & 2U)));
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
    return value;
}

uint32_t pci_config_read32(pci_address_t address, uint16_t offset)
{
    if ((offset & 3U) != 0)
        return 0xFFFFFFFFU;
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0)
        return *(volatile uint32_t *) ecam;
    if (address.segment != 0 || offset + 4U > PCI_LEGACY_CONFIG_SIZE)
        return 0xFFFFFFFFU;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    uint32_t value = asm_inl(PCI_CONFIG_DATA_PORT);
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
    return value;
}

void pci_config_write8(pci_address_t address, uint16_t offset, uint8_t value)
{
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0) {
        *(volatile uint8_t *) ecam = value;
        return;
    }
    if (address.segment != 0 || offset >= PCI_LEGACY_CONFIG_SIZE)
        return;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    asm_outb(value, (uint16_t) (PCI_CONFIG_DATA_PORT + (offset & 3U)));
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
}

void pci_config_write16(pci_address_t address, uint16_t offset, uint16_t value)
{
    if ((offset & 1U) != 0)
        return;
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0) {
        *(volatile uint16_t *) ecam = value;
        return;
    }
    if (address.segment != 0 || offset + 2U > PCI_LEGACY_CONFIG_SIZE)
        return;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    asm_outw(value, (uint16_t) (PCI_CONFIG_DATA_PORT + (offset & 2U)));
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
}

void pci_config_write32(pci_address_t address, uint16_t offset, uint32_t value)
{
    if ((offset & 3U) != 0)
        return;
    uintptr_t ecam = _ecam_config_vaddr(address, offset);
    if (ecam != 0) {
        *(volatile uint32_t *) ecam = value;
        return;
    }
    if (address.segment != 0 || offset + 4U > PCI_LEGACY_CONFIG_SIZE)
        return;

    uint32_t cfg = _legacy_config_address(address, offset);
    bool interrupts = spinlock_lock_irqsave(&_pci_lock);
    asm_outl(cfg, PCI_CONFIG_ADDRESS_PORT);
    asm_outl(value, PCI_CONFIG_DATA_PORT);
    spinlock_unlock_irqrestore(&_pci_lock, interrupts);
}

static void _probe_bars(pci_device_t *device)
{
    uint8_t type = device->header_type & PCI_HEADER_TYPE_MASK;
    uint8_t bar_count = 0;
    if (type == PCI_HEADER_TYPE_GENERAL)
        bar_count = PCI_MAX_BARS;
    else if (type == PCI_HEADER_TYPE_BRIDGE)
        bar_count = 2U;
    else
        return;

    uint16_t original_cmd = pci_config_read16(device->address, PCI_REG_COMMAND);
    pci_config_write16(
        device->address,
        PCI_REG_COMMAND,
        (uint16_t) (original_cmd & ~(PCI_CMD_IO_SPACE | PCI_CMD_MEMORY_SPACE)));

    for (uint8_t i = 0; i < bar_count; i++) {
        uint16_t reg = (uint16_t) (PCI_REG_BAR0 + i * 4U);
        uint32_t original = pci_config_read32(device->address, reg);
        if (original == 0)
            continue;

        pci_bar_t *bar = &device->bars[i];
        if ((original & 1U) != 0) {
            pci_config_write32(device->address, reg, 0xFFFFFFFFU);
            uint32_t mask = pci_config_read32(device->address, reg);
            pci_config_write32(device->address, reg, original);

            uint32_t size_mask = mask & 0xFFFFFFFCU;
            if (size_mask == 0)
                continue;
            bar->base = original & 0xFFFFFFFCU;
            bar->size = (~size_mask + 1U) & 0xFFFFU;
            bar->is_io = true;
            bar->is_64bit = false;
            bar->prefetchable = false;
            bar->valid = bar->size != 0;
        } else {
            uint8_t mem_type = (uint8_t) ((original >> 1) & 0x3U);
            bool is_64bit = mem_type == 0x2U && (uint8_t) (i + 1U) < bar_count;
            uint32_t original_high = is_64bit
                                         ? pci_config_read32(device->address, (uint16_t) (reg + 4U))
                                         : 0;

            pci_config_write32(device->address, reg, 0xFFFFFFFFU);
            uint32_t mask_low = pci_config_read32(device->address, reg);
            uint32_t mask_high = 0xFFFFFFFFU;
            if (is_64bit) {
                pci_config_write32(device->address, (uint16_t) (reg + 4U), 0xFFFFFFFFU);
                mask_high = pci_config_read32(device->address, (uint16_t) (reg + 4U));
                pci_config_write32(device->address, (uint16_t) (reg + 4U), original_high);
            }
            pci_config_write32(device->address, reg, original);

            uint64_t full_mask = ((uint64_t) mask_high << 32) | (mask_low & 0xFFFFFFF0U);
            if (full_mask == 0) {
                if (is_64bit)
                    i++;
                continue;
            }

            bar->base = ((uint64_t) original_high << 32) | (original & 0xFFFFFFF0U);
            bar->size = ~full_mask + 1ULL;
            bar->is_io = false;
            bar->is_64bit = is_64bit;
            bar->prefetchable = (original & (1U << 3)) != 0;
            bar->valid = bar->size != 0;

            if (is_64bit)
                i++;
        }
    }

    pci_config_write16(device->address, PCI_REG_COMMAND, original_cmd);
}

static void _scan_bus(uint16_t segment, uint8_t bus, uint8_t visited[32]);

static void _scan_function(
    uint16_t segment, uint8_t bus, uint8_t dev, uint8_t func, uint8_t visited[32])
{
    pci_address_t address = {
        .segment = segment,
        .bus = bus,
        .device = dev,
        .function = func,
    };
    uint16_t vendor_id = pci_config_read16(address, PCI_REG_VENDOR_ID);
    if (vendor_id == PCI_INVALID_VENDOR_ID)
        return;

    if (_device_count >= PCI_MAX_DEVICES)
        return;

    pci_device_t *device = &_devices[_device_count++];
    memset(device, 0, sizeof(*device));
    device->address = address;
    device->vendor_id = vendor_id;
    device->device_id = pci_config_read16(address, PCI_REG_DEVICE_ID);
    device->revision_id = pci_config_read8(address, PCI_REG_REVISION_ID);
    device->prog_if = pci_config_read8(address, PCI_REG_PROG_IF);
    device->subclass = pci_config_read8(address, PCI_REG_SUBCLASS);
    device->class_code = pci_config_read8(address, PCI_REG_CLASS_CODE);
    device->header_type = pci_config_read8(address, PCI_REG_HEADER_TYPE);
    device->interrupt_line = pci_config_read8(address, PCI_REG_INTERRUPT_LINE);
    device->interrupt_pin = pci_config_read8(address, PCI_REG_INTERRUPT_PIN);

    _probe_bars(device);

    debug_log(
        "PCI %x:%x:%x.%u [%x:%x] class %x:%x prog_if %x\n",
        (uintptr_t) segment,
        (uintptr_t) bus,
        (uintptr_t) dev,
        (unsigned int) func,
        (uintptr_t) device->vendor_id,
        (uintptr_t) device->device_id,
        (uintptr_t) device->class_code,
        (uintptr_t) device->subclass,
        (uintptr_t) device->prog_if);

    if (device->class_code == PCI_CLASS_BRIDGE && device->subclass == PCI_SUBCLASS_PCI_BRIDGE) {
        uint8_t secondary_bus = pci_config_read8(address, PCI_REG_SECONDARY_BUS);
        _scan_bus(segment, secondary_bus, visited);
    }
}

static void _scan_device(uint16_t segment, uint8_t bus, uint8_t dev, uint8_t visited[32])
{
    pci_address_t address = {
        .segment = segment,
        .bus = bus,
        .device = dev,
        .function = 0,
    };
    uint16_t vendor_id = pci_config_read16(address, PCI_REG_VENDOR_ID);
    if (vendor_id == PCI_INVALID_VENDOR_ID)
        return;

    _scan_function(segment, bus, dev, 0, visited);
    uint8_t header_type = pci_config_read8(address, PCI_REG_HEADER_TYPE);
    if ((header_type & PCI_HEADER_TYPE_MULTIFUNCTION) != 0) {
        for (uint8_t func = 1; func < 8U; func++)
            _scan_function(segment, bus, dev, func, visited);
    }
}

static void _scan_bus(uint16_t segment, uint8_t bus, uint8_t visited[32])
{
    if ((visited[bus >> 3] & (1U << (bus & 7U))) != 0)
        return;
    visited[bus >> 3] |= (uint8_t) (1U << (bus & 7U));

    for (uint8_t dev = 0; dev < 32U; dev++)
        _scan_device(segment, bus, dev, visited);
}

static void _scan_root_segment(uint16_t segment, uint8_t start_bus)
{
    uint8_t visited[32];
    memset(visited, 0, sizeof(visited));

    pci_address_t host = {
        .segment = segment,
        .bus = start_bus,
        .device = 0,
        .function = 0,
    };
    uint8_t header_type = pci_config_read8(host, PCI_REG_HEADER_TYPE);
    if ((header_type & PCI_HEADER_TYPE_MULTIFUNCTION) == 0) {
        _scan_bus(segment, start_bus, visited);
    } else {
        for (uint8_t func = 0; func < 8U; func++) {
            pci_address_t func_addr = {
                .segment = segment,
                .bus = start_bus,
                .device = 0,
                .function = func,
            };
            if (pci_config_read16(func_addr, PCI_REG_VENDOR_ID) == PCI_INVALID_VENDOR_ID)
                continue;
            _scan_bus(segment, (uint8_t) (start_bus + func), visited);
        }
    }
}

static void _load_mcfg(void)
{
    uacpi_table table;
    uacpi_status status = uacpi_table_find_by_signature(ACPI_MCFG_SIGNATURE, &table);
    if (uacpi_unlikely_error(status))
        return;

    struct acpi_mcfg *mcfg = table.ptr;
    if (mcfg->hdr.length >= sizeof(struct acpi_mcfg)) {
        size_t entry_count = (mcfg->hdr.length - sizeof(struct acpi_mcfg))
                             / sizeof(struct acpi_mcfg_allocation);
        for (size_t i = 0; i < entry_count && _ecam_region_count < PCI_MAX_ECAM_REGIONS; i++) {
            const struct acpi_mcfg_allocation *entry = &mcfg->entries[i];
            pci_ecam_region_t *region = &_ecam_regions[_ecam_region_count++];
            region->base_address = entry->address;
            region->segment = entry->segment;
            region->start_bus = entry->start_bus;
            region->end_bus = entry->end_bus;
            debug_log(
                "PCI ECAM segment %u buses %u-%u at 0x%lx\n",
                (unsigned int) region->segment,
                (unsigned int) region->start_bus,
                (unsigned int) region->end_bus,
                (uintptr_t) region->base_address);
        }
    }

    uacpi_table_unref(&table);
}

void pci_init(void)
{
    _ecam_region_count = 0;
    _device_count = 0;

    _load_mcfg();

    if (_ecam_region_count > 0) {
        for (size_t i = 0; i < _ecam_region_count; i++)
            _scan_root_segment(_ecam_regions[i].segment, _ecam_regions[i].start_bus);
    } else {
        _scan_root_segment(0, 0);
    }

    debug_log("PCI initialized: %lu devices found\n", (uint64_t) _device_count);
}

size_t pci_device_count(void)
{
    return _device_count;
}

const pci_device_t *pci_get_device(size_t index)
{
    if (index >= _device_count)
        return NULL;
    return &_devices[index];
}

const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id)
{
    for (size_t i = 0; i < _device_count; i++) {
        if (_devices[i].vendor_id == vendor_id && _devices[i].device_id == device_id)
            return &_devices[i];
    }
    return NULL;
}

const pci_device_t *pci_find_class(uint8_t class_code, uint8_t subclass, int prog_if)
{
    for (size_t i = 0; i < _device_count; i++) {
        if (_devices[i].class_code != class_code || _devices[i].subclass != subclass)
            continue;
        if (prog_if >= 0 && _devices[i].prog_if != (uint8_t) prog_if)
            continue;
        return &_devices[i];
    }
    return NULL;
}

void pci_enable_bus_mastering(const pci_device_t *device)
{
    if (device == NULL)
        return;
    uint16_t cmd = pci_config_read16(device->address, PCI_REG_COMMAND);
    pci_config_write16(device->address, PCI_REG_COMMAND, (uint16_t) (cmd | PCI_CMD_BUS_MASTER));
}

void pci_enable_memory_space(const pci_device_t *device)
{
    if (device == NULL)
        return;
    uint16_t cmd = pci_config_read16(device->address, PCI_REG_COMMAND);
    pci_config_write16(device->address, PCI_REG_COMMAND, (uint16_t) (cmd | PCI_CMD_MEMORY_SPACE));
}

void pci_enable_io_space(const pci_device_t *device)
{
    if (device == NULL)
        return;
    uint16_t cmd = pci_config_read16(device->address, PCI_REG_COMMAND);
    pci_config_write16(device->address, PCI_REG_COMMAND, (uint16_t) (cmd | PCI_CMD_IO_SPACE));
}

void pci_set_interrupts(const pci_device_t *device, bool enabled)
{
    if (device == NULL)
        return;
    uint16_t cmd = pci_config_read16(device->address, PCI_REG_COMMAND);
    if (enabled)
        cmd &= (uint16_t) ~PCI_CMD_INTX_DISABLE;
    else
        cmd |= PCI_CMD_INTX_DISABLE;
    pci_config_write16(device->address, PCI_REG_COMMAND, cmd);
}

uint8_t pci_find_capability(const pci_device_t *device, uint8_t cap_id)
{
    if (device == NULL)
        return 0;
    uint16_t status = pci_config_read16(device->address, PCI_REG_STATUS);
    if ((status & PCI_STATUS_CAPABILITIES_LIST) == 0)
        return 0;

    uint8_t ptr = (uint8_t) (pci_config_read8(device->address, PCI_REG_CAPABILITIES_PTR) & 0xFCU);
    for (uint8_t steps = 0; ptr != 0 && steps < 48U; steps++) {
        uint8_t id = pci_config_read8(device->address, ptr);
        if (id == cap_id)
            return ptr;
        ptr = (uint8_t) (pci_config_read8(device->address, (uint16_t) (ptr + 1U)) & 0xFCU);
    }
    return 0;
}

void *pci_map_bar(const pci_device_t *device, uint8_t bar_index)
{
    if (device == NULL || bar_index >= PCI_MAX_BARS)
        return NULL;
    const pci_bar_t *bar = &device->bars[bar_index];
    if (!bar->valid || bar->is_io || bar->size == 0)
        return NULL;
    return vmm_map_hhdm(
        (uintptr_t) bar->base, (size_t) bar->size, PTFLAG_P | PTFLAG_RW | PTFLAG_PCD | PTFLAG_PWT);
}
