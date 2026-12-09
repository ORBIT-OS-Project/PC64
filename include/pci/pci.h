/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_PCI_H
#define PC_PCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCI_MAX_BARS 6U
#define PCI_INVALID_VENDOR_ID 0xFFFFU

#define PCI_REG_VENDOR_ID 0x00U
#define PCI_REG_DEVICE_ID 0x02U
#define PCI_REG_COMMAND 0x04U
#define PCI_REG_STATUS 0x06U
#define PCI_REG_REVISION_ID 0x08U
#define PCI_REG_PROG_IF 0x09U
#define PCI_REG_SUBCLASS 0x0AU
#define PCI_REG_CLASS_CODE 0x0BU
#define PCI_REG_CACHE_LINE_SIZE 0x0CU
#define PCI_REG_LATENCY_TIMER 0x0DU
#define PCI_REG_HEADER_TYPE 0x0EU
#define PCI_REG_BIST 0x0FU
#define PCI_REG_BAR0 0x10U
#define PCI_REG_PRIMARY_BUS 0x18U
#define PCI_REG_SECONDARY_BUS 0x19U
#define PCI_REG_SUBORDINATE_BUS 0x1AU
#define PCI_REG_CAPABILITIES_PTR 0x34U
#define PCI_REG_INTERRUPT_LINE 0x3CU
#define PCI_REG_INTERRUPT_PIN 0x3DU

#define PCI_CMD_IO_SPACE (1U << 0)
#define PCI_CMD_MEMORY_SPACE (1U << 1)
#define PCI_CMD_BUS_MASTER (1U << 2)
#define PCI_CMD_INTX_DISABLE (1U << 10)

#define PCI_STATUS_CAPABILITIES_LIST (1U << 4)

#define PCI_HEADER_TYPE_MASK 0x7FU
#define PCI_HEADER_TYPE_GENERAL 0x00U
#define PCI_HEADER_TYPE_BRIDGE 0x01U
#define PCI_HEADER_TYPE_MULTIFUNCTION 0x80U

#define PCI_CAP_ID_MSI 0x05U
#define PCI_CAP_ID_PCIE 0x10U
#define PCI_CAP_ID_MSIX 0x11U

typedef struct
{
    uint16_t segment;
    uint8_t bus;
    uint8_t device;
    uint8_t function;
} pci_address_t;

typedef struct
{
    uint64_t base;
    uint64_t size;
    bool is_io;
    bool is_64bit;
    bool prefetchable;
    bool valid;
} pci_bar_t;

typedef struct
{
    pci_address_t address;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t revision_id;
    uint8_t header_type;
    uint8_t interrupt_line;
    uint8_t interrupt_pin;
    pci_bar_t bars[PCI_MAX_BARS];
} pci_device_t;

void pci_init(void);

bool pci_config_can_access(pci_address_t address, uint16_t offset, uint8_t width);
uint8_t pci_config_read8(pci_address_t address, uint16_t offset);
uint16_t pci_config_read16(pci_address_t address, uint16_t offset);
uint32_t pci_config_read32(pci_address_t address, uint16_t offset);
void pci_config_write8(pci_address_t address, uint16_t offset, uint8_t value);
void pci_config_write16(pci_address_t address, uint16_t offset, uint16_t value);
void pci_config_write32(pci_address_t address, uint16_t offset, uint32_t value);

size_t pci_device_count(void);
const pci_device_t *pci_get_device(size_t index);
const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id);
const pci_device_t *pci_find_class(uint8_t class_code, uint8_t subclass, int prog_if);

void pci_enable_bus_mastering(const pci_device_t *device);
void pci_enable_memory_space(const pci_device_t *device);
void pci_enable_io_space(const pci_device_t *device);
void pci_set_interrupts(const pci_device_t *device, bool enabled);
uint8_t pci_find_capability(const pci_device_t *device, uint8_t cap_id);
void *pci_map_bar(const pci_device_t *device, uint8_t bar_index);

#endif
