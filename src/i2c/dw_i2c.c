#include <asm.h>
#include <i2c/dw_i2c.h>
#include <interrupts/timer.h>
#include <memory/vmm.h>
#include <pci/pci.h>
#include <uacpi/resources.h>
#include <uacpi/uacpi.h>
#include <uacpi/utilities.h>

#define DW_I2C_MMIO_SIZE 0x1000U
#define DW_I2C_COMP_TYPE_VALUE 0x44570140U
#define DW_I2C_TIMEOUT_MS 100ULL
#define DW_I2C_MAX_IN_FLIGHT 8U
#define DW_I2C_FAST_SPEED_HZ 400000U

#define PCI_VENDOR_INTEL 0x8086U
#define DW_LPSS_PRIV_CLOCKS 0x200U
#define DW_LPSS_PRIV_RESETS 0x204U
#define DW_LPSS_CLOCKS_EN (1U << 0)
#define DW_LPSS_RESETS_RELEASE 0x07U

#define DW_IC_CON 0x00U
#define DW_IC_TAR 0x04U
#define DW_IC_DATA_CMD 0x10U
#define DW_IC_SS_SCL_HCNT 0x14U
#define DW_IC_SS_SCL_LCNT 0x18U
#define DW_IC_FS_SCL_HCNT 0x1CU
#define DW_IC_FS_SCL_LCNT 0x20U
#define DW_IC_INTR_MASK 0x30U
#define DW_IC_RAW_INTR_STAT 0x34U
#define DW_IC_CLR_INTR 0x40U
#define DW_IC_ENABLE 0x6CU
#define DW_IC_STATUS 0x70U
#define DW_IC_SDA_HOLD 0x7CU
#define DW_IC_ENABLE_STATUS 0x9CU
#define DW_IC_COMP_TYPE 0xFCU

#define DW_IC_CON_MASTER (1U << 0)
#define DW_IC_CON_SPEED_STD (1U << 1)
#define DW_IC_CON_SPEED_FAST (2U << 1)
#define DW_IC_CON_RESTART_EN (1U << 5)
#define DW_IC_CON_SLAVE_DISABLE (1U << 6)

#define DW_IC_DATA_CMD_READ (1U << 8)
#define DW_IC_DATA_CMD_STOP (1U << 9)
#define DW_IC_DATA_CMD_RESTART (1U << 10)
#define DW_IC_INTR_TX_ABRT (1U << 6)
#define DW_IC_STATUS_TFNF (1U << 1)
#define DW_IC_STATUS_TFE (1U << 2)
#define DW_IC_STATUS_RFNE (1U << 3)
#define DW_IC_STATUS_MST_ACTIVITY (1U << 5)
#define DW_IC_ENABLE_EN (1U << 0)

static volatile uint8_t *_mmio;

static uint32_t _read32(uint32_t off)
{
    return *(volatile uint32_t *) (_mmio + off);
}

static void _write32(uint32_t off, uint32_t val)
{
    *(volatile uint32_t *) (_mmio + off) = val;
}

static uacpi_iteration_decision _extract_mmio(void *ctx, uacpi_resource *res)
{
    if (res->type != UACPI_RESOURCE_TYPE_FIXED_MEMORY32)
        return UACPI_ITERATION_DECISION_CONTINUE;
    *(uintptr_t *) ctx = res->fixed_memory32.address;
    return UACPI_ITERATION_DECISION_BREAK;
}

static const pci_device_t *_find_pci_device(uacpi_namespace_node *node)
{
    uacpi_u64 adr = 0;
    if (uacpi_eval_adr(node, &adr) != UACPI_STATUS_OK)
        return NULL;

    uacpi_u64 bus = 0;
    for (uacpi_namespace_node *p = uacpi_namespace_node_parent(node); p != NULL && bus == 0;
         p = uacpi_namespace_node_parent(p))
        (void) uacpi_eval_simple_integer(p, "_BBN", &bus);

    for (size_t i = 0; i < pci_device_count(); i++) {
        const pci_device_t *dev = pci_get_device(i);
        if (dev != NULL && dev->address.bus == bus && dev->address.device == ((adr >> 16) & 0x1FU)
            && dev->address.function == (adr & 0x07U))
            return dev;
    }
    return NULL;
}

static volatile uint8_t *_map_mmio(uacpi_namespace_node *node)
{
    uintptr_t base = 0;
    if (uacpi_for_each_device_resource(node, "_CRS", _extract_mmio, &base) == UACPI_STATUS_OK
        && base != 0)
        return vmm_map_hhdm(base, DW_I2C_MMIO_SIZE, PTFLAG_P | PTFLAG_RW | PTFLAG_PCD | PTFLAG_PWT);

    const pci_device_t *dev = _find_pci_device(node);
    if (dev == NULL || !dev->bars[0].valid || dev->bars[0].is_io)
        return NULL;

    pci_enable_memory_space(dev);
    volatile uint8_t *mmio = pci_map_bar(dev, 0);
    if (mmio != NULL && dev->vendor_id == PCI_VENDOR_INTEL) {
        *(volatile uint32_t *) (mmio + DW_LPSS_PRIV_CLOCKS) |= DW_LPSS_CLOCKS_EN;
        *(volatile uint32_t *) (mmio + DW_LPSS_PRIV_RESETS) = DW_LPSS_RESETS_RELEASE;
    }
    return mmio;
}

static void _apply_timing(uacpi_namespace_node *node, bool fast)
{
    uacpi_object *pkg = NULL;
    if (uacpi_eval_simple_package(node, fast ? "FMCN" : "SSCN", &pkg) != UACPI_STATUS_OK)
        return;

    uacpi_object_array arr;
    uacpi_u64 hcnt = 0, lcnt = 0, sda_hold = 0;
    if (uacpi_object_get_package(pkg, &arr) == UACPI_STATUS_OK && arr.count >= 3
        && uacpi_object_get_integer(arr.objects[0], &hcnt) == UACPI_STATUS_OK
        && uacpi_object_get_integer(arr.objects[1], &lcnt) == UACPI_STATUS_OK
        && uacpi_object_get_integer(arr.objects[2], &sda_hold) == UACPI_STATUS_OK) {
        _write32(fast ? DW_IC_FS_SCL_HCNT : DW_IC_SS_SCL_HCNT, (uint32_t) hcnt);
        _write32(fast ? DW_IC_FS_SCL_LCNT : DW_IC_SS_SCL_LCNT, (uint32_t) lcnt);
        _write32(DW_IC_SDA_HOLD, (uint32_t) sda_hold);
    }
    uacpi_object_unref(pkg);
}

static bool _set_enable(bool enable)
{
    uint64_t deadline = timer_get_ticks() + DW_I2C_TIMEOUT_MS;
    _write32(DW_IC_ENABLE, enable);
    while ((_read32(DW_IC_ENABLE_STATUS) & DW_IC_ENABLE_EN) != enable) {
        if (timer_get_ticks() >= deadline)
            return false;
        asm_pause();
    }
    return true;
}

static bool _failed(uint64_t deadline)
{
    return (_read32(DW_IC_RAW_INTR_STAT) & DW_IC_INTR_TX_ABRT) != 0
           || timer_get_ticks() >= deadline;
}

bool dw_i2c_init(uacpi_namespace_node *node, uint16_t slave_addr, uint32_t speed_hz)
{
    (void) uacpi_execute_simple(node, "_PS0");

    _mmio = _map_mmio(node);
    if (_mmio == NULL || _read32(DW_IC_COMP_TYPE) != DW_I2C_COMP_TYPE_VALUE || !_set_enable(false))
        return false;

    bool fast = speed_hz >= DW_I2C_FAST_SPEED_HZ;
    _apply_timing(node, fast);
    _write32(
        DW_IC_CON,
        DW_IC_CON_MASTER | DW_IC_CON_SLAVE_DISABLE | DW_IC_CON_RESTART_EN
            | (fast ? DW_IC_CON_SPEED_FAST : DW_IC_CON_SPEED_STD));
    _write32(DW_IC_TAR, slave_addr & 0x7FU);
    _write32(DW_IC_INTR_MASK, 0U);
    (void) _read32(DW_IC_CLR_INTR);
    return _set_enable(true);
}

bool dw_i2c_transfer(const void *tx, size_t tx_len, void *rx, size_t rx_len)
{
    const uint8_t *tx_buf = tx;
    uint8_t *rx_buf = rx;
    uint64_t deadline = timer_get_ticks() + DW_I2C_TIMEOUT_MS;
    size_t sent = 0, issued = 0, received = 0;

    while (sent < tx_len || received < rx_len) {
        if (_failed(deadline))
            goto fail;
        bool tx_ready = (_read32(DW_IC_STATUS) & DW_IC_STATUS_TFNF) != 0;
        if (sent < tx_len) {
            if (tx_ready) {
                bool last = sent + 1U == tx_len && rx_len == 0;
                _write32(DW_IC_DATA_CMD, tx_buf[sent++] | (last ? DW_IC_DATA_CMD_STOP : 0U));
            }
            continue;
        }
        if (tx_ready && issued < rx_len && issued - received < DW_I2C_MAX_IN_FLIGHT) {
            uint32_t cmd = DW_IC_DATA_CMD_READ;
            if (issued == 0 && tx_len > 0)
                cmd |= DW_IC_DATA_CMD_RESTART;
            if (issued + 1U == rx_len)
                cmd |= DW_IC_DATA_CMD_STOP;
            _write32(DW_IC_DATA_CMD, cmd);
            issued++;
        }
        if ((_read32(DW_IC_STATUS) & DW_IC_STATUS_RFNE) != 0)
            rx_buf[received++] = (uint8_t) _read32(DW_IC_DATA_CMD);
    }

    while ((_read32(DW_IC_STATUS) & (DW_IC_STATUS_TFE | DW_IC_STATUS_MST_ACTIVITY))
           != DW_IC_STATUS_TFE) {
        if (_failed(deadline))
            goto fail;
        asm_pause();
    }
    if ((_read32(DW_IC_RAW_INTR_STAT) & DW_IC_INTR_TX_ABRT) == 0)
        return true;

fail:
    _set_enable(false);
    (void) _read32(DW_IC_CLR_INTR);
    _set_enable(true);
    return false;
}
